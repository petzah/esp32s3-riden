"""Place the parts, draw the outline, add GND areas and edge keep-outs.
Run in the KiCad container after update_pcb_from_schematic:  python3 /work/s3mini_easyeda/layout.py
Coordinates are mm from the board's top left corner (130, 93); board 40 x 17 mm as drawn in EasyEDA."""
import pcbnew
P = "/work/s3mini_easyeda/s3mini.kicad_pcb"
X0, Y0, W, H = 130.0, 93.0, 40.0, 17.0
mm, T = pcbnew.FromMM, pcbnew.ToMM
V = lambda x, y: pcbnew.VECTOR2I(mm(X0 + x), mm(Y0 + y))
b = pcbnew.LoadBoard(P)
f = {x.GetReference(): x for x in b.GetFootprints()}
PLACE = {
    "USB1": (3.200, 6.54, -90),             # top-mount; its front stands 0.45 mm over the board edge, so a plug goes fully in
    "U3": (11.32, 1.92, 90), "R5": (15.355, 1.96, -90), "R6": (17.155, 1.96, -90), "B": (21.08, 2.14, 0),
    "R1": (10.13, 5.85, 90), "C3": (12.12, 5.75, -90), "C1": (14.11, 5.85, -90),
    "R2": (10.13, 9.92, 90), "F1": (12.12, 9.97, 90), "C5": (14.20, 9.90, -90),
    "U2": (19.75, 7.55, 180), "R4": (18.26, 12.14, 0), "R3": (22.22, 12.14, 180),
    "LED1": (12.02, 15.09, 0), "C4": (14.68, 14.98, -90), "C2": (16.70, 15.03, -90), "R": (21.08, 14.97, 0),
}
for r, (x, y, a) in PLACE.items():
    f[r].SetOrientationDegrees(a); f[r].SetPosition(V(x, y))
# the top row is tight: courtyards there 0.2 mm around the part (from 0.5 / 0.3 mm), still 0.4 mm between solder pads
stale = []                                # removed last: KiCad's Python crashes on items used after a removal
for r, d in (("USB1", 0.31), ("U3", 0.1), ("R5", 0.1), ("R6", 0.1), ("B", 0.1)):
    bb = f[r].GetCourtyard(pcbnew.F_CrtYd).BBox(); bb.Inflate(-mm(d))
    stale += [(f[r], g) for g in f[r].GraphicalItems() if g.GetLayer() == pcbnew.F_CrtYd]
    s = pcbnew.PCB_SHAPE(f[r]); s.SetShape(pcbnew.SHAPE_T_RECT); s.SetLayer(pcbnew.F_CrtYd); s.SetWidth(mm(0.05))
    s.SetStart(bb.GetOrigin()); s.SetEnd(bb.GetEnd()); f[r].Add(s)
j = f["J1"]                              # pin 1 where the EasyEDA pad 1 was; pads end 0.5 mm from the edge
j.SetOrientationDegrees(0)
p1 = [p for p in j.Pads() if p.GetNumber() == "1"][0].GetPosition()
j.Move(V(1.016, 15.0) - p1)
# --- outline: a plain rectangle, the board runs on under the USB-C connector
E = pcbnew.Edge_Cuts
old = [d for d in b.GetDrawings() if d.GetLayer() == E]
pts = [(0, 0), (W, 0), (W, H), (0, H), (0, 0)]
for a, e in zip(pts, pts[1:]):
    s = pcbnew.PCB_SHAPE(b); s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetLayer(E); s.SetWidth(mm(0.1))
    s.SetStart(V(*a)); s.SetEnd(V(*e)); b.Add(s)
# --- GND on both layers, edge keep-outs for tracks and vias
def zone(pts, rule, layers, name):
    z = pcbnew.ZONE(b); ls = pcbnew.LSET()
    for l in layers: ls.AddLayer(l)
    z.SetLayerSet(ls); z.SetZoneName(name)
    o = z.Outline(); o.NewOutline()
    for x, y in pts: o.Append(V(x, y))
    if rule:
        z.SetIsRuleArea(True); z.SetDoNotAllowTracks(True); z.SetDoNotAllowVias(True)
        z.SetDoNotAllowPads(False); z.SetDoNotAllowZoneFills(False); z.SetDoNotAllowFootprints(False)
    else:
        z.SetNet(b.FindNet("GND")); z.SetLocalClearance(mm(0.2)); z.SetMinThickness(mm(0.2))
        z.SetThermalReliefGap(mm(0.25)); z.SetThermalReliefSpokeWidth(mm(0.3))
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
    b.Add(z)
box = lambda x1, y1, x2, y2: [(x1, y1), (x2, y1), (x2, y2), (x1, y2)]
for l in (pcbnew.F_Cu, pcbnew.B_Cu): zone(box(0, 0, W, H), False, [l], "GND")
M = 0.3
both = (pcbnew.F_Cu, pcbnew.B_Cu)
for n, r in enumerate([(0, 0, W, M), (0, H - M, W, H), (W - M, 0, W, H), (0, 0, M, H)]):
    zone(box(*r), True, both, f"EDGE{n}")
zone(box(0, 1.9, 6.35, 11.2), True, [pcbnew.F_Cu], "USB")    # nothing but ground under the connector's metal shell
for d in old: b.Remove(d)
for p, g in stale: p.Remove(g)
b.Save(P)
print("placed")
