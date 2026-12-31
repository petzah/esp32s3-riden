# ESP32-S3-MINI-1U board

[README](../../README.md) · [Dongle PCBs](../README.md) · [Hardware](../../docs/hardware.md) · [Setup](../../docs/setup.md)

![ESP32-S3-MINI-1U board, top](render/s3mini-3d-top.png)

Drawn in EasyEDA Pro and finished in KiCad. **The tracks were edited by hand: open the board in
KiCad to change it, there is no script that builds it.** It hasn't been made yet.

- **Power:** the PSU's 5 V and USB-C VBUS are the same net. It goes through F1 (PTC fuse,
  0805L100/12AR) to the AMS1117-3.3 regulator. **Never plug in USB while the board is in the PSU:**
  USB would feed the PSU's 5 V rail, and the PSU would feed the USB host.
- **Module:** the ESP32-S3-MINI-1U has no antenna of its own. Connect an external one to its U.FL
  socket.
- **USB-C:** native USB of the ESP32-S3 (USB-Serial/JTAG), with 5.1 kΩ on CC1/CC2.
- **Buttons:** R is RESET (EN), B is BOOT (IO0).
- **UART:** GPIO43 (TX) and GPIO44 (RX), straight to the header.
- **Status LED:** a WS2812B-2020-V6 on GPIO48.
- **Temperature sensor:** a TMP1075 (U3, address 0x48) on I2C, SDA GPIO6 and SCL GPIO7, with 10 kΩ
  pull-ups. Shown as **Dongle Temperature** ([Using it](../../docs/usage.md#entities)).

**First flash** (out of the PSU): plug in USB-C, hold **B**, tap **R**, release B, then flash the
factory image with ESPHome Web or esptool. After that it updates itself.

**Checks:** JLCPCB's limits are met ([`tools/jlc_check.py`](../tools/README.md)) and DRC has no errors and no open
connections. The remaining DRC warnings (footprints, silkscreen) and the ERC messages about pin
types come from the EasyEDA import.

## Ordering

Files and general settings: [Ordering from JLCPCB](../README.md#ordering-from-jlcpcb).

- PCB Assembly, top side: 19 parts. Only the edge header is soldered by hand.
- **Check in the placement preview before you pay** that USB1 (USB-C, opening over the board edge) and LED1 (pin 1) are turned
  the right way.
