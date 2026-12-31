# Using the dongle

[README](../README.md) · [Hardware](hardware.md) · [Setup](setup.md) · [Updates](updates.md) · [Using it](usage.md) · [Configuration](configuration.md) · [REST API and MCP](api.md) · [Development](development.md)

Home Assistant entities, the front-panel keypad, polling and reporting, and the web interface.

## Entities

| Kind | Entities |
|---|---|
| Sensors | Output voltage / current / power, input voltage, internal and probe temperature, battery voltage, charge (Ah), energy (Wh) |
| Controls | Voltage setpoint, current setpoint, OVP limit, OCP limit, backlight (0–5), output on/off, buzzer, output on power-up, boot logo, confirm preset recall, keep output on at recall, preset M0–M9 recall (M0 is the manual setting, active after the PSU is turned on), sync clock, remote control (keypad lock), HA reporting interval, released check interval |
| Status | Status (`Off`/`CV`/`CC`/`OVP`/`OCP`/`Disconnected`/`Front panel`/`Setup mode`), constant current, OVP/OCP tripped, keypad locked, battery mode, PSU connected |
| Diagnostics | Model, firmware version and serial number of the PSU; dongle board, chip and flash, WiFi signal, IP |
| Dongle | Firmware (update entity: installs new releases), Update Check (*Problem*: the dongle can't look for new releases, see [Updates](updates.md)), Restart (button), Dongle Temperature (only on boards with the sensor: ESP32-S3-MINI board, XIAO carrier v1.2) |

These are disabled in Home Assistant until you enable them (device page → the entity → settings): Probe Temperature,
Battery Voltage, Battery Mode, Output On Power-Up, Boot Logo, Confirm Preset Recall and Keep Output On At Recall.

**Dongle Board** names the board the firmware was built for, for example `ESP32-S3 Super Mini` or
`XIAO ESP32C6`. It is part of the firmware, not detected: an ESP32-S3-MINI board that runs the Super
Mini S3 firmware (as it does after an update from 2.4.5 or older) shows `ESP32-S3 Super Mini`.
**Dongle Chip** and **Dongle Flash** are read from the hardware, for example `ESP32-S3 (QFN56) v0.2`
and `4 MB XMC (embedded)`. The web UI shows more under Dongle tab → **Dongle hardware**, much like
`esptool flash-id` over USB: package, chip revision, cores, clock, crystal, features, flash size, maker, ids and
mode, and the PSRAM in the chip (which this firmware doesn't use).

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

After a failed check the dongle tries again every 5 s until the PSU answers. From the second
failure on, **Take over and Lock keypad** is greyed out.

In **setup mode** (the dongle has no password yet, or no network and runs its setup hotspot, see
[Hotspot](setup.md#hotspot)) the keypad is released too, and the PSU is checked once a
minute whatever Released Check says (every 5 s after a failed check). Status reads `Setup mode`. Remote control can't be
turned on until setup mode ends: when the network is back (it then returns to the mode from before), or once a
new dongle has a password.

## Polling speed and Home Assistant reporting

How often the dongle reads the PSU and how often Home Assistant hears about it
are separate settings:

| Setting | Where | Default | Range |
|---|---|---|---|
| Poll interval | web UI, Dongle tab → PSU link | 250 ms | 100–10000 ms |
| HA Reporting | Home Assistant select **HA Reporting**, or web UI, Dongle tab → Home Assistant | 1min | Off, 1s, 10s, 1min, 10min, 1h, 24h |

Both are stored on the dongle and survive reboots and updates. The YAML values
(`update_interval`, `ha_reporting`) are only the defaults.

A real RD6030 takes about 65–115 ms to answer a request (shown as **PSU response**
on the Dongle tab). Each poll reads the output values. The Ah/Wh counters and the
probe temperature are read about once a second, the settings and presets every 10th
poll, spread over different polls. At 250 ms that comes to about 6 requests per second
of the roughly 8 the PSU can do, so going much lower gains little. At 115200
baud a request takes only a few milliseconds on the wire, so the PSU's own response
time dominates; at 19200 baud or lower, use a poll interval of 500 ms–1 s.

HA Reporting only covers the measurements (voltages, current, power,
temperatures, Ah, Wh). Output on/off, CC, OVP/OCP, keypad lock and every setting
still reach Home Assistant at once. With **Off**, the measurements show as
unavailable in Home Assistant, while the web UI keeps updating at full speed.

## Web interface

Open `http://riden-xxxxxx.local/` (the last 6 hex digits of the dongle's MAC address,
also in the setup hotspot's name), or the dongle's IP address. The page lives in the
firmware (about 25 KB gzipped) and loads nothing from the internet. A setpoint
or preset row blinks red twice when the dongle has accepted the change. It has five tabs:

| Tab | What you can do |
|---|---|
| Control | Live V / A / W readouts, CV/CC/OVP/OCP badge, output on/off, voltage/current setpoints, OVP/OCP limits, input voltage, internal and probe temperature, Ah/Wh, keypad release, and live charts of V/A, power, input voltage, energy, charge and temperature (1 min – 24 h, kept in the browser, refreshed at the poll rate; hover or tap for the values at any moment) |
| Presets | Edit the stored presets M1–M9 (V, I, OVP, OCP) and recall them; also shows and recalls M0, the manual setting made on the PSU's keypad, which it goes back to when it is turned on. A voltage or current set over WiFi applies at once but isn't stored in M0. A preset recalled on the keypad is recognised by its voltage and current when the dongle takes over; if several presets have the same ones, none is marked as active |
| Settings | All the PSU menu options: key beep, output on at power-up, confirm preset recall, keep output on at recall, boot logo, backlight, language, plus syncing the clock |
| Dongle | WiFi network (status, change network, fixed IP address), REST API and MCP (on or off, MCP read-only and its limits), Modbus address, baud rate and poll interval (changed at runtime and stored on the dongle, so a PSU-side change doesn't need a reflash), Home Assistant reporting interval and pairing status, PSU check while released, **firmware update** (latest release, one-click install with progress, or install from a file on your computer; looking for updates automatically on or off), secure connection (certificate for HTTPS, allow HTTP), request statistics and PSU response time, model/firmware/serial, dongle hardware (board, chip, flash), MAC address, uptime, WiFi signal, memory (free, lowest since the start, largest free block), the password (login and hotspot), Home Assistant pairing, status LED (swap red and green) |
| Debug | The dongle's live log (as on its USB serial port), with Pause and Clear, and the **Reboot dongle** and **Factory reset** buttons |

Home Assistant and the web page work side by side. A setting changed in either
one shows up in the other on the next poll. Measurements reach Home Assistant at
the **HA Reporting** interval.

To script the PSU, use the [REST API v1](api.md) rather than the page's own API.

### Debug log, reboot and factory reset

The **Debug** tab shows the dongle's log, the same lines
ESPHome prints on its USB serial port, without a cable. The dongle keeps the last ~12 KB of
lines in RAM (never in flash; gone after a restart). The tab fetches new lines once a second
while it is open (`GET api/logs?after=<seq>`). **Pause** stops scrolling, and **Clear** empties
the view. Passwords appear as `***`. The USB port still shows the hotspot's password when the hotspot opens, so check
a log from there before you share it.

**Reboot dongle** reboots the dongle (`POST api/reboot`); the page reloads when it is
back. The PSU's output doesn't change, and after a reboot the keypad is released as after
any power-up. In setup mode the log is blocked (it shows PSU readings), but Reboot works.

**Factory reset** erases everything stored on the dongle, after a confirmation, and restarts it
(`POST api/factory-reset`). The dongle then leaves the network, so the page doesn't come back by
itself: see [Factory reset](setup.md#factory-reset).

### Chart history

The charts up to 2 hours use fine samples, from two sources:

- **The browser** saves its own samples, taken at the poll rate, in its
  localStorage. A refresh, or closing and reopening the page, keeps them. Each
  browser keeps its own copy.
- **The dongle** keeps a coarser history in RAM: one sample every 5 s (V/A/W and
  input voltage averaged over those 5 s), 2 hours deep, about 40 KB. It is
  **never written to flash** and is lost when the dongle restarts. When a page
  opens, it fetches this history (`GET /api/history`) and uses it to fill the time
  when no page was open.

The **6h, 12h and 24h** charts use aggregates instead, so a whole day takes little memory:
the dongle puts every 5 minutes together into one row with the average, the lowest and the
highest V, A, W and input voltage. The line is the average and the shaded band reaches from the
lowest to the highest reading (taken once a second), so short peaks stay visible. The dongle keeps
24 hours of them in RAM (about 14 KB), recorded with or without a page open
(`GET /api/history?aggregate=1`). The browser keeps a copy (about 30 KB), because the dongle
forgets its own when it restarts, for example after an update. A day fills up as it passes: right
after a restart there is nothing older than the browser's copy.

**Clear** empties the charts in that browser, and the dongle's older samples aren't
merged back on the next load. Nothing is recorded while the PSU is disconnected or
the keypad is released, so those times show as gaps.

The page's path, its [login](setup.md#password) and the history's length are set under `riden_web:`: see
[Configuration](configuration.md#web-interface-riden_web).
