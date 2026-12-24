# JLC BOM + CPL (all parts on the top side). usage: bom_cpl.py <pos.csv>. Writes the S31 build and an S3 stopgap build (module swapped, U6 left out).
import csv, sys, re, os, json, math, collections, pcbnew
G = os.path.dirname(os.path.abspath(__file__)) + '/../'
b = pcbnew.LoadBoard(G + 'GaugeS31.kicad_pcb')
fps = [f for f in b.GetFootprints() if not (f.GetAttributes() & pcbnew.FP_EXCLUDE_FROM_BOM)]
nat = lambda r: (re.match(r'[A-Z]+', r).group(), int(re.search(r'\d+', r).group()))
# JLC's library parts are turned relative to KiCad's footprints. Checked 2026-12-23 pad by pad against JLC/EasyEDA's own footprints, by LCSC number.
# If a part is changed, check it again: two parts in the same package can differ (U5 is 270, the other SOT-23s 180).
CORRECTION = [('Texas_HSOP', 270), ('SOT-23-6', 270), ('SOT-23', 180), ('TSOT-23', 180), ('SOT-353', 180), ('USB_C_Receptacle_HRO', 0), ('Hirose_FH12', 180)]
# JLC places by the centre of all the pads; these KiCad footprints have their origin elsewhere. mm along the unrotated footprint, Y up.
OFFSET = [('USB_C_Receptacle_HRO', (0, 1.42)), ('Hirose_FH12', (0, 0.22)), ('Molex_DuraClik', (0, 0.52))]
MPN = json.load(open(G + 'scripts/mpn.json'))   # LCSC number -> manufacturer, MPN, description (read from JLC's part records)
rows = {r['Ref']: r for r in csv.DictReader(open(sys.argv[1]))}
for tag, swap, omit in (('S31', {}, ()), ('S3_stopgap', {'U3': ('ESP32-S3-WROOM-1U-N16R8', 'C3013946')}, ('U6',))):
    g = collections.OrderedDict(); missing = []
    for f in sorted(fps, key=lambda f: nat(f.GetReference())):
        ref = f.GetReference()
        if ref in omit: continue
        val, l = swap.get(ref, (f.GetValue(), f.GetFieldText('LCSC') if f.HasField('LCSC') else ''))
        if not l: missing.append(ref)
        g.setdefault((str(f.GetFPID().GetLibItemName()), l), [val, []])[1].append(ref)
    with open(G + 'fab/GaugeS31_rA_BOM_%s.csv' % tag, 'w', newline='') as fh:
        w = csv.writer(fh); w.writerow(['Comment', 'Designator', 'Footprint', 'LCSC Part #'])
        for (fp, l), (val, refs) in g.items(): w.writerow([val, ','.join(refs), fp, l])
    keep = [r for _, rs in g.values() for r in rs]
    with open(G + 'fab/GaugeS31_rA_CPL_%s.csv' % tag, 'w', newline='') as fh:
        w = csv.writer(fh); w.writerow(['Designator', 'Mid X', 'Mid Y', 'Layer', 'Rotation'])
        for r in sorted(keep, key=nat):
            q = rows[r]; c = next((a for p, a in CORRECTION if q['Package'].startswith(p)), 0)
            ox, oy = next((o for p, o in OFFSET if q['Package'].startswith(p)), (0, 0)); a = math.radians(float(q['Rot']))
            x = float(q['PosX']) + ox * math.cos(a) - oy * math.sin(a); y = float(q['PosY']) + ox * math.sin(a) + oy * math.cos(a)
            w.writerow([r, '%.4fmm' % x, '%.4fmm' % y, 'Top', '%g' % ((float(q['Rot']) + c) % 360)])
    # For other assembly houses: MPN BOM, and placement with KiCad's own rotations (no JLC corrections)
    with open(G + 'fab/GaugeS31_rA_BOM_vendor_%s.csv' % tag, 'w', newline='') as fh:
        w = csv.writer(fh); w.writerow(['Item', 'Qty', 'Designator', 'Description', 'Manufacturer', 'MPN', 'Package', 'Substitute OK?', 'LCSC # (reference)'])
        for i, ((fp, l), (val, refs)) in enumerate(g.items(), 1):
            m = MPN[l]; w.writerow([i, len(refs), ', '.join(refs), m['desc'], m['mfr'], m['mpn'], fp, m['sub'], l])
    with open(G + 'fab/GaugeS31_rA_CPL_vendor_%s.csv' % tag, 'w', newline='') as fh:
        w = csv.writer(fh); w.writerow(['Designator', 'X (mm)', 'Y (mm)', 'Side', 'Rotation (deg)', 'Package'])
        for r in sorted(keep, key=nat):
            q = rows[r]; w.writerow([r, '%.4f' % float(q['PosX']), '%.4f' % float(q['PosY']), 'Top', '%g' % (float(q['Rot']) % 360), q['Package']])
    print(tag, 'BOM lines', len(g), 'parts', len(keep), 'missing LCSC', missing)
