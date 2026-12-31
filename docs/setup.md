# Setup

[README](../README.md) · [Hardware](hardware.md) · [Setup](setup.md) · [Using it](usage.md) · [Configuration](configuration.md) · [REST API and MCP](api.md) · [Development](development.md)

Flashing, first start, WiFi, updates and factory reset.

The firmware has no secrets built in, so the same image works for every dongle.

## Ready-made firmware (no build needed)

Each [release](https://github.com/petzah/esp32s3-riden/releases) has:

| File | Use |
|---|---|
| `riden-dongle-vX.Y.Z-<board>-factory.bin` | First flash over USB, at offset 0 (`esptool.py write_flash 0 riden-dongle-vX.Y.Z-<board>-factory.bin`, or [ESPHome Web](https://web.esphome.io/)) |
| `riden-dongle-vX.Y.Z-<board>.ota.bin` | Update image, signed. The dongle downloads it itself (see [Updates](#updates)) |
| `manifest-<board>.json` | What the dongle's update check reads (ESP Web Tools format) |

Each board has its own build, and its files carry the board's name. Only the manifest of
`supermini-s3` is plain `manifest.json`, the name dongles in use look for. (Up to v2.4.4 that
board's images had no board name either.)

| Board | Config | Release files | UART TX / RX | Status LED |
|---|---|---|---|---|
| ESP32-S3 Super Mini | `riden-supermini-s3.yaml` | `…-supermini-s3…`, `manifest.json` | GPIO43 / GPIO44 | GPIO48 |
| ESP32-S3-MINI board | `riden-mini-s3.yaml` | `…-mini-s3…`, `manifest-mini-s3.json` | GPIO43 / GPIO44 | GPIO48 |
| XIAO ESP32S3 | `riden-xiao-s3.yaml` | `…-xiao-s3…`, `manifest-xiao-s3.json` | GPIO43 / GPIO44 (D6 / D7) | GPIO9 (D10) |
| XIAO ESP32C6 | `riden-xiao-c6.yaml` | `…-xiao-c6…`, `manifest-xiao-c6.json` | GPIO16 / GPIO17 (D6 / D7) | GPIO18 (D10) |
| XIAO ESP32-C5 | `riden-xiao-c5.yaml` | `…-xiao-c5…`, `manifest-xiao-c5.json` | GPIO11 / GPIO12 (D6 / D7) | GPIO10 (D10) |
| ESP32-C3 Super Mini | `riden-supermini-c3.yaml` | `…-supermini-c3…`, `manifest-supermini-c3.json` | GPIO21 / GPIO20 (TX / RX) | blue LED, GPIO8 |
| ESP32-C6 Super Mini | `riden-supermini-c6.yaml` | `…-supermini-c6…`, `manifest-supermini-c6.json` | GPIO16 / GPIO17 (TX / RX) | GPIO8 |

Each build checks only its own board's manifest, so a dongle is never offered
another board's image. Flash the one that matches your board.

- **XIAO ESP32C6:** uses its built-in ceramic antenna (the firmware sets the RF
  switch at boot). For an antenna on the U.FL socket, set `rf_antenna_external`
  to `ALWAYS_ON` in `riden-xiao-c6.yaml` and build it yourself.
- **XIAO ESP32-C5:** has no built-in antenna: fit the antenna that comes with it
  to the U.FL socket. It joins 2.4 GHz or 5 GHz networks.
- **ESP32-C3 and ESP32-C6 Super Mini:** wired like the S3 Super Mini: 5V, GND, and the
  pins marked TX and RX (PSU TX to the board's RX). The C6 has an RGB LED; the C3 has a
  single blue LED that shows the same with patterns: see [Status LED](hardware.md#status-led).

## First start

1. **WiFi.** Right after a USB flash, ESPHome Web offers to set WiFi over USB
   (Improv). Otherwise join the hotspot **"Riden PSU Setup xxxxxx"** with the password
   **`ridenpsu`**: the setup page pops up (or browse to `http://192.168.4.1/`). Pick the
   network and enter its password. The [status LED](hardware.md#status-led) is red while the
   hotspot is up, blinks red while the dongle connects, and turns green or blue once it is on
   the network. To use the dongle without any network, see
   [Hotspot](#hotspot).
2. **Password.** Open `http://riden-xxxxxx.local/` and choose your own [password](#password). Until then
   the dongle doesn't let anyone use the PSU. It restarts, and your browser asks for the login:
   user name `admin`, and your password.
3. **Home Assistant** (optional), within 10 minutes of setting the password; later, first click
   **Dongle → Home Assistant → Allow pairing for 10 minutes**. It discovers `riden-xxxxxx` (Settings →
   Devices & services → ESPHome). Add it: Home Assistant creates an encryption
   key and stores it on the dongle. No key needs to be typed. The web UI's Dongle
   tab then shows *Paired*.

**Pairing.** Without a key, Home Assistant's connection to the dongle has no password. So once the
dongle has a password and isn't paired, it refuses that connection, except in the 10 minutes after you
set the password or allow pairing. ESPHome OTA then needs the key too. A paired dongle always accepts
Home Assistant with its key, and nobody else.

## Password

One password, 8 to 63 characters, is both:

- the **login** for the web page, the REST API and MCP, with the user name `admin`
- the password of the dongle's own [hotspot](#hotspot)

Set or change it on the web page: **Dongle → Password**. The dongle restarts to apply it; the PSU's output
doesn't change. Scripts and AI assistants then need the login as well: see
[REST API and MCP](api.md#security).

- **New dongles** (also after a [factory reset](#factory-reset)) stay in setup mode until you choose one.
- **Dongles in use before version 2.6.0** keep working without one after the update, and the page
  reminds you: without a password anyone on your network can control the PSU. An own hotspot password from
  before stays valid for the hotspot, but isn't a login until you set the password again.
- **Forgotten?** Switch the PSU off and on 5 times ([Factory reset](#factory-reset)). It can't be read
  out or removed any other way.
- Over plain HTTP the password keeps other people on your network out, but someone who can
  record your network traffic could read it. Use [HTTPS](#https) to prevent that. Either way, don't
  forward the dongle to the internet.

## HTTPS

The dongle also answers at `https://riden-xxxxxx.local/`, encrypted. It makes the certificate for that itself, on its
first start with a network, so a browser warns that it doesn't know who issued it. To get rid of the warning:

1. On the page, open **Dongle → Secure connection** and press **Download certificate** (`riden-xxxxxx.crt`).
2. Install it as a trusted certificate authority:

| Where | How |
|---|---|
| Windows (Edge, Chrome) | open the file → **Install Certificate** → **Place all certificates in the following store** → **Trusted Root Certification Authorities** |
| macOS (Safari, Chrome) | open the file in **Keychain Access**, then set it to **Always Trust** |
| Linux (Chrome) | `chrome://certificate-manager` → **Custom** → **Installed by you** → import under **Trusted Certificates** |
| Firefox | **Settings → Privacy & Security → View Certificates → Authorities → Import**, trust it for websites |
| Android | **Settings → Security → Encryption & credentials → Install a certificate → CA certificate** (names differ per phone) |
| iPhone, iPad | open the file, install the profile in **Settings**, then switch it on in **General → About → Certificate Trust Settings** |

3. Compare the SHA-256 fingerprint your system shows with the one on the page. A download over HTTP could have been
   changed on the way.

Installing it is safe: the certificate is limited to this dongle's name and to private network addresses, so
nobody can use it to imitate another website, even with a stolen dongle. It is valid for 10 years. The dongle renews the
web server's own certificate by itself, also when its IP address changes; you don't have to install anything again.
A factory reset makes a new authority.

**Turning HTTP off:** open the page over HTTPS and switch off **Allow HTTP**. The page, the REST API and MCP then only answer over HTTPS. HTTP
stays on in two cases, so you can't lock yourself out: on the dongle's own [hotspot](#hotspot), and when HTTPS can't
run. Home Assistant doesn't use either; its connection has its own encryption.

## WiFi setup

| When | How |
|---|---|
| Right after flashing over USB | ESPHome Web asks for the network (Improv over USB) |
| Any time it has no working network | Join the **"Riden PSU Setup xxxxxx"** hotspot (password `ridenpsu`). The setup page pops up, or browse to `http://192.168.4.1/`. Pick the network and enter its password |
| Later, from the network | PSU page → **Dongle** → WiFi → *Save & connect* |

- The dongle stores the network itself, so it survives firmware updates.
- If the network can't be reached for about a minute, the setup hotspot comes
  back, and the dongle goes into setup mode until the network is back (see
  [Hotspot](#hotspot)).

## Hotspot

The dongle opens its own hotspot whenever it has no WiFi network: right after it is
flashed, after a factory reset, or when its network can't be reached for about a minute.
What the hotspot allows depends on its password:

| Hotspot password | Name | What works over it |
|---|---|---|
| `ridenpsu` (default, published here) | Riden PSU Setup xxxxxx | **Setup mode:** only WiFi and hotspot settings |
| Your own [password](#password) | Riden PSU xxxxxx | Everything, with the login: PSU page, REST API and MCP, at `http://192.168.4.1/` |

**Setup mode** keeps a public hotspot from becoming a way into your PSU. A new dongle stays in it, also
on your network, until it has a password:

- The PSU page at `http://192.168.4.1/psu/` shows only the WiFi and password settings.
  Everything else is refused, the REST API and MCP included (403), and so is control from
  the Home Assistant API: writes, turning remote control on, clock sync.
- The dongle releases the PSU's keypad and reads the PSU only once a minute, to keep its
  model and connection status current. The front panel stays usable (each check locks it
  for about 3 s).
- When the network is back, setup mode ends by itself. Remote control returns to what it
  was before: if the dongle was controlling the PSU, it takes over again.

**Your own password** can be set in setup mode too. Anyone who knows it can use the PSU over the
hotspot, so choose it like a WiFi password.

**Use without any network (standalone):** on a dongle that has never been given a network
(a new one, or after a [factory reset](#factory-reset)), join "Riden PSU Setup xxxxxx" with
`ridenpsu` and open `http://192.168.4.1/psu/`. Skip the WiFi settings, and set your
password. After the restart, join "Riden PSU xxxxxx" with your password: the PSU
page is at `http://192.168.4.1/`. With no network configured, the hotspot stays on. Home
Assistant isn't needed, and the dongle doesn't restart when none connects.

**Hotspot and network at the same time** takes your own build: see
[Hotspot next to the network](configuration.md#hotspot-next-to-the-network).

## Updates

The dongle looks for a new release every 6 hours, and after a failed check again 5 minutes, 15 minutes and
an hour later. It asks the project's update server, `riden.znik.uk`, which passes on the latest GitHub release. If that
server doesn't answer, the first repeat goes to GitHub directly. For this the dongle needs internet access (DNS, and HTTPS to
riden.znik.uk, or to github.com and its download servers). If it has none, the Dongle tab says "Couldn't look for a new
release" and Home Assistant shows **Update Check** as *Problem*: new releases are not offered then, but you can still
install them [from a file](#install-from-a-file).

You can turn this off: **Dongle → Firmware → Look for updates automatically**. The dongle then never looks by itself.
**Check now** still works, and asks GitHub directly.

- **Web UI:** Dongle → Firmware → **Update to X.Y.Z** (one click, no Home Assistant needed).
- **Home Assistant:** the **Firmware** update entity offers the same.
- **From your computer:** Dongle → Firmware → **Install from file…** ([below](#install-from-a-file));
  the dongle needs no internet access for it.

The dongle downloads the signed image over HTTPS, checks its MD5 and signature,
installs it and restarts. WiFi, settings, the Home Assistant key and the keypad
mode are kept. Only images signed with one of the keys whose digests are listed
under `signed_ota_verification` in `riden.yaml` are accepted. That applies to
ESPHome OTA uploads and uploaded files too; a USB flash always works.

**Downgrade protection:** an update older than the running firmware is refused;
the same version may be installed again. The version inside the signed image is
compared, so it can't be faked. The web UI only offers releases newer than the
installed one. Going back to an older release takes a USB flash.

### What an update check sends

The update server counts the checks and downloads, to show which versions, boards and PSU models are in use and whether a
release causes trouble. A check looks like this:

`https://riden.znik.uk/v1/manifest?from=2.8.0&board=xiao-c6&model=RD6030&psu=1.47&why=timer&signal=good&mem=ok&ha=yes`

| Sent | Meaning |
|---|---|
| `from`, `board` | Firmware version of the dongle, and the board it is built for |
| `model`, `psu` | Model and firmware version of the PSU, or `unknown` |
| `why` | Reason for the check: `start` of the dongle, `timer`, `button` or `retry` |
| `signal`, `mem` | WiFi signal (`good`, `fair`, `poor`) and lowest free memory (`ok`, `low`, `critical`) |
| `ha` | Whether Home Assistant is paired: `yes` or `no` |
| `reset` | Once after a start, its cause: `normal`, `crash`, `watchdog` or `power` |
| `update` | Once after an installation: `ok` or `failed` |

A download of an update sends the version, the board and the PSU model. **Never sent:** serial number, MAC address, name of
the dongle, your network, readings or settings of the PSU, or any ID.

Only daily totals are stored, no single requests and no IP addresses. The server runs at Cloudflare, which sees your IP
address while it answers, as GitHub does when the dongle asks there. Against false counts, it counts at most 5 requests a minute
from one address. For that, it keeps the address in memory for a minute; it is never stored. Its program is in
[`cloudflare/`](../cloudflare/README.md). With automatic checks off, nothing of this is sent.

### Install from a file

1. Download the `.ota.bin` file for your board from the
   [releases](https://github.com/petzah/esp32s3-riden/releases), for example
   `riden-dongle-vX.Y.Z-supermini-s3.ota.bin`. The `-factory.bin` files are for USB flashing and are refused.
2. On the web page: **Dongle → Firmware → Install from file…**, choose the file and confirm.
3. Keep the page open. It shows the progress, and reloads when the dongle has restarted.

The page reads the version, chip and board from the file first. It refuses a file for another chip and
warns about one for another board: with the wrong pins the dongle may not reach the PSU. (Changing to
your board's own firmware is a good use of it, for example on an ESP32-S3-MINI board that still runs the
Super Mini S3 firmware.) Nothing changes if the file is refused or the connection breaks off: the dongle
keeps running its firmware.

Until the dongle has restarted, its web page, API and MCP server don't answer other requests; the PSU's
output stays as it is. The upload isn't available in setup mode.

Without the page:

```bash
curl -u admin:yourpassword -H "Content-Type: application/octet-stream" --data-binary @riden-dongle-vX.Y.Z-supermini-s3.ota.bin \
  http://<dongle>/api/firmware/upload
```

## Factory reset

Two ways to start from scratch:

- **On the web page:** **Debug → Factory reset**. It isn't available in setup mode, because
  that hotspot's password is public.
- **Without the page:** switch the PSU off and on **5 times in a row**, each time within 10 s
  of the dongle starting.

Both erase everything stored on the dongle: the WiFi network, the Home Assistant key, your
password and all dongle settings (address, baud rate, poll interval, HA Reporting,
Released Check, Status LED, HTTPS certificates and Allow HTTP). The PSU's own settings and presets stay, and so does the firmware version. The
button doesn't change the PSU's output.

The dongle then starts like a new one: it leaves your network and opens the hotspot "Riden PSU
Setup xxxxxx" with the password `ridenpsu` (see [First start](#first-start)).

**Home Assistant** still has the old key and asks for an encryption key, which you can't know. Leave that
empty. First set the dongle's new password; within 10 minutes of that, go to **Settings → Devices & services →
ESPHome**, open the dongle's menu (⋮) and choose **Reload**. The prompt then says that encryption was removed:
confirm it. Home Assistant sets a new key at once, and the device keeps its entities. If you were too late, allow
pairing on the Dongle tab and reload again.
