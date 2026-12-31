# Riden RD60xx → ESPHome (ESP32 Super Mini and others)

Replaces the stock WiFi dongle of a Riden RD60xx bench power supply with a small ESP32
board running ESPHome (an ESP32-S3, -C3 or -C6 Super Mini, an ESP32-S3-MINI board or a
Seeed XIAO), so you can control it from Home Assistant, the dongle's own web
page, an [Android app](#android-app), a REST API or an AI assistant (MCP).

Unlike a plain `modbus_controller` YAML config, this project ships a small
ESPHome **external component** (`components/riden`) that:

- talks Modbus RTU to the PSU itself: one transaction at a time, CRC/exception
  checks, timeouts, and up to 3 tries for each write
- **detects the model** (RD6006/6006P/RK6006/6012/6012P/6018/6018P/6024/6030) and
  applies the right voltage/current/power scaling, including the RD6012P's
  current range switching
- decodes the temperature **sign register** properly (negative probe readings work)
- sends writes **ahead of polling** and merges rapid changes (a dragged slider
  causes one or two writes, not dozens)
- polls fast (every 250 ms by default at 115200 baud) while sending Home
  Assistant only as much as you want (**HA Reporting**: off, every second up to
  once a day)
- notices when the PSU stops answering (sensors go *unavailable*, Status shows
  `Disconnected`) and detects the model again when it comes back
- **syncs the PSU clock** from Home Assistant on connect and at every time sync
- **shows the preset recalled on the PSU's keypad** when it takes over, although the PSU doesn't report it: it
  compares the live voltage and current with the stored presets
- never re-applies a remembered switch state on ESP reboot, so **rebooting the
  dongle never turns the output on or off**
- includes its own **web interface** (`components/riden_web`) for controlling
  and configuring the PSU directly from a browser, with or without Home Assistant, with
  charts of up to 24 hours
- is **one generic firmware for every dongle**: no secrets are built in. WiFi is
  set on the dongle, Home Assistant sets the encryption key when it adds the
  dongle, and updates come from GitHub releases with **one click**, or from a file on
  your computer (signed, so a dongle only accepts this project's firmware)

## Disclaimer

**Use this firmware and any dongle built from this project at your own risk.** They are provided "as is",
without warranty of any kind, express or implied, including fitness for a particular purpose. To the extent
the law allows, the author and contributors are not liable for any damage, loss or injury that results from
using them, such as damage to your power supply, the dongle, connected devices or batteries, data loss, or
fire.

A bench power supply can deliver dangerous voltages and currents, and this project lets it be controlled
remotely. Check the wiring and the settings before you turn the output on, set OVP and OCP to suit your
load, don't leave it running unattended, and don't rely on the dongle as a safety device. This is an
independent project, not affiliated with or endorsed by the makers of the Riden power supplies; opening or
modifying your PSU may void its warranty.

## Supported models

One firmware for the whole Riden RD60xx family. The dongle reads the model from the
PSU and adapts the scaling, the web UI's limits and decimals, and the Home
Assistant number ranges and steps.

| Model | Status |
|---|---|
| RD6030 | **Tested** on real hardware (firmware 1.47) |
| RD6006, RD6006P, RK6006, RD6012, RD6018, RD6018P, RD6024 | Should work: same register map and dongle connector; model detection and scaling per the published register map |
| RD6012P | Should work; its current-range switching (6 A / 12 A resolution) is implemented but untested |
| Ruideng DPS/DPH series, other brands | Not supported (different protocol and connector) |

- Tested with the stock Riden firmware. The UniSoft alternative firmware (available
  for some models) has not been tried.
- Home Assistant reads number ranges when it connects. When a dongle meets a new
  model for the first time, HA shows that model's ranges after the dongle's next
  restart; the dongle remembers the model from then on.
- If your model shows up wrong, the web UI's Dongle → Status shows its model id.
  Please report it.

## Screenshots

The web interface (v2.7.0) running on a real RD6030, driving a small load at 5 V (0.08–0.09 A)
and polling every 250 ms. The charts show the last 5 minutes: the coarser part on the left comes from the
dongle's own history, recorded while no page was open.
Serial number, WiFi network, IP and MAC addresses, the dongle's name and its certificate's fingerprint are masked, also in
the debug log.

![Control tab: live readouts, setpoints, measurements, and voltage/current, power, input voltage, energy, charge and temperature charts](docs/screenshots/control.png)

| Presets | Settings |
|---|---|
| ![Presets tab: the manual setting M0 and stored presets M1–M9, with save and recall](docs/screenshots/presets.png) | ![Settings tab: the PSU menu options](docs/screenshots/settings.png) |

| Dongle | Phone, dark mode |
|---|---|
| ![Dongle tab: PSU link, status with MAC address and memory, WiFi, password, firmware update and install from file, Home Assistant reporting, released check, status LED, secure connection (HTTPS) and dongle hardware](docs/screenshots/dongle.png) | <img src="docs/screenshots/phone-dark.png" alt="Control tab on a phone in dark mode" width="300"> |

![Debug tab: the dongle's live log, with Pause, Clear, Reboot dongle and Factory reset](docs/screenshots/debug.png)

## Quick start

1. **Wire it** to the PSU's dongle connector. How to identify the pins, and the other boards:
   [Hardware](docs/hardware.md). Or use the [Super Mini carrier](hardware/README.md#super-mini-carrier), a small PCB that
   plugs into the connector. The bare board (v1.1, no parts fitted, UK only) is
   [for sale on Lectronz](https://lectronz.com/products/esp32-s3-super-mini-carrier-for-riden-rd60xx-psus).

   | PSU dongle connector | ESP32-S3 Super Mini |
   |---|---|
   | 5V | 5V |
   | GND | GND |
   | TX (PSU → dongle) | GPIO44 (`RX` on the silkscreen) |
   | RX (dongle → PSU) | GPIO43 (`TX` on the silkscreen) |
   | EN | **not connected** |

   > **Warning:** the PSU's 5 V goes to the Super Mini's **5V** pin, **never** to its **3V3** pin.
   > 5 V on 3V3 destroys the ESP32-S3.
2. **Set the PSU** (system menu): Interface `TTL`, Baudrate `115200`, Address `1`.
3. **Flash** `riden-dongle-vX.Y.Z-<board>-factory.bin` (ESP32-S3 Super Mini: `supermini-s3`) from the
   [latest release](https://github.com/petzah/esp32s3-riden/releases) over USB, with the board out of
   the PSU ([ESPHome Web](https://web.esphome.io/) works). Each board has its own files:
   [Setup](docs/setup.md). For a Super Mini, use 2.6.2 or newer: with older versions, some of these boards
   can't connect to WiFi ([why](docs/hardware.md#wifi-transmit-power)).
4. **WiFi:** ESPHome Web offers it right after flashing; otherwise join the **"Riden PSU Setup xxxxxx"**
   hotspot with the password **`ridenpsu`**, which is only for this first setup.
5. **Open** `http://riden-xxxxxx.local/` and **choose a password**. The PSU can't be used before that.
   It is the login (user name `admin`) and the password of the dongle's own hotspot, which also
   works without any network: [Password](docs/setup.md#password).
6. **Home Assistant** (optional) discovers `riden-xxxxxx`: add it within 10 minutes of setting the
   password, or allow pairing again on the Dongle tab.

Later updates come from GitHub releases with one click, or from a file ([Updates](docs/setup.md#updates)). The dongle looks for
them by itself, which you can turn off; [what it sends](docs/setup.md#what-an-update-check-sends) doesn't tell who you are.

## Android app

[Riden PSU](https://github.com/petzah/riden-android) controls the PSU from a phone or tablet (Android 8.0 or newer), through the
dongle's REST API: live values, output, setpoints, presets, charts and PSU settings. It finds dongles on your network by
itself, and uses HTTPS with firmware 2.7.0 or newer. Download the APK from its
[releases](https://github.com/petzah/riden-android/releases). Like the dongle, it needs no account and no cloud.

## Integrations: REST API and MCP

Other software can control the PSU over the network without Home Assistant. See
[REST API and MCP](docs/api.md) for the full reference.

- **REST API v1** at `http://riden-xxxxxx.local/api/v1/`: JSON with SI units and stable names,
  for scripts, test benches, Node-RED and the like. [OpenAPI schema](docs/openapi.yaml).
  ```sh
  curl -u admin:yourpassword http://riden-xxxxxx.local/api/v1/status
  curl -u admin:yourpassword -X POST http://riden-xxxxxx.local/api/v1/output -H 'Content-Type: application/json' \
       -d '{"voltage":5,"current":0.5,"enabled":true}'
  ```
- **MCP server** at `http://riden-xxxxxx.local/mcp`, so an AI assistant can read and control
  the PSU. It has 8 tools: status, output, protection, presets, history and remote control.
  It can be read-only, or capped below the PSU's rating (`riden_web: mcp:`).
  ```sh
  claude mcp add --transport http riden http://riden-xxxxxx.local/mcp \
    --header "Authorization: Basic $(printf 'admin:yourpassword' | base64 -w0)"
  ```
  For clients that only run local (stdio) servers, such as Claude Desktop, there's a
  dependency-free bridge: `tools/riden_mcp_bridge.py`.
- **AI agents** find their way from the dongle's address alone: the page points them to
  `/llms.txt`, with instructions and safety rules.

Both also work over HTTPS ([how](docs/setup.md#https)). Both need the web page's login. A dongle updated from version 2.5.3 or older has none until you set a
password: until then anyone on the network can use them, as with the page. Both refuse web pages from other sites, also with DNS rebinding. Don't
expose the dongle to the internet: use a VPN for remote access.

## Documentation

| Document | What's in it |
|---|---|
| [Hardware](docs/hardware.md) | Parts, wiring and how to identify the pins, WiFi transmit power, status LED, PSU menu settings |
| [Dongle PCBs](hardware/README.md) | KiCad boards that plug into the PSU: the Super Mini carrier (made and working), an ESP32-S3-MINI-1U board and a XIAO carrier. The bare Super Mini carrier is [sold on Lectronz](https://lectronz.com/products/esp32-s3-super-mini-carrier-for-riden-rd60xx-psus) |
| [Setup](docs/setup.md) | Release files for each board, first start, WiFi, updates, factory reset |
| [Using the dongle](docs/usage.md) | Home Assistant entities, front-panel keypad lock, poll rate and HA reporting, web interface, chart history, debug log, reboot and factory reset |
| [Configuration](docs/configuration.md) | Building your own image, your own signing keys, YAML reference for `riden` and `riden_web` |
| [REST API and MCP](docs/api.md) | REST API v1 for integrations, MCP server for AI assistants, security |
| [Development](docs/development.md) | Register map, tests, how releases are made |
| [Changelog](CHANGELOG.md) | What changed in each release |

## License

This project's source code is under the [MIT License](LICENSE). The built firmware files also contain
[ESPHome](https://github.com/esphome/esphome/blob/dev/LICENSE)'s C++ code, which is under the GPLv3, so
the GPLv3 applies when you pass those files on. See also the [Disclaimer](#disclaimer).

## Credits

- [wildekek/rdtech-esphome](https://github.com/wildekek/rdtech-esphome): the ESPHome entity layout
- [morgendagen/riden-dongle](https://github.com/morgendagen/riden-dongle): register map, model IDs/scaling (incl. RD6030 = 60301), and the idea for the web UI
- [jesserockz/riden-modbus](https://github.com/jesserockz/riden-modbus): settings register meanings, RK6006 ID, preset layout
- [EEVblog: Riden WiFi module firmware with Modbus TCP and SCPI](https://www.eevblog.com/forum/testgear/riden-wifi-module-firmware-with-modbus-tcp-and-scpi-support/25/): EN-pin and TTL/TTL+EN practicalities, RD6018P scaling
