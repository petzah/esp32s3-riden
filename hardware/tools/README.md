# Tools for the dongle PCBs

[README](../../README.md) · [Dongle PCBs](../README.md) · [Hardware](../../docs/hardware.md) · [Setup](../../docs/setup.md)

The boards were made with KiCad 10.0.8 in Docker and the
[mcp-server-kicad](https://github.com/ProductOfAmerica/mcp-server-kicad) MCP server.

Paths are relative to `hardware/`.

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

## Container

```bash
cd hardware
docker build -t kicad-mcp:10.0.8 tools/
docker run -d --name kicad-mcp --user $(id -u):$(id -g) -e HOME=/home/mcp \
  -v $HOME/kicad-mcp/home:/home/mcp -v $PWD:/work kicad-mcp:10.0.8 sleep infinity
claude mcp add kicad -- docker exec -i -w /work kicad-mcp mcp-server-kicad
```

KiCad needs its global library tables once: copy `/usr/share/kicad/template/{sym,fp}-lib-table`
to `~/.config/kicad/10.0/` inside the container.
