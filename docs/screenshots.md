# Screenshots

[README](../README.md) · [Hardware](hardware.md) · [Setup](setup.md) · [Updates](updates.md) · [Using it](usage.md) · [Configuration](configuration.md) · [REST API and MCP](api.md) · [Development](development.md)

The web interface (v2.8.0) of a dongle in a real RD6024, which supplies a small load at 56 V and is polled every 250 ms. The charts
show the last 5 minutes from the dongle's own history. The PSU's serial number, WiFi network, IP and MAC addresses, the dongle's name and
its certificate's fingerprint are masked, also in the debug log. What each tab does: [Web interface](usage.md#web-interface).

## Control

![Control tab: live readouts, setpoints, measurements, and voltage/current, power, input voltage, energy, charge and temperature charts](screenshots/control.png)

On a phone, in dark mode:

<img src="screenshots/phone-dark.png" alt="Control tab on a phone in dark mode" width="300">

## Presets

![Presets tab: the manual setting M0 and stored presets M1–M9, with save and recall](screenshots/presets.png)

## Settings

![Settings tab: the PSU menu options](screenshots/settings.png)

## Dongle

![Dongle tab: PSU link, status with MAC address and memory, WiFi, password, firmware update with the switch for automatic checks and install from file, Home Assistant reporting, released check, status LED, secure connection (HTTPS) and dongle hardware](screenshots/dongle.png)

## Debug

![Debug tab: the dongle's live log, with Pause, Clear, Reboot dongle and Factory reset](screenshots/debug.png)
