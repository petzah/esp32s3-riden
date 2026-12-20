# Riden RD60xx → ESPHome (ESP32-S3 Super Mini)

Replaces the stock WiFi dongle of a Riden RD60xx bench power supply with an
ESP32-S3 Super Mini running ESPHome, so you can control it from Home Assistant.

Unlike a plain `modbus_controller` YAML config, this project ships a small
ESPHome **external component** (`components/riden`) that:

- talks Modbus RTU to the PSU itself: one transaction at a time, CRC/exception
  checks, timeouts, and up to 3 tries for each write
- **detects the model** (RD6006/6006P/6012/6012P/6018/6018P/6024/6030) and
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
- never re-applies a remembered switch state on ESP reboot, so **rebooting the
  dongle never turns the output on or off**
- includes its own **web interface** (`components/riden_web`) for controlling
  and configuring the PSU directly from a browser, with or without Home Assistant
- is **one generic firmware for every dongle**: no secrets are built in. WiFi is
  set on the dongle, Home Assistant sets the encryption key when it adds the
  dongle, and updates come from GitHub releases with **one click** (signed, so a
  dongle only accepts this project's firmware)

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

The web interface (v1.8.0) running on a real RD6030, driving a load at 25 V and polling every 250 ms. The smoother left part of the charts came from the dongle's RAM history, recorded before the page was opened; the rest is the page's own 250 ms samples. The pointer is over the V/A chart, so the crosshair runs through all the charts and the tooltip shows that moment's readings.
Serial number, WiFi network and IP address are masked.

![Control tab: live readouts, setpoints, measurements, and voltage/current, power, energy, charge and temperature charts with a hover crosshair and tooltip](docs/screenshots/control.png)

| Presets | Settings |
|---|---|
| ![Presets tab: stored presets M1–M9 with save and recall](docs/screenshots/presets.png) | ![Settings tab: the PSU menu options](docs/screenshots/settings.png) |

| Dongle | Phone, dark mode |
|---|---|
| ![Dongle tab: PSU link with poll interval, Home Assistant reporting, WiFi and status](docs/screenshots/dongle.png) | <img src="docs/screenshots/phone-dark.png" alt="Control tab on a phone in dark mode" width="300"> |

## Entities

| Kind | Entities |
|---|---|
| Sensors | Output voltage / current / power, input voltage, internal and probe temperature, battery voltage, charge (Ah), energy (Wh) |
| Controls | Voltage setpoint, current setpoint, OVP limit, OCP limit, backlight (0–5), output on/off, buzzer, output on power-up, boot logo, confirm preset recall, keep output on at recall, preset M1–M9 recall, sync clock, remote control (keypad lock), HA reporting interval |
| Status | Status (`Off`/`CV`/`CC`/`OVP`/`OCP`/`Disconnected`/`Front panel`), constant current, OVP/OCP tripped, keypad locked, battery mode, PSU connected |
| Diagnostics | Model, firmware version, serial number, WiFi signal, IP |

## Front-panel keypad lock

The stock Riden firmware locks the PSU's keypad while anything polls it over the
interface, and releases it about 3 s after the last request. SHIFT + . can't
unlock it while the dongle is polling. To use the front panel:

- web UI: **Release and Unlock Keypad** (next to the output button), or
- Home Assistant: switch **Remote Control** off.

The dongle then stops talking to the PSU until you press **Take over and Lock keypad**, turn
Remote Control back on, or change any setting from the web UI or Home Assistant
(which resumes it automatically). Meanwhile readings show as unavailable and
Status reads `Front panel`.

After a power-up or restart the dongle starts with the keypad **released** and
doesn't poll the PSU until you take over. To start polling right after boot instead,
set `remote_control_on_boot: true`.

A firmware update (OTA) is the exception: the dongle comes back in the mode it was in
before the update (polling, or keypad released). The update saves that mode just
before its reboot and the next boot clears it, so later restarts are unaffected.

While the keypad is released the dongle can't tell whether the PSU is there. The
optional **Released Check** (`off` by default; `10s`, `1min` or `10min`) sends one
read per interval: PSU Connected, model and serial stay current, Status stays
`Front panel` and readings stay paused. The catch: **each check locks the PSU keypad
for about 3 s**. Set it in the web UI's Dongle tab, with the Home Assistant
select **Released Check**, or as the default with `released_check:`.

## Polling speed and Home Assistant reporting

How often the dongle reads the PSU and how often Home Assistant hears about it
are separate settings:

| Setting | Where | Default | Range |
|---|---|---|---|
| Poll interval | web UI, Dongle tab → PSU link | 250 ms | 100–10000 ms |
| HA Reporting | Home Assistant select **HA Reporting**, or web UI, Dongle tab → Home Assistant | 1min | Off, 1s, 10s, 1min, 10min, 1h, 24h |

Both are stored on the dongle and survive reboots and updates. The YAML values
(`update_interval`, `ha_reporting`) are only the defaults.

A real RD6030 takes about 65–75 ms to answer a request (shown as **PSU response**
on the Dongle tab). Each poll makes two requests, and every 10th poll makes three
more for the settings and presets. At 250 ms that comes to about 8 requests per
second, close to what the PSU can do, so going much lower gains little.

HA Reporting only covers the measurements (voltages, current, power,
temperatures, Ah, Wh). Output on/off, CC, OVP/OCP, keypad lock and every setting
still reach Home Assistant at once. With **Off**, the measurements show as
unavailable in Home Assistant, while the web UI keeps updating at full speed.

## Web interface

Open `http://riden-xxxxxx.local/` (the last 6 hex digits of the dongle's MAC address,
also in the setup hotspot's name), or the dongle's IP address. The page lives in the
firmware (about 13 KB gzipped) and loads nothing from the internet. It has four tabs:

| Tab | What you can do |
|---|---|
| Control | Live V / A / W readouts, CV/CC/OVP/OCP badge, output on/off, voltage/current setpoints, OVP/OCP limits, input voltage, internal and probe temperature, Ah/Wh, keypad release, and live charts of V/A, power, input voltage, energy, charge and temperature (1 min – 2 h, kept in the browser, refreshed at the poll rate; hover or tap for the values at any moment) |
| Presets | Edit the stored presets M1–M9 (V, I, OVP, OCP) and recall them |
| Settings | All the PSU menu options: key beep, output on at power-up, confirm preset recall, keep output on at recall, boot logo, backlight, language, plus syncing the clock |
| Dongle | WiFi network (status, change network), Modbus address, baud rate and poll interval (changed at runtime and stored on the dongle, so a PSU-side change doesn't need a reflash), Home Assistant reporting interval and pairing status, PSU check while released, **firmware update** (latest release, one-click install with progress), request statistics and PSU response time, model/firmware/serial, uptime, WiFi signal |

Home Assistant and the web page work side by side. A setting changed in either
one shows up in the other on the next poll. Measurements reach Home Assistant at
the **HA Reporting** interval.

### Chart history

The charts keep up to 2 hours, from two sources:

- **The browser** saves its own samples, taken at the poll rate, in its
  localStorage. A refresh, or closing and reopening the page, keeps them. Each
  browser keeps its own copy.
- **The dongle** keeps a coarser history in RAM: one sample every 5 s (V/A/W and
  input voltage averaged over those 5 s), 2 hours deep, about 40 KB. It is
  **never written to flash** and is lost when the dongle restarts. When a page
  opens, it fetches this history (`GET /api/history`) and uses it to fill the time
  when no page was open.

**Clear** empties the chart in that browser, and the dongle's older samples aren't
merged back on the next load. Nothing is recorded while the PSU is disconnected or
the keypad is released, so those times show as gaps.

```yaml
riden_web:
  path: /                # default; use e.g. /psu if you also keep ESPHome's web_server
  username: admin        # optional login (Basic auth)
  password: !secret web_password
  history:               # RAM only; interval: 0s turns it off
    interval: 5s         # one averaged sample per interval (at least 1s)
    length: 2h           # at most 2880 samples (length / interval)
  mcp:                   # MCP server at <path>/mcp; leave out to switch it off
    read_only: false     # true: only the reading tools
    max_voltage: 24V     # optional caps for AI control
    max_current: 3A
```

Notes:
- The page replaces ESPHome's generic `web_server` page. If you want both, add
  `web_server:` and set `riden_web: path: /psu`; the build refuses a config where
  both claim `/`. With `web_server` present, set the login under
  `web_server: auth:`, which then protects both pages.
- Control requests have to be `POST` requests, and ESPHome rejects requests coming
  from other websites. So a random web page you open can't switch your PSU on.
- Firmware updates must be **signed** with the project's key (see
  [Updates](#updates)), however they arrive. The HTTP firmware upload that the
  captive portal brings along is switched off (`riden_web` sets ESPHome's
  `USE_WEBSERVER_OTA_DISABLED` flag when `web_server` isn't used).
- The page is also always available at `/psu/`. While the dongle's setup hotspot
  is active, ESPHome's WiFi setup page takes over `/` (phones need that for the
  sign-in popup), but the PSU page stays at `http://192.168.4.1/psu/`.
- To script the PSU, use the REST API v1 rather than the page's own API (see below).

## Integrations: REST API and MCP

Other software can control the PSU over the network without Home Assistant. See
[docs/api.md](docs/api.md) for the full reference.

- **REST API v1** at `http://riden-xxxxxx.local/api/v1/`: JSON with SI units and stable names,
  for scripts, test benches, Node-RED and the like. [OpenAPI schema](docs/openapi.yaml).
  ```sh
  curl http://riden-xxxxxx.local/api/v1/status
  curl -X POST http://riden-xxxxxx.local/api/v1/output -H 'Content-Type: application/json' \
       -d '{"voltage":5,"current":0.5,"enabled":true}'
  ```
- **MCP server** at `http://riden-xxxxxx.local/mcp`, so an AI assistant can read and control
  the PSU. It has 8 tools: status, output, protection, presets, history and remote control.
  It can be read-only, or capped below the PSU's rating (`riden_web: mcp:`).
  ```sh
  claude mcp add --transport http riden http://riden-xxxxxx.local/mcp
  ```
  For clients that only run local (stdio) servers, such as Claude Desktop, there's a
  dependency-free bridge: `tools/riden_mcp_bridge.py`.

Both use the web page's login if one is set. Without one, anyone on the network can use them,
as with the page. Web pages from other sites are refused, and DNS rebinding is blocked. Don't
expose the dongle to the internet: use a VPN for remote access.

## Hardware

### What you need

- ESP32-S3 Super Mini (4 MB flash)
- a 4–5 pin 2.54 mm header/socket to match the PSU's dongle connector, plus wires
- a multimeter

### Wiring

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
- The on-board WS2812 LED (GPIO48; on the XIAO carrier, the carrier's LED) shows status: **red** = PSU not answering,
  **blue** = PSU OK but Home Assistant isn't connected, **dim green** = all good.

## PSU settings

In the PSU's system settings menu:

| Setting | Value |
|---|---|
| Interface | `TTL` (`TTL+EN` only exists in the UniSoft alternative firmware, which some models can run but the RD6030 can't; the dongle hasn't been tried with it) |
| Baudrate | `115200` (or match `baud_rate` in the YAML) |
| Address | `1` (or match `modbus_address`) |

The dongle reads the PSU every 250 ms by default: the status and battery
blocks each time, plus settings and presets every 10th poll. At 115200 baud a
request takes a few milliseconds on the wire, so the PSU's own response time
dominates. The web UI's Dongle tab shows it as **PSU response**. At 19200 baud or
lower, use a poll interval of 500 ms–1 s.

You can change the poll interval at runtime in the Dongle tab (100–10000 ms,
stored on the dongle). However fast the dongle polls, Home Assistant gets
measurements only as often as **HA Reporting** says: Off, 1s, 10s,
1min, 10min, 1h or 24h. The default is 1min. You can set it from the select of that name in Home
Assistant, or on the web UI's Dongle tab. When Off, the measurements show as
unavailable in Home Assistant. State changes such as output, CC, OVP and OCP are
always sent straight away.

## Software setup

The firmware has no secrets built in, so the same image works for every dongle.

### Ready-made firmware (no build needed)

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

### First start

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

### WiFi setup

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
  To protect it, build your own image with a hotspot password (see below).

### Updates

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

### Factory reset

Switch the PSU off and on **5 times in a row**, each time within 10 s of the
dongle starting. WiFi, the Home Assistant key and all settings are erased, as on
a new dongle.

### Building your own image

`riden.yaml` needs no `secrets.yaml`. A dongle running the released firmware
accepts only images signed with the project's key, so your own build has to be
flashed over USB once. After that it updates as you configure it:

- **Personal options** (a hotspot password, a compiled-in network, a web login):
  see `secrets.yaml.example` and the comments in `riden.yaml`.
- **Your own signing keys:**
  1. Create them with `espsecure generate-signing-key --version 2 --scheme rsa3072 key.pem`.
  2. Replace the digests under `signed_ota_verification` with those of your keys.
  3. Sign each image with `tools/make_release.py`.
  4. Point `update_manifest` at your own releases.
- **No signature check at all:** remove the `signed_ota_verification` block. Also
  remove `update:` (it would offer the project's releases).

With ESPHome in Home Assistant (Device Builder add-on), copy `riden.yaml` and the
`components/` folder into `/config/esphome/` (for a XIAO, also its
`riden-xiao-*.yaml`, and build that one). With the CLI:

```bash
pip install esphome
esphome run riden.yaml   # first time with the board on USB
esphome run riden-xiao-c6.yaml   # a XIAO: its own file (it includes riden.yaml)
```

The XIAO files only change the chip, the pins and the release manifest; every
other setting comes from `riden.yaml`.

### Configuration reference

```yaml
riden:
  id: psu
  uart_id: uart_psu
  address: 1                 # Modbus address set in the PSU menu
  update_interval: 250ms     # how often the PSU is polled (default; the web UI can change it)
  ha_reporting: 1min         # default HA Reporting: off, 1s, 10s, 1min, 10min, 1h, 24h
  remote_control_on_boot: false  # false: keypad released after boot; true: poll at once
                             # (an OTA update keeps the mode it found)
  released_check: "off"      # while released, read the PSU every 10s/1min/10min (locks the keypad briefly)
  response_timeout: 500ms
  turnaround_time: 20ms      # pause between requests
  settings_poll_divider: 10  # poll setpoints/OVP/OCP/buzzer every N updates
  time_id: ha_time           # optional: keep the PSU clock in sync
```

Each entity under `sensor:`/`binary_sensor:`/`text_sensor:`/`number:`/
`switch:`/`select:`/`button:` with `platform: riden` is optional. Leave out the
ones you don't want. The `number` entities accept `min_value`, `max_value`,
`step` and `mode`. The voltage/current numbers follow the detected model when
`max_value`/`step` are left out: setpoints up to 2 % over the rating, OVP/OCP up
to 10 % over, in the model's resolution (e.g. 0–6.12 A in 0.001 A steps on an
RD6006). Set them in YAML to fix them instead.

## Register map

From the [riden-dongle](https://github.com/morgendagen/riden-dongle) project
and ShayBox/Riden. The component reads at most 20 registers per request,
because riden-dongle found the stock firmware fails silently on larger reads.
(riden-modbus reads all 120 registers at once, so that limit may only apply to
some firmware versions; 20 is the safe choice.)

| Regs | Content | Polled |
|---|---|---|
| 0–3 | model id, serial, firmware | on connect |
| 4–20 | temperature, V/I set, V/I/P out, V in, keypad, protection, CV/CC, output, preset, range | every update |
| 32–41 | battery mode/voltage, probe temperature, Ah, Wh | every update |
| 48–53 | clock (written only) | – |
| 66–83 | settings, backlight, M0 V/I/OVP/OCP | every 10th update |
| 84–119 | presets M1–M9 (V, I, OVP, OCP each) | every 10th update, only with `riden_web` |

## Tests

`tests/` contains:

- `unit.sh`: builds and runs the three unit tests below (`sh tests/unit.sh`). The first run
  downloads the ArduinoJson single header, the version ESPHome uses, into `tests/.deps/`
  and checks its SHA-256.
- `test_protocol.cpp`: unit tests for framing, CRC, parsing and scaling
- `test_web_api.cpp`: unit tests for the web API's JSON and request validation
- `test_integrations.cpp`: unit tests for the REST API v1, the MCP server (both protocol
  eras, header checks, tools, caps, read-only) and JSON request parsing
- `rd6030_sim.py`: an RD6030 simulator on a pseudo-terminal (10 Ω load, OVP
  behaviour, preset recall; `SIGUSR1` simulates unplugging, `SIGUSR2` swaps in
  another model, an RD6006 by default)
- `run_host_test.py`: builds the component for ESPHome's `host` platform, runs
  it against the simulator and drives it through the native API:
  detection, CV/CC, setpoint rounding, write merging, presets, OVP trip,
  disconnect/reconnect and clock sync. It also tests the web interface over HTTP:
  page, `/psu/` alias, state, setpoints, refused bad requests, preset editing,
  PSU settings, that Home Assistant sees web changes, and that link settings
  survive a restart. It also drives the REST API v1 and the MCP server end to end (output,
  presets, history, refused requests, MCP caps, remote control)
  (`python tests/run_host_test.py --workdir <scratch dir>`; nothing is written
  outside the work dir)

Tested with ESPHome 2026.11.2. The simulator follows the published register
map; the firmware itself also runs on a real RD6030 (firmware 1.47).

## Releases

The release version is set once, in `riden.yaml` (`substitutions: version`). The
firmware reports it in Home Assistant's device info, in the startup log, and on
the web page (the badge next to the title, and Dongle → Status). To make a release:

1. Bump `version` in `riden.yaml` and add an entry to `CHANGELOG.md`; commit and
   tag `vX.Y.Z`.
2. Build every board from a clean checkout of the tag: `esphome compile riden.yaml`,
   then `riden-xiao-s3.yaml`, `riden-xiao-c6.yaml` and `riden-xiao-c5.yaml`
   (each has its own build folder).
3. Sign each and write its manifest:
   ```bash
   python tools/make_release.py --build .esphome/build/riden/build \
       --version X.Y.Z --key ~/.config/riden-signing/primary.pem --out dist/vX.Y.Z
   for b in xiao-s3 xiao-c6 xiao-c5; do
     python tools/make_release.py --build .esphome/build/riden-$b/build --board $b \
         --version X.Y.Z --key ~/.config/riden-signing/primary.pem --out dist/vX.Y.Z
   done
   ```
   This signs each update image, checks the signature, and writes `manifest.json`
   and `manifest-xiao-*.json` (the chip family is read from each image).
4. Publish a GitHub release for the tag with all the files (three per board).
   Dongles find their manifest at `releases/latest/download/manifest….json`.

Keep the private signing keys (`primary.pem`, and `backup.pem` offline) safe and
backed up. Without one of them, dongles in the field can't be updated any more
except over USB.

## Credits

- [wildekek/rdtech-esphome](https://github.com/wildekek/rdtech-esphome): the ESPHome entity layout
- [morgendagen/riden-dongle](https://github.com/morgendagen/riden-dongle): register map, model IDs/scaling (incl. RD6030 = 60301), and the idea for the web UI
- [jesserockz/riden-modbus](https://github.com/jesserockz/riden-modbus): settings register meanings, RK6006 ID, preset layout
- [EEVblog: Riden WiFi module firmware with Modbus TCP and SCPI](https://www.eevblog.com/forum/testgear/riden-wifi-module-firmware-with-modbus-tcp-and-scpi-support/25/): EN-pin and TTL/TTL+EN practicalities, RD6018P scaling
