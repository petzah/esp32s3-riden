#!/bin/sh
# In the container: ground stitching and checks on the routed board -> s3mini.kicad_pcb
cd /tmp; ulimit -c 0; D=/work/s3mini_easyeda; B=$D/s3mini
python3 $D/stitch.py 2>&1 | grep -v Debug
python3 /work/tools/stitch_islands.py $B.kicad_pcb GND 2>&1 | grep -v Debug
python3 $D/silk.py 2>&1 | grep -vE "Debug|swig"
# the two checks don't depend on each other
python3 /work/tools/jlc_check.py $B.kicad_pcb >/tmp/jlc.txt 2>&1 &
kicad-cli pcb drc --refill-zones --schematic-parity --format json --severity-all -o /tmp/drc.json $B.kicad_pcb >/dev/null 2>&1 &
wait; grep -vE "Debug|swig|lib_foot" /tmp/jlc.txt; python3 $D/report.py
