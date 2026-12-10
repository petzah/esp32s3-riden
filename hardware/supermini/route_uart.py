"""Hand routing of the carrier's UART (run in the KiCad container):
python3 /work/supermini/route_uart.py && python3 /work/tools/stitch_islands.py /work/supermini/riden-dongle-supermini.kicad_pcb
Both signal vias sit at the same height, straight above their header pads.
B.Cu: header pad -> straight up -> via.  F.Cu: TX horizontal then one 45-degree run into
the Super Mini's TX pad; RX one 45-degree step up (over the TX via), horizontal, then one
45-degree run into the RX pad.
"""
import pcbnew

PATH = "/work/supermini/riden-dongle-supermini.kicad_pcb"
VIA_Y = 111.0
b = pcbnew.LoadBoard(PATH)
mm = pcbnew.FromMM
fps = {f.GetReference(): f for f in b.GetFootprints()}

def pad_xy(ref, num):
    p = next(p for p in fps[ref].Pads() if p.GetNumber() == num).GetPosition()
    return pcbnew.ToMM(p.x), pcbnew.ToMM(p.y)

plan = {"/UART_TX": (pad_xy("J1", "6"), pad_xy("U1", "1"), False),
        "/UART_RX": (pad_xy("J1", "4"), pad_xy("U1", "2"), True)}
for t in [t for t in b.GetTracks() if t.GetNetname() in plan]:
    b.Remove(t)

def track(net, a, e, layer):
    t = pcbnew.PCB_TRACK(b)
    t.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1]))); t.SetEnd(pcbnew.VECTOR2I(mm(e[0]), mm(e[1])))
    t.SetWidth(mm(0.25)); t.SetLayer(layer); t.SetNet(net); b.Add(t)

for name, ((hx, hy), (px, py), step_up) in plan.items():
    net = b.FindNet(name)
    via = (hx, VIA_Y)
    track(net, (hx, hy), via, pcbnew.B_Cu)
    v = pcbnew.PCB_VIA(b); v.SetPosition(pcbnew.VECTOR2I(mm(via[0]), mm(via[1])))
    v.SetDrill(mm(0.3)); v.SetWidth(pcbnew.F_Cu, mm(0.6)); v.SetNet(net); b.Add(v)
    pts = [via]
    if step_up:
        pts.append((hx + 1.0, VIA_Y - 1.0))
    run_y = pts[-1][1]
    pts.append((px - (py - run_y), run_y))
    pts.append((px, py))
    for a, e in zip(pts, pts[1:]):
        if a != e:
            track(net, a, e, pcbnew.F_Cu)
    print(name, " -> ".join(f"({x:.2f}, {y:.2f})" for x, y in pts))

# No zone fill here: filling after removing tracks in the same session crashes pcbnew 10.0.8.
# Refill afterwards with tools/stitch_islands.py (it loads the board fresh).
b.Save(PATH)
print("saved", flush=True)
