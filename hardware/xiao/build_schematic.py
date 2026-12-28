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
# Status LED as on the other boards, but on D10 = GPIO9 (the XIAO does not bring out GPIO48)
place("LED:WS2812B-2020", "D1", "WS2812B-2020", 101.6, 88.9, footprint="LED_SMD:LED_WS2812B-2020_PLCC4_2.0x2.0mm", lcsc="C52917434",
      desc="status LED on D10 = GPIO9, powered from the XIAO's 3V3 (WS2812B-2020-V6; check pin order against its datasheet)")
# I2C on D4 (SDA) and D5 (SCL): on-board temperature sensor and a STEMMA QT / Qwiic socket, both on the XIAO's 3V3
place("Sensor_Temperature:TMP1075DGK", "U2", "TMP1075DGKR", 203.2, 88.9, footprint="Package_SO:VSSOP-8_3x3mm_P0.65mm", lcsc="C2864807",
      desc="I2C temperature sensor, address 0x48 (A0-A2 to GND)")
# Pin order of Adafruit's boards (STEMMA QT = Qwiic): 1 GND, 2 V+, 3 SDA, 4 SCL
place("Connector_Generic_MountingPin:Conn_01x04_MountingPin", "J2", "STEMMA QT", 254.0, 88.9,
      footprint="Connector_JST:JST_SH_SM04B-SRSS-TB_1x04-1MP_P1.00mm_Horizontal", lcsc="C160404",
      desc="STEMMA QT / Qwiic I2C socket (JST SH 1.0 mm, SM04B-SRSS-TB). 1 GND, 2 3V3, 3 SDA, 4 SCL")
for ref, y in (("R1", 127.0), ("R2", 139.7)):
    place("Device:R", ref, "10k", 203.2, y, rot=90, footprint="Resistor_SMD:R_0805_2012Metric", lcsc="C17414",
          desc="I2C pull-up to 3V3 (R1 SDA, R2 SCL)")
place("Device:C", "C1", "100nF", 203.2, 152.4, rot=90, footprint="Capacitor_SMD:C_0805_2012Metric", lcsc="C49678",
      desc="decoupling of the TMP1075, X7R 50 V")
place("Device:C", "C2", "47uF", 203.2, 165.1, rot=90, footprint="Capacitor_SMD:C_0805_2012Metric", lcsc="C16780",
      desc="3V3 buffer for the LED and the TMP1075, X5R 6.3 V, as on the S3-MINI board")
# Seeed asks for a diode between an external supply and the 5V pin (= USB VBUS): USB can't feed the PSU
place("Device:D_Schottky", "D2", "B5819W", 101.6, 152.4, footprint="Diode_SMD:D_SOD-123", lcsc="C8598",
      desc="Schottky 40 V 1 A, PSU 5 V to the XIAO's 5V pin. 1 K (XIAO), 2 A (PSU)")
# ERC: the PSU supply, GND and the XIAO's 3V3 come from outside the sheet
for ref, x in (("#FLG01", 60.96), ("#FLG02", 81.28), ("#FLG03", 101.6)):
    ops.append(["add_power_symbol", {"lib_id": "power:PWR_FLAG", "reference": ref, "x": x, "y": 63.5, "rotation": 0,
                                     "schematic_path": SCH, "project_path": PRO}])
json.dump(ops, open(__file__.replace(".py", ".ops.json"), "w"))
print(len(ops), "ops")
