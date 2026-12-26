#!/bin/sh
# Rebuild the board from the imported parts: place, route, finish, check. Run on the host from hardware/.
# Tracks are edited by hand in the KiCad GUI since 2026-12-26: a rebuild throws those changes away.
[ "$1" = --overwrite-manual-changes ] || { echo "stopped: this would overwrite the hand-edited board (s3mini.kicad_pcb)"; exit 1; }
docker exec -w /tmp kicad-mcp sh -c 'D=/work/s3mini_easyeda; sh $D/run.sh 12 >/tmp/run.txt; grep -q FAILED /tmp/run.txt && { cat /tmp/run.txt; exit 1; }; grep -E "OPEN|clearance|crossing|short|overlap" /tmp/run.txt | grep -v GND; sh $D/finish.sh
for s in F B; do python3 /work/tools/plot_copper.py $D/s3mini.kicad_pcb /tmp/$s.png $s 40 >/dev/null 2>&1 & done; wait'
