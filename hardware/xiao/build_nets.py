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

# PSU 5 V -> D2 -> XIAO 5V (= its USB VBUS: still no USB cable while the carrier is in the PSU). No fuse since v1.2
net("+5V", "J1.8", "D2.2", "#FLG02.1")
net("VBUS", "D2.1", "U1.14")
net("+3V3", "U1.12", "D1.4", "U2.8", "J2.2", "R1.1", "R2.1", "C1.1", "C2.1", "#FLG03.1")
net("GND", "#FLG01.1", "J1.7", "U1.13", "D1.2", "U2.4", "U2.5", "U2.6", "U2.7", "J2.1", "J2.MP", "C1.2", "C2.2")
net("LED_DIN", "U1.11", "D1.3")
# UART: header RX (PSU -> dongle) to D7 = GPIO44 (RXD0), header TX to D6 = GPIO43 (TXD0)
net("UART_RX", "J1.4", "U1.8")
net("UART_TX", "J1.6", "U1.7")
# I2C: SDA on D4 (GPIO5 on the S3), SCL on D5 (GPIO6), the XIAO's default pins
net("SDA", "U1.5", "U2.1", "J2.3", "R1.2")
net("SCL", "U1.6", "U2.2", "J2.4", "R2.2")
nc("J1", "1", "2", "3", "5")
nc("U1", "1", "2", "3", "4", "9", "10")
nc("U2", "3")
nc("D1", "1")
json.dump(ops, open(__file__.replace(".py", ".ops.json"), "w"))
print(len(ops), "ops")
