import json, collections
j = json.load(open("/tmp/drc.json")); R = lambda i: (i["description"][:55], round(i["pos"]["x"] - 130, 2), round(i["pos"]["y"] - 93, 2))
print("DRC", dict(collections.Counter((v["severity"], v["type"]) for v in j["violations"])), "| open:", len(j["unconnected_items"]), "| schematic differences:", len(j["schematic_parity"]))
for v in j["violations"]:
    if v["severity"] == "error": print(" ", v["type"], [R(i) for i in v["items"]])
for v in j["schematic_parity"][:20]: print("  parity", v["type"], v["description"][:100], [i["description"][:50] for i in v["items"]])
