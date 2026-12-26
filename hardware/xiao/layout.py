"""MCP operations that place the XIAO ESP32S3 carrier (run with tools/mcpc.py batch).

The XIAO lies along the header edge, right of the header strip, with its USB-C toward the header
(left), over the strip. Its D0-D6 row is at the bottom (header) edge, the 5V-D7 row at the top.
The board is the XIAO's outline plus the header strip, with 0.25 mm margins. F1 and the LED D1
sit in the strip's top band, above where a USB-C plug goes; JP1 is on the back (route.py places
them).
"""
import json

PCB = "/work/xiao/riden-dongle-xiao.kicad_pcb"
M = 0.25                       # margin around the XIAO body
X0, Y0 = 100.0, 100.0          # board top-left
HDR_X = 101.4                  # header pin 1, as on the Super Mini carrier
BODY_L = 111.0                 # XIAO body left edge (clear of the header's courtyard)
U1X = BODY_L + 2.88            # origin = pin 1 (D0); rotation 90: body x = U1X-2.88 .. U1X+18.12
U1Y = Y0 + M + 16.51           # body y = U1Y-16.51 .. U1Y+1.27
X1 = U1X + 18.12 + M           # right edge
Y1 = U1Y + 1.27 + M            # bottom (header) edge
LBL_Y = 111.0                  # header pin labels (rotated), between the vias and F1
ops = []

def op(_tool, **kw):
    kw["pcb_path"] = PCB
    ops.append([_tool, kw])

if __name__ == "__main__":
    for (a, b, c, d) in [(X0, Y0, X1, Y0), (X1, Y0, X1, Y1), (X1, Y1, X0, Y1), (X0, Y1, X0, Y0)]:
        op("add_pcb_line", x1=a, y1=b, x2=c, y2=d, layer="Edge.Cuts", width=0.1)
    op("move_footprint", reference="J1", x=HDR_X, y=Y1, rotation=0)
    op("move_footprint", reference="U1", x=U1X, y=U1Y, rotation=90)    # USB-C left, toward the header
    for i, (t, b) in enumerate([("NC", "NC"), ("3V3", "RX"), ("EN", "TX"), ("GND", "5V")]):
        x = HDR_X + i * 2.54
        op("add_pcb_text", text=t, x=x, y=LBL_Y, layer="F.SilkS", rotation=90)
        op("add_pcb_text", text=b, x=x, y=LBL_Y, layer="B.SilkS", rotation=90)
    cx = 118.0
    op("add_pcb_text", text="Riden RD60xx dongle", x=cx, y=103.4, layer="B.SilkS")
    op("add_pcb_text", text="XIAO-S3 carrier v1.1", x=cx, y=105.4, layer="B.SilkS")
    op("add_pcb_text", text="petzah/esp32s3-riden", x=cx, y=107.4, layer="B.SilkS")
    corners = [{"x": X0, "y": Y0}, {"x": X1, "y": Y0}, {"x": X1, "y": Y1}, {"x": X0, "y": Y1}]
    op("add_copper_zone", net_name="/GND", layer="F.Cu", corners=corners, clearance=0.25)
    op("add_copper_zone", net_name="/GND", layer="B.Cu", corners=corners, clearance=0.25)
    json.dump(ops, open(__file__.replace(".py", ".ops.json"), "w"))
    print(f"board {X1 - X0:.2f} x {Y1 - Y0:.2f} mm; {len(ops)} ops")
