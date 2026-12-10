"""Give one GND pad its own via (for a pour island the autorouter left without one).

python3 /work/tools/stitch_pad.py <board.kicad_pcb> <REF.PAD>   e.g. R2.2
Tries via positions around the pad, nearest first, and keeps the first one whose via and
connecting track clear all copper of other nets by 0.2 mm. Refills the zones and saves.
"""
import math
import sys

import pcbnew

path, target = sys.argv[1], sys.argv[2]
ref, num = target.split(".")
b = pcbnew.LoadBoard(path)
mm = pcbnew.FromMM
fp = b.FindFootprintByReference(ref)
pad = next(p for p in fp.Pads() if p.GetNumber() == num)
net = pad.GetNet()
layer = pcbnew.F_Cu if pad.IsOnLayer(pcbnew.F_Cu) else pcbnew.B_Cu

def clear(item, layers):
    for lay in layers:
        shape = item.GetEffectiveShape(lay)
        for other in b.GetTracks():
            if other is item or other.GetNetCode() == net.GetNetCode() or not other.IsOnLayer(lay):
                continue
            if shape.Collide(other.GetEffectiveShape(lay), mm(0.25)):
                return False
        for f in b.GetFootprints():
            for p in f.Pads():
                if p.GetNetCode() == net.GetNetCode() or not p.IsOnLayer(lay):
                    continue
                if shape.Collide(p.GetEffectiveShape(lay), mm(0.25)):
                    return False
    return True

c = pad.GetPosition()
for r in (0.9, 1.1, 1.3, 1.6, 2.0):
    for k in range(16):
        a = 2 * math.pi * k / 16
        pos = pcbnew.VECTOR2I(int(c.x + mm(r) * math.cos(a)), int(c.y + mm(r) * math.sin(a)))
        if not b.GetBoardEdgesBoundingBox().Contains(pos):
            continue
        via = pcbnew.PCB_VIA(b); via.SetPosition(pos); via.SetDrill(mm(0.3)); via.SetWidth(pcbnew.F_Cu, mm(0.6)); via.SetNet(net)
        trk = pcbnew.PCB_TRACK(b); trk.SetStart(c); trk.SetEnd(pos); trk.SetWidth(mm(0.3)); trk.SetLayer(layer); trk.SetNet(net)
        b.Add(via); b.Add(trk)
        if clear(via, (pcbnew.F_Cu, pcbnew.B_Cu)) and clear(trk, (layer,)):
            print(f"via for {target} at ({pcbnew.ToMM(pos.x):.2f}, {pcbnew.ToMM(pos.y):.2f})")
            pcbnew.ZONE_FILLER(b).Fill(b.Zones())
            b.Save(path)
            sys.exit(0)
        b.Remove(via); b.Remove(trk)
sys.exit("no room for a via near " + target)
