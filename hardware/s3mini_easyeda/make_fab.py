"""JLCPCB order files from the finished board: fab/gerbers.zip, fab/BOM-JLCPCB.csv, fab/CPL-JLCPCB.csv.
First export the Gerbers and drill file to fab/gerbers (MCP tool export_gerbers), then in the KiCad container:
python3 /work/s3mini_easyeda/make_fab.py"""
import csv, os, re, zipfile, collections, pcbnew
D = "/work/s3mini_easyeda/"; F = D + "fab/"
b = pcbnew.LoadBoard(D + "s3mini.kicad_pcb"); T = pcbnew.ToMM
# The footprints come from EasyEDA, so their angles are JLCPCB's own; only the USB-C is KiCad's, which JLCPCB sees turned by 180.
TURN = {"USB1": 180}
key = lambda f: (re.sub(r"\d", "", f.GetReference()), int(re.sub(r"\D", "", f.GetReference()) or 0))
groups, rows, hand = collections.OrderedDict(), [], []
for f in sorted(b.GetFootprints(), key=key):
    d = {x.GetName(): x.GetText() for x in f.GetFields()}; ref = f.GetReference(); lcsc = d.get("Supplier Part", "")
    if not re.fullmatch(r"C\d+", lcsc): hand.append(ref); continue
    groups.setdefault((lcsc, d["Manufacturer Part"], str(f.GetFPID().GetLibItemName())), []).append((ref, f.GetValue()))
    p = f.GetPosition(); assert f.GetLayer() == pcbnew.F_Cu
    rows.append([ref, f"{T(p.x):.4f}mm", f"{-T(p.y):.4f}mm", "Top", f"{(f.GetOrientationDegrees() + TURN.get(ref, 0)) % 360:.0f}"])
with open(F + "BOM-JLCPCB.csv", "w", newline="") as o:
    w = csv.writer(o); w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
    for (lcsc, mpn, fp), r in groups.items(): w.writerow([mpn, ",".join(x[0] for x in r), fp, lcsc])
with open(F + "CPL-JLCPCB.csv", "w", newline="") as o:
    w = csv.writer(o); w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"]); w.writerows(rows)
STD = {".gtl": "F_Cu", ".gbl": "B_Cu", ".gts": "F_Mask", ".gbs": "B_Mask", ".gtp": "F_Paste", ".gbp": "B_Paste", ".gto": "F_Silkscreen", ".gbo": "B_Silkscreen", ".gm1": "Edge_Cuts"}
names = []                                # standard layer names instead of EasyEDA's ("Multi-Layer" is the outline); the job file lists the old ones
for n in sorted(os.listdir(F + "gerbers")):
    e = os.path.splitext(n)[1]
    if e in STD: names.append((n, f"s3mini-{STD[e]}{e}"))
    elif e == ".drl": names.append((n, n))
assert len(names) == 10, names
with zipfile.ZipFile(F + "gerbers.zip", "w", zipfile.ZIP_DEFLATED) as z:
    for n in names: z.write(F + "gerbers/" + n[0], n[1])
print(len(rows), "parts in", len(groups), "lines; by hand:", hand); print("zip:", *(n[1] for n in names))
