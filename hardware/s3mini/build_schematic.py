"""MCP operations that build the ESP32-S3-MINI-1 dongle schematic (run with mcpc.py batch)."""
import json

SCH = "/work/s3mini/riden-dongle-s3mini.kicad_sch"
PRO = "/work/s3mini/riden-dongle-s3mini.kicad_pro"
ops = []

def place(lib_id, ref, value, x, y, rot=0, footprint=None, lcsc=None, desc=None):
    ops.append(["place_component", {"lib_id": lib_id, "reference": ref, "value": value, "x": x, "y": y,
                                     "rotation": rot, "schematic_path": SCH, "project_path": PRO}])
    for key, val in (("Footprint", footprint), ("LCSC", lcsc), ("Description", desc)):
        if val:
            ops.append(["set_component_property", {"reference": ref, "key": key, "value": val, "schematic_path": SCH}])

R0402, C0402, C0603 = "Resistor_SMD:R_0402_1005Metric", "Capacitor_SMD:C_0402_1005Metric", "Capacitor_SMD:C_0603_1608Metric"

place("RF_Module:ESP32-S3-MINI-1", "U1", "ESP32-S3-MINI-1-N8", 152.4, 101.6, footprint="RF_Module:ESP32-S2-MINI-1", lcsc="C2913206",
      desc="ESP32-S3-MINI-1-N8 (PCB antenna). Same footprint takes ESP32-S3-MINI-1U-N8 (U.FL, LCSC C2980299)")
place("Connector_Generic:Conn_02x04_Odd_Even", "J1", "Riden dongle header", 50.8, 101.6,
      footprint="riden_dongle:Riden_Header_2x04_P2.54mm_EdgeStraddle",
      desc="2x4 2.54 mm male header straddling the board edge (hand-soldered). Top: 1 NC, 3 3V3, 5 EN, 7 GND; bottom: 2 NC, 4 RX, 6 TX, 8 5V")
place("Connector:USB_C_Receptacle_USB2.0_16P", "J2", "USB-C", 50.8, 160.0, footprint="Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12", lcsc="C165948",
      desc="USB-C for flashing and power (not at the same time as the PSU: both are diode-isolated anyway)")
place("Regulator_Linear:AP2112K-3.3", "U2", "AP2112K-3.3", 101.6, 50.8, footprint="Package_TO_SOT_SMD:SOT-23-5", lcsc="C51118")
place("Device:D_Schottky", "D1", "B5819W", 76.2, 45.72, footprint="Diode_SMD:D_SOD-123", lcsc="C8598", desc="PSU 5 V into the regulator")
place("Device:D_Schottky", "D2", "B5819W", 76.2, 58.42, footprint="Diode_SMD:D_SOD-123", lcsc="C8598", desc="USB VBUS into the regulator")
place("Device:C", "C2", "10uF", 88.9, 63.5, footprint=C0603, lcsc="C19702")
place("Device:C", "C3", "10uF", 116.84, 63.5, footprint=C0603, lcsc="C19702")
place("Device:C", "C4", "10uF", 127.0, 63.5, footprint=C0603, lcsc="C19702", desc="module 3V3 bulk")
place("Device:C", "C5", "100nF", 134.62, 63.5, footprint=C0402, lcsc="C1525", desc="module 3V3 decoupling")
place("Device:R", "R3", "10k", 101.6, 132.08, footprint=R0402, lcsc="C25744", desc="EN pull-up")
place("Device:C", "C1", "1uF", 109.22, 144.78, footprint=C0402, lcsc="C52923", desc="EN delay")
place("Switch:SW_Push", "SW1", "BOOT", 101.6, 157.48, footprint="Button_Switch_SMD:SW_Push_1P1T_XKB_TS-1187A", lcsc="C318884", desc="IO0 to GND: hold while resetting for download mode")
place("Switch:SW_Push", "SW2", "RESET", 121.92, 157.48, footprint="Button_Switch_SMD:SW_Push_1P1T_XKB_TS-1187A", lcsc="C318884", desc="EN to GND")
place("Device:R", "R1", "5.1k", 30.48, 182.88, footprint=R0402, lcsc="C25905", desc="CC1 pull-down (USB-C sink)")
place("Device:R", "R2", "5.1k", 40.64, 182.88, footprint=R0402, lcsc="C25905", desc="CC2 pull-down (USB-C sink)")
place("Device:R", "R4", "100", 88.9, 101.6, rot=90, footprint=R0402, lcsc="C25076", desc="UART TX series resistor")
place("Device:R", "R5", "100", 88.9, 111.76, rot=90, footprint=R0402, lcsc="C25076", desc="UART RX series resistor")
place("LED:WS2812B-2020", "D3", "WS2812B-2020", 203.2, 63.5, footprint="LED_SMD:LED_WS2812B-2020_PLCC4_2.0x2.0mm", lcsc="C52917434",
      desc="status LED on GPIO48, as on the Super Mini (WS2812B-2020-V6; check pin order against its datasheet)")
place("Device:C", "C6", "100nF", 215.9, 63.5, footprint=C0402, lcsc="C1525")
json.dump(ops, open(__file__.replace(".py", ".ops.json"), "w"))
print(len(ops), "ops")
