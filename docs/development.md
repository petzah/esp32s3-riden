# Development

[README](../README.md) · [Hardware](hardware.md) · [Setup](setup.md) · [Using it](usage.md) · [Configuration](configuration.md) · [REST API and MCP](api.md) · [Development](development.md)

Register map, tests and how releases are made.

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
  presets, history, refused requests, MCP caps, remote control), setup mode (no PSU access,
  keypad released, checks only; switched by a test button, as the host build has no WiFi),
  the own hotspot password, the MAC address, the debug log and the reboot button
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
   then `riden-xiao-s3.yaml`, `riden-xiao-c6.yaml`, `riden-xiao-c5.yaml`,
   `riden-supermini-c3.yaml` and `riden-supermini-c6.yaml` (each has its own build folder).
3. Sign each and write its manifest:
   ```bash
   python tools/make_release.py --build .esphome/build/riden/build \
       --version X.Y.Z --key ~/.config/riden-signing/primary.pem --out dist/vX.Y.Z
   for b in xiao-s3 xiao-c6 xiao-c5 supermini-c3 supermini-c6; do
     python tools/make_release.py --build .esphome/build/riden-$b/build --board $b \
         --version X.Y.Z --key ~/.config/riden-signing/primary.pem --out dist/vX.Y.Z
   done
   ```
   This signs each update image, checks the signature, and writes `manifest.json`
   and `manifest-<board>.json` (the chip family is read from each image).
4. Publish a GitHub release for the tag with all the files (three per board).
   Dongles find their manifest at `releases/latest/download/manifest….json`.

Keep the private signing keys (`primary.pem`, and `backup.pem` offline) safe and
backed up. Without one of them, dongles in the field can't be updated any more
except over USB.
