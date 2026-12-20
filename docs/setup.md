# Setup

[README](../README.md) · [Hardware](hardware.md) · [Setup](setup.md) · [Using it](usage.md) · [Configuration](configuration.md) · [REST API and MCP](api.md) · [Development](development.md)

Flashing, first start, WiFi, updates and factory reset.

The firmware has no secrets built in, so the same image works for every dongle.

## Ready-made firmware (no build needed)

Each [release](https://github.com/petzah/esp32s3-riden/releases) has:

| File | Use |
|---|---|
| `riden-dongle-vX.Y.Z-factory.bin` | First flash over USB, at offset 0 (`esptool.py write_flash 0 riden-dongle-vX.Y.Z-factory.bin`, or [ESPHome Web](https://web.esphome.io/)) |
| `riden-dongle-vX.Y.Z.ota.bin` | Update image, signed. The dongle downloads it itself (see [Updates](#updates)) |
| `manifest.json` | What the dongle's update check reads (ESP Web Tools format) |

The files above are for the ESP32-S3 Super Mini and the ESP32-S3-MINI board. The
Seeed XIAO carrier takes any of three XIAOs, each with its own build; its files
carry the board's name (`riden-dongle-vX.Y.Z-xiao-c6-factory.bin`,
`manifest-xiao-c6.json`, ...):

| Board | Config | Release files | UART TX / RX | Status LED |
|---|---|---|---|---|
| ESP32-S3 Super Mini, ESP32-S3-MINI board | `riden.yaml` | `riden-dongle-vX.Y.Z…`, `manifest.json` | GPIO43 / GPIO44 | GPIO48 |
| XIAO ESP32S3 | `riden-xiao-s3.yaml` | `…-xiao-s3…`, `manifest-xiao-s3.json` | GPIO43 / GPIO44 (D6 / D7) | GPIO9 (D10) |
| XIAO ESP32C6 | `riden-xiao-c6.yaml` | `…-xiao-c6…`, `manifest-xiao-c6.json` | GPIO16 / GPIO17 (D6 / D7) | GPIO18 (D10) |
| XIAO ESP32-C5 | `riden-xiao-c5.yaml` | `…-xiao-c5…`, `manifest-xiao-c5.json` | GPIO11 / GPIO12 (D6 / D7) | GPIO10 (D10) |

Each build checks only its own board's manifest, so a dongle is never offered
another board's image. Flash the one that matches your board.

- **XIAO ESP32C6:** uses its built-in ceramic antenna (the firmware sets the RF
  switch at boot). For an antenna on the U.FL socket, set `rf_antenna_external`
  to `ALWAYS_ON` in `riden-xiao-c6.yaml` and build it yourself.
- **XIAO ESP32-C5:** has no built-in antenna: fit the antenna that comes with it
  to the U.FL socket. It joins 2.4 GHz or 5 GHz networks.

## First start

1. **WiFi.** Right after a USB flash, ESPHome Web offers to set WiFi over USB
   (Improv). Otherwise join the open hotspot **"Riden PSU Setup xxxxxx"**: the setup
   page pops up (or browse to `http://192.168.4.1/`). Pick the network and enter
   its password.
2. **Home Assistant** (optional). It discovers `riden-xxxxxx` (Settings →
   Devices & services → ESPHome). Add it: Home Assistant creates an encryption
   key and stores it on the dongle. No key needs to be typed. The web UI's Dongle
   tab then shows *Paired*.
3. **The PSU page** is at `http://riden-xxxxxx.local/`, with or without Home Assistant.

Until Home Assistant has set a key, the API and ESPHome OTA accept unencrypted
connections from the local network (signing still blocks foreign firmware). Add
the dongle to Home Assistant soon after setup, or leave the API unused.

## WiFi setup

| When | How |
|---|---|
| Right after flashing over USB | ESPHome Web asks for the network (Improv over USB) |
| Any time it has no working network | Join the open **"Riden PSU Setup xxxxxx"** hotspot. The setup page pops up, or browse to `http://192.168.4.1/`. Pick the network and enter its password |
| Later, from the network | PSU page → **Dongle** → WiFi → *Save & connect* |

- The dongle stores the network itself, so it survives firmware updates.
- If the network can't be reached for about a minute, the setup hotspot comes
  back. The PSU page then works over the hotspot at `http://192.168.4.1/psu/`.
  Home Assistant and the internet are not needed for that.
- **The hotspot is open**, so anyone nearby can use the PSU page while it is up.
  To protect it, build your own image with a hotspot password (see
  [Building your own image](configuration.md#building-your-own-image)).

## Updates

The dongle checks the latest GitHub release every 6 hours.

- **Web UI:** Dongle → Firmware → **Update to X.Y.Z** (one click, no Home Assistant needed).
- **Home Assistant:** the **Firmware** update entity offers the same.

The dongle downloads the signed image over HTTPS, checks its MD5 and signature,
installs it and restarts. WiFi, settings, the Home Assistant key and the keypad
mode are kept. Only images signed with one of the keys whose digests are listed
under `signed_ota_verification` in `riden.yaml` are accepted. That applies to
ESPHome OTA uploads too; a USB flash always works.

**Downgrade protection:** an update older than the running firmware is refused;
the same version may be installed again. The version inside the signed image is
compared, so it can't be faked. The web UI only offers releases newer than the
installed one. Going back to an older release takes a USB flash.

## Factory reset

Switch the PSU off and on **5 times in a row**, each time within 10 s of the
dongle starting. WiFi, the Home Assistant key and all settings are erased, as on
a new dongle.
