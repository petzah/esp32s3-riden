# Configuration

[README](../README.md) · [Hardware](hardware.md) · [Setup](setup.md) · [Updates](updates.md) · [Using it](usage.md) · [Configuration](configuration.md) · [REST API and MCP](api.md) · [Development](development.md)

Building your own image and the YAML options of the `riden` and `riden_web` components.

## Building your own image

`riden.yaml` needs no `secrets.yaml`. A dongle running the released firmware
accepts only images signed with the project's key, so your own build has to be
flashed over USB once. After that it updates as you configure it:

- **Personal options** (a compiled-in network or hotspot password, a web login): see
  `secrets.yaml.example` and the comments in `riden.yaml`. A hotspot password other than
  `ridenpsu` counts as your own: it gives full PSU access over the hotspot (see
  [Hotspot](setup.md#hotspot)). The Dongle tab can set one at runtime, without a build.
- **Your own signing keys:**
  1. Create them with `espsecure generate-signing-key --version 2 --scheme rsa3072 key.pem`.
  2. Replace the digests under `signed_ota_verification` with those of your keys.
  3. Sign each image with `tools/make_release.py`.
  4. Point `update_manifest` at your own releases, and set `update_server: ""`: the project's update server only has the
     project's releases.
- **No signature check at all:** remove the `signed_ota_verification` block. Also
  remove `update:` (it would offer the project's releases).

With ESPHome in Home Assistant (Device Builder add-on), copy `riden.yaml` and the
`components/` folder into `/config/esphome/`, also your board's file
(`riden-supermini-s3.yaml`, `riden-xiao-c6.yaml`, ...), and build that one.

To only build (no flashing), with nothing installed on the host: `tools/build.sh <board>`
in this repository (see [Building](development.md#building)); the images end up in
`dist/dev/<board>/` (`firmware.factory.bin` for USB at offset 0, `firmware.ota.bin`, both unsigned).

To build and flash from your computer:

```bash
pip install esphome==2026.11.2         # the version the releases use
esphome run riden-supermini-s3.yaml   # your board's file; first time with the board on USB
```

The board files only hold what differs between the boards: the chip, the pins, the board name, the release
manifest, and where needed the status LED, the WiFi transmit power, the antenna switch and the temperature
sensor. Every other setting comes from `riden.yaml`.

## The riden component

```yaml
riden:
  id: psu
  uart_id: uart_psu
  address: 1                 # Modbus address set in the PSU menu
  update_interval: 250ms     # how often the PSU is polled (as in riden.yaml; 1s if left out; the web UI can change it)
  ha_reporting: 1min         # default HA Reporting: off, 1s, 10s, 1min, 10min, 1h, 24h
  remote_control_on_boot: false  # false: keypad released after boot; true: poll at once
                             # (an OTA update keeps the mode it found)
  released_check: "off"      # while released, read the PSU every 10s/1min/10min (locks the keypad briefly)
  response_timeout: 500ms
  turnaround_time: 20ms      # pause between requests
  settings_poll_divider: 10  # poll the settings (OVP/OCP, buzzer, ...) and presets every N updates
  time_id: ha_time           # optional: keep the PSU clock in sync
```

Each entity under `sensor:`/`binary_sensor:`/`text_sensor:`/`number:`/
`switch:`/`select:`/`button:` with `platform: riden` is optional. Leave out the
ones you don't want. The `number` entities accept `min_value`, `max_value`,
`step` and `mode`. The voltage/current numbers follow the detected model when
`max_value`/`step` are left out: setpoints up to 2 % over the rating, OVP/OCP up
to 10 % over, in the model's resolution (e.g. 0–6.12 A in 0.001 A steps on an
RD6006). Set them in YAML to fix them instead.

## Web interface (riden_web)

The web page, its RAM history and the MCP server ([REST API and MCP](api.md#settings)):

```yaml
riden_web:
  path: /                # default; use e.g. /psu if you also keep ESPHome's web_server
  username: admin        # optional login (Basic auth)
  password: !secret web_password
  require_password: false  # true: the login is chosen on the page instead (as in riden.yaml)
  history:               # RAM only; interval: 0s turns it off
    interval: 5s         # one averaged sample per interval (at least 1s)
    length: 2h           # at most 2880 samples (length / interval)
    aggregate:           # for the 6 h, 12 h and 24 h charts, about 14 KB; interval: 0s turns it off
      interval: 5min     # average, lowest and highest reading per interval
      length: 24h        # at most 720 aggregates (length / interval)
  board: ESP32-S3 Super Mini  # optional: board name in the Dongle tab and the API; set from board_name
  rgb_led: true          # the board has a colour status LED: offers to swap its red and green in the Dongle tab
  update_id: firmware_update  # optional: the update entity behind the Dongle tab's update button
  update_server:         # optional: ask this server for new releases, and GitHub if it fails (updates.md)
    url: https://riden.znik.uk  # "": only GitHub; set from update_server
    board: supermini-s3  # the board's name in the releases; set from release_board
  temperature_id: dongle_temperature  # optional: a temperature sensor on the dongle's board, see temperature-sensor.yaml
  firmware_upload: true  # "Install from file" in the Dongle tab; default: see the note below
  # port: 8080           # host (Linux) test builds only; on ESP32 the page uses the web server (port 80)
  https: true            # default; also serve port 443. false saves RAM and about 65 KB of flash
  mcp:                   # MCP server at <path>/mcp; leave out for a build without it. Defaults, changed in the Dongle tab
    read_only: false     # true: only the reading tools
    max_voltage: 24V     # optional caps for AI control
    max_current: 3A

text_sensor:
  - platform: riden_web  # each one optional
    board:
      name: Dongle Board   # `board` from above
    chip:
      name: Dongle Chip    # type, package and revision, read from the chip
    flash:
      name: Dongle Flash   # size and maker
```

Notes:
- `require_password: true` (set in `riden.yaml`): the owner chooses the [password](setup.md#password) on the page.
  Remove the line for a build without a login, or use `username`/`password` for one fixed in the firmware; the build
  refuses both together, and `require_password` with `web_server: auth:`. Without it, the password on the page is only the
  hotspot's, and Home Assistant can pair at any time.
- `https`: the dongle makes its own certificate ([HTTPS](setup.md#https)). At most three connections are open at once; each
  takes some of the dongle's RAM. Only this page is served over HTTPS, not ESPHome's `web_server`.
- The page replaces ESPHome's generic `web_server` page. If you want both, add
  `web_server:` and set `riden_web: path: /psu`; the build refuses a config where
  both claim `/`. With `web_server` present, set the login under
  `web_server: auth:`, which then protects both pages.
- Control requests have to be `POST` requests, and ESPHome rejects requests coming
  from other websites. So a random web page you open can't switch your PSU on.
- Firmware updates must be **signed** with the project's key (see
  [Updates](updates.md)), however they arrive.
- `update_server` gets the version, board, PSU model and a few technical states with each check
  ([the list](updates.md#what-an-update-check-sends)). The owner can turn the automatic checks off on the page. `riden_web` makes these
  checks itself, at the `update_interval` of the update entity (`platform: http_request`).
- `firmware_upload` lets the page install a [firmware file](updates.md#install-from-a-file). By default it
  is on if updates must be signed (`signed_ota_verification`, as in `riden.yaml`) or `username`/`password` is set,
  and off otherwise, because then anyone on your network could install any firmware. It needs `ota:`.
- ESPHome's own HTTP firmware upload (`/update`), which the captive portal brings along, only answers while the dongle's
  hotspot is up, also in setup mode (`riden_web` sets ESPHome's `USE_WEBSERVER_OTA_DISABLED` flag when `web_server` isn't used). With
  `signed_ota_verification`, as in `riden.yaml`, it only installs images signed with the project's key. In a build without that,
  anyone who knows the hotspot's password can install any firmware over it.
- The page is also always available at `/psu/`. While the dongle's hotspot with the
  public password `ridenpsu` is up (setup mode), ESPHome's WiFi setup page takes over `/`
  (phones need that for the sign-in popup). The page at `/psu/` then shows only the WiFi and
  password settings, and every PSU request is refused. With an own hotspot password the
  hotspot is for using the PSU, so the page also takes `/` there.

## Hotspot next to the network

The release firmware opens its hotspot only while it has no network. To keep it on all the
time, next to the network (AP+STA, ESP32 only), build your own image with:

```yaml
wifi:
  ap:
    ap_mode: ALWAYS_ON
    password: !secret fallback_ap_password   # your own, 8-63 characters, not ridenpsu
```

With your own password (in the YAML, or set later in the Dongle tab), the PSU is usable over
both the network and the hotspot. Keep it private: anyone within range who knows it can use
the PSU. With `ridenpsu` such a build would be in setup mode all the time.

HTTP can't be turned off in such a build ([HTTPS](setup.md#https)): it is needed on the hotspot, and then answers on your
network too.
