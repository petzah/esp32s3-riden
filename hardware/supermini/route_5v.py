"""Hand routing of the carrier's 5 V through the PTC fuse F1 (run in the KiCad container):
python3 /work/supermini/route_5v.py && python3 /work/tools/stitch_islands.py /work/supermini/riden-dongle-supermini.kicad_pcb

Header 5V (J1.8, bottom pad) -> B.Cu straight up -> one 45-degree bend -> via under F1 pad 1
-> F.Cu -> F1 (0805 PTC, next to the Super Mini's 5V pad, left of its outline) -> F.Cu ->
Super Mini 5V (U1.18). A copper keep-out (F1_THERMAL, both layers) keeps the pours
and stitching vias away from F1. Adds first, removes old items last, then saves (pcbnew 10).
"""
import pcbnew

PATH = "/work/supermini/riden-dongle-supermini.kicad_pcb"
W = 0.6
b = pcbnew.LoadBoard(PATH)
mm = pcbnew.FromMM
fps = {f.GetReference(): f for f in b.GetFootprints()}
nets = {n: b.FindNet(n) for n in ("/VIN_PSU", "/+5V", "/GND")}
gnd = nets["/GND"].GetNetCode()
tracks = list(b.GetTracks())
old = [t for t in tracks if t.GetNetname() in ("/VIN_PSU", "/+5V")]
gnd_vias = [t for t in tracks if isinstance(t, pcbnew.PCB_VIA) and t.GetNetCode() == gnd]
drawings = list(b.GetDrawings())
new = []

def track(net, a, e, layer):
    t = pcbnew.PCB_TRACK(b)
    t.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1]))); t.SetEnd(pcbnew.VECTOR2I(mm(e[0]), mm(e[1])))
    t.SetWidth(mm(W)); t.SetLayer(layer); t.SetNet(net); b.Add(t); new.append(t)

def pad_xy(ref, num):
    p = next(p for p in fps[ref].Pads() if p.GetNumber() == num).GetPosition()
    return pcbnew.ToMM(p.x), pcbnew.ToMM(p.y)

u5v = pad_xy("U1", "18")                    # (112.6, 101.63)
F = (108.9, u5v[1])                         # courtyard right edge 110.6 = the module's courtyard
f1 = fps["F1"]
f1.SetPosition(pcbnew.VECTOR2I(mm(F[0]), mm(F[1]))); f1.SetOrientationDegrees(0)
f1.Reference().SetLayer(pcbnew.F_Fab)
f_in, f_out = (F[0] - 0.9375, F[1]), (F[0] + 0.9375, F[1])

vin, v5 = nets["/VIN_PSU"], nets["/+5V"]
hx, hy = pad_xy("J1", "8")                  # (109.02, 116.5), bottom side
via = (f_in[0], 103.45)
bend = (hx, via[1] + (hx - via[0]))         # 45 degrees from here into the via
track(vin, (hx, hy), bend, pcbnew.B_Cu)
track(vin, bend, via, pcbnew.B_Cu)
v = pcbnew.PCB_VIA(b); v.SetPosition(pcbnew.VECTOR2I(mm(via[0]), mm(via[1])))
v.SetDrill(mm(0.3)); v.SetWidth(pcbnew.F_Cu, mm(0.6)); v.SetNet(vin); b.Add(v); new.append(v)
track(vin, via, f_in, pcbnew.F_Cu)
track(v5, f_out, u5v, pcbnew.F_Cu)
print(f"J1.8 ({hx}, {hy}) -B.Cu-> ({bend[0]:.3f}, {bend[1]:.3f}) -45-> via ({via[0]:.4f}, {via[1]}) -F.Cu-> F1 -> U1.18 {u5v}", flush=True)

# the EN-IO1 label moves left of JP1 to make room for F1's via
for d in drawings:
    if isinstance(d, pcbnew.PCB_TEXT) and d.GetText() == "EN-IO1":
        d.SetPosition(pcbnew.VECTOR2I(mm(104.5), mm(105.0)))

# Keep the copper pours (and stitching vias) away from F1 on both layers: a PTC trips on its
# own heat, and nearby copper would sink it (higher effective hold current, slower trip).
KEEP = (F[0] - 2.0, F[1] - 1.25, F[0] + 2.0, F[1] + 1.25)   # 4.0 x 2.5 mm around F1
old_keep = [z for z in b.Zones() if z.GetIsRuleArea() and z.GetZoneName() == "F1_THERMAL"]
k = pcbnew.ZONE(b)
k.SetIsRuleArea(True); k.SetZoneName("F1_THERMAL")
ls = pcbnew.LSET(); ls.AddLayer(pcbnew.F_Cu); ls.AddLayer(pcbnew.B_Cu); k.SetLayerSet(ls)
k.SetDoNotAllowZoneFills(True); k.SetDoNotAllowVias(True)
k.SetDoNotAllowTracks(False); k.SetDoNotAllowPads(False); k.SetDoNotAllowFootprints(False)
ol = k.Outline(); ol.NewOutline()
for x, y in ((KEEP[0], KEEP[1]), (KEEP[2], KEEP[1]), (KEEP[2], KEEP[3]), (KEEP[0], KEEP[3])):
    ol.Append(mm(x), mm(y))
b.Add(k)
print(f"F1 keep-out x {KEEP[0]:.2f}..{KEEP[2]:.2f} y {KEEP[1]:.2f}..{KEEP[3]:.2f} (F.Cu + B.Cu, no pour, no vias)", flush=True)

cy = f1.GetBoundingBox(); cy.Inflate(mm(0.4))
drop = [g for g in gnd_vias
        if cy.Contains(g.GetPosition())
        or (KEEP[0] - 0.6 < pcbnew.ToMM(g.GetPosition().x) < KEEP[2] + 0.6 and KEEP[1] - 0.6 < pcbnew.ToMM(g.GetPosition().y) < KEEP[3] + 0.6)
        or any(g.GetEffectiveShape(lay).Collide(o.GetEffectiveShape(lay), mm(0.3))
               for o in new for lay in (pcbnew.F_Cu, pcbnew.B_Cu) if o.IsOnLayer(lay))]
print("old 5V items removed:", len(old), "| stitching vias removed:", len(drop), flush=True)
for item in old + drop + old_keep:
    b.Remove(item)
b.Save(PATH)
print("saved", flush=True)
