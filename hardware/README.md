# Dongle PCBs

Boards that replace the Riden RD60xx WiFi dongle and run the firmware in this repository.

| Board | Folder | For | Size | Assembled by JLCPCB | Hand-soldered |
|---|---|---|---|---|---|
| ESP32-S3-MINI-1U | [`s3mini/`](s3mini/) | all on one board: module for an external antenna, USB-C, BOOT/RESET, status LED, temperature sensor | 40 × 17 mm | 19 parts, all on top | the edge header |
| Super Mini carrier | [`supermini/`](supermini/) | the cheapest option | 34.8 × 18.5 mm | F1 (PTC fuse), or hand-solder it | the edge header and the Super Mini |
| XIAO carrier | [`xiao/`](xiao/) | a Seeed XIAO ESP32-S3 instead of the Super Mini, with a temperature sensor and a STEMMA QT / Qwiic socket; not made yet | 35.9 × 18.3 mm | 7 parts, all on top | D1 (status LED), the edge header and the XIAO |

All are 2 layers, **1.6 mm thick** (the edge header straddles the board), with a ground pour on
both sides.

![ESP32-S3-MINI-1U board, top](s3mini/render/s3mini-3d-top.png)
![Super Mini carrier, top](supermini/render/riden-dongle-supermini-3d-top.png)
![Super Mini carrier, bottom](supermini/render/riden-dongle-supermini-3d-bottom.png)

## The dongle connector

A 2×4, 2.54 mm male header **straddles the board edge**, at the left end of the bottom edge as on
the original dongle. One row of 4 pads is on each side. Seen from the component side, with the
header at the bottom:

| | Pin 1/2 | Pin 3/4 | Pin 5/6 | Pin 7/8 |
|---|---|---|---|---|
| Top row (component side) | NC | 3V3 (not connected) | EN (not used; optional on the carrier, see JP1) | **GND** |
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

## ESP32-S3-MINI-1U board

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
  pull-ups. Shown as **Dongle Temperature** ([Using it](../docs/usage.md)).

**First flash** (out of the PSU): plug in USB-C, hold **B**, tap **R**, release B, then flash the
factory image with ESPHome Web or esptool. After that it updates itself.

**Checks:** JLCPCB's limits are met (`tools/jlc_check.py`) and DRC has no errors and no open
connections. The remaining DRC warnings (footprints, silkscreen) and the ERC messages about pin
types come from the EasyEDA import.

## Super Mini carrier

This is a prototype/dev board for specialist/hobbyist use: you solder it and check your work; see the
[disclaimer](../README.md#disclaimer).

| Version | Status | Changes |
|---|---|---|
| 1.2 (the files here) | not made yet | F1 is a 1206 fuse (750 mA hold), easier to solder by hand; prototype notice on the back; JP1 1 mm further left |
| [1.1](https://github.com/petzah/esp32s3-riden/tree/751e04d/hardware) | made by JLCPCB, works with an ESP32-S3 Super Mini | F1 is an 0805 fuse (500 mA hold) |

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

## XIAO carrier

Version 1.2, not made yet. Changed from 1.1: no PTC fuse and no EN jumper; 5 V diode, temperature sensor and I2C
socket added.

![XIAO carrier, top](xiao/render/riden-dongle-xiao-3d-top.png)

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
  built-in antenna. On a C6, connect an antenna to the U.FL socket and set `rf_antenna_external` in `riden-xiao-c6.yaml`
  to `ALWAYS_ON`: the ready-made firmware uses the built-in one.

## Ordering from JLCPCB

The `fab/` folder of each board has the files below. On the Super Mini carrier JLCPCB only places
F1 (or order the bare PCB and hand-solder the 1206).

| File | Use |
|---|---|
| `gerbers.zip` | PCB order: 2 layers, **1.6 mm**, any colour, HASL lead-free or ENIG |
| `BOM-JLCPCB.csv` | PCB Assembly, top side: the bill of materials (LCSC part numbers) |
| `CPL-JLCPCB.csv` | PCB Assembly: the placement file |
| `*.pdf` | schematic |

**S3-MINI-1U board: check in JLCPCB's placement preview before you pay** that USB1 (USB-C, opening
over the board edge) and LED1 (pin 1) are turned the right way.

**Super Mini carrier order:**
- PCB: 2 layers, 34.76 × 18.5 mm, **1.6 mm**, HASL lead-free or ENIG, vias tented (the default).
  No castellations, gold fingers or NPTH holes. The edge header's pads end 0.55 mm from the edge.
- Assembly (optional): **Economic PCBA**, top side, 1 part. It takes boards from 10 × 10 mm without
  edge rails; Standard PCBA would need 70 × 70 mm (rails added at extra cost). F1 = C315894
  (Littelfuse 1206L075SLYR). JLCPCB charges a loading fee for parts outside its basic range;
  hand-soldering the 1206 instead saves the assembly costs on a small order.
- Silkscreen meets JLCPCB's minimum (text ≥ 1.0 mm high, strokes ≥ 0.15 mm).
- Hand-solder J1 (2×4 edge-straddle header), U1 (the Super Mini) and, only if you use it,
  bridge JP1.

**XIAO carrier order:**
- PCB: 2 layers, 35.9 × 18.28 mm, **1.6 mm**, HASL lead-free or ENIG, vias tented (the default).
- Assembly: **Economic PCBA**, top side, 7 parts: C1, C2, D2, J2, R1, R2 and U2. J2 and U2 are outside JLCPCB's basic
  range (it has no basic connector or temperature sensor), so each adds a loading fee. D1 isn't in the files; if JLCPCB reports it as missing, continue without it.
- **Check in the placement preview before you pay:** J2 opens towards the top edge, U2's pin 1 is at the bottom left
  and D2's cathode (the bar) is towards the top edge.
- Hand-solder in this order: D1 on a hot plate (the dark bar on its underside towards the right edge), then U1 (the XIAO,
  already flashed) and J1 (2×4 edge-straddle header).

## Tools

The boards were made with KiCad 10.0.8 in Docker and the
[mcp-server-kicad](https://github.com/ProductOfAmerica/mcp-server-kicad) MCP server.

| File | What it does |
|---|---|
| `tools/Dockerfile` | the image: `kicad/kicad:10.0.8-full` plus mcp-server-kicad 0.21.1 and Java 25 (for Freerouting, the MCP server's autorouter) |
| `tools/mcpc.py` | a minimal MCP client (`tools`, `schema`, `call`, `batch`) |
| `s3mini/make_fab.py` | the S3-MINI-1U board's `gerbers.zip`, BOM and placement file, after exporting the Gerbers to `s3mini/fab/gerbers` |
| `supermini/layout.py`, `route_uart.py`, `route_5v.py`, `route_en.py`, `back_text.py`, `silk_lines.py` | the Super Mini carrier's placement (MCP operations), its hand-routed tracks, the texts on the back and the line width on the front (pcbnew) |
| `xiao/build_schematic.py`, `xiao/build_nets.py` | the XIAO carrier's schematic (MCP operations) |
| `xiao/build_board.sh` | rebuilds the XIAO carrier from its schematic, with the scripts beside it |
| `tools/jlc_check.py`, `tools/jlcpcb.kicad_dru` | check a board against JLCPCB's limits |
| `tools/finish_board.py` | after routing (pcbnew): mirrors back-side text, removes off-board silkscreen, widens power neck-downs where clearance allows, adds GND stitching vias, refills |
| `tools/stitch_islands.py` | gives ground-pour islands their own via |
| `tools/place_refs.py`, `tools/set_title_block.py` | place the part names on the silkscreen; fill in the board's title block |
| `tools/make_jlcpcb.py` | turns the Super Mini and XIAO carriers' KiCad exports into `gerbers.zip`, `BOM-JLCPCB.csv` and `CPL-JLCPCB.csv`. For the XIAO carrier: `tools/make_jlcpcb.py xiao --skip D1 --turn U2=270` |
| `lib/riden_dongle.pretty` | the edge-straddle header, Super Mini and XIAO footprints |

Container used here:

```bash
docker build -t kicad-mcp:10.0.8 tools/
docker run -d --name kicad-mcp --user $(id -u):$(id -g) -e HOME=/home/mcp \
  -v $HOME/kicad-mcp/home:/home/mcp -v $PWD:/work kicad-mcp:10.0.8 sleep infinity
claude mcp add kicad -- docker exec -i -w /work kicad-mcp mcp-server-kicad
```

KiCad needs its global library tables once: copy `/usr/share/kicad/template/{sym,fp}-lib-table`
to `~/.config/kicad/10.0/` inside the container.
