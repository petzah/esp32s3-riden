"""Places the parts in the header strip and routes the XIAO carrier by hand (run in the KiCad
container): python3 /work/xiao/route.py

The XIAO's USB-C points left, over the header strip. J2 (2.95 mm high) is at the top edge there, with
its housing to y 105: a wide USB-C plug may touch it, so flash the XIAO before soldering it on.
Behind the XIAO is a column of parts: LED D1 in the top right corner, without GND pour under it (it is
soldered on a hot plate); then C2 (47 uF), C1, U2 (TMP1075, V+ toward C1), R1 (SDA) and R2 (SCL).
Between J2 and the XIAO's USB-C, at the top edge: the Schottky diode D2.
- 5V: B.Cu from the header to a via, F.Cu up along the XIAO's edge to D2, on to the 5V pin (0.6 mm).
- J2: SDA and SCL on F.Cu to vias, 3V3 from a via below J2.
- RX, TX, SCL, SDA, and 3V3 for J2: nested on B.Cu, to their XIAO pins at 45 degrees.
- To the column: F.Cu from the XIAO's pins, LED_DIN and 3V3 at the top, SDA and SCL at the bottom.
The GND pour covers the whole board: the XIAO is used with an external antenna only.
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

def place(ref, x, y, rot):
    f = fps[ref]
    f.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
    f.SetOrientationDegrees(rot)

def track(net, pts, layer, w=TW):
    n = b.FindNet(net)
    for a, e in zip(pts, pts[1:]):
        if a == e:
            continue
        t = pcbnew.PCB_TRACK(b)
        t.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1]))); t.SetEnd(pcbnew.VECTOR2I(mm(e[0]), mm(e[1])))
        t.SetWidth(mm(w)); t.SetLayer(layer); t.SetNet(n); t.SetLocked(True); b.Add(t)

def via(net, p):
    v = pcbnew.PCB_VIA(b); v.SetPosition(pcbnew.VECTOR2I(mm(p[0]), mm(p[1])))
    v.SetDrill(mm(0.3)); v.SetWidth(pcbnew.F_Cu, mm(0.6)); v.SetNet(b.FindNet(net)); v.SetLocked(True); b.Add(v)

F, B = pcbnew.F_Cu, pcbnew.B_Cu
fps["U2"].SetLocalClearance(mm(0.15))   # its pads (0.65 mm pitch) are 0.15 mm apart; JLCPCB's limit is 0.127 mm
place("J2", 103.93, 103.3, 180)    # opening at the top edge; from the left: SCL, SDA, 3V3, GND
XB = pad("U1", "1")[0] + 18.12       # XIAO body's right edge
CX = XB + 2.05                       # the column's middle, as in layout.py
place("D2", 109.25, 102.65, 270)     # cathode at the top, beside the XIAO's 5V pin
place("D1", CX, 101.58, 180)         # DIN, VDD on the left
place("C2", CX, 104.17, 0)           # pad 1 (3V3) left
place("C1", CX, 106.24, 0)           # pad 1 (3V3) left, right above V+
U2_Y = 110.5
place("U2", CX, U2_Y, 90)             # V+ top left; SDA, SCL bottom left
place("R1", CX, 114.75, 180)          # pad 2 (SDA) left
place("R2", CX, 117.0, 180)          # pad 2 (SCL) left

rx_h, tx_h, v5_h = pad("J1", "4"), pad("J1", "6"), pad("J1", "8")      # bottom pads (B.Cu)
d4, d5, d6, d7 = (pad("U1", n) for n in "5678")
d10, p3v3, p5v = pad("U1", "11"), pad("U1", "12"), pad("U1", "14")
q_3v3, q_sda, q_scl = pad("J2", "2"), pad("J2", "3"), pad("J2", "4")
u_sda, u_scl, u_v = pad("U2", "1"), pad("U2", "2"), pad("U2", "8")
c_v, r1_v, r1_s, r2_v, r2_s = pad("C1", "1"), pad("R1", "1"), pad("R1", "2"), pad("R2", "1"), pad("R2", "2")
vdd, din = pad("D1", "4"), pad("D1", "3")

# 5V
V5 = (111.9, 113.6)
track("/+5V", [v5_h, (v5_h[0], V5[1] + 0.5), (v5_h[0] + 0.5, V5[1]), V5], B, PW)
via("/+5V", V5)
d2_k, d2_a = pad("D2", "1"), pad("D2", "2")
track("/+5V", [V5, (V5[0], d2_a[1] + 0.6), (V5[0] - 0.6, d2_a[1]), d2_a], F, PW)
track("/VBUS", [d2_k, (p5v[0] - (p5v[1] - d2_k[1]), d2_k[1]), p5v], F, PW)
# 3V3 to J2: B.Cu below the XIAO's 5V and GND pins, then up
V_Y, V_Y0, V_J2 = 102.35, 103.6, (q_3v3[0], 102.35)
track("/+3V3", [p3v3, (p3v3[0], V_Y0), (112.55, V_Y0), (112.55 - (V_Y0 - V_Y), V_Y), V_J2], B)
via("/+3V3", V_J2)
track("/+3V3", [V_J2, q_3v3], F)
# UART
RX_Y, TX_Y = 104.4, 106.0
track("/UART_RX", [rx_h, (rx_h[0], RX_Y), (d7[0] - (RX_Y - d7[1]), RX_Y), d7], B)
track("/UART_TX", [tx_h, (tx_h[0], TX_Y), (d6[0] - (d6[1] - TX_Y), TX_Y), d6], B)
# I2C from J2 to the XIAO: SDA inside SCL
SDA_V, SCL_V, SCL_Y, SDA_Y = (107.2, 107.3), (108.0, 108.0), 108.7, 110.3
track("/SDA", [q_sda, (q_sda[0], SDA_V[1] - 0.4), (q_sda[0] + 0.4, SDA_V[1]), SDA_V], F)
track("/SCL", [q_scl, (q_scl[0], SCL_V[1] - 0.4), (q_scl[0] + 0.4, SCL_V[1]), SCL_V], F)
via("/SDA", SDA_V); via("/SCL", SCL_V)
track("/SCL", [SCL_V, (SCL_V[0] + SCL_Y - SCL_V[1], SCL_Y), (d5[0] - (d5[1] - SCL_Y), SCL_Y), d5], B)
track("/SDA", [SDA_V, (SDA_V[0], SDA_Y - 0.5), (SDA_V[0] + 0.5, SDA_Y), (d4[0] - (d4[1] - SDA_Y), SDA_Y), d4], B)

# Parts column: LED data and 3V3
LD_Y = 102.8       # as close to the XIAO's pins as it goes, 3V3 right below it: more room for the GND pour
track("/LED_DIN", [d10, (d10[0], LD_Y - 0.4), (d10[0] + 0.4, LD_Y), (132.4 - (LD_Y - din[1]), LD_Y), (132.4, din[1]), din], F)
LV_Y = LD_Y + 0.52
track("/+3V3", [p3v3, (p3v3[0], LV_Y - 0.4), (p3v3[0] + 0.4, LV_Y), (c_v[0], LV_Y), c_v], F)
track("/+3V3", [(c_v[0], LV_Y), vdd], F)
# 3V3 on to V+, under U2 to a via, B.Cu to between R1 and R2
V_U2, V_R = (CX + 0.4, U2_Y), (r1_v[0], (r1_v[1] + r2_v[1]) / 2)
track("/+3V3", [c_v, u_v, (u_v[0], U2_Y - 0.5), (u_v[0] + 0.5, U2_Y), V_U2], F)
track("/+3V3", [V_U2, (V_U2[0], V_R[1] - (V_R[0] - V_U2[0])), V_R], B)
via("/+3V3", V_U2); via("/+3V3", V_R)
track("/+3V3", [r1_v, V_R, r2_v], F)
# I2C: to the pull-ups, SCL between R1's pads
track("/SDA", [d4, (d4[0], r1_s[1] + 0.4), (d4[0] + 0.4, r1_s[1]), r1_s, u_sda], F)
track("/SCL", [d5, (d5[0], 115.4), (130.4, 115.4), (130.4 + r2_s[1] - 115.4, r2_s[1]), r2_s, (CX, r2_s[1] - (CX - r2_s[0])), (CX, u_scl[1] + 1.2), (u_scl[0], u_scl[1] + 1.2 - (CX - u_scl[0])), u_scl], F)
# GND vias for the back pour, which the tracks cut into bands: without its own via a band is dropped
# (the stitching grid skips the texts). Below SDA, SDA-SCL, SCL-TX, TX-RX, RX-3V3; then the column
for g in [(113.5, 112.1), (117.2, 113.2), (113.3, 109.5), (116.2, 109.5), (109.3, 107.35), (122.3, 111.3),
          (114.7, 105.2), (123.4, 108.95), (105.21, 112.7), (105.6, 103.35),
          (CX + 0.15, 105.2), (127.5, 111.5), (130.6, 113.0), (CX - 0.5, U2_Y + 0.72)]:
    via("/GND", g)

# D1: no pour under it on either layer, so that a hot plate heats it quickly; GND by a track to C2
g1, g2 = pad("D1", "2"), pad("C2", "2")
track("/GND", [g1, (CX, g1[1]), (CX, g2[1] - (g2[0] - CX)), g2], F)
box = b.GetBoardEdgesBoundingBox()
a = pcbnew.ZONE(b)
a.SetIsRuleArea(True); a.SetZoneName("LED_NO_FILL")
ls = pcbnew.LSET(); ls.AddLayer(F); ls.AddLayer(B); a.SetLayerSet(ls)
a.SetDoNotAllowZoneFills(True); a.SetDoNotAllowVias(True)
a.SetDoNotAllowTracks(False); a.SetDoNotAllowPads(False); a.SetDoNotAllowFootprints(False)
ol = a.Outline(); ol.NewOutline()
x0, x1, y0, y1 = XB + 0.2, T(box.GetRight()), T(box.GetTop()), 103.1
for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)):
    ol.Append(mm(x), mm(y))
b.Add(a)
for f in fps.values():
    f.SetLocked(True)
b.Save(PATH)
print("placed and routed; board", round(T(box.GetWidth()), 2), "x", round(T(box.GetHeight()), 2))
