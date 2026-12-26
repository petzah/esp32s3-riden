"""Put every footprint's reference designator on the silkscreen, at the best free spot near it.

python3 place_refs.py <board.kicad_pcb> [layout.json] [size_mm=1.0]

layout.json (optional) fixes positions: {"R1": [x, y, rotation], ...}, a fourth item "B" for the
back silkscreen (mirrored), or "hide"; the rest are searched:

Candidates: positions on a 0.25 mm grid up to 4 mm around the footprint, text at 0 or 90 degrees.
A candidate must lie inside the board outline (0.2 mm in) and clear of the texts already placed;
the score then counts overlap with pads (the fab clips silkscreen there), with other footprints'
bodies (hidden under a part) and the footprint's own body, and the distance from the footprint.
Large footprints first. Silkscreen over tracks is allowed. Finally footprint outline segments that run
into a placed text are cut back to 0.1 mm from it.
"""
import json
import sys

import pcbnew

path = sys.argv[1]
fixed = json.load(open(sys.argv[2])) if len(sys.argv) > 2 and sys.argv[2].endswith(".json") else {}
size = float(sys.argv[-1]) if len(sys.argv) > 2 and not sys.argv[-1].endswith(".json") else 1.0
b = pcbnew.LoadBoard(path)
mm, T = pcbnew.FromMM, pcbnew.ToMM
outline = pcbnew.SHAPE_POLY_SET()
b.GetBoardPolygonOutlines(outline, False)

def rect(bb, grow=0.0):
    return (T(bb.GetLeft()) - grow, T(bb.GetTop()) - grow, T(bb.GetRight()) + grow, T(bb.GetBottom()) + grow)

def overlap(a, c):
    w = min(a[2], c[2]) - max(a[0], c[0])
    h = min(a[3], c[3]) - max(a[1], c[1])
    return w * h if w > 0 and h > 0 else 0.0

def inside(r, m=0.2):
    return all(outline.Contains(pcbnew.VECTOR2I(mm(x), mm(y))) for x in (r[0] - m, r[2] + m) for y in (r[1] - m, r[3] + m))

fps = sorted(b.GetFootprints(), key=lambda f: -f.GetCourtyard(pcbnew.F_CrtYd).BBox().GetArea())
pads = {lay: [rect(p.GetBoundingBox(), 0.1) for f in fps for p in f.Pads() if p.IsOnLayer(lay)]
        for lay in (pcbnew.F_Cu, pcbnew.B_Cu)}
bodies = {f.GetReference(): rect(f.GetCourtyard(pcbnew.B_CrtYd if f.IsFlipped() else pcbnew.F_CrtYd).BBox()) for f in fps}
placed = {pcbnew.F_SilkS: [], pcbnew.B_SilkS: []}
# board texts and footprint silkscreen already on each side
for d in b.GetDrawings():
    if isinstance(d, pcbnew.PCB_TEXT) and d.GetLayer() in placed:
        placed[d.GetLayer()].append(rect(d.GetBoundingBox(), 0.15))
fp_silk = {pcbnew.F_SilkS: [], pcbnew.B_SilkS: []}
for f in fps:
    for it in f.GraphicalItems():
        if it.GetLayer() in fp_silk:
            fp_silk[it.GetLayer()].append(rect(it.GetBoundingBox(), 0.1))

for f in fps:
    ref = f.Reference()
    back = f.IsFlipped()
    silk, cu = (pcbnew.B_SilkS, pcbnew.B_Cu) if back else (pcbnew.F_SilkS, pcbnew.F_Cu)
    ref.SetLayer(silk)
    ref.SetVisible(True)
    ref.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
    ref.SetTextThickness(mm(max(0.16, size * 0.16)))
    ref.SetKeepUpright(True)
    if fixed.get(f.GetReference()) == "hide":
        ref.SetVisible(False)
        print(f"{f.GetReference():4} hidden")
        continue
    if f.GetReference() in fixed:
        x, y, rot = fixed[f.GetReference()][:3]
        if fixed[f.GetReference()][3:] == ["B"]:
            silk = pcbnew.B_SilkS
            ref.SetLayer(silk)
            ref.SetMirrored(True)
        ref.SetTextAngleDegrees(rot)
        ref.SetTextPos(pcbnew.VECTOR2I(mm(x), mm(y)))
        r = rect(ref.GetBoundingBox())
        placed[silk].append((r[0] - 0.15, r[1] - 0.15, r[2] + 0.15, r[3] + 0.15))
        print(f"{f.GetReference():4} at ({x:.2f}, {y:.2f}) rot {rot:2}  (fixed)" + ("" if inside(r, 0.0) else "  OUTSIDE THE BOARD"))
        continue
    body = bodies[f.GetReference()]
    cx, cy = (body[0] + body[2]) / 2, (body[1] + body[3]) / 2
    best = None
    for rot in (0, 90):
        ref.SetTextAngleDegrees(rot)
        for i in range(-16, 17):
            for j in range(-16, 17):
                x, y = cx + i * 0.25, cy + j * 0.25
                ref.SetTextPos(pcbnew.VECTOR2I(mm(x), mm(y)))
                r = rect(ref.GetBoundingBox())
                if not inside(r) or any(overlap(r, o) > 0 for o in placed[silk]):
                    continue
                area = (r[2] - r[0]) * (r[3] - r[1])
                score = 40 * sum(overlap(r, p) for p in pads[cu]) / area
                score += 10 * sum(overlap(r, o) for k, o in bodies.items() if k != f.GetReference()) / area
                score += 3 * overlap(r, body) / area
                score += 4 * sum(overlap(r, s) for s in fp_silk[silk]) / area
                gx = max(body[0] - r[2], r[0] - body[2], 0)
                gy = max(body[1] - r[3], r[1] - body[3], 0)
                score += 2 * (gx + gy) + 0.2 * rot / 90
                if best is None or score < best[0]:
                    best = (score, x, y, rot, r)
    if best is None:
        print(f"{f.GetReference()}: no spot inside the board, left on the fab layer")
        ref.SetLayer(pcbnew.B_Fab if back else pcbnew.F_Fab)
        continue
    score, x, y, rot, r = best
    ref.SetTextAngleDegrees(rot)
    ref.SetTextPos(pcbnew.VECTOR2I(mm(x), mm(y)))
    placed[silk].append((r[0] - 0.15, r[1] - 0.15, r[2] + 0.15, r[3] + 0.15))
    print(f"{f.GetReference():4} at ({x:.2f}, {y:.2f}) rot {rot:2}  score {score:.2f}")
# Footprint outline lines give way to the texts: a silkscreen segment that runs into a reference or
# board text is cut back to 0.1 mm from it.
texts = [d for d in b.GetDrawings() if isinstance(d, pcbnew.PCB_TEXT) and d.GetLayer() in placed]
texts += [f.Reference() for f in fps if f.Reference().IsVisible() and f.Reference().GetLayer() in placed]
cut = 0
segments = [(f, g) for f in fps for g in f.GraphicalItems()      # collected before any change: the
            if g.GetLayer() in placed and isinstance(g, pcbnew.PCB_SHAPE)  # bindings fail on a footprint's
            and g.GetShape() == pcbnew.SHAPE_T_SEGMENT]                 # list once it has changed
for f, g in segments:
    if True:
        near = [t for t in texts if t.GetLayer() == g.GetLayer()
                and g.GetEffectiveShape(g.GetLayer()).Collide(t.GetEffectiveShape(t.GetLayer()), mm(0.1))]
        if not near:
            continue
        a, e = g.GetStart(), g.GetEnd()
        n = 200
        ok = []
        for i in range(n + 1):
            p_ = pcbnew.VECTOR2I(int(a.x + (e.x - a.x) * i / n), int(a.y + (e.y - a.y) * i / n))
            ok.append(not any(t.GetEffectiveShape(t.GetLayer()).Collide(p_, mm(0.1) + int(g.GetWidth() / 2)) for t in near))
        runs, start = [], None
        for i, v in enumerate(ok + [False]):
            if v and start is None:
                start = i
            if not v and start is not None:
                if i - 1 > start:
                    runs.append((start / n, (i - 1) / n))
                start = None
        f.Remove(g)
        for t0, t1 in runs:
            if (t1 - t0) * (e - a).EuclideanNorm() < mm(1.0):       # no stubs left beside a text
                continue
            s2 = pcbnew.PCB_SHAPE(f)
            s2.SetShape(pcbnew.SHAPE_T_SEGMENT); s2.SetLayer(g.GetLayer()); s2.SetWidth(g.GetWidth())
            s2.SetStart(pcbnew.VECTOR2I(int(a.x + (e.x - a.x) * t0), int(a.y + (e.y - a.y) * t0)))
            s2.SetEnd(pcbnew.VECTOR2I(int(a.x + (e.x - a.x) * t1), int(a.y + (e.y - a.y) * t1)))
            f.Add(s2)
        cut += 1
print("footprint outline segments cut back from texts:", cut)
b.Save(path)
