# Local symbols and the dual-fit module footprint. Writes ../GaugeS31.kicad_sym and ../GaugeS31.pretty/.
import os, re
HERE = os.path.dirname(os.path.abspath(__file__)); OUT = os.path.normpath(HERE + '/..') + '/'
SYSFP = '/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints/'
EFF = '(effects (font (size 1.27 1.27)))'

def sym(name, ref, left, right, desc, fp='', width=25.4):
    """left/right: lists of (number, name, type) or None for a gap."""
    n = max(len(left), len(right)); h = (n + 1) * 2.54; top = round(n // 2 * 2.54, 2); w = width / 2
    s = ['\t(symbol "%s"' % name, '\t\t(pin_names (offset 0.508))', '\t\t(exclude_from_sim no)', '\t\t(in_bom yes)', '\t\t(on_board yes)']
    for k, v, y, hide in [('Reference', ref, top + 3.81, 0), ('Value', name, top + 6.35, 0), ('Footprint', fp, 0, 1), ('Datasheet', '', 0, 1), ('Description', desc, 0, 1)]:
        s.append('\t\t(property "%s" "%s" (at 0 %.2f 0) (effects (font (size 1.27 1.27))%s))' % (k, v, y, ' (hide yes)' if hide else ''))
    s.append('\t\t(symbol "%s_0_1" (rectangle (start %.2f %.2f) (end %.2f %.2f) (stroke (width 0.254) (type default)) (fill (type background))))' % (name, -w, top + 2.54, w, top + 2.54 - h - 1.27))
    s.append('\t\t(symbol "%s_1_1"' % name)
    for side, lst in ((-1, left), (1, right)):
        for i, p in enumerate(lst):
            if p is None: continue
            num, nm, typ = p
            s.append('\t\t\t(pin %s line\n\t\t\t\t(at %.2f %.2f %d)\n\t\t\t\t(length 2.54)\n\t\t\t\t(name "%s" %s)\n\t\t\t\t(number "%s" %s)\n\t\t\t)'
                     % (typ, side * (w + 2.54), top - i * 2.54, 0 if side < 0 else 180, nm, EFF, num, EFF))
    s.append('\t\t)'); s.append('\t)')
    return '\n'.join(s)

# Perimeter pad -> (ESP32-S31-WROOM-1U GPIO, ESP32-S3-WROOM-1U GPIO). S31: datasheet v0.5 (preliminary). S3: KiCad symbol.
S31 = {4:2,5:3,6:4,7:5,8:0,9:1,10:6,11:7,12:35,15:20,16:21,17:22,18:23,19:24,20:25,21:36,22:37,23:38,24:39,25:40,26:60,27:61,28:42,29:43,
       30:44,31:45,32:46,33:47,34:54,35:55,36:59,37:58,38:56,39:57,13:33,14:34}
S3 = {4:4,5:5,6:6,7:7,8:15,9:16,10:17,11:18,12:8,15:3,16:46,17:9,18:10,19:11,20:12,21:13,22:14,23:21,24:47,25:48,26:45,27:0,28:35,29:36,
      30:37,31:38,32:39,33:40,34:41,35:42,36:44,37:43,38:2,39:1,13:19,14:20}
# HD371001C40 tail, panel pin -> name (datasheet page 10)
PANEL = {1:'LEDA',2:'LEDK',3:'LEDK',4:'GND',5:'VCI',6:'RST',7:'NC',8:'NC',9:'SDA',10:'SCK',11:'CS',12:'PCLK',13:'DE',14:'VS',15:'HS',34:'GND',
         35:'TP_INT',36:'TP_SDA',37:'TP_SCL',38:'TP_RST',39:'TP_VCI',40:'GND'}
PANEL.update({16 + i: 'DB%d' % i for i in range(18)})

if __name__ == '__main__':
    def mp(n):
        if n in (1, 40, 41): return (str(n), 'GND', 'power_in' if n == 1 else 'passive')
        if n == 2: return ('2', '3V3', 'power_in')
        if n == 3: return ('3', 'EN', 'input')
        x = {13: ' USB_D-', 14: ' USB_D+', 27: ' BOOT', 36: ' RX0', 37: ' TX0'}.get(n, '')
        return (str(n), 'S31:IO%d S3:IO%d%s' % (S31[n], S3[n], x), 'bidirectional')
    syms = [sym('ESP32-S31_S3-WROOM-1U', 'U', [mp(n) for n in range(1, 21)] , [mp(n) for n in range(40, 20, -1)] + [mp(41)],
                'ESP32-S31-WROOM-1U or ESP32-S3-WROOM-1U (same perimeter pads)', 'GaugeS31:ESP32-S31_S3-WROOM-1U', 60.96),
            sym('HD371001C40_TAIL', 'J', [(str(41 - p), 'panel %d %s' % (p, PANEL[p]), 'passive') for p in range(1, 21)] + [('MP', 'MP', 'passive')],
                [(str(41 - p), 'panel %d %s' % (p, PANEL[p]), 'passive') for p in range(21, 41)],
                '40-pin 0.5 mm FPC, bottom contact. Pad n = panel pin 41-n (tail folded back behind the panel)',
                'Connector_FFC-FPC:Hirose_FH12-40S-0.5SH_1x40-1MP_P0.50mm_Horizontal', 50.8),
            sym('TPS61169DCK', 'U', [('5', 'VIN', 'power_in'), ('4', 'CTRL', 'input'), ('2', 'GND', 'power_in')],
                [('1', 'SW', 'passive'), None, ('3', 'FB', 'input')], 'White LED boost, 38 V, 204 mV FB, SC-70-5', 'Package_TO_SOT_SMD:SOT-353_SC-70-5'),
            sym('TCAN3404DDF', 'U', [('1', 'TXD', 'input'), ('4', 'RXD', 'output'), ('5', 'SHDN', 'input'), ('8', 'STB', 'input')],
                [('3', 'VCC', 'power_in'), ('7', 'CANH', 'bidirectional'), ('6', 'CANL', 'bidirectional'), ('2', 'GND', 'power_in')],
                '3.3 V CAN FD transceiver, AEC-Q100, +-58 V bus fault', 'Package_TO_SOT_SMD:TSOT-23-8')]
    open(OUT + 'GaugeS31.kicad_sym', 'w').write('(kicad_symbol_lib\n\t(version 20241209)\n\t(generator "gen_lib")\n\t(generator_version "9.0")\n' + '\n'.join(syms) + '\n)\n')

    # Footprint: KiCad's ESP32-S3-WROOM-1U (pads 1-41 match the S31 land pattern, figure 11-2) with
    #  - body/courtyard extended to the S31's 20.5 mm length (1.3 mm more at the antenna end)
    #  - an F.Cu keepout under the S31's inner lands 42-61 and top lands 62-64, which this board leaves unsoldered (under solder mask)
    t = open(SYSFP + 'RF_Module.pretty/ESP32-S3-WROOM-1U.kicad_mod').read()
    t = t.replace('(footprint "ESP32-S3-WROOM-1U"', '(footprint "ESP32-S31_S3-WROOM-1U"', 1)
    def block(s, i):
        d = 0
        for j in range(i, len(s)):
            d += {'(': 1, ')': -1}.get(s[j], 0)
            if d == 0: return s[i:j + 1]
    i = 0
    while True:                                   # drop KiCad's outline graphics, model and zones; keep pads, vias, properties
        m = re.compile(r'\n\t\((fp_line|fp_rect|fp_poly|fp_circle|fp_arc|model|zone|embedded_fonts)\b').search(t, i)
        if not m: break
        b = block(t, m.start() + 2); t = t[:m.start()] + t[m.start() + 2 + len(b):]; i = m.start()
    L = lambda x1, y1, x2, y2, l, w: '\t(fp_line (start %g %g) (end %g %g) (stroke (width %g) (type solid)) (layer "%s"))' % (x1, y1, x2, y2, w, l)
    R = lambda x1, y1, x2, y2, l, w: '\t(fp_rect (start %g %g) (end %g %g) (stroke (width %g) (type solid)) (fill no) (layer "%s"))' % (x1, y1, x2, y2, w, l)
    KO = lambda pts: ('\t(zone (net 0) (net_name "") (layer "F.Cu") (hatch edge 0.5) (connect_pads (clearance 0)) (min_thickness 0.25)\n'
        '\t\t(keepout (tracks not_allowed) (vias not_allowed) (pads allowed) (copperpour not_allowed) (footprints allowed))\n'
        '\t\t(fill (thermal_gap 0.5) (thermal_bridge_width 0.5))\n\t\t(polygon (pts %s)))' % ' '.join('(xy %g %g)' % p for p in pts))
    ex, ey = -1.5, -0.69
    box = lambda x1, y1, x2, y2: [(x1, y1), (x2, y1), (x2, y2), (x1, y2)]
    g = [R(-9, -10.9, 9, 9.6, 'F.Fab', .1), R(-9.75, -11.15, 9.75, 10.35, 'F.CrtYd', .05),
         L(-9.12, -11.02, 9.12, -11.02, 'F.SilkS', .12), L(-9.12, -11.02, -9.12, -9.2, 'F.SilkS', .12), L(9.12, -11.02, 9.12, -9.2, 'F.SilkS', .12),
         L(-9.12, 9.72, -7.7, 9.72, 'F.SilkS', .12), L(-9.12, 8.9, -9.12, 9.72, 'F.SilkS', .12), L(9.12, 9.72, 7.7, 9.72, 'F.SilkS', .12), L(9.12, 8.9, 9.12, 9.72, 'F.SilkS', .12),
         L(-9, -9.6, 9, -9.6, 'Cmts.User', .1),
         KO(box(ex - 3.15, ey - 3.15, ex + 3.15, ey - 2.05)), KO(box(ex - 3.15, ey - 2.05, ex - 2.05, ey + 2.35)),
         KO(box(ex + 2.05, ey - 2.05, ex + 3.15, ey + 2.35)),
         KO(box(0.9, -11.5, 4.6, -9.8))]
    t = t.rstrip()[:-1].rstrip() + '\n' + '\n'.join(g) + '\n)\n'
    open(OUT + 'GaugeS31.pretty/ESP32-S31_S3-WROOM-1U.kicad_mod', 'w').write(t)
    # five plated holes for soldered wires: 1.0 mm hole, 1.5 mm pad
    w = ['(footprint "WireHoles_1x05_P2.00mm_D1.0mm"', '\t(version 20241229)', '\t(generator "gen_lib")', '\t(layer "F.Cu")', '\t(attr through_hole exclude_from_pos_files exclude_from_bom)',
         '\t(property "Reference" "REF**" (at 0 -1.8 0) (layer "F.SilkS") (effects (font (size 0.8 0.8) (thickness 0.12))))', '\t(property "Value" "WireHoles" (at 0 9.8 0) (layer "F.Fab") (effects (font (size 0.8 0.8) (thickness 0.12))))']
    w += ['\t(pad "%d" thru_hole %s (at 0 %g) (size 1.5 1.5) (drill 1) (layers "*.Cu" "*.Mask"))' % (i + 1, 'rect' if i == 4 else 'circle', 2 * i) for i in range(5)]
    w += [R(-1, -1, 1, 9, 'F.CrtYd', .05), R(-.75, -.75, .75, 8.75, 'F.Fab', .1), ')']
    open(OUT + 'GaugeS31.pretty/WireHoles_1x05_P2.00mm_D1.0mm.kicad_mod', 'w').write('\n'.join(w) + '\n')
    print('library written')
