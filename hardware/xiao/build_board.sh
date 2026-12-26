#!/bin/sh
# Rebuild the XIAO ESP32S3 carrier from its schematic: placement, hand routing, finishing.
# Run on the host from hardware/ with the kicad-mcp container up.
set -e
B=/work/xiao/riden-dongle-xiao
python3 xiao/layout.py
rm -f xiao/riden-dongle-xiao.kicad_pcb
python3 tools/mcpc.py call update_pcb_from_schematic "{\"schematic_path\":\"$B.kicad_sch\",\"pcb_path\":\"$B.kicad_pcb\"}" | grep -o '"status": "[a-z]*"'
python3 tools/mcpc.py batch xiao/layout.ops.json | grep -i -E "error|refus" || true
docker exec -w /tmp kicad-mcp sh -c 'ulimit -c 0; python3 /work/xiao/route.py'
docker exec -w /tmp -e SOLID_ZONES=1 -e REFS_SILK=1 -e SILK_MIN=0.15 kicad-mcp \
  sh -c "ulimit -c 0; python3 /work/tools/finish_board.py $B.kicad_pcb $B.kicad_pcb 3.0; python3 /work/tools/stitch_islands.py $B.kicad_pcb; python3 /work/tools/place_refs.py $B.kicad_pcb /work/xiao/ref_layout.json"
docker exec -w /tmp kicad-mcp sh -c "ulimit -c 0; python3 /work/tools/set_title_block.py $B.kicad_pcb 'Riden RD60xx dongle - Seeed XIAO ESP32S3 carrier' 1.1 2026-12-14 github.com/petzah/esp32s3-riden \
  '2 layers, 1.6 mm (edge-straddle header). Hand-solder J1 and the XIAO (on pin headers for the USB-C plug); JLCPCB may place F1 and D1' \
  'PSU 5 V through F1 (PTC 0.5 A hold) into the XIAO 5V pin (= its USB VBUS): no USB while in the PSU' \
  'D1 WS2812B status LED on GPIO9 (D10). JP1 (back, open): PSU EN to GPIO1, for experiments only'"
