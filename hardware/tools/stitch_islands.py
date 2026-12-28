"""Join GND pour islands to the main ground with stitching vias.

python3 /work/tools/stitch_islands.py <board.kicad_pcb> [net=/GND]

The ground is a graph: pour islands on F.Cu and B.Cu, joined where a GND via or plated hole sits
in an island on each layer. Any island outside the biggest connected group gets a 0.6/0.3 mm via
at a point inside it (0.2 mm search grid) where the other layer's fill belongs to the main group
and the via keeps the board's clearance from other nets on both layers (no via in an SMD pad).
Refills after each via, repeats until the ground is one group, and reports islands it cannot join.
"""
import sys

import pcbnew

path = sys.argv[1]
netname = sys.argv[2] if len(sys.argv) > 2 else "/GND"
b = pcbnew.LoadBoard(path)
mm = pcbnew.FromMM
code = b.FindNet(netname).GetNetCode()
net = b.FindNet(netname)
LAYERS = (pcbnew.F_Cu, pcbnew.B_Cu)
CLEAR = mm(0.2)
tracks = list(b.GetTracks())
pads = [p for f in b.GetFootprints() for p in f.Pads()]
zones = [z for z in b.Zones() if not z.GetIsRuleArea() and z.GetNetCode() == code]
keepouts = [z for z in b.Zones() if z.GetIsRuleArea() and z.GetDoNotAllowVias()] + \
           [z for f in b.GetFootprints() for z in f.Zones() if z.GetIsRuleArea() and z.GetDoNotAllowVias()]

def via_ok(via):
    pos = via.GetPosition()
    if any(k.Outline().Collide(pos, mm(0.3)) for k in keepouts):
        return False
    for p in pads:  # hole to hole: the via's drill (0.3 mm) 0.25 mm from any plated hole
        if p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH and \
                (p.GetPosition() - pos).EuclideanNorm() < p.GetDrillSizeX() / 2 + mm(0.15 + 0.25):
            return False
    for lay in LAYERS:
        shape = via.GetEffectiveShape(lay)
        for other in tracks:
            if other.GetNetCode() == code or not other.IsOnLayer(lay):
                continue
            if shape.Collide(other.GetEffectiveShape(lay), CLEAR):
                return False
        for p in pads:
            if p.IsOnLayer(lay) and (p.GetNetCode() != code or p.GetAttribute() == pcbnew.PAD_ATTRIB_SMD):
                if shape.Collide(p.GetEffectiveShape(lay), CLEAR):
                    return False
    return True

def islands():
    """[(layer, polyset, index)] for every GND fill island."""
    out = []
    for z in zones:
        for lay in LAYERS:
            if z.IsOnLayer(lay):
                ps = z.GetFilledPolysList(lay)
                out += [(lay, ps, i) for i in range(ps.OutlineCount())]
    return out

def groups(isl, with_tracks=False):
    """Union-find over islands, joined by GND vias and plated GND holes."""
    parent = list(range(len(isl)))
    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]; a = parent[a]
        return a
    links = [v.GetPosition() for v in b.GetTracks() if isinstance(v, pcbnew.PCB_VIA) and v.GetNetCode() == code]
    # A plated hole: the fill is cut away at its drill, so look just outside the hole.
    links = [[pos] for pos in links]
    for p in pads:
        if p.GetNetCode() == code and p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH:
            c, r = p.GetPosition(), p.GetDrillSizeX() // 2 + mm(0.05)
            links.append([c] + [pcbnew.VECTOR2I(c.x + dx * r, c.y + dy * r) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))])
    for pts in links:
        hit = sorted({n for n, (lay, ps, i) in enumerate(isl) for pos in pts if ps.Contains(pos, i)})
        for n in hit[1:]:
            parent[find(n)] = find(hit[0])
    if with_tracks:            # islands joined by a GND track (one segment from island to island)
        for t in b.GetTracks():
            if t.GetClass() == "PCB_TRACK" and t.GetNetCode() == code:
                hit = [n for n, (lay, ps, i) in enumerate(isl) if t.IsOnLayer(lay)
                       and (ps.Contains(t.GetStart(), i) or ps.Contains(t.GetEnd(), i))]
                for n in hit[1:]:
                    parent[find(n)] = find(hit[0])
    g = {}
    for n in range(len(isl)):
        g.setdefault(find(n), []).append(n)
    return sorted(g.values(), key=lambda m: -sum(isl[n][1].Outline(isl[n][2]).Area() for n in m))

failed = set()
for _ in range(40):
    pcbnew.ZONE_FILLER(b).Fill(b.Zones())
    isl = islands()
    gs = groups(isl)
    main = set(gs[0])
    todo = [n for m in gs[1:] for n in m]
    todo = [n for n in todo if (isl[n][0], isl[n][1].Outline(isl[n][2]).BBox().GetCenter().x,
                                isl[n][1].Outline(isl[n][2]).BBox().GetCenter().y) not in failed]
    if not todo:
        break
    n = max(todo, key=lambda n: isl[n][1].Outline(isl[n][2]).Area())
    lay, ps, i = isl[n]
    bb = ps.Outline(i).BBox()
    targets = [(ops, k) for m, (olay, ops, k) in enumerate(isl) if m in main and olay != lay]
    placed = False
    y = bb.GetTop() + mm(0.2)
    while y < bb.GetBottom() and not placed:
        x = bb.GetLeft() + mm(0.2)
        while x < bb.GetRight() and not placed:
            pos = pcbnew.VECTOR2I(int(x), int(y))
            if ps.Contains(pos, i) and any(ops.Contains(pos, k) for ops, k in targets):
                via = pcbnew.PCB_VIA(b); via.SetPosition(pos); via.SetDrill(mm(0.3))
                via.SetWidth(pcbnew.F_Cu, mm(0.6)); via.SetNet(net)
                if via_ok(via):
                    b.Add(via)
                    print(f"island on {b.GetLayerName(lay)} ({ps.Outline(i).Area() / 1e12:.1f} mm2): "
                          f"via at ({pcbnew.ToMM(x):.2f}, {pcbnew.ToMM(y):.2f})")
                    placed = True
            x += mm(0.2)
        y += mm(0.2)
    if not placed:
        c = bb.GetCenter()
        failed.add((lay, c.x, c.y))
        print(f"no room for a via joining the island on {b.GetLayerName(lay)} at "
              f"x {pcbnew.ToMM(bb.GetLeft()):.1f}..{pcbnew.ToMM(bb.GetRight()):.1f} y {pcbnew.ToMM(bb.GetTop()):.1f}..{pcbnew.ToMM(bb.GetBottom()):.1f}")

pcbnew.ZONE_FILLER(b).Fill(b.Zones())
gs = groups(islands(), with_tracks=True)
print("GND is one connected group" if len(gs) == 1 else f"GND still in {len(gs)} groups")
b.Save(path)
