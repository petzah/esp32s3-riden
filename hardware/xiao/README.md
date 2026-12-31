# XIAO carrier

[README](../../README.md) · [Dongle PCBs](../README.md) · [Hardware](../../docs/hardware.md) · [Setup](../../docs/setup.md)

For a Seeed XIAO ESP32-S3, ESP32-C6 or ESP32-C5: the carrier uses the same pins (D4 to D7 and D10) of all three.

![XIAO carrier, top](render/riden-dongle-xiao-3d-top.png)
![XIAO carrier, bottom](render/riden-dongle-xiao-3d-bottom.png)

Version 1.2, not made yet. Changed from 1.1: no PTC fuse and no EN jumper; 5 V diode, temperature sensor and I2C
socket added.

- **I2C** on the XIAO's D4 (SDA) and D5 (SCL), its default I2C pins, with 10 kΩ pull-ups (R1, R2) to 3.3 V. The
  firmware reads U2; for anything on J2, add it to your own build.
- **J2, STEMMA QT / Qwiic socket** (JST SM04B-SRSS-TB, 1.0 mm), with the cable leaving at the top edge. Pin order as on
  Adafruit's boards: 1 GND, 2 3.3 V, 3 SDA, 4 SCL. The 3.3 V comes from the XIAO's regulator.
- **U2, TMP1075DGKR** (LCSC C2864807) at address 0x48: a sensor on J2 needs another address. It sits next to the XIAO, so
  it reads the temperature of the dongle, not of the room.
- **Status LED:** D1, a WS2812B-2020-V6 on D10, in the top right corner. There is no ground area under it, so that it
  heats up quickly on a hot plate. C2 (47 µF, C16780, as on the S3-MINI board) buffers its 3.3 V. JLCPCB places this
  LED (C52917434) only with the dearer Standard assembly, so it is left out of the order files. Adafruit 4684, a pack
  of ten WS2812B-2020, fits the same pads, but its datasheet asks for at least 3.7 V: at 3.3 V its blue may be dim.
  The V6 is specified from 3.3 V.
- **D2, Schottky diode** (B5819W, C8598) between the PSU's 5 V and the XIAO's 5V pin, as Seeed asks for: USB can't feed
  the PSU's 5 V rail. It drops up to about 0.5 V.
- **No fuse:** a short on the dongle loads the PSU's 5 V rail.
- **USB cable:** the XIAO's USB-C faces J2 and the header; apart from these two and D2 at the top edge, the strip in front of it is free. J2's
  housing (3 mm high) begins about 4 mm above the middle of the socket, so a plug wider than about 8 mm can touch it:
  flash the XIAO before you solder it on. **Never plug in USB while the carrier is in the PSU:** the 5V pin is the
  XIAO's USB VBUS, so the PSU could still feed your computer's USB port through D2.
- **External antenna only:** the ground area covers the whole board, also under the end where a XIAO ESP32-C6 has its
  built-in antenna. On a C6, connect an antenna to the U.FL socket and set `rf_antenna_external` in [`riden-xiao-c6.yaml`](../../riden-xiao-c6.yaml)
  to `ALWAYS_ON`: the ready-made firmware uses the built-in one.

## Ordering

Files and general settings: [Ordering from JLCPCB](../README.md#ordering-from-jlcpcb).

- PCB: 2 layers, 35.9 × 18.28 mm, **1.6 mm**, HASL lead-free or ENIG, vias tented (the default).
- Assembly: **Economic PCBA**, top side, 7 parts: C1, C2, D2, J2, R1, R2 and U2. J2 and U2 are outside JLCPCB's basic
  range (it has no basic connector or temperature sensor), so each adds a loading fee. D1 isn't in the files; if JLCPCB reports it as missing, continue without it.
- **Check in the placement preview before you pay:** J2 opens towards the top edge, U2's pin 1 is at the bottom left
  and D2's cathode (the bar) is towards the top edge.
- Hand-solder in this order: D1 on a hot plate (the dark bar on its underside towards the right edge), then U1 (the XIAO,
  already flashed) and J1 (2×4 edge-straddle header).
