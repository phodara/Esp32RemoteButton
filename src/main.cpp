#include <Arduino.h>
#include <Zigbee.h>
#include <atomic>
#include <cstring>

namespace {
#if defined(ARDUINO_XIAO_ESP32C6)
constexpr uint8_t ledPin = D10;
constexpr uint8_t buttonPin = D9;
#else
constexpr uint8_t ledPin = 10;
constexpr uint8_t buttonPin = 11;
#endif
constexpr uint8_t lightEndpoint = 1;
constexpr uint8_t acknowledgeEndpoint = 2;
constexpr uint16_t coordinatorAddress = 0x0000;
constexpr uint8_t zhaEndpoint = 1;
constexpr uint32_t debounceMs = 30;
constexpr uint32_t acknowledgementTestMs = 150;
constexpr uint32_t blinkHalfPeriodMs = 250;
constexpr uint32_t blinkDurationMs = 6 * blinkHalfPeriodMs;

ZigbeeLight mailboxLight(lightEndpoint);
ZigbeeBinary acknowledgeButton(acknowledgeEndpoint);
bool acknowledgeEndpointReady = false;
// The Zigbee task updates the requested state. The Arduino loop owns the LED pin.
std::atomic<bool> mailboxLedOn{false};
bool zigbeeStarted = false;
bool rawPressed = false;
bool stablePressed = false;
uint32_t buttonChangedAt = 0;
bool acknowledgementTest = false;
uint32_t acknowledgementTestStartedAt = 0;
bool blinking = false;
uint32_t blinkStartedAt = 0;
char serialLine[32];
size_t serialLength = 0;
bool serialLineTooLong = false;

void setMailboxLed(bool on) {
  mailboxLedOn.store(on);
}

void acknowledgeMailbox() {
  blinking = false;
  if (zigbeeStarted && esp_zb_lock_acquire(portMAX_DELAY)) {
    // Serialize the local acknowledgment with incoming Zigbee commands.
    bool off = false;
    const auto status = esp_zb_zcl_set_attribute_val(
      lightEndpoint, ESP_ZB_ZCL_CLUSTER_ID_ON_OFF, ESP_ZB_ZCL_CLUSTER_SERVER_ROLE,
      ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID, &off, false
    );
    setMailboxLed(false);
    esp_zb_lock_release();
    if (status != ESP_ZB_ZCL_STATUS_SUCCESS) {
      Serial.println("Could not update the Zigbee light state");
    }
    return;
  }
  setMailboxLed(false);
}

void printSwitchState(bool pressed) {
  Serial.println(pressed ? "Switch: pressed (LOW)" : "Switch: released (HIGH)");
}

void reportAcknowledgeButton(bool pressed) {
  if (!zigbeeStarted || !acknowledgeEndpointReady) {
    return;
  }
  if (!acknowledgeButton.setBinaryInput(pressed) ||
      !esp_zb_lock_acquire(pdMS_TO_TICKS(100))) {
    Serial.println("Could not update the Zigbee button state");
    return;
  }

  // The pinned Zigbee SDK's report helper asserts for this Binary Input attribute.
  // Send the standard ZCL report to ZHA through the APS API instead.
  constexpr uint8_t reportFrameControl = 0x18;  // Server to client, no default response.
  constexpr uint8_t reportAttributesCommand = 0x0a;
  constexpr uint16_t presentValue = ESP_ZB_ZCL_ATTR_BINARY_INPUT_PRESENT_VALUE_ID;
  static uint8_t sequence = 0;
  uint8_t payload[] = {
    reportFrameControl, sequence++, reportAttributesCommand,
    static_cast<uint8_t>(presentValue), static_cast<uint8_t>(presentValue >> 8),
    ESP_ZB_ZCL_ATTR_TYPE_BOOL, static_cast<uint8_t>(pressed),
  };
  esp_zb_apsde_data_req_t report = {};
  report.dst_addr_mode = ESP_ZB_APS_ADDR_MODE_16_ENDP_PRESENT;
  report.dst_addr.addr_short = coordinatorAddress;
  report.dst_endpoint = zhaEndpoint;
  report.src_endpoint = acknowledgeEndpoint;
  report.profile_id = ESP_ZB_AF_HA_PROFILE_ID;
  report.cluster_id = ESP_ZB_ZCL_CLUSTER_ID_BINARY_INPUT;
  report.asdu = payload;
  report.asdu_length = sizeof(payload);
  report.tx_options = ESP_ZB_APSDE_TX_OPT_ACK_TX;
  const esp_err_t status = esp_zb_aps_data_request(&report);
  esp_zb_lock_release();
  if (status != ESP_OK) {
    Serial.printf("Could not report the Zigbee button state: %s\n", esp_err_to_name(status));
  }
}

void printDiagnosticHelp() {
  Serial.println("Diagnostics: blink | switch | ack | zigbee | help");
}

void printZigbeeStatus() {
  if (!zigbeeStarted || !esp_zb_lock_acquire(pdMS_TO_TICKS(100))) {
    Serial.println("Zigbee: status unavailable");
    return;
  }

  const bool factoryNew = esp_zb_bdb_is_factory_new();
  const uint8_t channel = esp_zb_get_current_channel();
  const uint16_t address = esp_zb_get_short_address();
  esp_zb_lock_release();

  if (factoryNew) {
    Serial.println("Zigbee: unpaired, looking for an open network");
  } else {
    Serial.printf("Zigbee: pairing stored, channel %u, short address 0x%04x\n",
                  static_cast<unsigned>(channel), static_cast<unsigned>(address));
  }
}

void runDiagnosticCommand(uint32_t now) {
  if (std::strcmp(serialLine, "blink") == 0) {
    blinking = true;
    blinkStartedAt = now;
    Serial.println("Blinking the LED three times");
  } else if (std::strcmp(serialLine, "switch") == 0) {
    printSwitchState(digitalRead(buttonPin) == LOW);
  } else if (std::strcmp(serialLine, "ack") == 0) {
    acknowledgementTest = true;
    acknowledgementTestStartedAt = now;
  } else if (std::strcmp(serialLine, "zigbee") == 0) {
    printZigbeeStatus();
  } else if (std::strcmp(serialLine, "help") == 0) {
    printDiagnosticHelp();
  } else {
    Serial.println("Unknown command. Type help.");
  }
}

void readDiagnosticCommands(uint32_t now) {
  // Limit work per loop so serial input cannot starve the button.
  for (size_t count = 0; count < sizeof(serialLine) && Serial.available() > 0; ++count) {
    const int character = Serial.read();
    if (character == '\r' || character == '\n') {
      if (serialLineTooLong) {
        Serial.println("Command too long. Type help.");
      } else if (serialLength > 0) {
        serialLine[serialLength] = '\0';
        runDiagnosticCommand(now);
      }
      serialLength = 0;
      serialLineTooLong = false;
    } else if (serialLength < sizeof(serialLine) - 1) {
      serialLine[serialLength++] = static_cast<char>(character);
    } else {
      serialLineTooLong = true;
    }
  }
}

void updateLed(uint32_t now) {
  bool on = mailboxLedOn.load();
  if (blinking) {
    const uint32_t elapsed = now - blinkStartedAt;
    if (elapsed < blinkDurationMs) {
      on = (elapsed / blinkHalfPeriodMs) % 2 == 0;
    } else {
      blinking = false;
      Serial.println("LED blink test complete");
    }
  }
  digitalWrite(ledPin, on ? HIGH : LOW);
}
}  // namespace

void setup() {
  Serial.begin(115200);
  pinMode(ledPin, OUTPUT);
  digitalWrite(ledPin, LOW);
  pinMode(buttonPin, INPUT_PULLUP);

  mailboxLight.setManufacturerAndModel("DIY", "Mailbox Indicator");
  mailboxLight.setPowerSource(ZB_POWER_SOURCE_MAINS);
  mailboxLight.onLightChange(setMailboxLed);
  Zigbee.addEndpoint(&mailboxLight);
  if (acknowledgeButton.addBinaryInput()) {
    acknowledgeButton.setBinaryInputDescription("Mailbox Acknowledge");
    acknowledgeEndpointReady = Zigbee.addEndpoint(&acknowledgeButton);
  }
  if (!acknowledgeEndpointReady) {
    Serial.println("Could not register the Zigbee acknowledge button");
  }

  Serial.println("Starting the mailbox indicator Zigbee router");
  zigbeeStarted = Zigbee.begin(ZIGBEE_ROUTER);
  if (zigbeeStarted) {
    Serial.println("Zigbee ready. Enable joining in Home Assistant for first-time pairing.");
  } else {
    Serial.println("Zigbee failed to start");
  }
  printDiagnosticHelp();
}

void loop() {
  const uint32_t now = millis();
  readDiagnosticCommands(now);
  if (acknowledgementTest && now - acknowledgementTestStartedAt >= acknowledgementTestMs) {
    acknowledgementTest = false;
  }
  const bool pressed = digitalRead(buttonPin) == LOW || acknowledgementTest;
  if (pressed != rawPressed) {
    rawPressed = pressed;
    buttonChangedAt = now;
  }

  if (rawPressed != stablePressed && now - buttonChangedAt >= debounceMs) {
    stablePressed = rawPressed;
    if (stablePressed) {
      acknowledgeMailbox();
    }
    reportAcknowledgeButton(stablePressed);
    printSwitchState(stablePressed);
  }

  updateLed(now);
  delay(5);
}
