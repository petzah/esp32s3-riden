"""Hand routing of the optional EN sense line (run in the KiCad container):
python3 /work/supermini/route_en.py && python3 /work/tools/stitch_islands.py /work/supermini/riden-dongle-supermini.kicad_pcb

Header EN (J1.5, top pad) -> 45-degree hop to via A -> B.Cu straight up (left of the 5V track)
-> via B -> JP1 (solder jumper, open) in the free top-left area -> F.Cu under the module ->
Super Mini GPIO1 (U1.3). Adds first, removes colliding GND vias last, then saves (pcbnew 10).
"""
import pcbnew

PATH = "/work/supermini/riden-dongle-supermini.kicad_pcb"
b = pcbnew.LoadBoard(PATH)
mm = pcbnew.FromMM
fps = {f.GetReference(): f for f in b.GetFootprints()}
nets = {n: b.FindNet(n) for n in ("/PSU_EN", "/EN_SENSE", "/GND")}
gnd = nets["/GND"].GetNetCode()
tracks = list(b.GetTracks())
old = [t for t in tracks if t.GetNetname() in ("/PSU_EN", "/EN_SENSE")]
gnd_vias = [t for t in tracks if isinstance(t, pcbnew.PCB_VIA) and t.GetNetCode() == gnd]
new = []

def track(net, a, e, layer, w=0.25):
    t = pcbnew.PCB_TRACK(b)
    t.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1]))); t.SetEnd(pcbnew.VECTOR2I(mm(e[0]), mm(e[1])))
    t.SetWidth(mm(w)); t.SetLayer(layer); t.SetNet(net); b.Add(t); new.append(t)

def via(net, p):
    v = pcbnew.PCB_VIA(b); v.SetPosition(pcbnew.VECTOR2I(mm(p[0]), mm(p[1])))
    v.SetDrill(mm(0.3)); v.SetWidth(pcbnew.F_Cu, mm(0.6)); v.SetNet(net); b.Add(v); new.append(v)

# JP1: horizontal, pad 1 (PSU_EN) left, pad 2 (EN_SENSE) right
JP = (108.6, 105.0)
jp = fps["JP1"]
jp.SetPosition(pcbnew.VECTOR2I(mm(JP[0]), mm(JP[1]))); jp.SetOrientationDegrees(0)
jp.Reference().SetLayer(pcbnew.F_Fab)
p1, p2 = (JP[0] - 0.65, JP[1]), (JP[0] + 0.65, JP[1])

en, sense = nets["/PSU_EN"], nets["/EN_SENSE"]
A, B = (107.95, 114.0), (107.95, 107.0)
track(en, (106.48, 115.47), A, pcbnew.F_Cu)      # 45 degrees out of the EN pad
via(en, A)
track(en, A, B, pcbnew.B_Cu)                      # straight up on the back
via(en, B)
track(en, B, p1, pcbnew.F_Cu)                     # into JP1 pad 1
gpio1 = (117.68, 116.87)                          # U1 pin 3
for a, e in ((p2, (116.68, 105.0)), ((116.68, 105.0), (117.68, 106.0)), ((117.68, 106.0), gpio1)):
    track(sense, a, e, pcbnew.F_Cu)

txt = pcbnew.PCB_TEXT(b); txt.SetText("EN-IO1"); txt.SetLayer(pcbnew.F_SilkS)
txt.SetPosition(pcbnew.VECTOR2I(mm(JP[0]), mm(JP[1] - 1.9)))
txt.SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8))); txt.SetTextThickness(mm(0.12)); b.Add(txt)

drop = [v for v in gnd_vias
        if any(v.GetEffectiveShape(lay).Collide(o.GetEffectiveShape(lay), mm(0.25))
               for o in new for lay in (pcbnew.F_Cu, pcbnew.B_Cu) if o.IsOnLayer(lay))
        or v.GetEffectiveShape(pcbnew.F_Cu).Collide(jp.GetBoundingBox().GetPosition(), 0)]
# also keep vias out of JP1's courtyard
cy = jp.GetBoundingBox(); cy.Inflate(mm(0.4))
drop += [v for v in gnd_vias if v not in drop and cy.Contains(v.GetPosition())]
print("old EN items:", len(old), "| stitching vias removed:", len(drop), flush=True)
for item in old + drop:
    b.Remove(item)
b.Save(PATH)
print("saved", flush=True)
