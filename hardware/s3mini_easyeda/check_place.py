import pcbnew,itertools
T=pcbnew.ToMM
b=pcbnew.LoadBoard('/work/s3mini_easyeda/s3mini.kicad_pcb')
F=[x for x in b.GetFootprints()]
box={}
for x in F:
    c=x.GetCourtyard(pcbnew.F_CrtYd); box[x.GetReference()]=c
for a,c in itertools.combinations(box,2):
    s=pcbnew.SHAPE_POLY_SET(box[a]); s.BooleanIntersection(box[c])
    if s.Area()>0: print("overlap",a,c,round(s.Area()/1e12,3),"mm2")
for x in F:
    if x.GetReference() in("U1","USB1"): continue
    print(x.GetReference(),[(p.GetNumber(),p.GetNetname(),round(T(p.GetPosition().x)-130,2),round(T(p.GetPosition().y)-93,2)) for p in x.Pads()])
