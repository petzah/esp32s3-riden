"""Remove the extra solder paste shapes of EasyEDA's 0805 footprints: they reach past the pads, whose own openings are enough."""
import pcbnew
P = "/work/s3mini_easyeda/s3mini.kicad_pcb"; b = pcbnew.LoadBoard(P)
drop = [(f, g) for f in b.GetFootprints() for g in f.GraphicalItems() if g.GetLayer() in (pcbnew.F_Paste, pcbnew.B_Paste)]
for f, g in drop: f.Remove(g)
b.Save(P); print("paste shapes removed:", len(drop))
