"""MCP operations that wire the ESP32-S3-MINI-1 dongle schematic (run with mcpc.py batch)."""
import json

SCH = "/work/s3mini/riden-dongle-s3mini.kicad_sch"
ops = []

def net(name, *pins):
    ops.append(["wire_pins_to_net", {"pins": [{"reference": p.split(".")[0], "pin": p.split(".")[1]} for p in pins],
                                     "label_text": name, "schematic_path": SCH}])

def nc(ref, *pins):
    for p in pins:
        ops.append(["no_connect_pin", {"reference": ref, "pin_name": p, "schematic_path": SCH}])

# Power: PSU 5 V and USB VBUS, each through a Schottky, into the 3.3 V LDO.
net("PSU_5V", "J1.8", "D1.2")
net("VBUS", "J2.A4", "J2.A9", "J2.B4", "J2.B9", "D2.2")
net("VIN_5V", "D1.1", "D2.1", "U2.1", "U2.3", "C2.1")
net("+3V3", "U2.5", "C3.1", "U1.3", "C4.1", "C5.1", "R3.1", "D3.4", "C6.1")
gnd_u1 = ["U1.%d" % n for n in [1, 2, 42, 43] + list(range(46, 66))]
net("GND", "J1.7", "J2.A1", "J2.A12", "J2.B1", "J2.B12", "J2.SH", "U2.2", "C1.2", "C2.2", "C3.2", "C4.2", "C5.2", "C6.2",
    "SW1.2", "SW2.2", "D3.2", "R1.2", "R2.2", *gnd_u1)
# Reset / boot
net("EN", "U1.45", "R3.2", "C1.1", "SW2.1")
net("IO0", "U1.4", "SW1.1")
# USB (native USB-Serial/JTAG of the ESP32-S3)
net("USB_DP", "J2.A6", "J2.B6", "U1.24")
net("USB_DM", "J2.A7", "J2.B7", "U1.23")
net("CC1", "J2.A5", "R1.1")
net("CC2", "J2.B5", "R2.1")
# UART to the PSU (TXD0 = GPIO43, RXD0 = GPIO44: the same pins as on the Super Mini)
net("ESP_TX", "U1.39", "R4.1")
net("UART_TX", "R4.2", "J1.6")
net("UART_RX", "J1.4", "R5.1")
net("ESP_RX", "R5.2", "U1.40")
# Status LED on GPIO48 (as on the Super Mini)
net("LED_DIN", "U1.30", "D3.3")
# Unused
nc("J1", "1", "2", "3", "5")
nc("J2", "A8", "B8")
nc("U2", "4")
nc("D3", "1")
used = {1, 2, 3, 4, 23, 24, 30, 39, 40, 42, 43, 45} | set(range(46, 66))
nc("U1", *[str(n) for n in range(1, 66) if n not in used])
json.dump(ops, open(__file__.replace(".py", ".ops.json"), "w"))
print(len(ops), "ops")
