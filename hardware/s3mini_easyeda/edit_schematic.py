"""MCP operations that complete the schematic imported from EasyEDA (run once with tools/mcpc.py batch):
I2C pull-ups R5 / R6, top-mount USB-C connector, LDO input capacitor C5, header J1, ERC power flags."""
import json
SCH, PRO = "/work/s3mini_easyeda/s3mini.kicad_sch", "/work/s3mini_easyeda/s3mini.kicad_pro"
ops = []
def place(lib_id, ref, value, x, y, footprint, lcsc=None, mpn=None):
    ops.append(["place_component", {"lib_id": lib_id, "reference": ref, "value": value, "x": x, "y": y, "schematic_path": SCH, "project_path": PRO}])
    for k, v in (("Footprint", footprint), ("Supplier Part", lcsc), ("Manufacturer Part", mpn)):
        if v:
            ops.append(["set_component_property", {"reference": ref, "key": k, "value": v, "schematic_path": SCH}])
def net(name, *pins):
    ops.append(["wire_pins_to_net", {"pins": [dict(zip(("reference", "pin"), p.split("."))) for p in pins], "label_text": name, "schematic_path": SCH}])
R0805 = "v2-easyedapro:R0805"
place("Device:R", "R5", "10k", 88.9, 124.46, R0805, "C17414", "0805W8F1002T5E")
place("Device:R", "R6", "10k", 101.6, 124.46, R0805, "C17414", "0805W8F1002T5E")
place("Device:C", "C5", "10uF", 88.9, 96.52, "v2-easyedapro:C0805", "C15850", "CL21A106KAYNNNE")
place("Connector_Generic:Conn_02x04_Odd_Even", "J1", "Riden dongle header", 99.06, 76.2, "riden_dongle:Riden_Header_2x04_P2.54mm_EdgeStraddle")
net("+3V3", "R5.1", "R6.1"); net("SDA", "R5.2"); net("SCL", "R6.2")
net("+5V", "C5.1"); net("GND", "C5.2", "J1.7")
net("RX", "J1.4"); net("TX", "J1.6"); net("VBUS", "J1.8")
for p in "1235":
    ops.append(["no_connect_pin", {"reference": "J1", "pin_name": p, "schematic_path": SCH}])
USB = {"Value": "TYPE-C-31-M-12", "Footprint": "v2-easyedapro:USB-C_HRO_TYPE-C-31-M-12", "Manufacturer Part": "TYPE-C-31-M-12", "Manufacturer": "Korean Hroparts Elec",
       "Supplier Part": "C165948", "LCSC Part Name": "USB-C 16P, on top of the board", "Datasheet": "https://datasheet.lcsc.com/datasheet/pdf/9e56b777c022540fcce7c7f67825f55e.pdf"}
for k, v in USB.items():                  # the import calls it USB; instead of the sink-in connector HYCW581-USBC16-160B, which needs a slot in the board
    ops.append(["set_component_property", {"reference": "USB", "key": k, "value": v, "schematic_path": SCH}])
json.dump(ops, open(__file__.replace(".py", ".ops.json"), "w")); print(len(ops), "ops")
