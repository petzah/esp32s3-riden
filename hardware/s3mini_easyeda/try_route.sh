#!/bin/sh
# In the container: autoroute s3mini.kicad_pcb into s3mini_routed.kicad_pcb and report. $1 = passes
ulimit -c 0; cd /tmp; B=/work/s3mini_easyeda/s3mini
cp $B.kicad_pro ${B}_routed.kicad_pro
timeout 110 python3 /work/tools/autoroute.py $B.kicad_pcb ${B}_routed.kicad_pcb ${1:-40} 2>&1 | grep -v Debug
kicad-cli pcb drc --refill-zones --format json --severity-all -o /tmp/d.json ${B}_routed.kicad_pcb 2>&1 | tail -1
python3 - <<P
import json,collections
j=json.load(open("/tmp/d.json")); print(collections.Counter((v["severity"],v["type"]) for v in j["violations"]))
R=lambda i:(i["description"][:60],round(i["pos"]["x"]-130,2),round(i["pos"]["y"]-93,2))
for v in j["violations"]:
    if v["type"] in("clearance","shorting_items","tracks_crossing","copper_edge_clearance","hole_clearance","starved_thermal","courtyards_overlap","invalid_outline"): print(v["type"],v["description"][-60:],[R(i) for i in v["items"]])
for u in j["unconnected_items"]: print("OPEN",[R(i) for i in u["items"]])
P
