# Riden RD60xx → ESPHome (ESP32 Super Mini and others)

Replaces the stock WiFi dongle of a Riden RD60xx bench power supply with a small ESP32
board running ESPHome (an ESP32-S3, -C3 or -C6 Super Mini, an ESP32-S3-MINI board or a
Seeed XIAO), so you can control it from Home Assistant, the dongle's own web
page, an [Android app](#android-app), a REST API or an AI assistant (MCP).

- **Works with or without Home Assistant:** the dongle has its own web page, with charts of up to 24 hours.
- **Detects the PSU's model** and adapts its scaling and limits.
- **Fast:** reads the PSU every 250 ms, and sends Home Assistant only as much as you want.
- **Never switches the output by itself:** a restart or an update of the dongle leaves it as it is.
- **One firmware for every dongle**, without built-in secrets: you set the WiFi and the password on the dongle.
- **Signed updates** with one click, or from a file.

How it does this: [Development](docs/development.md#how-the-firmware-works).

![Control tab: live readouts, setpoints, measurements, and voltage/current, power, input voltage, energy, charge and temperature charts](docs/screenshots/control.png)

More: [Screenshots](docs/screenshots.md)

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

| Model | Status |
|---|---|
| RD6030, RD6024 | **Tested** on real hardware (firmware 1.47 and 1.37) |
| RD6006, RD6006P, RK6006, RD6012, RD6018, RD6018P | Should work: same register map and dongle connector; model detection and scaling per the published register map |
| RD6012P | Should work; its current-range switching (6 A / 12 A resolution) is implemented but untested |
| Ruideng DPS/DPH series, other brands | Not supported (different protocol and connector) |

Tested with the stock Riden firmware, not with the UniSoft alternative firmware. More: [PSU models](docs/hardware.md#psu-models).

## Quick start

1. **Wire it** to the PSU's dongle connector: [Hardware](docs/hardware.md#wiring). Or use the
   [Super Mini carrier](hardware/README.md#super-mini-carrier), a small PCB that plugs into the connector. The bare board
   (v1.1, no parts fitted, UK only) is
   [for sale on Lectronz](https://lectronz.com/products/esp32-s3-super-mini-carrier-for-riden-rd60xx-psus).

   > **Warning:** the PSU's 5 V goes to the Super Mini's **5V** pin, **never** to its **3V3** pin.
   > 5 V on 3V3 destroys the ESP32.
2. **Set the PSU** (system menu): Interface `TTL`, Baudrate `115200`, Address `1`.
3. **Flash** `riden-dongle-vX.Y.Z-<board>-factory.bin` (ESP32-S3 Super Mini: `supermini-s3`) from the
   [latest release](https://github.com/petzah/esp32s3-riden/releases) over USB, with the board out of
   the PSU ([ESPHome Web](https://web.esphome.io/) works). Each board has its own files:
   [Setup](docs/setup.md).
4. **WiFi:** ESPHome Web offers it right after flashing; otherwise join the **"Riden PSU Setup xxxxxx"**
   hotspot with the password **`ridenpsu`**, which is only for this first setup.
5. **Open** `http://riden-xxxxxx.local/` and **choose a password**. The PSU can't be used before that.
   It is the login (user name `admin`) and the password of the dongle's own hotspot, which also
   works without any network: [Password](docs/setup.md#password).
6. **Home Assistant** (optional) discovers `riden-xxxxxx`: add it within 10 minutes of setting the
   password, or allow pairing again on the Dongle tab.

The dongle looks for [updates](docs/updates.md) by itself, which you can turn off;
[what it sends](docs/updates.md#what-an-update-check-sends) doesn't tell who you are.

## Android app

[Riden PSU](https://github.com/petzah/riden-android) controls the PSU from a phone or tablet (Android 8.0 or newer). It finds
dongles on your network by itself. Download the APK from its [releases](https://github.com/petzah/riden-android/releases).
Like the dongle, it needs no account and no cloud.

## REST API and MCP

Other software can control the PSU over the network without Home Assistant: a **REST API** for scripts and test benches,
and an **MCP server** for AI assistants, which can be read-only or capped below the PSU's rating. Both need the dongle's login.
Don't expose the dongle to the internet: use a VPN for remote access. Reference and examples: [REST API and MCP](docs/api.md).

```sh
curl -u admin:yourpassword http://riden-xxxxxx.local/api/v1/status
```

## Documentation

| Document | What's in it |
|---|---|
| [Hardware](docs/hardware.md) | Parts, wiring and pins, PSU models, WiFi transmit power, status LED, PSU menu settings |
| [Dongle PCBs](hardware/README.md) | KiCad boards that plug into the PSU: the Super Mini carrier (made and working), an ESP32-S3-MINI-1U board and a XIAO carrier (both not made yet) |
| [Setup](docs/setup.md) | Release files for each board, first start, password, HTTPS, WiFi and hotspot, factory reset |
| [Updates](docs/updates.md) | Installing updates, what an update check sends, updating from a file |
| [Using the dongle](docs/usage.md) | Home Assistant entities, front-panel keypad lock, poll rate and HA reporting, web interface, chart history, debug log |
| [Screenshots](docs/screenshots.md) | Every tab of the web interface |
| [Configuration](docs/configuration.md) | Building your own image, your own signing keys, YAML reference for `riden` and `riden_web` |
| [REST API and MCP](docs/api.md) | REST API v1 for integrations, MCP server for AI assistants, security |
| [Development](docs/development.md) | How the firmware works, register map, tests, how releases are made |
| [Update server](cloudflare/README.md) | The program behind `riden.znik.uk`, which counts update checks |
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
