# Hardware

[README](../README.md) · [Hardware](hardware.md) · [Setup](setup.md) · [Using it](usage.md) · [Configuration](configuration.md) · [REST API and MCP](api.md) · [Development](development.md)

Parts, wiring and the PSU menu settings.

## What you need

- ESP32-S3 Super Mini (4 MB flash), or another supported board: an ESP32-C3 or ESP32-C6
  Super Mini (wired the same way), a Seeed XIAO on the XIAO carrier, or the ESP32-S3-MINI
  board (see [Boards](#boards))
- a 4–5 pin 2.54 mm header/socket to match the PSU's dongle connector, plus wires
- a multimeter

## Wiring

The PSU's UART is 3.3 V logic, because the original ESP8266/ESP8684 module
connects to it directly. No level shifter is needed.

| PSU dongle connector | ESP32-S3 Super Mini |
|---|---|
| 5V | 5V |
| GND | GND |
| TX (PSU → dongle) | GPIO44 (`RX` on the silkscreen) |
| RX (dongle → PSU) | GPIO43 (`TX` on the silkscreen) |
| EN | **not connected** |

> **Warning:** the PSU's 5 V goes to the Super Mini's **5V** pin, **never** to its
> **3V3** pin. 5 V on 3V3 destroys the ESP32-S3. The Super Mini makes its own 3.3 V
> from the 5V pin.

**Identify the pins before you power anything.** The pin order is not
documented reliably, so check it on your own original dongle. Use continuity
mode to trace each header pin to the ESP module on the dongle:

- the pin connected to the module's **TXD** is the PSU's **RX** line → GPIO43
- the pin connected to the module's **RXD** is the PSU's **TX** line → GPIO44
- **GND** connects to the module's GND and the shield can
- **5V**: find it by measuring, not by tracing. With the original dongle removed
  and the PSU switched on, carefully measure each socket pin against GND: the
  **5V** pin reads about 5 V. Wire it to the Super Mini's **5V** pin only. A pin
  that reads about 3.3 V is a signal line (or, on some dongles, a 3.3 V supply
  pin): never wire it to the Super Mini's 5V or 3V3 pin.
- the remaining pin goes to the module's **EN**; leave it unconnected. People
  in the EEVblog thread who left EN connected to their reflashed modules got no
  communication with the PSU at all.

If you get RX and TX swapped, nothing gets damaged: the log shows
`Power supply not responding` and the LED stays red. Swap the two wires.

Other notes:

- **Don't power it from USB and the PSU at the same time.** On most Super Mini
  boards the 5V pin is wired straight to USB VBUS. Flash the first time over USB
  with the board *out of the PSU*; after that, update over WiFi (OTA).
- The RD6030's case is metal and the Super Mini's chip antenna is small. Place
  the antenna as close to the dongle slot opening as you can, and keep it clear
  of the metal case.
- The on-board WS2812 LED (GPIO48; on the C6 Super Mini GPIO8; on the XIAO carrier, the carrier's LED) shows status: **red** = PSU not answering,
  **blue** = PSU OK but Home Assistant isn't connected, **dim green** = all good.
  The ESP32-C3 Super Mini has a single blue LED instead: on = PSU not answering,
  blinking = Home Assistant not connected, off = all good.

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
