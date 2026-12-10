"""Stitch GND pour islands that have no via or plated hole to the rest of the ground.
(The via is placed only where the other layer's largest GND area is.)

python3 /work/tools/stitch_islands.py <board.kicad_pcb> [net=/GND]
For each island on F.Cu/B.Cu without a via/PTH, sample points inside it (0.4 mm grid) and
place a 0.6/0.3 mm via at the first point that keeps 0.25 mm from other nets on both copper
layers. Refills after each via and repeats until every island has one (or no room is left).
"""
import sys

import pcbnew

path = sys.argv[1]
netname = sys.argv[2] if len(sys.argv) > 2 else "/GND"
b = pcbnew.LoadBoard(path)
mm = pcbnew.FromMM
net = b.FindNet(netname)
code = net.GetNetCode()
LAYERS = (pcbnew.F_Cu, pcbnew.B_Cu)

def via_ok(via):
    for lay in LAYERS:
        shape = via.GetEffectiveShape(lay)
        for other in b.GetTracks():
            if other is via or other.GetNetCode() == code or not other.IsOnLayer(lay):
                continue
            if shape.Collide(other.GetEffectiveShape(lay), mm(0.25)):
                return False
        for f in b.GetFootprints():
            for p in f.Pads():
                if p.IsOnLayer(lay) and (p.GetNetCode() != code or p.GetAttribute() == pcbnew.PAD_ATTRIB_SMD):
                    if shape.Collide(p.GetEffectiveShape(lay), mm(0.25)):
                        return False
    return True

def anchors():
    pts = [v.GetPosition() for v in b.GetTracks() if isinstance(v, pcbnew.PCB_VIA) and v.GetNetCode() == code]
    pts += [p.GetPosition() for f in b.GetFootprints() for p in f.Pads()
            if p.GetNetCode() == code and p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH]
    return pts

for _ in range(20):
    pcbnew.ZONE_FILLER(b).Fill(b.Zones())
    todo = []
    for z in b.Zones():
        if z.GetIsRuleArea() or z.GetNetCode() != code:
            continue
        for lay in LAYERS:
            if not z.IsOnLayer(lay):
                continue
            polys = z.GetFilledPolysList(lay)
            for i in range(polys.OutlineCount()):
                if not any(polys.Contains(p, i) for p in anchors()):
                    todo.append((lay, polys, i))
    if not todo:
        print("every GND island has a via")
        break
    lay, polys, i = todo[0]
    bb = polys.Outline(i).BBox()
    # the via must land in the largest GND area on the other layer, or it joins nothing
    other = pcbnew.B_Cu if lay == pcbnew.F_Cu else pcbnew.F_Cu
    main_other = []
    for z in b.Zones():
        if not z.GetIsRuleArea() and z.GetNetCode() == code and z.IsOnLayer(other):
            op = z.GetFilledPolysList(other)
            if op.OutlineCount():
                k = max(range(op.OutlineCount()), key=lambda n: op.Outline(n).Area())
                main_other.append((op, k))
    placed = False
    y = bb.GetTop() + mm(0.3)
    while y < bb.GetBottom() and not placed:
        x = bb.GetLeft() + mm(0.3)
        while x < bb.GetRight() and not placed:
            pos = pcbnew.VECTOR2I(int(x), int(y))
            if polys.Contains(pos, i) and any(op.Contains(pos, k) for op, k in main_other):
                via = pcbnew.PCB_VIA(b); via.SetPosition(pos); via.SetDrill(mm(0.3))
                via.SetWidth(pcbnew.F_Cu, mm(0.6)); via.SetNet(net); b.Add(via)
                if via_ok(via):
                    print(f"island on {b.GetLayerName(lay)}: via at ({pcbnew.ToMM(x):.2f}, {pcbnew.ToMM(y):.2f})")
                    placed = True
                else:
                    b.Remove(via)
            x += mm(0.4)
        y += mm(0.4)
    if not placed:
        print(f"no room for a via in an island on {b.GetLayerName(lay)} at "
              f"x {pcbnew.ToMM(bb.GetLeft()):.1f}..{pcbnew.ToMM(bb.GetRight()):.1f} y {pcbnew.ToMM(bb.GetTop()):.1f}..{pcbnew.ToMM(bb.GetBottom()):.1f}")
        break
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
b.Save(path)
