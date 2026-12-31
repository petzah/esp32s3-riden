# Hardware

[README](../README.md) · [Hardware](hardware.md) · [Setup](setup.md) · [Updates](updates.md) · [Using it](usage.md) · [Configuration](configuration.md) · [REST API and MCP](api.md) · [Development](development.md)

Parts, wiring, PSU models and the PSU menu settings.

## What you need

- ESP32-S3 Super Mini (4 MB flash), or another supported board: an ESP32-C3 or ESP32-C6
  Super Mini (wired the same way), a Seeed XIAO on the XIAO carrier, or the ESP32-S3-MINI
  board (see [Boards](#boards))
- a 2×4 pin 2.54 mm header to match the PSU's dongle connector, plus wires; or the
  [Super Mini carrier](../hardware/README.md#super-mini-carrier), a small PCB that plugs into it (KiCad and JLCPCB files)
- a multimeter

## Wiring

The PSU's UART is 3.3 V logic, because the original ESP8266/ESP8684 module
connects to it directly. No level shifter is needed.

| PSU dongle connector | ESP32-S3 Super Mini |
|---|---|
| 5V | 5V |
| GND | GND |
| RX (PSU → dongle) | RX (GPIO44) |
| TX (dongle → PSU) | TX (GPIO43) |
| EN, 3V3, NC | **not connected** |

RX and TX are named as on the original dongle and on the [carriers](../hardware/README.md), as the dongle sees them:
connect RX to RX and TX to TX. (Firmware documents up to 2.8.0 named them the other way round, as the PSU sees them. The
wiring is the same.)

> **Warning:** the PSU's 5 V goes to the Super Mini's **5V** pin, **never** to its
> **3V3** pin. 5 V on 3V3 destroys the ESP32-S3. The Super Mini makes its own 3.3 V
> from the 5V pin.

The connector has 2 rows of 4 pins. [The dongle connector](../hardware/README.md#the-dongle-connector) shows where each one is;
this was confirmed on an RD6030.

**Check the pins before you power anything**, on your own original dongle. Use continuity mode to trace each
header pin to the ESP module on it:

- the pin connected to the module's **RXD** is **RX** → GPIO44
- the pin connected to the module's **TXD** is **TX** → GPIO43
- **GND** connects to the module's GND and the shield can
- **5V**: find it by measuring, not by tracing. With the original dongle removed
  and the PSU switched on, carefully measure each socket pin against GND: the
  **5V** pin reads about 5 V. Wire it to the Super Mini's **5V** pin only. A pin
  that reads about 3.3 V is a signal line or a 3.3 V supply
  pin: never wire it to the Super Mini's 5V or 3V3 pin.
- the module's **EN** goes to another pin; leave it unconnected. People
  in the EEVblog thread who left EN connected to their reflashed modules got no
  communication with the PSU at all.

If you get RX and TX swapped, nothing gets damaged: the log shows
`Power supply not responding` and the LED turns blue once you take over (**Take over and Lock
keypad** on the web page). Swap the two wires.

Other notes:

- **Don't power it from USB and the PSU at the same time.** On most Super Mini
  boards the 5V pin is wired straight to USB VBUS. Flash the first time over USB
  with the board *out of the PSU*; after that, update over WiFi (OTA).
- The RD6030's case is metal and the Super Mini's chip antenna is small. Place
  the antenna as close to the dongle slot opening as you can, and keep it clear
  of the metal case.

### WiFi transmit power

The Super Mini images (S3, C3, C6) send with 15 dBm instead of the chip's maximum of about 20 dBm. Some of these
boards receive well but can't connect at full power: the log then repeats `Disconnected … reason='Auth Expired'`
for every access point. One ESP32-S3 Super Mini, measured on USB power, failed 3 to 37 times in a row at full
power, and connected at the first attempt in every start with 15 or 11 dBm. The reach is a little shorter. If your
board works at full power and needs it, change `output_power` under `wifi:` in its
`riden-supermini-….yaml` (up to 20.5 dB) and [build it yourself](configuration.md#building-your-own-image).

A dongle that can't connect can't update itself over WiFi either: flash the new version over USB. That keeps its
settings, as long as the flash isn't erased.

## PSU models

One firmware covers the whole RD60xx family ([which are tested](../README.md#supported-models)). The dongle reads the model
from the PSU and adapts the scaling, the web UI's limits and decimals, and the Home Assistant number ranges and steps.

- Home Assistant reads number ranges when it connects. When a dongle meets a new
  model for the first time, HA shows that model's ranges after the dongle's next
  restart; the dongle remembers the model from then on.
- If your model shows up wrong, the web UI's Dongle → Status shows its model id.
  Please report it.
- The UniSoft alternative firmware (available for some models) has not been tried.

## Status LED

The on-board WS2812 RGB LED (GPIO48; on the C6 Super Mini GPIO8; on the XIAO carrier, the
carrier's LED) shows how the dongle is doing. **Green is good, red is bad.** The ESP32-C3 Super
Mini has a single blue LED without colours, so it shows the same with patterns:

| RGB LED | C3's blue LED | Meaning |
|---|---|---|
| **green, blinking** (1 s on, 1 s off) | a short flash every 2 s | connected to WiFi and talking to the PSU |
| **green** | off | connected to WiFi, keypad released: the PSU isn't polled |
| **blue** | on | connected to WiFi, but the PSU doesn't answer |
| **red, blinking** (fast) | blinking fast | trying to connect to WiFi |
| **red** | on | no WiFi: the setup hotspot is up ([Hotspot](setup.md#hotspot)) |

- While the keypad is released, the dongle only notices a missing PSU with the
  [Released Check](usage.md#front-panel-keypad-lock) on. With it off, the LED stays green.
- A hotspot with your own password counts as a network: the LED is then green or blue, not red.
- **Red where it should be green?** Some boards, also of the same type, have an LED with red and green the
  other way round (blue is right). Turn on **Dongle → Status LED → Swap red and green** on the web page,
  which also says what the LED should show right now. It is stored on the dongle and kept by updates.
- The LED doesn't show whether Home Assistant is connected. The dongle works without it.

## PSU settings

In the PSU's system settings menu:

| Setting | Value |
|---|---|
| Interface | `TTL` (`TTL+EN` only exists in the UniSoft alternative firmware, which some models can run but the RD6030 can't; the dongle hasn't been tried with it) |
| Baudrate | `115200` (or match `baud_rate` in the YAML) |
| Address | `1` (or match `modbus_address`) |

How often the dongle polls, and what to do at lower baud rates: see
[Polling speed](usage.md#polling-speed-and-home-assistant-reporting).

## Boards

The ESP32-S3 Super Mini wired as above, the ESP32-C3 and ESP32-C6 Super Minis (wired the same
way, to their TX/RX pins), the ESP32-S3-MINI board and the Seeed XIAO carrier all run this
firmware. Each has its own release files, pins and status LED: see
[Ready-made firmware](setup.md#ready-made-firmware-no-build-needed).
