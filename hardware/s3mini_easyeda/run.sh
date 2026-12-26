#!/bin/sh
# In the container: place, hand-route, autoroute, report. $1 = router passes
cd /tmp; ulimit -c 0; D=/work/s3mini_easyeda; cp $D/imported.kicad_pcb $D/s3mini.kicad_pcb
python3 $D/layout.py >/tmp/layout.txt 2>&1 || { echo 'LAYOUT FAILED'; tail -5 /tmp/layout.txt; exit 1; }
 python3 $D/check_place.py 2>&1 | grep overlap
python3 $D/route_manual.py 2>&1 | grep -v Debug; sh $D/try_route.sh ${1:-40} | grep -vE "copper_edge|courtyards"
