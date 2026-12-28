"""MCP operations that place the XIAO ESP32S3 carrier (run with tools/mcpc.py batch).

From the left: the header strip, the XIAO, the parts column.
- The header J1 is at the bottom edge, the STEMMA QT socket J2 above it at the top edge (cable out of
  the top edge). The 5 V diode D2 is right of it. The rest of the strip stays free, for the XIAO's USB cable.
- The XIAO is as close to the header as its courtyard allows, USB-C toward the header (left). Its D0-D6
  row is at the bottom (header) edge, the 5V-D7 row at the top.
- Behind the XIAO, from the top: LED D1, C2, C1, TMP1075 U2, R1, R2 (route.py places them).
"""
import json

PCB = "/work/xiao/riden-dongle-xiao.kicad_pcb"
M = 0.25                       # margin around the XIAO body
X0, Y0 = 100.0, 100.0          # board top-left
HDR_X = 101.4                  # header pin 1, as on the Super Mini carrier
BODY_L = 110.9                 # XIAO body left edge, right behind the header
U1X = BODY_L + 2.88            # origin = pin 1 (D0); rotation 90: body x = U1X-2.88 .. U1X+18.12
U1Y = Y0 + M + 16.51           # body y = U1Y-16.51 .. U1Y+1.27
COL_X = U1X + 18.12 + 2.05       # middle of the parts column
X1 = COL_X + 1.95              # right edge: 0.5 mm from the 0805 pads
Y1 = U1Y + 1.27 + M            # bottom (header) edge
LBL_Y = 113.0                  # header pin labels (rotated), just above the pads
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
    cx = 120.5
    y = 105.7                                # two blocks, centred between the pin rows
    for block in (["Riden RD60xx dongle", "XIAO carrier v1.2", "petzah/esp32s3-riden"],
                  ["Prototype/dev board for", "specialist/hobbyist use."]):
        for text in block:
            op("add_pcb_text", text=text, x=cx, y=y, layer="B.SilkS")
            y = round(y + 1.55, 2)
        y = round(y + 0.7, 2)
    op("add_pcb_text", text="I2C", x=101.35, y=106.9, layer="F.SilkS")
    corners = [{"x": X0, "y": Y0}, {"x": X1, "y": Y0}, {"x": X1, "y": Y1}, {"x": X0, "y": Y1}]
    op("add_copper_zone", net_name="/GND", layer="F.Cu", corners=corners, clearance=0.25)
    op("add_copper_zone", net_name="/GND", layer="B.Cu", corners=corners, clearance=0.25)
    json.dump(ops, open(__file__.replace(".py", ".ops.json"), "w"))
    print(f"board {X1 - X0:.2f} x {Y1 - Y0:.2f} mm; {len(ops)} ops")
