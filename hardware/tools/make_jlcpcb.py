#!/usr/bin/env python3
"""Package a board for JLCPCB: gerbers.zip, BOM-JLCPCB.csv, CPL-JLCPCB.csv.

python3 tools/make_jlcpcb.py <project dir> [--skip D1] [--turn U2=270]
(run on the host after the KiCad exports)
Reads <dir>/fab/gerbers/*, <dir>/fab/*-pos.csv and the LCSC fields of <dir>/*.kicad_sch.
Parts without an LCSC number (hand-soldered: the edge header, a plug-in module) are left
out of the BOM and the placement file, and so are the --skip parts. --turn adds degrees to a part whose
KiCad footprint is turned differently from JLCPCB's own (EasyEDA) footprint.
"""
import argparse
import csv
import re
import zipfile
from collections import OrderedDict
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument("dir", type=Path)
ap.add_argument("--skip", nargs="*", default=[])
ap.add_argument("--turn", nargs="*", default=[])
args = ap.parse_args()
d = args.dir
turn = {ref: float(deg) for ref, deg in (t.split("=") for t in args.turn)}
fab = d / "fab"
sch = next(d.glob("*.kicad_sch")).read_text()

# Placed symbols: reference -> {Value, Footprint, LCSC}
parts = {}
for blk in re.findall(r'\(symbol\s+\(lib_id "[^"]+"\).*?\n\t\(instances', sch, re.S) or re.split(r'\n\t\(symbol\n', sch)[1:]:
    props = dict(re.findall(r'\(property "([^"]+)" "([^"]*)"', blk))
    ref = props.get("Reference", "")
    if ref and not ref.startswith("#"):
        parts[ref] = props
if unknown := (set(args.skip) | set(turn)) - set(parts):
    raise SystemExit(f"not in the schematic: {', '.join(sorted(unknown))}")
assembled = {r: p for r, p in parts.items() if p.get("LCSC") and r not in args.skip}

if not assembled:  # nothing for JLCPCB to assemble: a bare PCB order
    for f in ("BOM-JLCPCB.csv", "CPL-JLCPCB.csv"):
        (fab / f).unlink(missing_ok=True)

# BOM grouped by value + footprint + LCSC
groups = OrderedDict()
for ref in sorted(assembled, key=lambda r: (re.sub(r"\d", "", r), int(re.sub(r"\D", "", r) or 0))):
    p = assembled[ref]
    key = (p.get("Value", ""), p.get("Footprint", "").split(":")[-1], p["LCSC"])
    groups.setdefault(key, []).append(ref)
with open(fab / "BOM-JLCPCB.csv", "w", newline="") if assembled else open("/dev/null", "w") as f:
    w = csv.writer(f)
    w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
    for (val, fp, lcsc), refs in groups.items():
        w.writerow([val, ",".join(refs), fp, lcsc])

# Placement (CPL) for the assembled parts
pos = next(fab.glob("*-pos.csv"))
with open(pos) as f, (open(fab / "CPL-JLCPCB.csv", "w", newline="") if assembled else open("/dev/null", "w")) as g:
    w = csv.writer(g)
    w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
    for row in csv.DictReader(f):
        if row["Ref"] in assembled:
            w.writerow([row["Ref"], f'{float(row["PosX"]):.4f}mm', f'{float(row["PosY"]):.4f}mm',
                        "Top" if row["Side"] == "top" else "Bottom", f'{(float(row["Rot"]) + turn.get(row["Ref"], 0)) % 360:.0f}'])

# Gerbers: only what the fab needs
keep = ("F_Cu", "B_Cu", "F_Mask", "B_Mask", "F_Paste", "B_Paste", "F_Silkscreen", "B_Silkscreen", "Edge_Cuts")
with zipfile.ZipFile(fab / "gerbers.zip", "w", zipfile.ZIP_DEFLATED) as z:
    for p in sorted((fab / "gerbers").iterdir()):
        if p.suffix in (".drl",) or any(p.name.endswith(f"-{k}{p.suffix}") for k in keep) or p.suffix == ".gbrjob":
            z.write(p, p.name)
print(f"{d.name}: " + ("PCB only (no BOM/CPL: nothing to assemble); " if not assembled else "") + f"{len(assembled)} assembled parts in {len(groups)} BOM lines; hand-soldered: "
      f"{', '.join(sorted(set(parts) - set(assembled))) or 'none'}")
with zipfile.ZipFile(fab / "gerbers.zip") as z:
    print("  gerbers.zip:", ", ".join(z.namelist()))
