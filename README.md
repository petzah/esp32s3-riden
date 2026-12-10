# Riden RD6030 → ESPHome (ESP32-S3 Super Mini)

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
interface, and releases it a few seconds after the last request. SHIFT + . can't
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
for a few seconds**. Set it in the web UI's Dongle tab, with the Home Assistant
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

Open `http://rd6030.local/` (or the dongle's IP address). The page lives in the
firmware (about 13 KB gzipped) and loads nothing from the internet. It has four tabs:

| Tab | What you can do |
|---|---|
| Control | Live V / A / W readouts, CV/CC/OVP/OCP badge, output on/off, voltage/current setpoints, OVP/OCP limits, input voltage, internal and probe temperature, Ah/Wh, keypad release, and live charts of V/A, power, input voltage, energy, charge and temperature (1 min – 2 h, kept in the browser, refreshed at the poll rate; hover or tap for the values at any moment) |
| Presets | Edit the stored presets M1–M9 (V, I, OVP, OCP) and recall them |
| Settings | All the PSU menu options: key beep, output on at power-up, confirm preset recall, keep output on at recall, boot logo, backlight, language, plus syncing the clock |
| Dongle | WiFi network (status, change network), Modbus address, baud rate and poll interval (changed at runtime and stored on the dongle, so a PSU-side change doesn't need a reflash), Home Assistant reporting interval, request statistics and PSU response time, model/firmware/serial, uptime, WiFi signal |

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
```

Notes:
- The page replaces ESPHome's generic `web_server` page. If you want both, add
  `web_server:` and set `riden_web: path: /psu`; the build refuses a config where
  both claim `/`. With `web_server` present, set the login under
  `web_server: auth:`, which then protects both pages.
- Control requests have to be `POST` requests, and ESPHome rejects requests coming
  from other websites. So a random web page you open can't switch your PSU on.
- Firmware updates go through ESPHome's encrypted OTA. The HTTP firmware upload
  that the captive portal brings along only works while the password-protected
  setup hotspot is active (`riden_web` sets ESPHome's `USE_WEBSERVER_OTA_DISABLED`
  flag when `web_server` isn't used).
- The page is also always available at `/psu/`. While the dongle's setup hotspot
  is active, ESPHome's WiFi setup page takes over `/` (phones need that for the
  sign-in popup), but the PSU page stays at `http://192.168.4.1/psu/`.
- The JSON API behind the page is documented in `components/riden_web/riden_web.h`,
  if you want to script the PSU with `curl`.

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
- The on-board WS2812 LED (GPIO48) shows status: **red** = PSU not answering,
  **blue** = PSU OK but Home Assistant isn't connected, **dim green** = all good.

## PSU settings

In the PSU's system settings menu:

| Setting | Value |
|---|---|
| Interface | `TTL` (`TTL+EN` only exists in UniSoft firmware, which doesn't support the RD6030) |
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

### ESPHome in Home Assistant (Device Builder add-on)

1. Copy `rd6030.yaml` and the whole `components/` folder into `/config/esphome/`
   (so you have `/config/esphome/components/riden/...` and `.../riden_web/...`).
2. Add the entries from `secrets.yaml.example` to `/config/esphome/secrets.yaml`:
   the setup hotspot password and an API key (`openssl rand -base64 32`).
   No WiFi credentials are needed in the YAML.
3. Install → "Plug into this computer" (or ESPHome Web) for the first flash over
   USB. When it's done, the installer offers to send WiFi credentials over USB
   (Improv). Later updates go over WiFi.
4. Home Assistant discovers the device; accept it with the API key.

### WiFi setup

The dongle doesn't need WiFi credentials at build time. Any of these works:

| When | How |
|---|---|
| Right after flashing over USB | The ESPHome installer asks for the network (Improv over USB) |
| Any time it has no working network | Join the **"RD6030 Setup"** hotspot (password `fallback_ap_password` from your secrets). The setup page pops up, or browse to `http://192.168.4.1/`. Pick the network and enter its password |
| Later, from the network | PSU page → **Dongle** → WiFi → *Save & connect* |

- The dongle stores the network itself, so it survives firmware updates.
- If the network can't be reached for about a minute, the setup hotspot comes
  back. The PSU page then works over the hotspot at `http://192.168.4.1/psu/`.
  Home Assistant and the internet are not needed for that.
- The hotspot has a password because the PSU page is reachable over it.

To compile a network in instead, uncomment `ssid`/`password` under `wifi:` in
`rd6030.yaml`. Note that ESPHome then forgets a network set on the device
whenever the config changes.

If you publish the component to a git repository, you can switch
`external_components` to `source: github://<you>/<repo>` instead of a local path.

### ESPHome CLI

```bash
pip install esphome
cp secrets.yaml.example secrets.yaml   # edit it
esphome run rd6030.yaml                # first time: with the board on USB, then use the setup hotspot
```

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
`step` and `mode`; the defaults suit the RD6030 (60 V / 30 A, 0.01 steps). For
other models, change `max_current` in the substitutions and add `step:` to the
setpoint numbers if the model is finer, e.g. 0.001 A for the RD6006.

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

- `test_protocol.cpp`: unit tests for framing, CRC, parsing and scaling
  (`g++ -std=c++17 -Icomponents/riden tests/test_protocol.cpp && ./a.out`)
- `test_web_api.cpp`: unit tests for the web API's JSON and request validation
  (`g++ -std=c++17 tests/test_web_api.cpp && ./a.out`)
- `rd6030_sim.py`: an RD6030 simulator on a pseudo-terminal (10 Ω load, OVP
  behaviour, preset recall; `SIGUSR1` simulates unplugging)
- `run_host_test.py`: builds the component for ESPHome's `host` platform, runs
  it against the simulator and drives it through the native API:
  detection, CV/CC, setpoint rounding, write merging, presets, OVP trip,
  disconnect/reconnect and clock sync. It also tests the web interface over HTTP:
  page, `/psu/` alias, state, setpoints, refused bad requests, preset editing,
  PSU settings, that Home Assistant sees web changes, and that link settings
  survive a restart
  (`python tests/run_host_test.py --workdir <scratch dir>`; nothing is written
  outside the work dir)

Tested with ESPHome 2026.11.2. The simulator follows the published register
map. It has not been checked against a real RD6030, so the first run on the
real PSU is still the real test.

## Releases

The release version is set once, in `rd6030.yaml` (`substitutions: version`). The
firmware reports it in Home Assistant's device info, in the startup log, and on
the web page (badge next to the title, and Dongle → Status). To make a release:

1. Bump `version` in `rd6030.yaml` and add an entry to `CHANGELOG.md`.
2. Commit, then `git tag -a vX.Y.Z -m "vX.Y.Z"` and push the tag.

Release builds aren't attached to GitHub releases, because a built image embeds
your `secrets.yaml` (API key, hotspot password). Build your own with `esphome compile rd6030.yaml`.

## Credits

- [wildekek/rdtech-esphome](https://github.com/wildekek/rdtech-esphome): the ESPHome entity layout
- [morgendagen/riden-dongle](https://github.com/morgendagen/riden-dongle): register map, model IDs/scaling (incl. RD6030 = 60301), and the idea for the web UI
- [jesserockz/riden-modbus](https://github.com/jesserockz/riden-modbus): settings register meanings, RK6006 ID, preset layout
- [EEVblog: Riden WiFi module firmware with Modbus TCP and SCPI](https://www.eevblog.com/forum/testgear/riden-wifi-module-firmware-with-modbus-tcp-and-scpi-support/25/): EN-pin and TTL/TTL+EN practicalities, RD6018P scaling
