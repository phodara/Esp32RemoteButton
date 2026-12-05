# Zigbee mailbox indicator

The ESP32-C6 joins Home Assistant's existing Zigbee network as a router and exposes a light and a **Mailbox Acknowledge** binary sensor. When the mailbox door opens, Home Assistant turns on the indicator and the beacon. Both stay lit after the door closes. The wired button clears the indicator locally and tells Home Assistant to turn both lights off. The local LED starts off on power-up.

## Wiring

The default PlatformIO target is the **Seeed Studio XIAO ESP32C6 with 4 MB flash**. Its pin marked `D10` (GPIO18) sits between `3V3` and `D9` (GPIO20). Keep the board powered by USB so it can route Zigbee traffic. [Seeed Studio XIAO ESP32C6 pinout](https://wiki.seeedstudio.com/xiao_esp32c6_getting_started/)

| Part | Wiring |
| --- | --- |
| External LED | D10 → 330 Ω resistor → LED anode. Connect the cathode to GND. |
| Normally open momentary switch | Connect one contact to D9 and the other to GND. Firmware enables the internal pull-up. |

For an **Espressif ESP32-C6-DevKitC-1 with 8 MB flash**, wire the same components to GPIO10 (LED) and GPIO11 (switch). Select that target by adding `-e esp32-c6-devkitc-1` to the PlatformIO build and upload commands. [Espressif board pinout](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32c6/esp32-c6-devkitc-1/user_guide.html#header-block)

## Build, upload, and pair

1. Connect the board to your computer with a data-capable USB cable. The XIAO uses its USB-C port. On the DevKitC-1, use the USB-to-UART port for upload and serial logging.
2. From this project folder, run `pio run` to build and `pio run -t upload` to flash. Use `pio device monitor` for serial logs at 115200 baud.
3. In Home Assistant, open the ZHA Zigbee integration and select **Add device**. The board scans for an open network on first boot. If needed, restart the board while joining is enabled. [Home Assistant ZHA pairing guide](https://www.home-assistant.io/integrations/zha/#adding-devices)
4. Open the device Home Assistant discovers and copy its light and **Mailbox Acknowledge** entity IDs. Toggle the light from Home Assistant to check the LED wiring. If the board was already paired before the button endpoint was added, run **Reconfigure** on the ZHA device page and refresh it to discover the button.

## Terminal diagnostics

With the board connected over USB, open `pio device monitor --echo` from the project folder. Enter a command and press Return. The commands work before Zigbee pairing.

| Command | Result |
| --- | --- |
| `blink` | Flashes the external LED three times, then restores the mailbox indicator state. |
| `switch` | Reads the momentary contact switch. Expect `released (HIGH)` at rest and `pressed (LOW)` while held. |
| `ack` | Simulates a brief button press to test that Home Assistant turns both lights off. |
| `zigbee` | Shows whether the board is looking for a network or has saved pairing information. |
| `help` | Lists the commands. |

The terminal also prints press and release events as they happen. A button press during the blink test ends it and clears the mailbox indicator. Press Ctrl+C to close the PlatformIO monitor.

## Home Assistant automation

1. Create a blank automation under **Settings → Automations & scenes**. Open its menu, select **Edit in YAML**, and paste [home-assistant/mailbox-open.yaml](home-assistant/mailbox-open.yaml).
2. The example uses the current mailbox contact sensor, acknowledge button, indicator, and beacon entity IDs. Update these IDs if you use different devices. The contact sensor reports `off` when closed and `on` when open. The acknowledge button reports `on` while pressed. [Home Assistant state triggers](https://www.home-assistant.io/docs/automation/trigger/#state-trigger)
3. Save and enable the automation.

## Verify the complete setup

1. With the mailbox closed, open it and confirm that both lights turn on.
2. Close the mailbox and confirm that both lights stay on.
3. Open the mailbox again, then press the local button while the door is open. Confirm that both lights turn off and stay off while the door remains open.
4. Close and reopen the mailbox. Confirm that both lights turn on again.

## License

Released under the [MIT License](LICENSE).
