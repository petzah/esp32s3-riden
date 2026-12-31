# Updates

[README](../README.md) · [Hardware](hardware.md) · [Setup](setup.md) · [Updates](updates.md) · [Using it](usage.md) · [Configuration](configuration.md) · [REST API and MCP](api.md) · [Development](development.md)

How the dongle finds and installs updates, what it sends for that, and updating from a file.

## Looking for updates

The dongle looks for a new release every 6 hours, and after a failed check again 5 minutes, 15 minutes and
an hour later. It asks the project's update server, `riden.znik.uk`, which passes on the latest GitHub release. If that
server doesn't answer, the first repeat goes to GitHub directly. For this the dongle needs internet access (DNS, and HTTPS to
riden.znik.uk, or to github.com and its download servers). If it has none, the Dongle tab says "Couldn't look for a new
release" and Home Assistant shows **Update Check** as *Problem*: new releases are not offered then, but you can still
install them [from a file](#install-from-a-file).

You can turn this off: **Dongle → Firmware → Look for updates automatically**. The dongle then never looks by itself.
**Check now** still works, and asks GitHub directly.

## Installing an update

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

## What an update check sends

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

## Install from a file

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
output stays as it is. The page's upload isn't available in
[setup mode](setup.md#hotspot).

Without the page:

```bash
curl -u admin:yourpassword -H "Content-Type: application/octet-stream" --data-binary @riden-dongle-vX.Y.Z-supermini-s3.ota.bin \
  http://<dongle>/api/firmware/upload
```
