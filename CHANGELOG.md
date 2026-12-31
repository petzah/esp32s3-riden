# Changelog

The version lives in `riden.yaml` (`substitutions: version`). Releases are tagged `vX.Y.Z`.

## 2.9.0 – 2026-12-31

- **The hotspot with your own password is now called `riden-xxxxxx`**, like the dongle itself, instead of "Riden PSU xxxxxx". A phone
  that knows the old name has to join the new one once. The setup hotspot keeps its name, "Riden PSU Setup xxxxxx".
- Fixed: changing the WiFi network on the page while connected only stored it. The dongle stayed on the old network until it lost
  it or restarted; now it changes within seconds.
- **REST API and MCP can be turned off** on the page (Dongle → REST API and MCP). Both stay on by default. MCP's read-only mode and
  its highest voltage and current are set there too, without a build.
- **Fixed IP address** instead of DHCP (Dongle → WiFi). The dongle tries a new address for 3 minutes and goes back if nobody opens its
  page there.
- **Passwords no longer appear in the page's log.** The hotspot's password did when the hotspot opened, and the WiFi password when it
  was entered on the setup page. The WiFi password is gone from the USB log as well.

## 2.8.1 – 2026-12-31

- REST API: the endpoint list at `api/v1/` also names `certificate`.
- The page's "what is sent" link leads to the new [Updates](docs/updates.md) document.
- Documentation: shorter README, the boards' details in a README each, and corrections throughout. The PSU's data lines are now
  named **RX** and **TX** as on the original dongle and the carriers; before, the wiring tables named them the other way round. The
  wiring itself hasn't changed.
- The RD6024 (firmware 1.37) is tested.

## 2.8.0 – 2026-12-31

- **The automatic update check can be turned off:** Dongle → Firmware → **Look for updates automatically**. The dongle then
  never looks by itself; **Check now** still works.
- **Update checks go through the project's own server**, `riden.znik.uk`. It passes on the latest GitHub release and counts
  how many dongles ask, by firmware version, board and PSU model, with a few technical states such as the WiFi
  signal. Nothing sent tells who you are, and only daily totals are stored: [the full list](docs/updates.md#what-an-update-check-sends).
  If the server fails, the dongle asks GitHub directly. Updates are still only accepted with the project's signature.
- Your own build with your own releases (`update_manifest`) now also needs `update_server: ""`; the build says so.

## 2.7.1 – 2026-12-31

- **Home Assistant shows when the dongle can't look for new releases**, for example because its network has no internet
  access: the new diagnostic sensor **Update Check** says *Problem*. Before, the Firmware entity just looked up to date.
  It now also shows the installed version from the start.
- After a failed check the dongle tries again 5 minutes, 15 minutes and an hour later, not only after 6 hours.

## 2.7.0 – 2026-12-29

- **HTTPS.** The page, the REST API and MCP also answer at `https://riden-xxxxxx.local/`, so nobody on your network can
  read the password. Each dongle makes its own certificate authority (valid for 10 years) on its first start with a
  network; its key never leaves the dongle. Download the certificate on the Dongle tab and install it on your phone
  or computer, and the browser's warning goes away. The authority can only vouch for that one dongle.
- **HTTP can be turned off** on the Dongle tab (**Allow HTTP**). It stays on after this update, and always on the
  dongle's own hotspot. See [HTTPS](docs/setup.md#https).
- HTTPS takes about 30 KB of the dongle's memory with several clients connected. It was tried on an ESP32-S3 Super Mini
  in an RD6030; on the C3, C5 and C6 boards it is built and not yet tried on real hardware.
- **Temperature sensor on the dongle's board.** The boards with a TMP1075 (ESP32-S3-MINI board, XIAO carrier v1.2) show its
  temperature on the Dongle tab, in Home Assistant (**Dongle Temperature**) and in the REST API (`dongle.temperature` in
  `api/v1/info`). A XIAO on an older carrier, without the sensor, shows nothing. Super Mini boards are unchanged.
- **The dongle's name** (`riden-xxxxxx`) is at the top of the page and in the browser tab, which now also shows the
  current: `RD6030 riden-xxxxxx 5.10V 0.09A`. The serial number at the top reads `PSU S/N 0x…` (hex only; the Dongle tab
  still has both forms).

## 2.6.2 – 2026-12-27

- **Super Mini boards (S3, C3, C6) now connect to WiFi more reliably.** They send with 15 dBm instead of full power,
  with which some of them couldn't join a network at all (`Auth Expired` in the log), even close to the access point. A
  dongle that is offline because of this needs the new version over USB
  ([WiFi transmit power](docs/hardware.md#wifi-transmit-power)). The other boards are unchanged.

## 2.6.1 – 2026-12-27

- A preset recalled on the PSU's keypad is now shown when the dongle takes over again. The PSU doesn't report it (it
  goes on naming the last preset recalled over WiFi, or M0), so the dongle compares the live voltage and current with
  the stored presets. If several presets have the same values, the preset is shown as unknown. The OVP and OCP limits
  shown are then the right ones too, and changes to them go to the right preset.
- Hardware: two more boards in [`hardware/`](hardware/README.md), a dongle with an ESP32-S3-MINI-1U module (not made
  yet) and a carrier for the Seeed XIAO ESP32-S3. No change to the firmware.

## 2.6.0 – 2026-12-25

- **A password of your own.** One password, chosen on the web page (Dongle tab), is now the login for the page, the
  REST API and MCP (user name `admin`) and the password of the dongle's hotspot.
  - New dongles, and those after a factory reset, can't use the PSU until it is set. The published password
    `ridenpsu` is only for the first setup.
  - Dongles already in use keep working after the update and show a reminder. Once you set the password, scripts and
    AI assistants need the login too ([Password](docs/setup.md#password)).
  - It can be changed, but only a factory reset removes it. Your own builds can leave it out
    (`riden_web: require_password`).
- **Home Assistant pairing can be closed.** With a password set, a dongle that isn't paired yet refuses the Home
  Assistant connection, which let anyone on the network past the login. Allow pairing for 10 minutes on the Dongle tab;
  setting the password opens it as well. Paired dongles are not affected.
- After a factory reset, a dongle that was paired needs a reload and a confirmation in Home Assistant
  ([Factory reset](docs/setup.md#factory-reset)).
- Hardware: the [Super Mini carrier v1.1](hardware/README.md), a PCB that turns an ESP32-S3 Super Mini into a
  plug-in dongle, with KiCad and JLCPCB files. No change to the firmware.
- Super Mini carrier v1.2 (not made yet): 1206 PTC fuse instead of 0805, notice and default WiFi password on
  the back.

## 2.5.3 – 2026-12-25

- Charts: a gap of 5 to 15 seconds after closing and reopening the web page could stay empty although the
  dongle had recorded that time. The page now uses the dongle's samples wherever the line would break.
- The project is now under the MIT license, and the README has a disclaimer.

## 2.5.2 – 2026-12-25

- **M0, the PSU's manual setting, is shown like the presets.** The PSU goes back to it whenever it is turned
  on. The Control tab says "M0 (manual)" instead of "–", and the Presets tab has a row for it with a Recall
  button. Recalling M0 loads its stored values; the output goes off unless "Keep output on at recall" is set,
  as with the other presets. REST API and MCP: `presets` ends with M0 as slot 0, and slot 0 can be recalled
  (not saved).
- Home Assistant: the Preset select has the new option **M0**. Before, it kept showing the last recalled preset
  after the PSU had gone back to M0.
- The Presets tab fits on phones: it was wider than the screen and cut off the OVP and OCP values.
- Web page: a setpoint field (Set or Enter) and a preset row (Save, Recall) blink red twice when the dongle
  has accepted the change.
- Tests: `tests/ha/run.sh` runs the simulated dongle in a throwaway Home Assistant.

## 2.5.1 – 2026-12-25

- Status LED: some boards have an LED with red and green the other way round, so it showed steady red when
  all was well. New switch for them: Dongle → Status LED → **Swap red and green**; the card also says what the
  LED should show right now ([Status LED](docs/hardware.md#status-led)).

## 2.5.0 – 2026-12-25

- Charts: new **6h, 12h and 24h** ranges. The dongle keeps one row per 5 minutes for them (average, lowest
  and highest) in about 14 KB of RAM, with or without a page open; the browser keeps a copy of about 30 KB.
  The shaded band shows the lowest and highest readings, so short peaks stay visible.
  Setting: `riden_web: history: aggregate:`.
- REST API: `GET history?aggregate=1` returns these rows. MCP: `get_history` now really reaches back up to
  24 hours (before: 2).
- **Status LED: new colours.** Green is good, red is bad: blinking green = on WiFi and talking to the PSU,
  green = keypad released, blue = the PSU doesn't answer, blinking red = connecting to WiFi, red = no
  WiFi (setup hotspot). It no longer shows whether Home Assistant is connected. The ESP32-C3 Super Mini's
  blue LED shows the same with patterns ([Status LED](docs/hardware.md#status-led)).
- The dongle's own hardware: Home Assistant gets the diagnostic entities **Dongle Board** (the board the
  firmware was built for), **Dongle Chip** (type, package, revision) and **Dongle Flash** (size, maker). The
  web page has a **Dongle hardware** card in the Dongle tab with the details esptool shows: revision, cores,
  clock, crystal, features, flash maker, ids and mode, PSRAM. REST API: `board`, `chip`, `flash` and `psram`
  in `info`.
- **Install firmware from your computer:** Dongle → Firmware → **Install from file…** sends an `.ota.bin`
  file from the browser, so the dongle needs no internet access. The page checks the file's version, chip and
  board first; the dongle accepts only signed firmware that isn't older, as before. Setting:
  `riden_web: firmware_upload:` ([Install from a file](docs/updates.md#install-from-a-file)).

## 2.4.6 – 2026-12-24

- Web page: **Factory reset** button in the Debug tab, next to Reboot. It erases the WiFi network, the
  Home Assistant key, your own hotspot password and all dongle settings. Not available in setup mode;
  switching the PSU off and on 5 times works there.
- MCP fixed: `set_output` with `"enabled": 1` (instead of `true`) switched the output on but answered
  "output off"; `set_remote_control` likewise.
- The API and MCP descriptions now say that values are `null` while the PSU doesn't answer.
- Log: with the keypad released, "Power supply not responding" is logged once per outage, and
  "Detected RD6030" once rather than at every check.
- `/llms.txt` ([llmstxt.org](https://llmstxt.org)): give an AI agent the dongle's address, and the web page
  points it to instructions for the MCP server and the REST API, with safety rules.
- `riden-supermini-s3.yaml` and `riden-mini-s3.yaml`: the two ESP32-S3 boards have their own file like the
  others. `riden.yaml` is the shared base; built on its own it still gives the Super Mini S3 firmware.
- The ESP32-S3-MINI board has its own release files (`…-mini-s3…`, `manifest-mini-s3.json`). One that
  runs an earlier release keeps getting the Super Mini S3 updates; the firmware is the same.

## 2.4.5 – 2026-12-24

- Web page: **Take over and Lock keypad** is greyed out while the PSU doesn't respond. This needs the
  PSU check (Dongle tab) to be on: with it off, the dongle can't know until you take over.
- Keypad released with the PSU check on: after a failed check the dongle tries again every 5 s instead
  of waiting for the next regular check, and checks right away after an address or baud rate change.
- Release files: the ESP32-S3 Super Mini / S3-MINI images now carry a board name like the others
  (`riden-dongle-vX.Y.Z-supermini-s3…`). Its manifest stays `manifest.json`, so updates keep working.

## 2.4.4 – 2026-12-24

- The Dongle tab's Status shows the dongle's memory: free, lowest since the start, and the largest
  free block (also `memory` in `api/v1/info`).

## 2.4.3 – 2026-12-21

- Fixed: "output off" followed quickly by "set 5 V, output on" could switch the output on at the
  old voltage. Writes are now merged only where their order doesn't matter.
- The Ah/Wh counters, probe temperature and battery values are read about once a second, and settings
  and presets on different polls: about 6 instead of 9 requests per second at 250 ms, which the
  PSU can keep up with.
- Web page: much less work per refresh with long, fast chart histories, and none while the charts are
  hidden. The browser's copy of the history is saved every 5 minutes and when the page is hidden or
  closed (was every 30 s).

## 2.4.2 – 2026-12-21

- Web page: on phones the five tabs fit again (in 2.4.1 the Debug tab pushed the tab bar past
  the screen edge, so the page scrolled sideways).

## 2.4.1 – 2026-12-21

- The debug log has its own **Debug** tab (after Dongle), with a log view as tall as the window.
- `tools/build.sh` and `docker-compose.yml`: build (and, with `--release`, sign and check)
  every board in ESPHome's image, with ESP-IDF, the compilers and the build folders cached in
  Docker volumes. All six boards: 64 s after a small change, was 765 s. See
  [Building](docs/development.md#building).

## 2.4.0 – 2026-12-21

- New boards: **ESP32-C3 Super Mini** (`riden-supermini-c3.yaml`; its blue LED is on while
  the PSU doesn't answer, blinks while Home Assistant isn't connected) and **ESP32-C6 Super
  Mini** (`riden-supermini-c6.yaml`, RGB LED). Both are wired like the S3 Super Mini, to the pins
  marked TX/RX. Release files `riden-dongle-vX.Y.Z-supermini-c3…` / `-supermini-c6…`.
- The Dongle tab's Status shows the dongle's MAC address (also `mac` in `api/v1/info`).
- **Debug** card in the Dongle tab: the dongle's live log (the last ~12 KB of lines, kept in
  RAM), with Pause and Clear, and a **Reboot dongle** button. The PSU's output is not affected.
- Docs reviewed against the code: missing options and entities added, outdated figures fixed.

## 2.3.0 – 2026-12-20

### Hotspot: password and setup mode
- The dongle's hotspot is no longer open: its password is **`ridenpsu`**.
- **Setup mode:** while the hotspot runs with that public password (first setup, after a
  factory reset, or when the network has been gone for a minute), the PSU can't be used at
  all. The page at `192.168.4.1/psu/` shows only the WiFi and Hotspot settings. Every PSU
  request, the REST API and MCP answer 403, and Home Assistant API writes, remote control and
  clock sync are refused. The dongle releases the keypad and reads the PSU once a minute.
  When the network is back, it returns to its previous mode. Status shows `Setup mode`.
- **Own hotspot password** (Dongle → Hotspot, 8–63 characters, stored on the dongle): the
  hotspot becomes "Riden PSU xxxxxx" with full PSU access, at `http://192.168.4.1/`. This is for
  use without any network. AP+STA (hotspot next to the network) is documented for your own
  build (`ap_mode: ALWAYS_ON`).
- The dongle no longer restarts every 15 minutes when no Home Assistant is connected
  (`api: reboot_timeout: 0s`).

## 2.2.1 – 2026-12-20

- REST API and MCP request bodies are parsed with ArduinoJson (7.4.3, ESPHome's JSON library,
  already in the firmware for the update check) instead of a parser of our own. Nesting is
  still limited to 10 levels. Every setpoint a PSU accepts reaches it unchanged.
- Unit tests: `sh tests/unit.sh` runs all three (it fetches the ArduinoJson header once).

## 2.2.0 – 2026-12-20

### REST API and MCP server for integrations and AI assistants
- **REST API v1** at `/api/v1/`: JSON with SI units and stable names. It covers status,
  info (model, accepted ranges), output setpoints and on/off, protection limits, presets
  (store and recall), PSU settings, history, remote control and clock sync. JSON bodies are
  strict (an unknown field is an error), and form parameters work too. Writes return
  202, or 409 while the PSU can't be reached. Reference in `docs/api.md`, plus an OpenAPI
  schema in `docs/openapi.yaml`.
- **MCP server** at `/mcp`, so AI assistants can control the PSU. It has 8 tools: status,
  output, protection, list/save/recall presets, history and remote control. It speaks
  Streamable HTTP with protocol 2026-07-28 and the older 2025-03-26/06-18/11-25. Optional
  `riden_web: mcp:` settings: `read_only`, and `max_voltage`/`max_current` caps. Write tools
  are marked destructive. The release firmware has it on, without caps.
- `tools/riden_mcp_bridge.py`: a stdio bridge for clients that only start local servers
  (Claude Desktop).
- Both use the web login if one is set. Browser requests from other sites, and DNS
  rebinding, are refused.
- On ESP32, web requests are handled on a task of their own with an 8 KB stack (the web
  server's own task has 4.5 KB). Tested on a real RD6030 over both interfaces.

### Seeed XIAO builds
- New board files for the XIAO carrier: `riden-xiao-s3.yaml` (XIAO ESP32S3),
  `riden-xiao-c6.yaml` (XIAO ESP32C6) and `riden-xiao-c5.yaml` (XIAO ESP32-C5).
  Each includes `riden.yaml` and changes only the chip, the UART pins (D6/D7),
  the status LED pin (D10) and the release manifest.
- XIAO ESP32C6: the RF switch is set at boot to the built-in ceramic antenna.
- `riden.yaml`: the status LED pin is a substitution (`status_led_pin`, GPIO48 as
  before). Super Mini and ESP32-S3-MINI builds are unchanged.
- Releases carry one set of files per board (`riden-dongle-vX.Y.Z-xiao-c6…`,
  `manifest-xiao-c6.json`, ...); `tools/make_release.py --board` names them and reads
  the chip family from the image. Existing dongles keep using `manifest.json`.

## 2.1.1 – 2026-12-10

- Web UI: "Serial" is now **"Serial Number"** and also shows the value in hex,
  e.g. `00012345 (0x3039)`. The page header shows it too (`S/N …`, next to the
  model name).

## 2.1.0 – 2026-12-10

### One firmware for the whole RD60xx family
- **Home Assistant number ranges follow the PSU model**: setpoints up to 2 % over
  the rating, OVP/OCP up to 10 % over, in the model's resolution (e.g. 0–6.12 A in
  0.001 A steps on an RD6006; before, every model got 0–30 A in 0.01 A steps).
  The dongle remembers the last model, so the ranges are right from boot on; for
  a newly seen model HA shows them after the next restart. `max_value`/`step` in
  YAML still fix them.
- **Generic names:** `rd6030.yaml` is now `riden.yaml`; the dongle is
  `riden-xxxxxx.local`, its hotspot "Riden PSU Setup xxxxxx", the HA device
  "Riden PSU". Release files are `riden-dongle-vX.Y.Z…`. Existing Home Assistant
  entities keep their IDs and history.
- README: a table of supported models (RD6030 tested on hardware; the other RD60xx
  models should work).
- Tests: the simulator can swap in another model (`SIGUSR2`, an RD6006 by default);
  the end-to-end test checks RD6006 detection, scaling and HA ranges.

## 2.0.6 – 2026-12-10

- Fix: after an update started from the web page, that page could stay at
  "Installing …%" for good. While the dongle flashes, its network stack accepts
  connections but nothing answers them, and the page's request had no time limit,
  so polling stopped and the restart went unnoticed. Requests now give up after
  5 s (state) or 10 s (commands, history); the page then shows "dongle not
  reachable" and reloads once the restarted dongle answers.

## 2.0.5 – 2026-12-10

- Dongle tab: Status now sits next to PSU link at the top, WiFi and Firmware form
  the second row, then Home Assistant and Keypad released.

## 2.0.4 – 2026-12-10

- The web page **reloads itself when the dongle restarts** (after an update or
  otherwise), so it no longer keeps showing "Installing…". `GET api/state` has
  `dongle.boot`, a random number that is new at every start. While the dongle is
  away during an update, the Firmware card says "Restarting…".
- Known limit of 2.0.3's downgrade protection: images built before 2.0.3 carry
  ESPHome's version (2026.11.2) in place of the release version, so the check
  takes them for newer and accepts them. Releases from 2.0.3 on are compared
  correctly.

## 2.0.3 – 2026-12-10

- **Downgrade protection:** the dongle refuses an update older than the running
  firmware, over any OTA path (ESPHome's `enable_ota_downgrade_protection`; the
  version inside the signed image is compared). The same version can be
  installed again. Going back takes a USB flash.
- The web UI's Firmware card only offers releases newer than the installed one.
  Before, any different version counted as an update.

## 2.0.2 – 2026-12-10

- Fix: looking for updates on GitHub always failed ("HTTP_CLIENT: Out of buffer").
  GitHub's response headers have lines over 4 KB, and its downloads redirect to
  very long signed URLs, more than ESP-IDF's 512-byte HTTP buffers hold. The
  buffers are now 8 KB (receive) and 2 KB (send), only while a request runs.
  Dongles on 2.0.0 or 2.0.1 can't fetch this fix with their update button; flash
  2.0.2 once over ESPHome OTA or USB.

## 2.0.1 – 2026-12-10

- The web UI's Firmware card says **"Couldn't reach GitHub"** when looking for a
  release fails, for example on a network without internet access. Before, it kept
  showing "not checked yet". While a check runs it shows "checking…".
- `GET api/state` has `firmware.check_failed`.

## 2.0.0 – 2026-12-10

### One generic firmware for every dongle (breaking)
- **No secrets are built in any more**, so one image fits every dongle and releases
  now include ready-made firmware (`-factory.bin` for USB, signed `.ota.bin`,
  `manifest.json`).
- **Home Assistant sets the encryption key** when it adds the dongle (ESPHome
  integration); it is stored on the dongle. The web UI shows whether the dongle is
  paired. Until then the API and ESPHome OTA accept unencrypted local connections.
- **One-click updates from GitHub**, with or without Home Assistant: Dongle →
  Firmware → *Update to X.Y.Z*, or Home Assistant's **Firmware** update entity.
  The dongle checks every 6 h, downloads over HTTPS, checks the MD5 and installs.
- **Signed updates:** the dongle only installs images signed with the project's
  key (RSA-3072, primary and backup key), over any OTA path. USB flashing is not
  affected.
- **Unique names:** `rd6030-xxxxxx.local` and the open hotspot
  **"RD6030 Setup xxxxxx"** (last 6 hex digits of the MAC address).
- **The setup hotspot is open** (no password). Personal builds can add one again,
  see `secrets.yaml.example`.
- **Factory reset:** switch the PSU off and on 5 times, each within 10 s.
- `tools/make_release.py` signs a build and writes the manifest.
- Upgrading from 1.x: flash once with your own key (ESPHome OTA). Your existing
  key can then be handed to the dongle over the API, so Home Assistant keeps
  working. Or remove the device in Home Assistant and add it again.

## 1.10.0 – 2026-12-10

### Optional PSU check while the keypad is released
- New setting **Released Check**: `Off` (default), `10s`, `1min` or `10min`. While
  the keypad is released, the dongle reads the PSU once per interval, so PSU
  Connected, model, firmware and serial stay current. Status stays `Front panel`,
  readings stay paused, and nothing is written. One failed check marks the PSU offline.
- Each check locks the PSU keypad for about 3 s (measured on the RD6030), which is why it is off by default.
- Set it in the web UI (Dongle tab), with the Home Assistant select **Released
  Check**, or as the default with `riden: released_check:`. Stored on the dongle.
- Model, firmware and serial are only sent to Home Assistant when they change.

## 1.9.1 – 2026-12-10

- Fix: since 1.9.0 the web UI's **Take over and Lock keypad** button stayed disabled
  after a boot, because it waited for the PSU to be detected, which can't happen
  until you take over. The button is now always usable. (Home Assistant's Remote
  Control switch was not affected.)
- The internal temperature sensor's config key is now `internal_temperature:` (was
  `temperature:`), matching its name. The old key still works but logs a deprecation
  warning; rename it in your YAML. The Home Assistant entity doesn't change.

## 1.9.0 – 2026-12-10

### Keypad released after boot
- After a power-up or restart the dongle starts with the PSU keypad released: it
  doesn't poll the PSU until you press **Take over and Lock keypad** in the web UI,
  turn Remote Control on in Home Assistant or change a setting. Previously it always
  started polling.
- A firmware update (OTA) keeps the mode it found: the update saves it just before
  its reboot, and the next boot restores and clears it.
- New option `riden: remote_control_on_boot` (default `false`); set it to `true`
  to keep the old behaviour.

## 1.8.0 – 2026-12-09

### Chart history survives a refresh
- **Browser:** the web UI saves its chart history (up to 2 h at the poll rate) in
  localStorage and restores it when the page is reloaded or reopened.
- **Dongle:** the dongle keeps its own history **in RAM only (never in flash)**: one
  averaged sample every 5 s, 2 h deep (about 40 KB, lost on restart). Served at
  `GET /api/history`. A page that opens fills the time no page was open from it.
  Configure with `riden_web: history: {interval, length}`, or `interval: 0s` to
  turn it off.
- **Clear** also forgets the stored history in that browser.

## 1.7.1 – 2026-12-09

### Fixed
- Probe Temperature no longer flashes −89 °C with no probe plugged in. Without a
  probe, an RD6030 (firmware 1.47) reports −191 °C most of the time and exactly
  −89 °C for a poll or two every few seconds. Only −191 was caught. Readings below
  −50 °C now count as "no probe connected" (unavailable in Home Assistant, "–" in
  the web UI).

## 1.7.0 – 2026-12-09

### Web UI
- New **Input Voltage** chart, below Power, with now/min/max for the visible
  window. Its axis spans the visible values (at least 1 V), so supply sag under
  load shows. Hover works on it like on the other charts.

## 1.6.0 – 2026-12-09

### Web UI
- Chart hover, like Grafana: a crosshair at the same moment on every chart and a
  tooltip with the time and that chart's values (V/A, W, Wh, Ah, °C). On a phone,
  tap or drag sideways on a chart; tap elsewhere to hide it.

## 1.5.1 – 2026-12-09

### Fixed
- OVP/OCP after a preset recall. Recalling M1–M9 makes that preset's own OVP/OCP
  the limits in force, and the PSU doesn't copy them into registers 82/83 (verified
  on firmware 1.47 by [powerSupplyControl](https://github.com/phil16021/powerSupplyControl)).
  Home Assistant's OVP/OCP Limit and the web UI now show the active preset's limits.
  Changing them writes 82/83, which take effect at once, and the recalled preset's
  copy, so a later recall doesn't bring back the old value. With M0 active, nothing
  changes.

## 1.5.0 – 2026-12-09

### Faster polling
- Poll interval is now a setting in the web UI's Dongle tab (100–10000 ms, stored on
  the dongle; "Reset to firmware defaults" restores it). Default 250 ms, was 1 s.
- Default baud rate is now 115200 (set the same in the PSU menu), was 19200.
- New **HA Reporting** setting: how often measurements go to Home Assistant,
  whatever the poll rate. Choose Off, 1s, 10s, 1min, 10min, 1h or 24h. It's a
  select entity in Home Assistant and a field on the web UI's Dongle tab, stored
  on the dongle. The default is 1 minute (`ha_reporting: 1min`); before this, Home Assistant got every poll. Status flags (output, CC,
  OVP, OCP, …) are still sent immediately. Off marks the measurements unavailable.
- Dongle tab shows the PSU's average response time.
- Web UI refreshes as often as the dongle polls (up to 5×/s). Charts keep 2 hours
  and draw long ranges efficiently without losing peaks.

### Web UI
- The keypad button now reads **Release and Unlock Keypad** /
  **Take over and Lock keypad**, so it says what happens to remote control.
- "Temperature" is now "Internal Temperature", in the web UI and in Home Assistant.
  Home Assistant creates a new entity for it (`sensor.rd6030_internal_temperature`).
  The old `sensor.rd6030_temperature` keeps its history and can be deleted.

## 1.4.0 – 2026-12-09

### Keypad unlock
- The stock Riden firmware locks the front-panel keypad while it is being polled
  (SHIFT + . can't unlock it) and releases it a few seconds after the last request.
  New **Unlock keypad / Lock keypad** button in the web UI and **Remote Control**
  switch in Home Assistant: unlocking pauses all communication with the PSU (readings
  show as unavailable, Status "Front panel"); locking, or any setting change from the
  web UI or Home Assistant, resumes it. The dongle always starts with remote control on.

## 1.3.1 – 2026-12-09

- Repository renamed to `esp32s3-riden`; the firmware's ESPHome project name is now
  `petzah.esp32s3-riden` (shown in Home Assistant's device info and the web UI).
- README: screenshots of the web interface on a real RD6030.

## 1.3.0 – 2026-12-09

### Web interface
- Temperature chart: internal and probe temperature on a shared °C axis that may go
  below 0. A disconnected probe leaves a gap and shows "probe not connected".
- The "Probe" measurement is now labelled "Probe Temperature".

## 1.2.1 – 2026-12-09

### Security
- Close an open firmware-upload path. The captive portal pulls in ESPHome's HTTP
  firmware upload (`POST /update`); without `web_server` in the config nothing
  restricted it, so since 1.0.0 anyone on the local network could upload firmware
  without a password or encryption. `riden_web` now limits it to while the
  password-protected setup hotspot is active. The encrypted ESPHome OTA is unaffected.

## 1.2.0 – 2026-12-09

### Web interface
- Energy (Wh) and charge (Ah) charts under the power chart, sharing its time window.
  Their axes span the visible values instead of starting at 0, so a small rise on a
  large total stays visible; each shows the current value and the rise in the window.

### Tests
- The simulator's Ah/Wh counters now accumulate while its output is on.

## 1.1.0 – 2026-12-09

### Web interface
- Output power chart under the voltage/current chart, sharing its time window,
  with peak and average power for the visible window. The Power readout uses the
  chart's colour.

## 1.0.0 – 2026-12-09

First release. Tested on a real RD6030 (PSU firmware 1.47) with an ESP32-S3 Super Mini.

### ESPHome component (`components/riden`)
- Own Modbus RTU master: one transaction at a time, CRC/exception checks, timeouts,
  writes retried and sent ahead of polling, rapid changes merged.
- Model auto-detection and scaling: RD6006/6006P, RK6006, RD6012/6012P, RD6018/6018P,
  RD6024, RD6030.
- Home Assistant entities: measurements, setpoints, OVP/OCP, output, PSU menu
  settings, preset recall, status, diagnostics.
- Disconnect detection with automatic model re-detection; PSU clock sync.
- Rebooting the dongle never changes the PSU output.
- An unconnected temperature probe (reported as -191 °C) shows as unavailable.

### Web interface (`components/riden_web`)
- Self-contained page at `/` and `/psu/`: control and live chart, presets M1–M9,
  PSU menu settings, Modbus link settings, WiFi, status and release version.
- POST-only control API with origin check; optional login.
- Reachable at `http://192.168.4.1/psu/` while the setup hotspot is active.

### Device configuration (`rd6030.yaml`)
- WiFi provisioned on the device: Improv over USB, setup hotspot with captive
  portal, or the web UI. Stored credentials survive firmware updates.
- Encrypted API and OTA.
