"""MCP operations that place the Super Mini carrier (run with tools/mcpc.py batch).

The Super Mini lies along the header edge: USB-C toward the header, antenna at the far end.
Its long side sits on the bottom (header) edge; the board is the module's footprint plus the
header strip, with 0.25 mm margins.
"""
import json

PCB = "/work/supermini/riden-dongle-supermini.kicad_pcb"
M = 0.25                       # margin around the module body
X0, Y0 = 100.0, 100.0          # board top-left
HDR_X = 101.4                  # header pin 1, as close to the left edge as the plastic body allows
U1X = 112.6                    # module origin (pin 1); body x = U1X-1.59 .. U1X+21.91
U1Y = Y0 + M + 16.62           # body y = U1Y-16.62 .. U1Y+1.38 (rotation 90)
X1 = U1X + 21.91 + M           # right edge
Y1 = U1Y + 1.38 + M            # bottom (header) edge
ops = []

def op(_tool, **kw):
    kw["pcb_path"] = PCB
    ops.append([_tool, kw])

for (a, b, c, d) in [(X0, Y0, X1, Y0), (X1, Y0, X1, Y1), (X1, Y1, X0, Y1), (X0, Y1, X0, Y0)]:
    op("add_pcb_line", x1=a, y1=b, x2=c, y2=d, layer="Edge.Cuts", width=0.1)
op("move_footprint", reference="J1", x=HDR_X, y=Y1, rotation=0)
op("move_footprint", reference="U1", x=U1X, y=U1Y, rotation=90)   # USB-C left, antenna right
op("move_footprint", reference="D1", x=108.0, y=108.0, rotation=270)  # cathode up (to 5V pin 18)
for i, (t, b) in enumerate([("NC", "NC"), ("3V3", "RX"), ("EN", "TX"), ("GND", "5V")]):
    x = HDR_X + i * 2.54
    op("add_pcb_text", text=t, x=x, y=Y1 - 5.6, layer="F.SilkS", rotation=90)
    op("add_pcb_text", text=b, x=x, y=Y1 - 5.6, layer="B.SilkS", rotation=90)
cx = U1X + 8.4
op("add_pcb_text", text="Riden RD60xx dongle", x=cx, y=106.2, layer="B.SilkS")
op("add_pcb_text", text="SuperMini carrier v1.1", x=cx, y=108.2, layer="B.SilkS")
op("add_pcb_text", text="petzah/esp32s3-riden", x=cx, y=110.2, layer="B.SilkS")
op("add_pcb_text", text="ANTENNA", x=X1 - 3.0, y=(Y0 + Y1) / 2, layer="B.SilkS", rotation=90)
# no copper under the Super Mini's chip antenna (its far end, between the pin rows)
op("add_keepout_zone", corners=[{"x": U1X + 16.0, "y": U1Y - 14.3}, {"x": X1, "y": U1Y - 14.3},
                                {"x": X1, "y": U1Y - 0.9}, {"x": U1X + 16.0, "y": U1Y - 0.9}],
   layers=["F.Cu", "B.Cu"], no_tracks=True, no_vias=True, no_pads=False, no_copper_pour=True, no_footprints=False)
corners = [{"x": X0, "y": Y0}, {"x": X1, "y": Y0}, {"x": X1, "y": Y1}, {"x": X0, "y": Y1}]
op("add_copper_zone", net_name="/GND", layer="F.Cu", corners=corners, clearance=0.3)
op("add_copper_zone", net_name="/GND", layer="B.Cu", corners=corners, clearance=0.3)
json.dump(ops, open(__file__.replace(".py", ".ops.json"), "w"))
print(f"board {X1 - X0:.2f} x {Y1 - Y0:.2f} mm; {len(ops)} ops")
