# Super Mini carrier

A small board that turns an ESP32-S3 Super Mini into a plug-in WiFi dongle for the Riden RD60xx: solder the
Super Mini and the edge header onto it, and flash this repository's firmware. 34.8 × 18.5 mm, 2 layers,
**1.6 mm thick** (the edge header straddles the board), KiCad 10.

This is a prototype/dev board for specialist/hobbyist use: you solder it and check your work; see the
[disclaimer](../README.md#disclaimer).

| Version | Status | Changes |
|---|---|---|
| 1.2 (the files here) | not made yet | F1 is a 1206 fuse (750 mA hold), easier to solder by hand; notice and default WiFi password on the back; JP1 1 mm further left |
| [1.1](https://github.com/petzah/esp32s3-riden/tree/751e04d/hardware) | made by JLCPCB, works with an ESP32-S3 Super Mini | F1 is an 0805 fuse (500 mA hold) |

![Super Mini carrier, top](supermini/render/riden-dongle-supermini-3d-top.png)
![Super Mini carrier, bottom](supermini/render/riden-dongle-supermini-3d-bottom.png)

## The dongle connector

A 2×4, 2.54 mm male header **straddles the board edge**, at the left end of the bottom edge as on
the original dongle. One row of 4 pads is on each side. Seen from the component side, with the
header at the bottom:

| | Pin 1/2 | Pin 3/4 | Pin 5/6 | Pin 7/8 |
|---|---|---|---|---|
| Top row (component side) | NC | 3V3 (not connected) | EN (not used, see JP1) | **GND** |
| Bottom row (beneath) | NC | **RX** (PSU → dongle) | **TX** (dongle → PSU) | **5V** |

- Each bottom pin sits directly beneath the top pin of the same column (5V under GND).
- RX/TX are named as on the original module. RX goes to the ESP32's RXD (GPIO44) and TX to its
  TXD (GPIO43).
- The pinout comes from the [improwis RD6024 notes](https://www.improwis.com/projects/hw_RD6024powersupply/)
  and matches the silkscreen of the new-style dongle. It was confirmed on the RD6030 used for
  this project.
- The component side must face the same way as the original dongle's.

Use a standard straight 2×4 male header (0.64 mm square pins): its rows are 2.54 mm apart,
which leaves 1.9 mm between them, enough for the 1.6 mm board. Push the board between the two
rows, flush with the edge, and solder both sides.

## The board

- The ESP32-S3 Super Mini (18 × 23.5 mm, 2 × 9 pins, rows 15.24 mm apart) sits on two 1×9 pin
  headers. It can also be soldered flat by its castellations: keep its bottom pads clear.
- The Super Mini lies along the header edge, its long side on the bottom (header) edge.
  **USB-C points toward the header and the antenna is at the far end**, away from the header. The
  area under the antenna has no copper.
- The board is the module's footprint plus the strip with the header, with 0.25 mm margins:
  34.8 × 18.5 mm.
- The header's 5V (through the fuse F1), GND, TX and RX go to the Super Mini's 5V, GND, TX (GPIO43)
  and RX (GPIO44). The space next to the Super Mini's USB-C end stays free for the cable.
- **F1, resettable PTC fuse (1206)** in the 5 V line, next to the Super Mini's 5V pad: Littelfuse
  1206L075SLYR (LCSC C315894), 750 mA hold, 1.5 A trip, 300 ms, 6 V. It protects the PSU's 5 V rail from a short on the dongle. A copper
  keep-out (4.8 × 2.5 mm, both layers) keeps the ground pours away from it: a PTC trips on its own
  heat, and copper nearby would make it trip later and less predictably.
- **JP1 (EN-IO1), open by default,** next to F1 at the top-left: a solder jumper from the header's EN pin to the Super
  Mini's GPIO1 (an analog input as well), to experiment with what the PSU does on EN. The
  firmware doesn't use it. Measure EN with the PSU on before you bridge JP1: it must not be
  above 3.3 V. People who connected EN to a reflashed dongle's enable pin lost communication
  with the PSU; JP1 only lets GPIO1 read it.
- **3V3 stays unconnected.** The original dongle leaves it open, and the PSU side may be live.
  The Super Mini makes its own 3.3 V from 5V, and tying its regulator to a supply in the PSU
  would put two supplies in parallel.
- **Never plug in USB while the carrier is in the PSU.** The Super Mini's 5V pin is wired
  straight to its USB VBUS, so USB would feed the PSU's 5 V rail, and the PSU would feed the
  USB host. Flash the first time with the carrier out of the PSU; after that it updates over
  WiFi.
- Pin positions follow the common layout. Seen from the front with USB-C at the top:
  - left column: TX(43), RX(44), IO1–IO7;
  - right column: 5V, GND, 3V3, IO13–IO8.

  Clones differ between sellers, so compare your board with
  `lib/riden_dongle.pretty/ESP32-S3_SuperMini_THT.kicad_mod` before soldering.

## Ordering from JLCPCB

| File in [`supermini/fab/`](supermini/fab/) | Use |
|---|---|
| `gerbers.zip` | PCB order: 2 layers, **1.6 mm**, any colour, HASL lead-free or ENIG |
| `BOM-JLCPCB.csv` | PCB assembly, top side: the bill of materials (only F1) |
| `CPL-JLCPCB.csv` | PCB assembly: the placement file |
| `riden-dongle-supermini.pdf` | schematic |

- PCB: 2 layers, 34.76 × 18.5 mm, **1.6 mm**, HASL lead-free or ENIG, vias tented (the default).
  No castellations, gold fingers or NPTH holes. The edge header's pads end 0.55 mm from the edge.
- Assembly (optional): **Economic PCBA**, top side, 1 part. It takes boards from 10 × 10 mm without
  edge rails; Standard PCBA would need 70 × 70 mm (rails added at extra cost). F1 = C315894
  (Littelfuse 1206L075SLYR). JLCPCB charges a loading fee for parts outside its basic range;
  hand-soldering the 1206 instead saves the assembly costs on a small order.
- Silkscreen meets JLCPCB's minimum (text ≥ 1.0 mm high, strokes ≥ 0.15 mm).
- Hand-solder J1 (2×4 edge-straddle header), U1 (the Super Mini) and, only if you use it,
  bridge JP1.

## Tools

Made with KiCad 10.0.8 in Docker and the
[mcp-server-kicad](https://github.com/ProductOfAmerica/mcp-server-kicad) MCP server. Not needed to order or
change the board: it opens in a normal KiCad 10.

| File | What it does |
|---|---|
| `tools/Dockerfile` | the image: `kicad/kicad:10.0.8-full` plus mcp-server-kicad and Java |
| `tools/mcpc.py` | a minimal MCP client (`tools`, `schema`, `call`, `batch`) |
| `supermini/layout.py`, `supermini/route_*.py`, `supermini/back_text.py` | the placement, the hand-routed tracks and the texts on the back |
| `tools/finish_board.py`, `tools/stitch_islands.py` | back-side texts, GND vias, zone fill |
| `tools/set_title_block.py`, `tools/make_jlcpcb.py` | title block; Gerber ZIP, BOM and placement file |
