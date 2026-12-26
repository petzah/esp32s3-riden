"""Finish an autorouted board: mirror back-side texts, add GND stitching vias where
there is room, refill zones, and save it as the main board file.

Run inside the KiCad container:  python3 /work/tools/finish_board.py <routed.kicad_pcb> <out.kicad_pcb> [pitch_mm]
"""
import math
import sys

import pcbnew

src, out = sys.argv[1], sys.argv[2]
pitch = float(sys.argv[3]) if len(sys.argv) > 3 else 4.0
b = pcbnew.LoadBoard(src)
mm = pcbnew.FromMM
T = pcbnew.ToMM

# 1) Back-side texts must be mirrored to read correctly from below.
for d in b.GetDrawings():
    if isinstance(d, pcbnew.PCB_TEXT) and d.GetLayer() == pcbnew.B_SilkS and not d.IsMirrored():
        d.SetMirrored(True)

# Board-specific text layout (optional): "<text>": (x, y, size) for back-side texts.
import json, os
layout = json.load(open(os.environ["TEXT_LAYOUT"])) if os.environ.get("TEXT_LAYOUT") else {}
for d in b.GetDrawings():
    if isinstance(d, pcbnew.PCB_TEXT) and d.GetText() in layout:
        spec = layout[d.GetText()]
        x, y, size = spec[:3]
        if len(spec) > 3:
            d.SetText(spec[3])
        d.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
        d.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
        d.SetTextThickness(mm(size * 0.15))
# Footprint user texts listed in FAB_TEXTS move from silkscreen to the fab layer.
for fp in b.GetFootprints():
    for item in fp.GraphicalItems():
        if isinstance(item, pcbnew.PCB_TEXT) and item.GetText() in layout.get("_fab_texts", []):
            item.SetLayer(pcbnew.F_Fab)
# Vias from the autorouter may come without a size: give every via 0.6 / 0.3 mm.
for t in b.GetTracks():
    if isinstance(t, pcbnew.PCB_VIA) and (t.GetWidth(pcbnew.F_Cu) < mm(0.45) or t.GetDrillValue() < mm(0.2)):
        t.SetDrill(mm(0.3))  # only vias that came without a usable size
        t.SetWidth(pcbnew.F_Cu, mm(0.6))
# Footprint silkscreen that hangs off the board (an antenna outline, a connector front)
# would be clipped by the fab anyway: drop it, the fab layers keep the outline.
outline = pcbnew.SHAPE_POLY_SET()
b.GetBoardPolygonOutlines(outline, False)

def on_board(x, y, margin):
    """True if (x, y) and the points `margin` around it lie inside the board outline (a stepped edge too)."""
    return all(outline.Contains(pcbnew.VECTOR2I(int(x + dx), int(y + dy)))
               for dx in (-margin, 0, margin) for dy in (-margin, 0, margin))

off_board = []
for fp in b.GetFootprints():
    for item in fp.GraphicalItems():
        if item.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS) and not isinstance(item, pcbnew.PCB_TEXT):
            bb = item.GetBoundingBox()
            if not all(on_board(x, y, mm(0.15)) for x in (bb.GetLeft(), bb.GetRight()) for y in (bb.GetTop(), bb.GetBottom())):
                off_board.append((fp, item))
for fp, item in off_board:  # removed after the walk, not during it
    fp.Remove(item)
print("off-board silkscreen items removed:", len(off_board))
# Optional (SILK_MIN=<mm>, e.g. 0.15 for JLCPCB): footprint silkscreen lines at least that wide,
# and kept that far from pads: a line that comes closer is cut back (the fab would clip it).
if os.environ.get("SILK_MIN"):
    smin = mm(float(os.environ["SILK_MIN"]))
    pads_by_side = {pcbnew.F_SilkS: [], pcbnew.B_SilkS: []}
    for fp in b.GetFootprints():
        for pd in fp.Pads():
            for silk_l, cu_l in ((pcbnew.F_SilkS, pcbnew.F_Cu), (pcbnew.B_SilkS, pcbnew.B_Cu)):
                if pd.IsOnLayer(cu_l):
                    pads_by_side[silk_l].append(pd)
    cut = removed = 0
    for fp in b.GetFootprints():
        for g in list(fp.GraphicalItems()):
            if g.GetLayer() not in pads_by_side or isinstance(g, pcbnew.PCB_TEXT):
                continue
            if g.GetWidth() < smin:
                g.SetWidth(smin)
            if not isinstance(g, pcbnew.PCB_SHAPE) or g.GetShape() != pcbnew.SHAPE_T_SEGMENT:
                continue
            near = [pd for pd in pads_by_side[g.GetLayer()] if g.GetEffectiveShape(g.GetLayer()).Collide(
                pd.GetEffectiveShape(pcbnew.F_Mask if g.GetLayer() == pcbnew.F_SilkS else pcbnew.B_Mask), smin)]
            if not near:
                continue
            a, e = g.GetStart(), g.GetEnd()
            n = 200
            def clear(t):
                p = pcbnew.VECTOR2I(int(a.x + (e.x - a.x) * t), int(a.y + (e.y - a.y) * t))
                return not any(pd.GetEffectiveShape(pcbnew.F_Mask if g.GetLayer() == pcbnew.F_SilkS else pcbnew.B_Mask)
                               .Collide(p, smin + int(g.GetWidth() / 2)) for pd in near)
            ok = [clear(i / n) for i in range(n + 1)]
            runs, start = [], None
            for i, v in enumerate(ok + [False]):
                if v and start is None:
                    start = i
                if not v and start is not None:
                    if i - 1 > start:
                        runs.append((start / n, (i - 1) / n))
                    start = None
            fp.Remove(g)
            for t0, t1 in runs:
                if (t1 - t0) * (e - a).EuclideanNorm() < smin:
                    continue
                s2 = pcbnew.PCB_SHAPE(fp)
                s2.SetShape(pcbnew.SHAPE_T_SEGMENT); s2.SetLayer(g.GetLayer()); s2.SetWidth(g.GetWidth())
                s2.SetStart(pcbnew.VECTOR2I(int(a.x + (e.x - a.x) * t0), int(a.y + (e.y - a.y) * t0)))
                s2.SetEnd(pcbnew.VECTOR2I(int(a.x + (e.x - a.x) * t1), int(a.y + (e.y - a.y) * t1)))
                fp.Add(s2)
            cut += 1
    print(f"silkscreen lines >= {T(smin)} mm; {cut} cut back from pads", flush=True)

# Footprint reference texts go to the fab layer (silkscreen space is tight on these boards), unless
# REFS_SILK is set: tools/place_refs.py then places them on the silkscreen.
if not os.environ.get("REFS_SILK"):
    for fp in b.GetFootprints():
        fp.Reference().SetLayer(pcbnew.B_Fab if fp.IsFlipped() else pcbnew.F_Fab)
# Autorouter neck-downs at pads go to 0.187 mm: allow 0.15 mm (JLCPCB: 0.127 mm).
b.GetDesignSettings().m_TrackMinWidth = mm(0.15)

# 2) Report tracks under 0.2 mm.
for t in b.GetTracks():
    if not isinstance(t, pcbnew.PCB_VIA) and t.GetWidth() < mm(0.2):
        print("thin track:", t.GetNetname(), pcbnew.ToMM(t.GetWidth()))

# 3) GND stitching vias on a grid, only where nothing else is near.
gnd = b.FindNet("/GND")
edge = b.GetBoardEdgesBoundingBox()
# board rule areas and the ones inside footprints (a module's antenna keep-out)
keepouts = [z for z in b.Zones() if z.GetIsRuleArea()] + [z for fp in b.GetFootprints() for z in fp.Zones() if z.GetIsRuleArea()]
need = mm(0.7)  # via radius 0.3 + clearance
# board silkscreen texts (titles, labels): a via hole would cut through the lettering
texts = []
for d in b.GetDrawings():
    if isinstance(d, pcbnew.PCB_TEXT) and d.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS):
        bb = d.GetBoundingBox(); bb.Inflate(mm(0.4)); texts.append(bb)

def far_from_others(p):
    for t in b.GetTracks():
        if isinstance(t, pcbnew.PCB_VIA):
            if (t.GetPosition() - p).EuclideanNorm() < mm(1.6):  # any via, any net
                return False
            continue
        if t.GetNetCode() == gnd.GetNetCode():
            continue
        a, e = t.GetStart(), t.GetEnd()
        ax, ay, ex, ey = a.x, a.y, e.x, e.y
        L2 = (ex - ax) ** 2 + (ey - ay) ** 2
        u = 0 if L2 == 0 else max(0, min(1, ((p.x - ax) * (ex - ax) + (p.y - ay) * (ey - ay)) / L2))
        dx, dy = ax + u * (ex - ax) - p.x, ay + u * (ey - ay) - p.y
        if math.hypot(dx, dy) < need + t.GetWidth() / 2:
            return False
    for fp in b.GetFootprints():
        cy = fp.GetCourtyard(pcbnew.F_CrtYd)
        for pad in fp.Pads():
            bb = pad.GetBoundingBox()
            bb.Inflate(need)
            if bb.Contains(p) and pad.GetNetCode() != gnd.GetNetCode():
                return False
            if bb.Contains(p) and pad.GetAttribute() == pcbnew.PAD_ATTRIB_SMD:
                return False
            if pad.HasHole() and (pad.GetPosition() - p).EuclideanNorm() < pad.GetDrillSizeX() / 2 + mm(0.15 + 0.25):
                return False  # hole to hole, also for GND pins
    if any(bb.Contains(p) for bb in texts):
        return False
    for z in keepouts:
        bb = z.GetBoundingBox()
        bb.Inflate(need)
        if z.Outline().Contains(p) or bb.Contains(p):
            return False
    return True

added = 0
x = edge.GetLeft() + mm(1.5)
while x < edge.GetRight() - mm(1.2):
    y = edge.GetTop() + mm(1.5)
    while y < edge.GetBottom() - mm(4.5):  # stay clear of the header edge
        p = pcbnew.VECTOR2I(int(x), int(y))
        if on_board(x, y, mm(1.0)) and far_from_others(p):
            v = pcbnew.PCB_VIA(b)
            v.SetPosition(p)
            v.SetDrill(mm(0.3))
            v.SetWidth(pcbnew.F_Cu, mm(0.6))
            v.SetNet(gnd)
            b.Add(v)
            added += 1
        y += mm(pitch)
    x += mm(pitch)
print("stitching vias added:", added)

# Copper pours drop islands that connect to nothing.
for z in b.Zones():
    if not z.GetIsRuleArea():
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
# Optional: widen long autorouter neck-downs on power nets (WIDEN_NETS="a,b", to 0.3 mm).
def collides(track, clearance):
    """True if the track comes closer than `clearance` to copper of another net on its layer."""
    layer = track.GetLayer()
    shape = track.GetEffectiveShape(layer)
    for other in b.GetTracks():
        if other is track or other.GetNetCode() == track.GetNetCode() or not other.IsOnLayer(layer):
            continue
        if shape.Collide(other.GetEffectiveShape(layer), clearance):
            return True
    for fp in b.GetFootprints():
        for pad in fp.Pads():
            if pad.GetNetCode() == track.GetNetCode() or not pad.IsOnLayer(layer):
                continue
            if shape.Collide(pad.GetEffectiveShape(layer), clearance):
                return True
    return False

widen = [n for n in os.environ.get("WIDEN_NETS", "").split(",") if n]
for t in b.GetTracks():
    if (not isinstance(t, pcbnew.PCB_VIA) and t.GetNetname() in widen
            and t.GetWidth() < mm(0.4) and t.GetLength() > mm(1.0)):
        old_w = t.GetWidth()
        for w in (0.5, 0.4, 0.3):
            if mm(w) <= old_w:
                break
            t.SetWidth(mm(w))
            if not collides(t, mm(0.2)):
                print("widened", t.GetNetname(), round(pcbnew.ToMM(t.GetLength()), 2), "mm to", w)
                break
            t.SetWidth(old_w)
# Optional: pads join the copper pours solidly (no thermal spokes), e.g. for module GND pads.
if os.environ.get("SOLID_ZONES"):
    for z in b.Zones():
        if not z.GetIsRuleArea():
            z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)

# 4) Refill and save.
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
b.Save(out)
print("saved", out)
