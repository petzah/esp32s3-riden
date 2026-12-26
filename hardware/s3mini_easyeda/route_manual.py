"""Hand-routed, locked parts: the USB-C escape (D+/D-/CC) and the module's ground vias. The autorouter does the rest.
Run in the KiCad container after layout.py."""
import pcbnew
P = "/work/s3mini_easyeda/s3mini.kicad_pcb"
b = pcbnew.LoadBoard(P); mm = pcbnew.FromMM
V = lambda x, y: pcbnew.VECTOR2I(mm(130 + x), mm(93 + y))
def path(net, pts, layer=pcbnew.F_Cu, w=0.3):
    for a, e in zip(pts, pts[1:]):
        t = pcbnew.PCB_TRACK(b); t.SetStart(V(*a)); t.SetEnd(V(*e)); t.SetWidth(mm(w)); t.SetLayer(layer)
        t.SetNet(b.FindNet(net)); t.SetLocked(True); b.Add(t)
def via(net, x, y):
    v = pcbnew.PCB_VIA(b); v.SetPosition(V(x, y)); v.SetDrill(mm(0.3)); v.SetWidth(pcbnew.F_Cu, mm(0.6))
    v.SetNet(b.FindNet(net)); v.SetLocked(True); b.Add(v)
W = 0.2                                  # inside the 0.5 mm pad pitch; everything else is 0.3 mm
path("D-", [(7.27, 5.79), (8.12, 5.79), (8.22, 5.69), (8.8, 5.69), (9.1, 5.99), (9.1, 6.6), (8.81, 6.89), (8.22, 6.89), (8.12, 6.79), (7.27, 6.79)], w=W)
path("D-", [(9.1, 6.6), (9.1, 7.6), (9.4, 7.9), (11.11, 7.9)], w=W); via("D-", 11.11, 7.9)
path("D+", [(7.27, 6.29), (8.5, 6.29)], w=W); via("D+", 8.5, 6.29)
path("D+", [(7.27, 7.29), (8.12, 7.29), (8.38, 7.55), (8.5, 7.55)], w=W); via("D+", 8.5, 7.55)
path("D+", [(8.5, 6.29), (8.5, 7.55)], pcbnew.B_Cu)
path("Net-(USB1-CC1)", [(7.27, 5.29), (8.2, 5.29), (8.64, 4.85), (10.13, 4.85)], w=W)
path("Net-(USB1-CC2)", [(7.27, 8.29), (8.2, 8.29), (8.83, 8.92), (10.13, 8.92)], w=W)
# UART out of the header: RX between the USB-C shell pad and the pads, TX beside it
RXX, TXX = 36.5, 37.2                    # lanes along y 12.5 / 13.1, up right of the module's ground pad
path("RX", [(3.56, 15.0), (3.56, 13.24), (3.78, 13.02), (7.1, 13.02), (7.6, 12.52), (35.5, 12.52), (RXX, 11.52), (RXX, 6.79)], pcbnew.B_Cu)
via("RX", RXX, 6.79); path("RX", [(RXX, 6.79), (39.26, 6.79)])
path("TX", [(6.1, 14.2), (6.7, 14.2), (7.83, 13.07), (35.78, 13.07), (TXX, 11.65), (TXX, 7.64)], pcbnew.B_Cu)
via("TX", TXX, 7.64); path("TX", [(TXX, 7.64), (39.26, 7.64)])
# D+ above D- on the back, then across the UART lanes on the front, straight into the module
path("D+", [(8.5, 7.55), (8.85, 7.2), (14.0, 7.2), (17.85, 11.05), (32.6, 11.05), (33.11, 11.56)], pcbnew.B_Cu)
via("D+", 33.11, 11.56); path("D+", [(33.11, 11.56), (33.11, 15.49)])
path("D-", [(11.11, 7.9), (13.9, 7.9), (17.7, 11.7), (32.26, 11.7)], pcbnew.B_Cu)
via("D-", 32.26, 11.7); path("D-", [(32.26, 11.7), (32.26, 15.49)])
# PSU 5 V: header pin 8 on the back -> via beside it -> fuse
path("VBUS", [(8.64, 14.6), (9.8, 14.6)], pcbnew.B_Cu); via("VBUS", 9.8, 14.6)
path("VBUS", [(9.8, 14.6), (9.8, 13.1), (11.4, 11.5), (11.83, 11.07), (12.12, 11.07)])
# USB VBUS: the upper pin joins the lower one on the back, clear of the lower GND pin
path("VBUS", [(7.27, 4.14), (8.36, 4.14), (8.6, 3.9)]); via("VBUS", 8.6, 3.9)
path("VBUS", [(8.6, 3.9), (7.6, 4.9), (7.6, 9.45), (8.75, 10.6)], pcbnew.B_Cu); via("VBUS", 8.75, 10.6)
path("VBUS", [(7.27, 8.94), (8.17, 8.94), (8.75, 9.52), (8.75, 10.6)])
path("VBUS", [(8.75, 10.6), (8.75, 11.3), (9.4, 11.95), (10.95, 11.95)])
# reset line: capacitor, pull-up and button joined above the button, so the ground below stays open
path("EN", [(16.7, 14.03), (17.3, 13.43), (20.6, 13.43), (21.22, 12.81), (21.22, 12.14)])
path("EN", [(20.6, 13.43), (22.74, 13.43), (23.26, 13.95), (23.26, 14.97)])
path("EN", [(39.26, 2.54), (37.6, 2.54)]); via("EN", 37.6, 2.54)
path("EN", [(37.6, 2.54), (38.1, 3.04), (38.1, 11.9), (34.9, 15.1), (24.35, 15.1)], pcbnew.B_Cu)
via("EN", 24.35, 15.1); path("EN", [(24.35, 15.1), (23.26, 15.1)])
path("+3V3", [(23.4, 9.0), (23.4, 12.14)])
# I2C leaves the module inwards
path("SDA", [(25.26, 10.19), (25.91, 10.19), (26.6, 9.5)]); via("SDA", 26.6, 9.5)
path("SCL", [(25.26, 11.04), (26.0, 11.04), (27.44, 9.6), (28.4, 9.6)]); via("SCL", 28.4, 9.6)
via("GND", 11.11, 5.95)                  # R1 / C3 ground
# module supply: from the regulator's tab straight up to pin 3; C1's ground straight to the regulator's
path("+3V3", [(23.3, 6.4), (24.375, 5.325), (24.375, 4.46), (24.595, 4.24), (25.26, 4.24)])
path("GND", [(14.11, 4.85), (15.2, 4.85), (15.6, 5.25), (16.78, 5.25)])
path("IO0", [(25.26, 5.09), (26.6, 5.09)]); via("IO0", 26.6, 5.09)
# module ground pad: vias in the gaps between its nine pads
for x in (31.435, 33.085):
    for y in (7.665, 9.315):
        via("GND", x, y)
exec(open("/work/s3mini_easyeda/route_extra.py").read()) if __import__("os").path.exists("/work/s3mini_easyeda/route_extra.py") else None
b.Save(P); print("manual routes done")
