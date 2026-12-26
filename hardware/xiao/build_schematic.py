"""MCP operations that build the XIAO ESP32S3 carrier schematic (run with tools/mcpc.py batch)."""
import json

SCH = "/work/xiao/riden-dongle-xiao.kicad_sch"
PRO = "/work/xiao/riden-dongle-xiao.kicad_pro"
ops = []

def place(lib_id, ref, value, x, y, rot=0, footprint=None, lcsc=None, desc=None):
    ops.append(["place_component", {"lib_id": lib_id, "reference": ref, "value": value, "x": x, "y": y,
                                     "rotation": rot, "schematic_path": SCH, "project_path": PRO}])
    for key, val in (("Footprint", footprint), ("LCSC", lcsc), ("Description", desc)):
        if val:
            ops.append(["set_component_property", {"reference": ref, "key": key, "value": val, "schematic_path": SCH}])

place("Connector_Generic:Conn_02x04_Odd_Even", "J1", "Riden dongle header", 50.8, 101.6,
      footprint="riden_dongle:Riden_Header_2x04_P2.54mm_EdgeStraddle",
      desc="2x4 2.54 mm male header straddling the board edge (hand-soldered). Top: 1 NC, 3 3V3, 5 EN, 7 GND; bottom: 2 NC, 4 RX, 6 TX, 8 5V")
# Seeed numbering, counter-clockwise: 1-7 = D0-D6, 8-14 = D7, D8, D9, D10, 3V3, GND, 5V
place("Connector_Generic:Conn_02x07_Counter_Clockwise", "U1", "Seeed XIAO ESP32S3", 152.4, 101.6,
      footprint="riden_dongle:Seeed_XIAO_ESP32S3_THT",
      desc="Seeed Studio XIAO ESP32S3 (hand-soldered, not assembled). 1 D0/GPIO1, 7 D6/TX/GPIO43, 8 D7/RX/GPIO44, 12 3V3, 13 GND, 14 5V (= USB VBUS)")
place("Device:Polyfuse", "F1", "500mA/1A PTC", 76.2, 88.9, footprint="Fuse:Fuse_0805_2012Metric", lcsc="C269104",
      desc="Resettable PTC 0805: 500 mA hold, 1 A trip, 100 ms, 6 V (alt.: Littelfuse 0805L050WR, C207022)")
# Status LED as on the other boards, but on D10 = GPIO9 (the XIAO does not bring out GPIO48)
place("LED:WS2812B-2020", "D1", "WS2812B-2020", 101.6, 88.9, footprint="LED_SMD:LED_WS2812B-2020_PLCC4_2.0x2.0mm", lcsc="C52917434",
      desc="status LED on D10 = GPIO9, powered from the XIAO's 3V3 (WS2812B-2020-V6; check pin order against its datasheet)")
place("Jumper:SolderJumper_2_Open", "JP1", "EN_SENSE", 101.6, 127.0, footprint="Jumper:SolderJumper-2_P1.3mm_Open_RoundedPad1.0x1.5mm",
      desc="Open by default (on the back). Bridge to read the PSU's EN line on GPIO1 (measure EN first: max 3.3 V)")
# ERC: the PSU supply, GND and the XIAO's 3V3 come from outside the sheet
for ref, x in (("#FLG01", 60.96), ("#FLG02", 81.28), ("#FLG03", 101.6)):
    ops.append(["add_power_symbol", {"lib_id": "power:PWR_FLAG", "reference": ref, "x": x, "y": 63.5, "rotation": 0,
                                     "schematic_path": SCH, "project_path": PRO}])
json.dump(ops, open(__file__.replace(".py", ".ops.json"), "w"))
print(len(ops), "ops")
