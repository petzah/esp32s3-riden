"""Texts on the back of the carrier (run in the KiCad container):
python3 /work/supermini/back_text.py

Replaces the block between the pin rows. JLCPCB's minimum: 1.0 mm high, 0.15 mm strokes.
"""
import os

import pcbnew

PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "riden-dongle-supermini.kicad_pcb")
X, Y0, STEP, GAP = 121.0, 103.5, 1.52, 0.38  # GAP: extra space before each group
GROUPS = [["Riden RD60xx dongle", "SuperMini carrier v1.2", "petzah/esp32s3-riden"],
          ["This is a prototype/dev", "board for specialist/", "hobbyist use."],
          ["Default WiFi password:", "ridenpsu"]]

b = pcbnew.LoadBoard(PATH)
mm = pcbnew.FromMM
old = [d for d in b.GetDrawings() if isinstance(d, pcbnew.PCB_TEXT) and d.GetLayer() == pcbnew.B_SilkS
       and abs(d.GetPosition().x - mm(X)) < mm(0.1)]
lines = [(text, g) for g, group in enumerate(GROUPS) for text in group]
for i, (text, g) in enumerate(lines):
    t = pcbnew.PCB_TEXT(b)
    t.SetText(text); t.SetLayer(pcbnew.B_SilkS); t.SetMirrored(True)
    t.SetPosition(pcbnew.VECTOR2I(mm(X), mm(Y0 + STEP * i + GAP * g)))
    t.SetTextSize(pcbnew.VECTOR2I(mm(1.0), mm(1.0))); t.SetTextThickness(mm(0.15))
    b.Add(t)
    bb = t.GetBoundingBox()
    print(f"{text}: x {pcbnew.ToMM(bb.GetLeft()):.1f}..{pcbnew.ToMM(bb.GetRight()):.1f}")
for d in old:
    b.Remove(d)
b.Save(PATH)
print("old texts removed:", len(old))
