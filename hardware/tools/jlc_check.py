"""Check a board against JLCPCB's limits (standard 2-layer, 1 oz).

python3 jlc_check.py <board.kicad_pcb>

1. KiCad DRC on a copy of the board with tools/jlcpcb.kicad_dru as the project's custom rules
   (JLCPCB's minimums: track / spacing 0.1, via 0.15 / 0.25, PTH ring 0.18, NPTH 0.5, holes,
   edge 0.2, silkscreen text 1.0 / 0.15). Warnings that are not manufacturing limits (footprint
   differs from library, silkscreen overlap) are listed separately.
2. What custom rules cannot express: silkscreen line width >= 0.15 mm, silkscreen >= 0.15 mm from
   pads, plated slots >= 0.5 mm wide, solder mask dams >= 0.1 mm between pads of different nets,
   board size >= 3 x 3 mm.
Prints PASS or the problems; exit code 1 on any error.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile

import pcbnew

src = os.path.abspath(sys.argv[1])
here = os.path.dirname(os.path.abspath(__file__))
mm, T = pcbnew.FromMM, pcbnew.ToMM
errors, notes = [], []

# 1) KiCad DRC with JLCPCB's rules
with tempfile.TemporaryDirectory() as tmp:
    stem = os.path.splitext(os.path.basename(src))[0]
    for ext in (".kicad_pcb", ".kicad_pro"):
        if os.path.exists(src[:-len(".kicad_pcb")] + ext):
            shutil.copy(src[:-len(".kicad_pcb")] + ext, os.path.join(tmp, stem + ext))
    shutil.copy(os.path.join(here, "jlcpcb.kicad_dru"), os.path.join(tmp, stem + ".kicad_dru"))
    out = os.path.join(tmp, "drc.json")
    subprocess.run(["kicad-cli", "pcb", "drc", "--format", "json", "--severity-all", "-o", out,
                    os.path.join(tmp, stem + ".kicad_pcb")], capture_output=True)
    d = json.load(open(out))
not_fab = {"lib_footprint_mismatch", "lib_footprint_issues", "silk_overlap", "footprint_symbol_mismatch"}
for v in d["violations"]:
    msg = f"{v['type']}: {v['description']} " + "; ".join(f"{i['description'][:50]} @({i['pos']['x']:.2f}, {i['pos']['y']:.2f})" for i in v["items"])
    (notes if v["type"] in not_fab else errors).append("DRC " + msg)
for u in d["unconnected_items"]:
    errors.append("DRC unconnected: " + "; ".join(i["description"][:50] for i in u["items"]))

# 2) Checks custom rules cannot express
b = pcbnew.LoadBoard(src)
silk = (pcbnew.F_SilkS, pcbnew.B_SilkS)
mask_of = {pcbnew.F_SilkS: pcbnew.F_Mask, pcbnew.B_SilkS: pcbnew.B_Mask}
items = [d for d in b.GetDrawings() if d.GetLayer() in silk]
for f in b.GetFootprints():
    items += [g for g in f.GraphicalItems() if g.GetLayer() in silk]
    for fld in (f.Reference(), f.Value()):
        if fld.IsVisible() and fld.GetLayer() in silk:
            items.append(fld)
pads = [p for f in b.GetFootprints() for p in f.Pads()]
thin = [g for g in items if not isinstance(g, (pcbnew.PCB_TEXT, pcbnew.PCB_FIELD)) and g.GetWidth() < mm(0.15) - 1]
for g in thin:
    errors.append(f"silkscreen line {T(g.GetWidth()):.3f} mm wide (< 0.15) in {g.GetParentFootprint().GetReference() if g.GetParentFootprint() else 'board'}")
for g in items:
    lay = g.GetLayer()
    shape = g.GetEffectiveShape(lay)
    for p in pads:
        if p.IsOnLayer(mask_of[lay]) and shape.Collide(p.GetEffectiveShape(mask_of[lay]), mm(0.15) - 1):
            owner = g.GetParentFootprint().GetReference() if g.GetParentFootprint() else "board"
            what = g.GetText() if hasattr(g, "GetText") else "line"
            errors.append(f"silkscreen ({owner} {what!r}) within 0.15 mm of pad {p.GetParentFootprint().GetReference()}.{p.GetNumber()}")
            break
for p in pads:
    if p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH and p.GetDrillShape() == pcbnew.PAD_DRILL_SHAPE_OBLONG:
        w = min(p.GetDrillSize().x, p.GetDrillSize().y)
        if w < mm(0.5):
            errors.append(f"plated slot {T(w):.2f} mm wide (< 0.5) at {p.GetParentFootprint().GetReference()}.{p.GetNumber()}")
for lay in (pcbnew.F_Mask, pcbnew.B_Mask):
    lp = [p for p in pads if p.IsOnLayer(lay)]
    for i, a in enumerate(lp):
        sa = a.GetEffectiveShape(lay)
        for c in lp[i + 1:]:
            if a.GetNetCode() == c.GetNetCode() and a.GetNetCode() > 0:
                continue
            if a.GetParentFootprint() == c.GetParentFootprint() and a.GetNumber() == c.GetNumber():
                continue
            if sa.Collide(c.GetEffectiveShape(lay), mm(0.1) - 1):
                errors.append(f"solder mask dam < 0.1 mm between {a.GetParentFootprint().GetReference()}.{a.GetNumber()} "
                              f"and {c.GetParentFootprint().GetReference()}.{c.GetNumber()} on {b.GetLayerName(lay)}")
bb = b.GetBoardEdgesBoundingBox()
w, h = T(bb.GetWidth()) - 0.1, T(bb.GetHeight()) - 0.1
if min(w, h) < 3.0:
    errors.append(f"board {w:.2f} x {h:.2f} mm is under JLCPCB's 3 x 3 mm")
tracks = [t for t in b.GetTracks() if not isinstance(t, pcbnew.PCB_VIA)]
vias = [t for t in b.GetTracks() if isinstance(t, pcbnew.PCB_VIA)]
print(f"{os.path.basename(src)}: board {w:.2f} x {h:.2f} mm; tracks {T(min(t.GetWidth() for t in tracks)):.2f}-"
      f"{T(max(t.GetWidth() for t in tracks)):.2f} mm; vias {sorted({(T(v.GetWidth(pcbnew.F_Cu)), T(v.GetDrillValue())) for v in vias})}; "
      f"solder mask expansion {T(b.GetDesignSettings().m_SolderMaskExpansion):.3f} mm")
for n in sorted(set(notes)):
    print("  note:", n)
for e in errors:
    print("  ERROR:", e)
print("PASS: JLCPCB limits met" if not errors else f"FAIL: {len(errors)} problem(s)")
sys.exit(1 if errors else 0)
