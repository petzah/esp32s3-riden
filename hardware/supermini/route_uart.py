"""Hand routing of the carrier's UART (run in the KiCad container):
python3 /work/supermini/route_uart.py && python3 /work/tools/stitch_islands.py /work/supermini/riden-dongle-supermini.kicad_pcb

Both signal vias sit at the same height, straight above their header pads.
B.Cu: header pad -> straight up -> via.
F.Cu: TX horizontal then one 45-degree run into the Super Mini's TX pad; RX a 45-degree step up
(RX_STEP, over the TX via), horizontal, then one 45-degree run into the RX pad. RX's run is
1.2 mm above the TX via, so the GND fill passes there and fills the band between RX and TX.
"""
import os

import pcbnew

PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "riden-dongle-supermini.kicad_pcb")
VIA_Y = 111.0
RX_STEP = 1.6

b = pcbnew.LoadBoard(PATH)
mm = pcbnew.FromMM
# pcbnew 10's Python lookups can break after b.Remove(): look everything up and add the new
# routing first, remove old items last, then save at once (no zone fill here either; refill
# with tools/stitch_islands.py, which loads the board fresh).
fps = {f.GetReference(): f for f in b.GetFootprints()}
nets = {n: b.FindNet(n) for n in ("/UART_TX", "/UART_RX", "/GND")}
gnd = nets["/GND"].GetNetCode()
tracks = list(b.GetTracks())
old = [t for t in tracks if t.GetNetname() in ("/UART_TX", "/UART_RX")]
gnd_vias = [t for t in tracks if isinstance(t, pcbnew.PCB_VIA) and t.GetNetCode() == gnd]

def pad_xy(ref, num):
    p = next(p for p in fps[ref].Pads() if p.GetNumber() == num).GetPosition()
    return pcbnew.ToMM(p.x), pcbnew.ToMM(p.y)

plan = {"/UART_TX": (pad_xy("J1", "6"), pad_xy("U1", "1"), False),
        "/UART_RX": (pad_xy("J1", "4"), pad_xy("U1", "2"), True)}
new = []

def track(net, a, e, layer):
    t = pcbnew.PCB_TRACK(b)
    t.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1]))); t.SetEnd(pcbnew.VECTOR2I(mm(e[0]), mm(e[1])))
    t.SetWidth(mm(0.25)); t.SetLayer(layer); t.SetNet(net); b.Add(t); new.append(t)

for name, ((hx, hy), (px, py), step_up) in plan.items():
    net = nets[name]
    via = (hx, VIA_Y)
    track(net, (hx, hy), via, pcbnew.B_Cu)
    v = pcbnew.PCB_VIA(b); v.SetPosition(pcbnew.VECTOR2I(mm(via[0]), mm(via[1])))
    v.SetDrill(mm(0.3)); v.SetWidth(pcbnew.F_Cu, mm(0.6)); v.SetNet(net); b.Add(v); new.append(v)
    pts = [via]
    if step_up:
        pts.append((hx + RX_STEP, VIA_Y - RX_STEP))
    run_y = pts[-1][1]
    pts.append((px - (py - run_y), run_y))
    pts.append((px, py))
    for a, e in zip(pts, pts[1:]):
        if a != e:
            track(net, a, e, pcbnew.F_Cu)
    print(name, " -> ".join(f"({x:.2f}, {y:.2f})" for x, y in pts), flush=True)

# GND stitching vias too close to the new signals go (stitch_islands adds vias where needed).
drop = [v for v in gnd_vias
        if any(v.GetEffectiveShape(lay).Collide(o.GetEffectiveShape(lay), mm(0.25))
               for o in new for lay in (pcbnew.F_Cu, pcbnew.B_Cu) if o.IsOnLayer(lay))]
print("old UART items removed:", len(old), "| stitching vias removed:", len(drop), flush=True)
for item in old + drop:
    b.Remove(item)
b.Save(PATH)
print("saved", flush=True)
