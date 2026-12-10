"""MCP operations that place the ESP32-S3-MINI-1 dongle board (run with mcpc.py batch)."""
import json

PCB = "/work/s3mini/riden-dongle-s3mini.kicad_pcb"
X0, Y0, W, H = 100.0, 100.0, 44.0, 26.0
ops = []

def op(_tool, **kw):
    kw["pcb_path"] = PCB
    ops.append([_tool, kw])

def at(ref, x, y, rot=0):
    op("move_footprint", reference=ref, x=x, y=y, rotation=rot)

for (x1, y1, x2, y2) in [(X0, Y0, X0 + W, Y0), (X0 + W, Y0, X0 + W, Y0 + H), (X0 + W, Y0 + H, X0, Y0 + H), (X0, Y0 + H, X0, Y0)]:
    op("add_pcb_line", x1=x1, y1=y1, x2=x2, y2=y2, layer="Edge.Cuts", width=0.1)

# Module: antenna over the top edge (footprint y = -5.25 is where the antenna starts).
at("U1", 111.7, Y0 + 5.75)  # antenna starts 0.5 mm inside the edge: GND pads keep 0.9 mm
at("C4", 102.0, 103.6, 90)     # 10 uF at the 3V3 pin
at("C5", 102.0, 106.4, 90)     # 100 nF at the 3V3 pin
# Header at the bottom-left edge, as on the original dongle.
at("J1", 102.0, Y0 + H)
at("D1", 113.6, 120.6)         # PSU 5 V -> VIN
# UART series resistors and EN network on the module's right side
at("R4", 121.0, 107.0, 90)
at("R5", 122.4, 107.0, 90)
at("R3", 121.0, 101.8, 90)
at("C1", 122.4, 101.8, 90)
# Regulator and its capacitors
at("U2", 128.4, 104.2, 0)
at("C2", 125.4, 107.4, 90)
at("C3", 131.6, 104.2, 90)
# USB-C on the right edge, opening outwards; CC resistors and VBUS diode next to it
at("J2", 140.4, 113.0, 90)
at("R1", 133.4, 114.25, 180)   # CC1 (J2.A5 at y 114.25)
at("R2", 133.4, 111.25, 180)   # CC2 (J2.B5 at y 111.25)
at("D2", 132.0, 108.4, 90)
# Buttons along the bottom (only needed when flashing)
at("SW1", 123.0, 121.8)
at("SW2", 131.0, 121.8)
# Status LED in the top-right corner (outside the PSU)
at("D3", 141.2, 102.6)
at("C6", 138.4, 102.6, 90)

# Silkscreen
for i, (t, b) in enumerate([("NC", "NC"), ("3V3", "RX"), ("EN", "TX"), ("GND", "5V")]):
    x = 102.0 + i * 2.54
    op("add_pcb_text", text=t, x=x, y=Y0 + H - 5.6, layer="F.SilkS", rotation=90)
    op("add_pcb_text", text=b, x=x, y=Y0 + H - 5.6, layer="B.SilkS", rotation=90)
op("add_pcb_text", text="BOOT", x=123.0, y=118.2, layer="F.SilkS")
op("add_pcb_text", text="RESET", x=131.0, y=118.2, layer="F.SilkS")
op("add_pcb_text", text="Riden RD60xx dongle", x=130.0, y=102.6, layer="B.SilkS")
op("add_pcb_text", text="ESP32-S3-MINI-1 v1.0", x=130.0, y=104.4, layer="B.SilkS")
op("add_pcb_text", text="petzah/esp32s3-riden", x=130.0, y=106.2, layer="B.SilkS")
op("add_pcb_text", text="ANTENNA SIDE UP", x=111.7, y=102.0, layer="B.SilkS")

corners = [{"x": X0, "y": Y0}, {"x": X0 + W, "y": Y0}, {"x": X0 + W, "y": Y0 + H}, {"x": X0, "y": Y0 + H}]
op("add_copper_zone", net_name="/GND", layer="F.Cu", corners=corners, clearance=0.3)
op("add_copper_zone", net_name="/GND", layer="B.Cu", corners=corners, clearance=0.3)
op("set_net_class", name="Power", nets=["/PSU_5V", "/VBUS", "/VIN_5V", "/+3V3", "/GND"], track_width=0.5, clearance=0.2)
op("set_net_class", name="Default", nets=["/EN", "/IO0", "/USB_DP", "/USB_DM", "/CC1", "/CC2", "/ESP_TX", "/ESP_RX",
                                          "/UART_TX", "/UART_RX", "/LED_DIN"], track_width=0.25, clearance=0.2)
json.dump(ops, open(__file__.replace(".py", ".ops.json"), "w"))
print(len(ops), "ops")
