"""Silkscreen and board limits. Lines >= 0.15 mm, kept 0.15 mm from pads and 0.2 mm from the edge; part names not
printed; titles and header legend on the back."""
import pcbnew
P = "/work/s3mini_easyeda/s3mini.kicad_pcb"
b = pcbnew.LoadBoard(P); mm, T = pcbnew.FromMM, pcbnew.ToMM
V = lambda x, y: pcbnew.VECTOR2I(mm(130 + x), mm(93 + y))
FS, BS = pcbnew.F_SilkS, pcbnew.B_SilkS
fps = list(b.GetFootprints()); pads = [p for f in fps for p in f.Pads()]
mask = {FS: (pcbnew.F_Mask, pcbnew.F_Cu), BS: (pcbnew.B_Mask, pcbnew.B_Cu)}
psh = {l: [p.GetEffectiveShape(mask[l][1]) for p in pads if p.IsOnLayer(mask[l][1])] for l in (FS, BS)}
def inside(x, y, m):                      # board coordinates
    return m <= x <= 40 - m and m <= y <= 17 - m
def clear(p, l, half):
    return inside(T(p.x) - 130, T(p.y) - 93, 0.2 + T(half)) and not any(s.Collide(p, mm(0.16) + half) for s in psh[l])
add, drop = [], []
for f in fps:
    for g in [x for x in f.GraphicalItems()]:
        l = g.GetLayer()
        if l not in psh or g.GetClass() not in ("PCB_SHAPE",): continue
        w = max(g.GetWidth(), mm(0.15)); g.SetWidth(w)
        bb = g.GetBoundingBox()
        if g.GetShape() != pcbnew.SHAPE_T_SEGMENT:
            hit = any(g.GetEffectiveShape(l).Collide(s, mm(0.16)) for s in psh[l])
            cs = [(T(x) - 130, T(y) - 93) for x in (bb.GetLeft(), bb.GetRight()) for y in (bb.GetTop(), bb.GetBottom())]
            if hit or not all(inside(x, y, 0.2) for x, y in cs): drop.append((f, g))
            continue
        a, e = g.GetStart(), g.GetEnd(); n = 100
        ok = [clear(pcbnew.VECTOR2I(int(a.x + (e.x - a.x) * i / n), int(a.y + (e.y - a.y) * i / n)), l, w // 2) for i in range(n + 1)]
        if all(ok): continue
        drop.append((f, g)); st = None
        for i, v in enumerate(ok + [False]):
            if v and st is None: st = i
            if not v and st is not None:
                if (i - 1 - st) / n * (e - a).EuclideanNorm() > mm(0.3): add.append((f, l, w, a, e, st / n, (i - 1) / n))
                st = None
for f, l, w, a, e, t0, t1 in add:
    s = pcbnew.PCB_SHAPE(f); s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetLayer(l); s.SetWidth(w)
    s.SetStart(pcbnew.VECTOR2I(int(a.x + (e.x - a.x) * t0), int(a.y + (e.y - a.y) * t0)))
    s.SetEnd(pcbnew.VECTOR2I(int(a.x + (e.x - a.x) * t1), int(a.y + (e.y - a.y) * t1))); f.Add(s)
def rect(bb): return (T(bb.GetLeft()) - 130, T(bb.GetTop()) - 93, T(bb.GetRight()) - 130, T(bb.GetBottom()) - 93)
def hit(a, c, m=0.0): return min(a[2], c[2]) - max(a[0], c[0]) > -m and min(a[3], c[3]) - max(a[1], c[1]) > -m
padr = {l: [rect(p.GetBoundingBox()) for p in pads if p.IsOnLayer(mask[l][1])] for l in (FS, BS)}
gone = {id(g) for _, g in drop}
lines = [rect(g.GetBoundingBox()) for f in fps for g in [x for x in f.GraphicalItems()] if g.GetLayer() == FS and id(g) not in gone
         and g.GetClass() == "PCB_SHAPE" and g.GetShape() == pcbnew.SHAPE_T_SEGMENT]
body = {f.GetReference(): rect(f.GetCourtyard(pcbnew.F_CrtYd).BBox()) for f in fps}
used = {FS: [], BS: []}
def board_text(s, x, y, l, size=1.0):
    t = pcbnew.PCB_TEXT(b); t.SetText(s); t.SetLayer(l); t.SetPosition(V(x, y)); t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
    t.SetTextThickness(mm(0.15)); t.SetMirrored(l == BS); b.Add(t); used[l].append(rect(t.GetBoundingBox()))
for n, s in enumerate(["Riden RD60xx dongle", "ESP32-S3-MINI-1U", "petzah/esp32s3-riden"]):
    board_text(s, 31.0, 3.0 + n * 1.8, BS)
board_text("this side: NC RX TX 5V", 28.0, 10.4, BS); board_text("front: NC 3V3 EN GND", 28.0, 12.2, BS)
board_text("B", 23.6, 4.75, FS)
for f in fps:                             # part names aren't printed (no room on the front): assembly drawing only
    r = f.Reference(); c = body[f.GetReference()]; r.SetVisible(True); f.Value().SetVisible(False)
    r.SetMirrored(False); r.SetLayer(pcbnew.F_Fab); r.SetPosition(V((c[0] + c[2]) / 2, (c[1] + c[3]) / 2))
ds = b.GetDesignSettings()
ds.m_CopperEdgeClearance = mm(0.2)        # JLCPCB minimum
ds.m_MinClearance = mm(0.15); ds.m_TrackMinWidth = mm(0.15)
for f, g in drop: f.Remove(g)
b.Save(P); print("silkscreen done")
