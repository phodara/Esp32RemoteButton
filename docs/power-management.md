# Battery power: design notes

**Status:** proposal. The current firmware runs as a mains-powered Zigbee router and implements none of this yet.

The goal is to run the mailbox indicator on a battery and still have the button turn off both the indicator and the beacon quickly.

**Recommendation:** make the board a Zigbee end device that uses light sleep and wakes instantly on the button. Then reduce the LED's draw, which costs more battery than the radio.

## Why not deep sleep with a 30-second wake

- **Most "turn on" commands would be lost.** The board doesn't check the mailbox itself; Home Assistant sends it a command. While the board sleeps, its parent router holds that command for only about 7.7 seconds. If the board wakes every 30 seconds, about three of every four commands expire before it asks for them. ZHA doesn't queue commands to send later.
- **Every deep-sleep wake is a reboot.** The board has to restart Zigbee and rejoin the network, which keeps the radio on for about a second at tens of milliamps. Doing that every 30 seconds costs more than staying connected in light sleep.

## Recommended design

1. **Switch from Zigbee router to end device.** Routers must stay awake; end devices can sleep.
2. **Use light sleep instead of deep sleep.** The board stays joined to the network between check-ins and wakes almost instantly.
3. **Check in with the parent every 5–7 seconds,** inside the 7.7-second window. "Mailbox opened" then reaches the LED within about 7 seconds. Each check-in uses only a few milliseconds of radio time. The chip's sleep current dominates, so stretching to 30 seconds would save very little.
4. **Check in every quarter second for about 10 seconds after a press or command,** then drop back to the slow rate.
5. **Report the battery level hourly.** You get a low-battery warning, and ZHA won't mark the board unavailable, which it does to battery devices that stay silent for 6 hours.

## Turning both lights off quickly

- **Wake on the button press itself** with a GPIO interrupt. An end device can transmit at any time without waiting for its next check-in. Home Assistant sees the press within a fraction of a second, and the beacon runs on mains power, so it turns off right away.
- **Turn the local LED off before transmitting,** so it responds even if the radio is slow.
- **Send one message per press.** The firmware now sends a "pressed" report and then a "released" report. Sending a single command, the way a Zigbee remote does, triggers a `zha_event` that the automation can use. That halves the transmissions.
- **Remove the indicator from Home Assistant's turn-off action.** The board already turns itself off and can report that state, so the command would only wake a sleeping device for nothing.
- **Optional:** bind the button directly to the beacon in ZHA. The press then turns the beacon off even if Home Assistant is slow or down.

## Will the board miss "mailbox opened" while asleep?

No, as long as it checks in more often than its parent holds messages. The cost is a short delay, not a lost notification.

The board doesn't watch the mailbox. The door sensor reports to Home Assistant on its own, so the board sleeping doesn't affect it. When the door opens:

1. The door sensor tells Home Assistant right away.
2. Home Assistant turns on the beacon. The beacon runs on mains power and is always listening, so it lights immediately.
3. Home Assistant sends "turn on" to the board. The board's parent router holds the message, because the board is asleep.
4. The board wakes on its next check-in, which is no more than 5–7 seconds away. It asks its parent for waiting messages, receives "turn on", and lights the LED.

The LED therefore comes on within a few seconds of the beacon, about 3 seconds later on average.

### When a message can be lost

- **The check-in interval is longer than the parent's hold time.** Many Zigbee radios hold messages for sleeping devices for about 7.7 seconds, but the exact time depends on the radio. A 5-second interval leaves margin. This is the reason a 30-second interval fails.
- **The board has lost its parent.** For example, the router it connects through is unplugged. Messages sent while it's finding a new parent are lost.
- **The radio link drops a message,** which is rare.

### Safety net in the automation

Turn the beacon on first so it's never delayed. Then retry the indicator a few times until Home Assistant confirms it's on:

```yaml
- action: light.turn_on
  target:
    entity_id: light.third_reality_inc_3rsnl02043z
- repeat:
    sequence:
      - action: light.turn_on
        continue_on_error: true
        target:
          entity_id: light.living_room_mailboxsmartindicator
      - delay: 3
    until:
      - condition: or
        conditions:
          - condition: state
            entity_id: light.living_room_mailboxsmartindicator
            state: "on"
          - condition: template
            value_template: "{{ repeat.index >= 3 }}"
```

When a command fails, ZHA reports an error and doesn't mark the light on. `continue_on_error` keeps the automation running after that error, so it can try again up to three times.

### Most robust option

Have the board check the beacon's state each time it wakes and copy it. A lost message then doesn't matter, because the board catches up at its next check-in. This takes more firmware work and isn't needed if the check-in interval stays at about 5 seconds.

## The LED is the biggest drain

A steady 5 mA LED that stays lit 6 hours a day uses about 5 times as much as the radio. Options, best first:

- **Blink it.** A 50 ms flash every 2 seconds averages about 0.1 mA and catches the eye better.
- **Use a high-efficiency LED with a larger resistor.** About 1 mA is visible indoors.
- **Use an indicator that holds without power,** such as e-paper or a latching mechanical flag.

## Rough battery life

These figures are estimates. They assume the LED is lit 6 hours a day and a light-sleep floor of about 0.2 mA, which hasn't been measured on this board. A power profiler such as the Nordic PPK2 would give real numbers.

| Design | Average draw | 2,000 mAh LiPo lasts |
| --- | --- | --- |
| Deep sleep, wake every 30 s, steady LED | ~3.3 mA | ~3–4 weeks |
| Light sleep, check in every 7 s, steady LED | ~1.5 mA | ~2 months |
| Light sleep, check in every 7 s, blinking LED | ~0.3 mA | ~9–10 months |

## Practical notes

- **Use the XIAO for battery power.** It has a LiPo charger and battery pads on the back. The DevKitC-1's power LED and USB-to-UART chip draw milliamps all the time.
- **The button pin matters only with deep sleep.** On the ESP32-C6, only GPIO0–GPIO7 can wake the chip from deep sleep, so D9 (GPIO20) can't. The button would move to D0–D2. Light sleep can wake from any pin.
- **The board must be re-paired.** Changing from router to end device means removing the board from ZHA, erasing its flash and pairing it again. Its entity IDs may change, so the automation will need updating. Any devices that currently route through it will find another router.
- **For the longest battery life, consider the ESP32-H2,** Espressif's Zigbee-only chip. It draws less while receiving and sleeping, and the same Zigbee library supports it.

## Library changes for light sleep

Light sleep needs two changes to the Arduino libraries. The automation safety net above needs none. These findings were checked on 2026-12-05 against the installed pioarduino platform 55.03.311 (Arduino core 3.3.11) and the arduino-esp32 master branch.

1. **Rebuild the Arduino core with power management on.** The prebuilt core for the ESP32-C6 ships with power management off (`CONFIG_PM_ENABLE` is not set), so the chip can't enter light sleep. pioarduino can rebuild the core with different settings: adding `custom_sdkconfig` to `platformio.ini` switches the project to a combined Arduino and ESP-IDF build. The first build downloads ESP-IDF and recompiles the core, so it takes much longer. A starting point, including the end-device settings, based on the options Espressif's light-sleep Zigbee example uses and not yet tested here:

   ```ini
   [env:seeed_xiao_esp32c6]
   board = seeed_xiao_esp32c6
   board_build.partitions = zigbee.csv
   build_flags = -DZIGBEE_MODE_ED
   custom_sdkconfig =
     CONFIG_PM_ENABLE=y
     CONFIG_FREERTOS_USE_TICKLESS_IDLE=y
     CONFIG_IEEE802154_SLEEP_ENABLE=y
   ```

2. **Patch the Zigbee library's signal handler.** When the Zigbee stack is ready to sleep, it sends a "can sleep" signal, and the firmware must respond by calling `esp_zb_sleep_now()`. The Arduino Zigbee library defines the only signal handler, in `libraries/Zigbee/src/ZigbeeCore.cpp`, and that handler has no case for this signal. A sketch can't supply its own handler, because the library already defines one. Neither the installed core nor the master branch handles the signal, although the prebuilt Zigbee SDK does include the sleep functions (`esp_zb_sleep_enable()` and `esp_zb_sleep_now()`).

   The cleanest fix is to copy the Zigbee library into the project's `lib/` folder, which PlatformIO uses ahead of the built-in copy, and add the missing case there. The change then lives in the repo and survives core updates. An edit to the copy under `~/.platformio` would be lost at the next platform update.

The remaining changes are in the firmware and use existing APIs: switch the role to end device, turn the receiver off when idle with `Zigbee.setRxOnWhenIdle(false)`, enable Zigbee sleep, set the check-in interval and set up the button wake.

The alternative is to drop Arduino and start from Espressif's light-sleep Zigbee example for ESP-IDF, which already handles the sleep signal. Either way, prove light sleep with a small test sketch and a current measurement before rewriting the firmware.
