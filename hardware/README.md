# Dongle PCBs

Two boards that replace the Riden RD60xx WiFi dongle. Both run the firmware in this
repository unchanged: UART on GPIO43/44, status LED on GPIO48.

| Board | Folder | For | Assembled by JLCPCB | Hand-soldered |
|---|---|---|---|---|
| ESP32-S3-MINI-1 | [`s3mini/`](s3mini/) | the product: certified module, USB-C, BOOT/RESET, status LED | 19 parts (module, LDO, USB-C, buttons, LED, passives) | the edge header |
| Super Mini carrier | [`supermini/`](supermini/) | the cheapest option, 34.8 × 18.5 mm | F1 (PTC fuse), or hand-solder it | the edge header and the Super Mini |

The S3-MINI board is 44 × 26 mm and the carrier 34.8 × 18.5 mm. Both are 2 layers, **1.6 mm thick** (the edge header straddles the board), with
a ground pour on both sides. DRC (with schematic parity) is clean on both. The S3-MINI board has
two warnings because its module and USB-C footprints differ from the library: the silkscreen that
hung off the board edge was removed.

![ESP32-S3-MINI-1 board, top](s3mini/render/riden-dongle-s3mini-3d-top.png)
![Super Mini carrier, top](supermini/render/riden-dongle-supermini-3d-top.png)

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

## ESP32-S3-MINI-1 board

**Power.** Two 5 V sources each feed the 600 mA AP2112K-3.3 regulator through a B5819W
Schottky diode:
- the PSU's 5 V;
- USB-C VBUS.

With the diodes, USB power never reaches the PSU and the PSU's 5 V never reaches the USB host.
That makes it safe to leave the PSU switched on while flashing over USB.

**Other parts.**
- **USB-C:** native USB of the ESP32-S3 (USB-Serial/JTAG), with 5.1 kΩ on CC1/CC2.
- **EN:** a 10 kΩ / 1 µF RC.
- **Buttons:** RESET (EN) and BOOT (IO0).
- **UART:** TXD0/RXD0 go to the header through 100 Ω.
- **Status LED:** a WS2812B-2020 on GPIO48.

**Module.**
- The module's antenna overhangs the top edge by about 4.3 mm. That's the edge farthest from
  the PSU, as Espressif recommends for the PCB antenna: no copper under or around it.
- The same footprint takes the **ESP32-S3-MINI-1U** (U.FL for an external antenna, LCSC
  C2980299). Change U1's LCSC number in the BOM to order that one.

**First flash:** plug in USB-C, hold **BOOT**, tap **RESET**, release BOOT, then flash
`riden-dongle-vX.Y.Z-factory.bin` with ESPHome Web or esptool. After that it updates itself.

## Super Mini carrier

- The ESP32-S3 Super Mini (18 × 23.5 mm, 2 × 9 pins, rows 15.24 mm apart) sits on two 1×9 pin
  headers. It can also be soldered flat by its castellations: keep its bottom pads clear.
- The Super Mini lies along the header edge, its long side on the bottom (header) edge.
  **USB-C points toward the header and the antenna is at the far end**, away from the header. The
  area under the antenna has no copper.
- The board is the module's footprint plus the strip with the header, with 0.25 mm margins:
  34.8 × 18.5 mm.
- The header's 5V, GND, TX and RX go straight to the Super Mini's 5V, GND, TX (GPIO43) and RX
  (GPIO44). The space next to the Super Mini's USB-C end stays free for the cable.
- **F1, resettable PTC fuse (0805)** in the 5 V line, next to the Super Mini's 5V pad: Brightking
  SMD0805B050TF (LCSC C269104), 500 mA hold, 1 A trip, 100 ms, 6 V. Second source: Littelfuse
  0805L050WR (C207022). It protects the PSU's 5 V rail from a short on the dongle. A copper
  keep-out (4 × 2.5 mm, both layers) keeps the ground pours away from it: a PTC trips on its own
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

Each board's `fab/` folder has the files below. On the Super Mini carrier JLCPCB only places
F1 (or order the bare PCB and hand-solder the 0805).

| File | Use |
|---|---|
| `gerbers.zip` | PCB order: 2 layers, **1.6 mm**, any colour, HASL lead-free or ENIG |
| `BOM-JLCPCB.csv` | PCB Assembly, top side: the bill of materials (LCSC part numbers) |
| `CPL-JLCPCB.csv` | PCB Assembly: the placement file |
| `riden-dongle-*.pdf` | schematic |

Every LCSC number was checked against LCSC/JLCPCB; all parts were in stock on 2026-12-10.

**Check in JLCPCB's placement preview before you pay:**
- **Rotations.** KiCad and JLCPCB disagree on some footprints' zero angle. Watch U2 (SOT-23-5),
  J2 (USB-C), D1/D2 (diode polarity bar), D3 (LED pin 1) and U1 (module).
- **The LED.** The WS2812B-2020 (C965555) was out of stock, so the BOM uses the
  **WS2812B-2020-V6 (C52917434)**. Compare its pin order with the footprint (1 DOUT, 2 GND,
  3 DIN, 4 VDD) in its data sheet.
- **The module's position.** U1's KiCad origin is 0.25 mm from the module's centre; the preview
  shows whether it needs a nudge.

**Super Mini carrier order (checked 2026-12-10):**
- PCB: 2 layers, 34.76 × 18.5 mm, **1.6 mm**, HASL lead-free or ENIG, vias tented (the default).
  No castellations, gold fingers or NPTH holes. The edge header's pads end 0.55 mm from the edge.
- Assembly (optional): **Economic PCBA**, top side, 1 part. It takes boards from 10 × 10 mm without
  edge rails; Standard PCBA would need 70 × 70 mm (rails added at extra cost). F1 = C269104
  (Brightking SMD0805B050TF: 0.5 A hold, 1 A trip, 100 ms, 6 V), an extended part with a loading
  fee; hand-soldering the 0805 instead saves the assembly costs on a small order.
- Silkscreen meets JLCPCB's minimum (text ≥ 1.0 mm high, strokes ≥ 0.15 mm).
- Hand-solder J1 (2×4 edge-straddle header), U1 (the Super Mini) and, only if you use it,
  bridge JP1.

Not on the boards (possible additions): ESD protection on USB D+/D−; a fuse on the S3-MINI board
(the Super Mini carrier has F1).

## Tools

The boards were made with KiCad 10.0.8 in Docker and the
[mcp-server-kicad](https://github.com/ProductOfAmerica/mcp-server-kicad) MCP server.

| File | What it does |
|---|---|
| `tools/Dockerfile` | the image: `kicad/kicad:10.0.8-full` plus mcp-server-kicad 0.21.1 and Java 25 (for Freerouting) |
| `tools/mcpc.py` | a minimal MCP client (`tools`, `schema`, `call`, `batch`) |
| `s3mini/build_schematic.py`, `build_nets.py`, `layout.py` | MCP operations that build the S3-MINI board's schematic and placement |
| `supermini/layout.py`, `supermini/route_uart.py` | the carrier's placement (MCP operations) and its hand-routed UART (pcbnew) |
| `tools/finish_board.py` | after autorouting (pcbnew): mirrors back-side text, removes off-board silkscreen, widens power neck-downs where clearance allows, adds GND stitching vias, refills |
| `tools/stitch_islands.py`, `tools/stitch_pad.py` | give ground-pour islands, or a single GND pad, their own via |
| `tools/make_jlcpcb.py` | turns the KiCad exports into `gerbers.zip`, `BOM-JLCPCB.csv` and `CPL-JLCPCB.csv` |
| `lib/riden_dongle.pretty` | the edge-straddle header and the Super Mini footprints |

Container used here:

```bash
docker build -t kicad-mcp:10.0.8 tools/
docker run -d --name kicad-mcp --user $(id -u):$(id -g) -e HOME=/home/mcp \
  -v $HOME/kicad-mcp/home:/home/mcp -v $PWD:/work kicad-mcp:10.0.8 sleep infinity
claude mcp add kicad -- docker exec -i -w /work kicad-mcp mcp-server-kicad
```

KiCad needs its global library tables once: copy `/usr/share/kicad/template/{sym,fp}-lib-table`
to `~/.config/kicad/10.0/` inside the container.
