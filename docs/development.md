# Development

[README](../README.md) · [Hardware](hardware.md) · [Setup](setup.md) · [Updates](updates.md) · [Using it](usage.md) · [Configuration](configuration.md) · [REST API and MCP](api.md) · [Development](development.md)

How the firmware works, register map, tests and how releases are made.

## How the firmware works

Unlike a plain `modbus_controller` YAML config, this project has its own ESPHome external components: `components/riden` talks
to the PSU, `components/riden_web` is the web interface, the REST API and the MCP server. `components/riden`:

- talks Modbus RTU to the PSU itself: one transaction at a time, CRC/exception
  checks, timeouts, and up to 3 tries for each write
- detects the model and applies the right voltage/current/power scaling, including the RD6012P's
  current range switching
- decodes the temperature sign register, so negative probe readings work
- sends writes ahead of polling and merges rapid changes (a dragged slider
  causes one or two writes, not dozens)
- notices when the PSU stops answering (sensors go *unavailable*, Status shows
  `Disconnected`) and detects the model again when it comes back
- syncs the PSU clock from Home Assistant on connect and at every time sync
- shows the preset recalled on the PSU's keypad when it takes over, although the PSU doesn't report it: it
  compares the live voltage and current with the stored presets
- never re-applies a remembered switch state after a restart, so restarting the
  dongle never turns the output on or off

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
| 32–41 | battery mode/voltage, probe temperature, Ah, Wh | about once a second (every update from 1 s up) |
| 48–53 | clock (written only) | – |
| 66–83 | settings, backlight, M0 V/I/OVP/OCP | every 10th update |
| 84–119 | presets M1–M9 (V, I, OVP, OCP each) | every 10th update, only with `riden_web` or the OVP/OCP `number` entities |

## Tests

`tests/` contains:

- `unit.sh`: builds and runs the three unit tests below (`sh tests/unit.sh`). The first run
  downloads the ArduinoJson single header, the version ESPHome uses, into `tests/.deps/`
  and checks its SHA-256.
- `test_protocol.cpp`: unit tests for framing, CRC, parsing and scaling
- `test_web_api.cpp`: unit tests for the web API's JSON and request validation
- `test_integrations.cpp`: unit tests for the REST API v1, the MCP server (both protocol
  eras, header checks, tools, caps, read-only), `/llms.txt` and JSON request parsing
- `cert.sh`: builds `test_dongle_cert.cpp` in Docker and checks the certificates the dongle makes for HTTPS
  with OpenSSL: names, limits, renewal, and the endorsement by `tools/dongle_ca.py`
- `../cloudflare/test.sh`: tests the [update server](../cloudflare/README.md) on Cloudflare's own runtime, in Docker
- `qemu.sh`: builds the firmware for an emulated ESP32 (Espressif's QEMU, in Docker) and tests HTTPS from outside, and the update checks:
  first start, certificate checks, login, several clients at once, memory, turning HTTP off, restarts. The
  host build below has no HTTPS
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
  the password as login (new and updated dongles, 401 without it) and Home Assistant's pairing window
  (`--only-login` runs just these), the automatic update checks (`--only-updates`), the MAC address, the debug log, the reboot button, the factory
  reset, `/llms.txt`, the Released Check, the firmware update from a local manifest and
  the firmware upload
  (`python tests/run_host_test.py --workdir <scratch dir>`; nothing is written
  outside the work dir)
- `ha/`: the same simulated dongle in a real, throwaway Home Assistant, both in Docker.
  `tests/ha/run.sh test` sets Home Assistant up, adds the dongle through the ESPHome
  integration's dialog and checks both directions: entities, units, setpoints, output, presets
  (also after the PSU was turned off and on), protection, firmware update, lost connections.
  `tests/ha/run.sh up` only starts them, to click around: Home Assistant at
  `http://127.0.0.1:18123` (user `test`, password `riden-test`), the dongle's page at
  `http://127.0.0.1:18080`. `stop` keeps its data, `down` removes everything. It needs about
  3.5 GB of disk space for the two images; your own Home Assistant and dongles aren't touched.
  It doesn't cover the login or WiFi, which the simulated dongle doesn't have.

Tested with ESPHome 2026.11.2. The simulator follows the published register
map; the firmware itself also runs on a real RD6030 (firmware 1.47) and RD6024 (firmware 1.37).

## HTTPS certificates

`components/riden_web/dongle_cert.cpp` makes them with mbedTLS, `https_server.cpp` stores and serves them:

- Every dongle has its own authority (EC P-256, 10 years). Its key is made on the dongle and never leaves it. It isn't
  encrypted in flash: someone with the dongle in their hands can read it. That is why the authority is limited (name
  constraints) to the dongle's name and private addresses.
- The authority signs the web server's certificate (820 days, the most Apple accepts), which is made again when the IP address
  changes or it gets old.
- The firmware contains no private key. It would be public, and with it anybody could imitate every dongle.
- `tools/dongle_ca.sh` manages a vendor's authority (`tools/dongle_ca.py` in Docker). It *endorses* a dongle: signs that dongle's own authority. Apps that
  know the vendor's certificate (`components/riden_web/dongle_ca_cert.pem`, in the firmware too) then
  trust such a dongle at once. Dongles that aren't endorsed work the same; an app remembers their authority on first use.

## Building

`tools/build.sh` builds the firmware in ESPHome's official image (pinned in
`docker-compose.yml`, the version releases use), with nothing installed on the host:

```bash
tools/build.sh                       # every board
tools/build.sh supermini-s3 xiao-c6  # some: supermini-s3, mini-s3, xiao-s3, xiao-c6, xiao-c5, supermini-c3, supermini-c6
tools/build.sh -j 2                  # boards built at once (default 3)
tools/build.sh --clean-cache         # drop the caches
```

Two Docker volumes keep ESP-IDF, the compilers and each board's build folder between runs,
so only the first build installs them and later builds recompile only what changed. They
take about 7 GB (in Docker's storage, not the checkout). Measured on an 8-core machine, with the six boards there were
then (now seven):

| Build | Before (fresh container each time) | With the caches |
|---|---|---|
| One board, first build | 123 s | 130 s |
| One board, nothing changed | 123 s | 5 s |
| One board, one source file changed | 123 s | 16–18 s |
| Six boards, first build | 765 s | 466 s (3 at a time) |
| Six boards, one source file changed | 765 s | 64 s |

## Releases

The release version is set once, in `riden.yaml` (`substitutions: version`). The
firmware reports it in Home Assistant's device info, in the startup log, and on
the web page (the badge next to the title, and Dongle → Status). To make a release:

1. Bump `version` in `riden.yaml` and add an entry to `CHANGELOG.md`; commit and
   tag `vX.Y.Z`.
2. In a clean checkout of the tag (e.g. `git worktree add ../rel vX.Y.Z`), build, sign and
   check every board:
   ```bash
   RIDEN_SECRETS=~/path/to/secrets.yaml tools/build.sh --release X.Y.Z
   # key: RIDEN_SIGNING_KEY, default ~/.config/riden/primary.pem
   ```
   This compiles all seven boards (see [Building](#building)), signs each update image,
   checks the signature, writes `manifest.json` (supermini-s3) and `manifest-<board>.json` (the chip
   family is read from each image) into `dist/vX.Y.Z`, and scans the images for the values
   in the `secrets.yaml` that `RIDEN_SECRETS` names (a fresh checkout has none of its own).
3. By hand, the same per board: `esphome compile riden-<board>.yaml`, then
   `python tools/make_release.py --build .esphome/build/riden-<board>/build --board <board>
   --version X.Y.Z --key <key> --out dist/vX.Y.Z`.
4. Publish a GitHub release for the tag with all the files (three per board).
   Dongles from 2.8.0 on ask the [update server](../cloudflare/README.md), which passes on a new release within about 5 minutes;
   it needs no change for that. Older ones, and **Check now** with automatic checks off, read
   `releases/latest/download/manifest….json` on GitHub.

Keep the private signing keys (`primary.pem`, and `backup.pem` offline) safe and
backed up. Without one of them, dongles in the field can't be updated any more
except over USB.
