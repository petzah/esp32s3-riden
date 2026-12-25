"""Hand routing of the optional EN sense line (run in the KiCad container):
python3 /work/supermini/route_en.py && python3 /work/tools/stitch_islands.py /work/supermini/riden-dongle-supermini.kicad_pcb

Header EN (J1.5, top pad) -> 45-degree hop to via A -> B.Cu straight up (left of the 5V track),
45 degrees into via B -> JP1 (solder jumper, open) at F1's height, just left of it -> pad 2
straight down, 45 degrees into the run under the module -> via -> B.Cu straight down to
Super Mini GPIO1 (U1.3), so the front GND fill stays in one piece. Adds first, removes colliding GND vias last, then saves (pcbnew 10).
"""
import os

import pcbnew

PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "riden-dongle-supermini.kicad_pcb")
b = pcbnew.LoadBoard(PATH)
mm = pcbnew.FromMM
fps = {f.GetReference(): f for f in b.GetFootprints()}
nets = {n: b.FindNet(n) for n in ("/PSU_EN", "/EN_SENSE", "/GND")}
gnd = nets["/GND"].GetNetCode()
tracks = list(b.GetTracks())
old = [t for t in tracks if t.GetNetname() in ("/PSU_EN", "/EN_SENSE")]
gnd_vias = [t for t in tracks if isinstance(t, pcbnew.PCB_VIA) and t.GetNetCode() == gnd]
drawings = list(b.GetDrawings())
new = []

def track(net, a, e, layer, w=0.25):
    t = pcbnew.PCB_TRACK(b)
    t.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1]))); t.SetEnd(pcbnew.VECTOR2I(mm(e[0]), mm(e[1])))
    t.SetWidth(mm(w)); t.SetLayer(layer); t.SetNet(net); b.Add(t); new.append(t)

def via(net, p):
    v = pcbnew.PCB_VIA(b); v.SetPosition(pcbnew.VECTOR2I(mm(p[0]), mm(p[1])))
    v.SetDrill(mm(0.3)); v.SetWidth(pcbnew.F_Cu, mm(0.6)); v.SetNet(net); b.Add(v); new.append(v)

# JP1: horizontal, at F1's height just left of it (1 mm gap to F1's pad);
# pad 1 (PSU_EN) left, pad 2 (EN_SENSE) right
JP = (104.25, 101.63)
jp = fps["JP1"]
jp.SetPosition(pcbnew.VECTOR2I(mm(JP[0]), mm(JP[1]))); jp.SetOrientationDegrees(0)
jp.Reference().SetLayer(pcbnew.F_Fab)
p1, p2 = (JP[0] - 0.65, JP[1]), (JP[0] + 0.65, JP[1])

en, sense = nets["/PSU_EN"], nets["/EN_SENSE"]
EN_X, GND_X = 106.48, 109.02           # header EN and GND pads (top row)
A = ((EN_X + GND_X) / 2, 114.0)        # via A: centred between the EN and GND pads
B = (p1[0], 104.5)                     # via B: below JP1 pad 1
K = (A[0], B[1] + (A[0] - B[0]))       # B.Cu: straight up to here, then 45 degrees into via B
track(en, (EN_X, A[1] + (A[0] - EN_X)), A, pcbnew.F_Cu)   # 45 degrees out of the EN pad
via(en, A)
track(en, A, K, pcbnew.B_Cu)                      # straight up on the back
track(en, K, B, pcbnew.B_Cu)                      # 45 degrees up-left
via(en, B)
track(en, B, p1, pcbnew.F_Cu)                     # up into JP1 pad 1
gpio1 = (117.68, 116.87)                          # U1 pin 3
run_y = 105.0
d = (p2[0], run_y - 1.0)                          # JP1 pad 2 straight down, 45 degrees into the run
for a, e in ((p2, d), (d, (p2[0] + 1.0, run_y)), ((p2[0] + 1.0, run_y), (116.68, run_y)),
             ((116.68, run_y), (117.68, run_y + 1.0))):
    track(sense, a, e, pcbnew.F_Cu)
# Drop to B.Cu right after the bend: an F.Cu track from JP1 (sealed by the top edge and F1) to
# the bottom pin row (sealed by the bottom edge) would cut the front GND fill in two. Ending it
# at a via leaves that end open; on B.Cu it is a stub straight down to the through-hole pin.
C = (117.68, run_y + 1.0)
via(sense, C)
track(sense, C, gpio1, pcbnew.B_Cu)
print(f"EN: pad -> via A {A} -B.Cu-> {K} -45-> via B {B} -> JP1 {JP} -> GPIO1 {gpio1}", flush=True)

old_txt = [t for t in drawings if isinstance(t, pcbnew.PCB_TEXT) and t.GetText() == "EN-IO1"]
txt = pcbnew.PCB_TEXT(b); txt.SetText("EN-IO1"); txt.SetLayer(pcbnew.F_SilkS)
txt.SetPosition(pcbnew.VECTOR2I(mm(JP[0]), mm(103.45)))   # below JP1, above via B
txt.SetTextSize(pcbnew.VECTOR2I(mm(1.0), mm(1.0))); txt.SetTextThickness(mm(0.15)); b.Add(txt)   # JLCPCB: >= 1.0 mm / 0.153 mm

cy = jp.GetBoundingBox(); cy.Inflate(mm(0.4))
drop = [v for v in gnd_vias
        if cy.Contains(v.GetPosition())
        or any(v.GetEffectiveShape(lay).Collide(o.GetEffectiveShape(lay), mm(0.25))
               for o in new for lay in (pcbnew.F_Cu, pcbnew.B_Cu) if o.IsOnLayer(lay))]
old += old_txt
print("old EN items:", len(old), "| stitching vias removed:", len(drop), flush=True)
for item in old + drop:
    b.Remove(item)
b.Save(PATH)
print("saved", flush=True)
