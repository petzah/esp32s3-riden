"""Outlines of F1 and JP1 on the front at JLCPCB's minimum width (run in the KiCad container):
python3 /work/supermini/silk_lines.py

KiCad's footprints have 0.12 mm lines. At 0.15 mm, F1's would come too close to its pads: they are
0.08 mm shorter at each end.
"""
import os

import pcbnew

PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "riden-dongle-supermini.kicad_pcb")
mm = pcbnew.FromMM
b = pcbnew.LoadBoard(PATH)
n = 0
for ref, trim in (("F1", 0.08), ("JP1", 0)):
    for g in b.FindFootprintByReference(ref).GraphicalItems():
        if g.GetLayer() != pcbnew.F_SilkS or not isinstance(g, pcbnew.PCB_SHAPE) or g.GetWidth() >= mm(0.15):
            continue
        g.SetWidth(mm(0.15))
        if trim:  # horizontal lines, left to right
            s, e = g.GetStart(), g.GetEnd()
            g.SetStart(pcbnew.VECTOR2I(s.x + mm(trim), s.y))
            g.SetEnd(pcbnew.VECTOR2I(e.x - mm(trim), e.y))
        n += 1
b.Save(PATH)
print("lines widened:", n)
