"""Places F1, the LED D1 and JP1 and routes the XIAO carrier by hand (run in the KiCad container):
python3 /work/xiao/route.py

The XIAO's USB-C points left, over the header strip: a plug lies above the strip's middle
(y about 103-115), so F1 and the LED sit in the strip's top band and only flat copper (tracks, the
header pads, JP1 on the back) is under the plug.

Header (bottom edge, left): top pads 3V3 (NC), EN, GND on F.Cu; bottom pads RX, TX, 5V on B.Cu.
- 5V: B.Cu to a via 2.4 mm above the header pad, F.Cu straight up into F1 (top band), F1 to the XIAO's 5V pin.
- RX: B.Cu straight up the strip, along under the XIAO, 45 degrees into D7 (GPIO44, top right).
- TX: B.Cu up, along under the XIAO, 45 degrees into D6 (GPIO43, bottom right).
- EN: F.Cu to a via between the header pads, B.Cu through JP1 (back, open) into D0 (GPIO1).
- LED: VDD from the XIAO's 3V3 pin and DIN from D10 (GPIO9) along B.Cu under the XIAO's top row,
  vias next to the LED, F.Cu into its pads; GND from the pour.
Signals 0.3 mm, the power path 0.6 mm. A rule area keeps the pours and vias away from F1; another
keeps both layers free of pour from the right edge to the XIAO's last two pin columns (antenna end
of a XIAO C5/C6).
"""
import pcbnew

PATH = "/work/xiao/riden-dongle-xiao.kicad_pcb"
TW, PW = 0.3, 0.6
b = pcbnew.LoadBoard(PATH)
mm = pcbnew.FromMM
T = pcbnew.ToMM
fps = {f.GetReference(): f for f in b.GetFootprints()}

def pad(ref, num):
    p = next(p for p in fps[ref].Pads() if p.GetNumber() == num).GetPosition()
    return round(T(p.x), 4), round(T(p.y), 4)

def place(ref, x, y, rot, back=False):
    f = fps[ref]
    if back and not f.IsFlipped():
        f.Flip(f.GetPosition(), pcbnew.FLIP_DIRECTION_TOP_BOTTOM)
    f.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
    f.SetOrientationDegrees(rot)

def track(net, pts, layer, w=TW):
    n = b.FindNet(net)
    for a, e in zip(pts, pts[1:]):
        t = pcbnew.PCB_TRACK(b)
        t.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1]))); t.SetEnd(pcbnew.VECTOR2I(mm(e[0]), mm(e[1])))
        t.SetWidth(mm(w)); t.SetLayer(layer); t.SetNet(n); t.SetLocked(True); b.Add(t)

def via(net, p):
    v = pcbnew.PCB_VIA(b); v.SetPosition(pcbnew.VECTOR2I(mm(p[0]), mm(p[1])))
    v.SetDrill(mm(0.3)); v.SetWidth(pcbnew.F_Cu, mm(0.6)); v.SetNet(b.FindNet(net)); v.SetLocked(True); b.Add(v)

F, B = pcbnew.F_Cu, pcbnew.B_Cu
rx_h, tx_h, v5_h = pad("J1", "4"), pad("J1", "6"), pad("J1", "8")      # bottom pads (B.Cu)
en_h = pad("J1", "5")                                                    # top pad (F.Cu)
d0, d6, d7 = pad("U1", "1"), pad("U1", "7"), pad("U1", "8")
p3v3, p5v, d10 = pad("U1", "12"), pad("U1", "14"), pad("U1", "11")
TOP = p5v[1]                               # the XIAO's top pin row = F1's and the LED's band

# F1 in the top band, its courtyard clear of the XIAO's; the LED left of it, vias between them
place("F1", 109.0, TOP, 0)                 # pad 1 (from the PSU) left, pad 2 right toward the 5V pin
place("D1", 103.0, TOP + 0.38, 0)          # pads 4 VDD / 3 DIN on the right
f1a, f1b = pad("F1", "1"), pad("F1", "2")
vdd, din = pad("D1", "4"), pad("D1", "3")
ENX = (en_h[0] + v5_h[0]) / 2              # between the header's EN and GND / TX and 5V pads
JP_Y = 111.0                               # JP1 and the EN line, above the 5V via
place("JP1", 111.3, JP_Y, 0, back=True)
j1, j2 = pad("JP1", "1"), pad("JP1", "2")
if j1[0] > j2[0]:                          # PSU_EN (pad 1) on the left
    place("JP1", 111.3, JP_Y, 180, back=True)
    j1, j2 = pad("JP1", "1"), pad("JP1", "2")

# 5V
V5 = (v5_h[0], 112.4)                     # 2.4 mm of track above the header pad (solder heat)
track("/VIN_PSU", [v5_h, V5], B, PW)
via("/VIN_PSU", V5)
jog = V5[0] - f1a[0]
track("/VIN_PSU", [V5, (V5[0], f1a[1] + 1.0 + jog), (f1a[0], f1a[1] + 1.0), f1a], F, PW)
track("/+5V", [f1b, p5v], F, PW)
# LED: VDD and DIN on B.Cu low enough under the top row that the pour reaches the GND pin;
# vias below-left of F1's rule area
VDD_Y, DIN_Y = 103.75, 104.45
vv, dv = (107.0, VDD_Y), (106.3, DIN_Y)
track("/+3V3", [vdd, (vv[0] - (vv[1] - vdd[1]), vdd[1]), vv], F)
track("/LED_DIN", [din, (dv[0] - (dv[1] - din[1]), din[1]), dv], F)
via("/+3V3", vv); via("/LED_DIN", dv)
track("/+3V3", [vv, (p3v3[0], VDD_Y), p3v3], B)
track("/LED_DIN", [dv, (d10[0], DIN_Y), d10], B)
# RX: straight up, along under the XIAO with pour on both sides, 45 degrees up into D7
RX_Y = 106.2
track("/UART_RX", [rx_h, (rx_h[0], RX_Y), (d7[0] - (RX_Y - d7[1]), RX_Y), d7], B)
# TX: up, along under the XIAO, 45 degrees down into D6
TX_Y = 108.4
track("/UART_TX", [tx_h, (tx_h[0], TX_Y), (d6[0] - (d6[1] - TX_Y), TX_Y), d6], B)
# EN: header -> via -> B.Cu over the 5V via -> JP1 (back) -> D0
EN_Y = j1[1]
via("/PSU_EN", (ENX, en_h[1]))
track("/PSU_EN", [en_h, (ENX, en_h[1])], F)
track("/PSU_EN", [(ENX, en_h[1]), (ENX, EN_Y), j1], B)
track("/EN_SENSE", [j2, (d0[0] - 1.0, EN_Y), (d0[0], EN_Y + 1.0), d0], B)

# GND vias for the back pour between RX and TX, which lies under the titles (the grid skips them):
# one left of the TX riser, one at the right end between the two diagonals
for g in [(105.2, 108.0), (123.5, 108.9)]:
    via("/GND", g)

# EN-IO1 label right of JP1 (back)
t = pcbnew.PCB_TEXT(b); t.SetText("EN-IO1"); t.SetLayer(pcbnew.B_SilkS); t.SetMirrored(True)
t.SetPosition(pcbnew.VECTOR2I(mm(113.7), mm(JP_Y + 0.6))); t.SetTextAngleDegrees(90)
t.SetTextSize(pcbnew.VECTOR2I(mm(1.0), mm(1.0))); t.SetTextThickness(mm(0.15)); b.Add(t)

# F1 thermal rule area: no pour, no vias within 0.3 mm of its pads (both layers)
pads = [pd.GetBoundingBox() for pd in fps["F1"].Pads()]
KEEP = (min(T(q.GetLeft()) for q in pads) - 0.3, min(T(q.GetTop()) for q in pads) - 0.3,
        max(T(q.GetRight()) for q in pads) + 0.3, max(T(q.GetBottom()) for q in pads) + 0.3)
z = pcbnew.ZONE(b)
z.SetIsRuleArea(True); z.SetZoneName("F1_THERMAL")
ls = pcbnew.LSET(); ls.AddLayer(F); ls.AddLayer(B); z.SetLayerSet(ls)
z.SetDoNotAllowZoneFills(True); z.SetDoNotAllowVias(True)
z.SetDoNotAllowTracks(False); z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
ol = z.Outline(); ol.NewOutline()
for x, y in ((KEEP[0], KEEP[1]), (KEEP[2], KEEP[1]), (KEEP[2], KEEP[3]), (KEEP[0], KEEP[3])):
    ol.Append(mm(x), mm(y))
b.Add(z)

# Antenna keep-out: no pour and no vias on either layer from the board's right edge to between
# the XIAO's 3rd- and 2nd-last pin columns, under the end where a XIAO C5/C6 has its antenna
AX = (pad("U1", "5")[0] + pad("U1", "6")[0]) / 2      # between D4 and D5
X1, Y0, Y1 = T(b.GetBoardEdgesBoundingBox().GetRight()), T(b.GetBoardEdgesBoundingBox().GetTop()), \
    T(b.GetBoardEdgesBoundingBox().GetBottom())
a = pcbnew.ZONE(b)
a.SetIsRuleArea(True); a.SetZoneName("ANTENNA_KEEPOUT")
a.SetLayerSet(ls)
a.SetDoNotAllowZoneFills(True); a.SetDoNotAllowVias(True)
a.SetDoNotAllowTracks(False); a.SetDoNotAllowPads(False); a.SetDoNotAllowFootprints(False)
ol = a.Outline(); ol.NewOutline()
for x, y in ((AX, Y0), (X1, Y0), (X1, Y1), (AX, Y1)):
    ol.Append(mm(x), mm(y))
b.Add(a)
for f in fps.values():
    f.SetLocked(True)
b.Save(PATH)
print("F1", f1a, f1b, "LED VDD", vdd, "DIN", din, "JP1", j1, j2, "5V via", V5, "keep", [round(v, 2) for v in KEEP], "antenna x >=", AX)
