# Dongle PCBs

Boards that replace the Riden RD60xx WiFi dongle and run the firmware in this repository.

| Board | Folder | For | Size | Assembled by JLCPCB | Hand-soldered |
|---|---|---|---|---|---|
| ESP32-S3-MINI-1U | [`s3mini/`](s3mini/) | all on one board: module for an external antenna, USB-C, BOOT/RESET, status LED, temperature sensor | 40 × 17 mm | 19 parts, all on top | the edge header |
| Super Mini carrier | [`supermini/`](supermini/) | the cheapest option | 34.8 × 18.5 mm | F1 (PTC fuse), or hand-solder it | the edge header and the Super Mini |
| XIAO carrier | [`xiao/`](xiao/) | a Seeed XIAO ESP32-S3, -C6 or -C5 instead of the Super Mini, with a temperature sensor and a STEMMA QT / Qwiic socket; not made yet | 35.9 × 18.3 mm | 7 parts, all on top | D1 (status LED), the edge header and the XIAO |

All are 2 layers, **1.6 mm thick** (the edge header straddles the board), with a ground pour on
both sides.

## The dongle connector

A 2×4, 2.54 mm male header **straddles the board edge**, at the left end of the bottom edge as on
the original dongle. One row of 4 pads is on each side. Seen from the component side, with the
header at the bottom:

| | Pin 1/2 | Pin 3/4 | Pin 5/6 | Pin 7/8 |
|---|---|---|---|---|
| Top row (component side) | NC | 3V3 (not connected) | EN (not used; optional on the Super Mini carrier, see [JP1](supermini/README.md)) | **GND** |
| Bottom row (beneath) | NC | **RX** (PSU → dongle) | **TX** (dongle → PSU) | **5V** |

- Each bottom pin sits directly beneath the top pin of the same column (5V under GND).
- RX/TX are named as on the original module, as the dongle sees them. RX goes to the ESP32's RXD (GPIO44) and TX to its
  TXD (GPIO43).
- The pinout comes from the [improwis RD6024 notes](https://www.improwis.com/projects/hw_RD6024powersupply/)
  and matches the silkscreen of the new-style dongle. It was confirmed on the RD6030 used for
  this project.
- The component side must face the same way as the original dongle's.

Use a standard straight 2×4 male header (0.64 mm square pins): its rows are 2.54 mm apart,
which leaves 1.9 mm between them, enough for the 1.6 mm board. Push the board between the two
rows, flush with the edge, and solder both sides.

## The boards

### ESP32-S3-MINI-1U board

![ESP32-S3-MINI-1U board, top](s3mini/render/s3mini-3d-top.png)

Everything on one board, for an external antenna. Not made yet. [Details and ordering](s3mini/README.md)

### Super Mini carrier

![Super Mini carrier, top](supermini/render/riden-dongle-supermini-3d-top.png)

Version 1.1 is made and works; the bare board (no parts fitted, UK only) is
[for sale on Lectronz](https://lectronz.com/products/esp32-s3-super-mini-carrier-for-riden-rd60xx-psus). The files here are version 1.2, not made yet.
[Details and ordering](supermini/README.md)

### XIAO carrier

![XIAO carrier, top](xiao/render/riden-dongle-xiao-3d-top.png)

With a temperature sensor and an I2C socket. Not made yet. [Details and ordering](xiao/README.md)

> **Never plug in USB while a dongle is in the PSU:** USB and the PSU could feed each other. Flash the first time with the
> board out of the PSU; after that it updates over WiFi.

## Ordering from JLCPCB

The `fab/` folder of each board has the files below. What to choose and to check for each
board is on its own page (**Ordering**).

| File | Use |
|---|---|
| `gerbers.zip` | PCB order: 2 layers, **1.6 mm**, any colour, HASL lead-free or ENIG |
| `BOM-JLCPCB.csv` | PCB Assembly, top side: the bill of materials (LCSC part numbers) |
| `CPL-JLCPCB.csv` | PCB Assembly: the placement file |
| `*.pdf` | schematic |

## Tools

KiCad 10 in Docker, and the scripts that place, route and check the boards: [Tools](tools/README.md).
