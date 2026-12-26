"""Routed board -> main file: GND vias, solid pad connections on the module, zone refill."""
import pcbnew, math
D = "/work/s3mini_easyeda/s3mini"
b = pcbnew.LoadBoard(D + "_routed.kicad_pcb"); mm, T = pcbnew.FromMM, pcbnew.ToMM
gnd = b.FindNet("GND"); code = gnd.GetNetCode()
for z in b.Zones():
    if not z.GetIsRuleArea(): z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
# nets routed completely by hand: drop the router's duplicates
HAND = {"D+", "D-", "RX", "TX", "VBUS", "EN", "Net-(USB1-CC1)", "Net-(USB1-CC2)"}
extra = [t for t in b.GetTracks() if t.GetNetname() in HAND and not t.IsLocked()]
print("router duplicates dropped:", len(extra), sorted({t.GetNetname() for t in extra}))
for t in extra: b.Remove(t)
tracks = [t for t in b.GetTracks()]; pads = [p for f in b.GetFootprints() for p in f.Pads()]
keep = [z for z in b.Zones() if z.GetIsRuleArea()]
vias = [t for t in tracks if isinstance(t, pcbnew.PCB_VIA)]
def ok(v, pitch):
    pos = v.GetPosition()
    if any(k.Outline().Collide(pos, mm(0.3)) for k in keep): return False
    if any((o.GetPosition() - pos).EuclideanNorm() < mm(pitch if o.GetNetCode() == code else 0.8) for o in vias): return False
    for lay in (pcbnew.F_Cu, pcbnew.B_Cu):
        s = v.GetEffectiveShape(lay)
        for t in tracks:
            if t.GetNetCode() != code and t.IsOnLayer(lay) and s.Collide(t.GetEffectiveShape(lay), mm(0.21)): return False
        for p in pads:
            if p.IsOnLayer(lay) and s.Collide(p.GetEffectiveShape(lay), mm(0.21)): return False
    return True
left = 0                                  # router neck-downs back to 0.3 mm where the 0.2 mm clearance allows it
for t in tracks:
    if isinstance(t, pcbnew.PCB_VIA) or t.IsLocked() or t.GetWidth() >= mm(0.3): continue
    old, lay = t.GetWidth(), t.GetLayer(); t.SetWidth(mm(0.3)); s = t.GetEffectiveShape(lay)
    if any(o.GetNetCode() != t.GetNetCode() and o.IsOnLayer(lay) and s.Collide(o.GetEffectiveShape(lay), mm(0.198)) for o in tracks + pads):
        t.SetWidth(old); left += 1; print("stays", round(T(old), 3), t.GetNetname(), round(T(t.GetLength()), 2), "mm long at", round(T(t.GetStart().x) - 130, 2), round(T(t.GetStart().y) - 93, 2))
n = 0
def grid(pitch, step, zone=(0, 0, 40, 17)):
    global n
    y = zone[1] + 0.6
    while y < zone[3] - 0.5:
        x = zone[0] + 0.6
        while x < zone[2] - 0.5:
            v = pcbnew.PCB_VIA(b); v.SetPosition(pcbnew.VECTOR2I(mm(130 + x), mm(93 + y))); v.SetDrill(mm(0.3)); v.SetWidth(pcbnew.F_Cu, mm(0.6)); v.SetNet(gnd)
            if ok(v, pitch): b.Add(v); vias.append(v); n += 1
            x += step
        y += step
grid(2.0, 0.1, (7.5, 0, 24.5, 17)); grid(2.8, 0.1)
pcbnew.ZONE_FILLER(b).Fill(b.Zones()); b.Save(D + ".kicad_pcb"); print("GND vias added:", n)
