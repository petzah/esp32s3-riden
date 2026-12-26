"""KiCad's HRO TYPE-C-31-M-12 footprint (top-mount USB-C, LCSC C165948) with the pad numbers 1-16 of the EasyEDA symbol."""
import pcbnew
f = pcbnew.FootprintLoad("/usr/share/kicad/footprints/Connector_USB.pretty", "USB_C_Receptacle_HRO_TYPE-C-31-M-12")
NUM = {"A1": "1", "B12": "1", "A4": "2", "B9": "2", "B8": "3", "A5": "4", "B7": "5", "A6": "6", "A7": "7", "B6": "8", "A8": "9", "B5": "10",
       "A9": "11", "B4": "11", "A12": "12", "B1": "12"}
seen, twice, shell = set(), [], 13
for p in f.Pads():
    n = p.GetNumber()
    if n == "SH": p.SetNumber(str(shell)); shell += 1
    elif n:
        p.SetNumber(NUM[n])
        if NUM[n] in seen: twice.append(p)          # A1/B12 etc. are the same pad
        seen.add(NUM[n])
for p in twice: f.Remove(p)
f.SetFPID(pcbnew.LIB_ID("", "USB-C_HRO_TYPE-C-31-M-12"))
pcbnew.FootprintSave("/work/s3mini_easyeda/s3mini-import-fps.pretty", f); print("saved, pads", len(list(f.Pads())))
