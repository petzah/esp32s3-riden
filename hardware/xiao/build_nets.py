"""MCP operations that wire the XIAO ESP32S3 carrier schematic (run with tools/mcpc.py batch)."""
import json

SCH = "/work/xiao/riden-dongle-xiao.kicad_sch"
ops = []

def net(name, *pins):
    ops.append(["wire_pins_to_net", {"pins": [{"reference": p.split(".")[0], "pin": p.split(".")[1]} for p in pins],
                                     "label_text": name, "schematic_path": SCH}])

def nc(ref, *pins):
    for p in pins:
        ops.append(["no_connect_pin", {"reference": ref, "pin_name": p, "schematic_path": SCH}])

# PSU 5 V -> PTC fuse -> XIAO 5V (= its USB VBUS: no USB cable while the carrier is in the PSU)
net("VIN_PSU", "J1.8", "F1.1", "#FLG02.1")
net("+5V", "F1.2", "U1.14")
net("+3V3", "U1.12", "D1.4", "#FLG03.1")
net("GND", "#FLG01.1", "J1.7", "U1.13", "D1.2")
net("LED_DIN", "U1.11", "D1.3")
# UART: header RX (PSU -> dongle) to D7 = GPIO44 (RXD0), header TX to D6 = GPIO43 (TXD0)
net("UART_RX", "J1.4", "U1.8")
net("UART_TX", "J1.6", "U1.7")
# optional EN sense on D0 = GPIO1 (JP1 open by default)
net("PSU_EN", "J1.5", "JP1.1")
net("EN_SENSE", "JP1.2", "U1.1")
nc("J1", "1", "2", "3")
nc("U1", "2", "3", "4", "5", "6", "9", "10")
nc("D1", "1")
json.dump(ops, open(__file__.replace(".py", ".ops.json"), "w"))
print(len(ops), "ops")
