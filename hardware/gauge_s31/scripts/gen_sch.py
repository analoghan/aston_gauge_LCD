# Gauge controller rev A: ESP32-S31 (or S3) WROOM-1U, HD371001C40 panel, CAN, 12 V input.
# Flow taken from the Aston CAN BCM scripts. Generates ../GaugeS31.kicad_sch (single sheet, global labels) and gen_parts.json.
import re, uuid, json, os

SYM = '/Applications/KiCad/KiCad.app/Contents/SharedSupport/symbols/'
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, '..')) + '/'
PROJ = 'GaugeS31'
LOCAL = {'GaugeS31': OUT + 'GaugeS31.kicad_sym'}
U = lambda: str(uuid.uuid4())
SHEET = U()

def block(text, start):
    d = 0
    for j in range(start, len(text)):
        if text[j] == '(': d += 1
        elif text[j] == ')':
            d -= 1
            if d == 0: return text[start:j + 1]

def raw_sym(lib, name):
    s = open(LOCAL.get(lib, SYM + lib + '.kicad_sym')).read()
    i = s.find('\n\t(symbol "%s"' % name) + 1
    assert i > 0, (lib, name)
    return block(s, i)

def props(b):
    out = []; i = 0
    while True:
        i = b.find('(property "', i)
        if i < 0: break
        pb = block(b, i); out.append(pb); i += len(pb)
    return out

def get_sym(lib, name):
    b = raw_sym(lib, name)
    m = re.search(r'\(extends "([^"]*)"\)', b)
    if m:
        parent = raw_sym(lib, m.group(1))
        pname = m.group(1)
        cprops = props(b)
        for pp in props(parent):
            parent = parent.replace(pp, '', 1)
        parent = parent.replace('(symbol "%s"' % pname, '(symbol "%s"' % name, 1)
        parent = parent.replace('(symbol "%s_' % pname, '(symbol "%s_' % name)
        k = parent.find('\n')
        b = parent[:k] + '\n' + '\n'.join(cprops) + parent[k:]
    b = b.replace('(symbol "%s"' % name, '(symbol "%s:%s"' % (lib, name), 1)
    return b

def pins(b):
    res = {}
    for p in re.finditer(r'\(pin (\w+) \w+\s*\(at ([-\d.]+) ([-\d.]+) (\d+)\).*?\(number "([^"]*)"', b, re.S):
        res.setdefault(p.group(5), (float(p.group(2)), float(p.group(3)), int(p.group(4)), p.group(1)))
    return res

parts = []
def add(ref, lib, name, x, y, value, fp, lcsc, nets, extra=None, nc=()):
    parts.append(dict(ref=ref, lib=lib, name=name, x=x, y=y, value=value, fp=fp, lcsc=lcsc, nets=nets,
                      uuid=U(), extra=extra or {}, nc=list(nc)))

R0402 = 'Resistor_SMD:R_0402_1005Metric'
R0603 = 'Resistor_SMD:R_0603_1608Metric'
R1206 = 'Resistor_SMD:R_1206_3216Metric'
C0402 = 'Capacitor_SMD:C_0402_1005Metric'
C0603 = 'Capacitor_SMD:C_0603_1608Metric'
C0805 = 'Capacitor_SMD:C_0805_2012Metric'
C1206 = 'Capacitor_SMD:C_1206_3216Metric'
SOT23 = 'Package_TO_SOT_SMD:SOT-23'
def R(ref, x, y, val, lcsc, n1, n2, fp=R0402, extra=None): add(ref, 'Device', 'R', x, y, val, fp, lcsc, {'1': n1, '2': n2}, extra)
def C(ref, x, y, val, lcsc, n1, n2='GND', fp=C0402): add(ref, 'Device', 'C', x, y, val, fp, lcsc, {'1': n1, '2': n2})


def M(m): return {'MPN': m}
# ================= J1: power and both CAN buses. J4: solder holes for the switches
add('J1', 'Connector_Generic_MountingPin', 'Conn_01x06_MountingPin', 33.02, 60.96, 'DuraClik 6-way', 'Connector_Molex:Molex_DuraClik_502352-0600_1x06-1MP_P2.00mm_Horizontal', 'C114106',
    {'1': '+12V', '2': 'GND', '3': 'CAN1_H', '4': 'CAN1_L', '5': 'CAN2_H', '6': 'CAN2_L', 'MP': 'GND'}, M('Molex 502352-0600'))
# J4: plated holes for soldered switch wires (nothing fitted by JLC)
add('J4', 'Connector_Generic', 'Conn_01x05', 33.02, 91.44, 'SWITCH WIRES', 'GaugeS31:WireHoles_1x05_P2.00mm_D1.0mm', '', {'1': 'SW1_IN', '2': 'SW2_IN', '3': 'SW3_IN', '4': 'SW4_IN', '5': 'GND'})

# ================= Input protection: fuse -> TVS -> reverse diode -> ferrite
add('F1', 'Device', 'Fuse', 81.28, 45.72, '1A 63V', 'Fuse:Fuse_1206_3216Metric', 'C151135', {'1': '+12V', '2': 'VIN_F'}, M('Littelfuse 0466001.NRHF'))
add('D1', 'Device', 'D_TVS', 99.06, 60.96, 'SMBJ33CA', 'Diode_SMD:D_SMB', 'C83325', {'1': 'VIN_F', '2': 'GND'}, M('Littelfuse SMBJ33CA'))
add('D2', 'Device', 'D_Schottky', 116.84, 45.72, 'PMEG10010ELR-Q', 'Diode_SMD:Nexperia_CFP3_SOD-123W', 'C5361358', {'1': 'VIN_L', '2': 'VIN_F'}, M('Nexperia PMEG10010ELR-QX'))
add('D3', 'Device', 'D_Schottky', 116.84, 60.96, 'PMEG6020ER-Q', 'Diode_SMD:Nexperia_CFP3_SOD-123W', 'C7508919', {'1': 'VIN_L', '2': 'VBUS'}, M('Nexperia PMEG6020ER-QX'))
C('C1', 134.62, 60.96, '10uF 50V', 'C13585', 'VIN_L', fp=C1206)
add('FB1', 'Device', 'FerriteBead', 147.32, 45.72, '600R@100MHz 500mA', 'Inductor_SMD:L_0805_2012Metric', 'C1017', {'1': 'VIN_L', '2': 'VIN_B'}, M('Sunlord GZ2012D601TF'))
C('C2', 160.02, 60.96, '10uF 50V', 'C13585', 'VIN_B', fp=C1206)
C('C3', 170.18, 60.96, '100nF 50V', 'C14663', 'VIN_B', fp=C0603)

# ================= 3.3 V buck: TPS54360B-Q1, 600 kHz. Vout = 0.8 * (1 + 31.6k/10k) = 3.33 V. EN open = on (internal pull-up).
add('U1', 'Regulator_Switching', 'TPS54360DDA', 195.58, 53.34, 'TPS54360BQDDARQ1', 'Package_SO:Texas_HSOP-8-1EP_3.9x4.9mm_P1.27mm_ThermalVias', 'C2687968',
    {'2': 'VIN_B', '1': 'BUCK_BOOT', '8': 'BUCK_SW', '5': 'BUCK_FB', '6': 'BUCK_COMP', '4': 'BUCK_RT', '7': 'GND', '9': 'GND'}, M('TI TPS54360BQDDARQ1'), nc=['3'])
R('R1', 177.8, 83.82, '160k', 'C25757', 'BUCK_RT', 'GND')            # 101756 / f^1.008 -> ~600 kHz
C('C4', 220.98, 43.18, '100nF', 'C1525', 'BUCK_BOOT', 'BUCK_SW')
add('D4', 'Device', 'D_Schottky', 220.98, 60.96, 'PMEG6020ER-Q', 'Diode_SMD:Nexperia_CFP3_SOD-123W', 'C7508919', {'1': 'BUCK_SW', '2': 'GND'}, M('Nexperia PMEG6020ER-QX'))
add('L1', 'Device', 'L', 233.68, 45.72, '10uH', 'Inductor_SMD:L_Sunlord_SWPA5040S', 'C84608', {'1': 'BUCK_SW', '2': '+3V3'}, M('Sunlord SWPA5040S100MT'))
R('R2', 193.04, 83.82, '6.8k', 'C25917', 'BUCK_COMP', 'BUCK_CZ')
C('C5', 203.2, 83.82, '22nF', 'C337699', 'BUCK_CZ')
C('C6', 213.36, 83.82, '100pF', 'C1546', 'BUCK_COMP')
R('R3', 226.06, 83.82, '31.6k', 'C11463', '+3V3', 'BUCK_FB')
R('R4', 236.22, 83.82, '10k', 'C25744', 'BUCK_FB', 'GND')
for k in range(3): C('C%d' % (7 + k), 248.92 + 10.16 * k, 60.96, '22uF', 'C45783', '+3V3', fp=C0805)

# ================= Module. JLC had no S31 stock in Dec 2026; ESP32-S3-WROOM-1U-N16R8 (C3013946) fits the same pads, with one CAN channel
MOD = {'2': '+3V3', '3': 'EN', '1': 'GND', '40': 'GND', '41': 'GND', '13': 'USB_DN', '14': 'USB_DP', '27': 'BOOT',
       '4': 'SW1', '5': 'SW2', '6': 'SW3', '7': 'SW4',
       '8': 'LCD_R4', '9': 'LCD_R3', '10': 'LCD_R2', '11': 'LCD_R1', '12': 'LCD_R0',
       '15': 'LCD_G5', '16': 'LCD_G4', '17': 'LCD_G3', '18': 'LCD_G2', '19': 'LCD_G1', '20': 'LCD_G0',
       '21': 'LCD_B4', '22': 'LCD_B3', '23': 'LCD_B2', '24': 'LCD_B1', '25': 'LCD_B0',
       '26': 'LCD_HS', '31': 'LCD_VS', '32': 'LCD_DE', '33': 'LCD_PCLK', '36': 'LCD_CS', '37': 'LCD_RST',
       '35': 'BL_PWM', '38': 'CAN1_RX', '39': 'CAN1_TX', '30': 'CAN2_TX', '34': 'CAN2_RX'}
add('U3', 'GaugeS31', 'ESP32-S31_S3-WROOM-1U', 104.14, 152.4, 'ESP32-S31-WROOM-1U-N16R16V', 'GaugeS31:ESP32-S31_S3-WROOM-1U', 'C9900347640', MOD,
    {'MPN': 'ESP32-S31-WROOM-1U-N16R16V (alt. ESP32-S3-WROOM-1U-N16R8)'}, nc=['28', '29'])
C('C10', 33.02, 124.46, '22uF', 'C45783', '+3V3', fp=C0805)
C('C11', 43.18, 124.46, '100nF', 'C1525', '+3V3')
R('R5', 33.02, 144.78, '10k', 'C25744', '+3V3', 'EN')
C('C12', 43.18, 144.78, '1uF', 'C52923', 'EN')
R('R6', 33.02, 165.1, '10k', 'C25744', '+3V3', 'BOOT')
TS = 'Button_Switch_SMD:SW_SPST_TS-1088-xR020'
add('S1', 'Switch', 'SW_Push', 38.1, 185.42, 'RESET', TS, 'C720477', {'1': 'EN', '2': 'GND'}, M('XUNPU TS-1088-AR02016'))
add('S2', 'Switch', 'SW_Push', 38.1, 200.66, 'BOOT', TS, 'C720477', {'1': 'BOOT', '2': 'GND'}, M('XUNPU TS-1088-AR02016'))

# ================= Panel tail. DB0 and DB12 repeat the top bit of blue and red (RGB565 on an 18-bit bus).
from gen_lib import PANEL
P2N = {'LEDA': 'LED_A', 'LEDK': 'LED_K', 'GND': 'GND', 'VCI': '+3V3', 'RST': 'LCD_RST', 'SDA': 'LCD_B1', 'SCK': 'LCD_B0', 'CS': 'LCD_CS', 'PCLK': 'LCD_PCLK_R',
       'DE': 'LCD_DE', 'VS': 'LCD_VS', 'HS': 'LCD_HS', 'DB0': 'LCD_B4', 'DB12': 'LCD_R4'}
P2N.update({'DB%d' % (1 + i): 'LCD_B%d' % i for i in range(5)}); P2N.update({'DB%d' % (6 + i): 'LCD_G%d' % i for i in range(6)})
P2N.update({'DB%d' % (13 + i): 'LCD_R%d' % i for i in range(5)})
add('J2', 'GaugeS31', 'HD371001C40_TAIL', 233.68, 152.4, 'FH12-40S-0.5SH(55)', 'Connector_FFC-FPC:Hirose_FH12-40S-0.5SH_1x40-1MP_P0.50mm_Horizontal', 'C202114',
    dict([(str(41 - p), P2N[n]) for p, n in PANEL.items() if n in P2N] + [('MP', 'GND')]), M('Hirose FH12-40S-0.5SH(55)'),
    nc=[str(41 - p) for p, n in PANEL.items() if n not in P2N])
R('R7', 180.34, 185.42, '33R', 'C25105', 'LCD_PCLK', 'LCD_PCLK_R')   # series damping on the pixel clock
R('R8', 190.5, 185.42, '10k', 'C25744', 'LCD_RST', 'GND')            # panel held in reset until the firmware runs
C('C13', 200.66, 185.42, '1uF', 'C52923', '+3V3')

# ================= Backlight: constant current boost, 204 mV / 10R = 20.4 mA, PWM dimming on CTRL
add('U4', 'GaugeS31', 'TPS61169DCK', 332.74, 137.16, 'TPS61169DCKR', 'Package_TO_SOT_SMD:SOT-353_SC-70-5', 'C71045',
    {'5': '+3V3', '4': 'BL_PWM', '2': 'GND', '1': 'BL_SW', '3': 'LED_K'}, M('TI TPS61169DCKR'))
add('L2', 'Device', 'L', 322.58, 114.3, '10uH', 'Inductor_SMD:L_Sunlord_SWPA4030S', 'C38117', {'1': '+3V3', '2': 'BL_SW'}, M('Sunlord SWPA4030S100MT'))
add('D5', 'Device', 'D_Schottky', 340.36, 114.3, 'MBR0540', 'Diode_SMD:D_SOD-123', 'C21353', {'1': 'LED_A', '2': 'BL_SW'}, M('onsemi MBR0540T1G'))
C('C14', 355.6, 114.3, '1uF 50V', 'C15849', 'LED_A', fp=C0603)
C('C15', 309.88, 114.3, '10uF', 'C15850', '+3V3', fp=C0805)
R('R9', 368.3, 137.16, '10R', 'C25077', 'LED_K', 'GND')
R('R10', 309.88, 160.02, '100k', 'C25741', 'BL_PWM', 'GND')

# ================= CAN x2. STB and SHDN low = normal mode. Bridge JP1/JP2 only if the gauge is at the end of that bus.
# CAN2 needs the ESP32-S31 (two controllers). With an ESP32-S3 fitted leave U6 off: its pad 30 is the S3's PSRAM bus.
for ch, (u, c, d, r, jp, x) in enumerate([('U2', 'C16', 'D6', 'R11', 'JP1', 332.74), ('U6', 'C22', 'D7', 'R22', 'JP2', 416.56)], 1):
    n = 'CAN%d_' % ch
    add(u, 'GaugeS31', 'TCAN3404DDF', x, 45.72, 'TCAN3404DDFRQ1', 'Package_TO_SOT_SMD:TSOT-23-8', 'C32428067',
        {'1': n + 'TX', '4': n + 'RX', '3': '+3V3', '2': 'GND', '5': 'GND', '8': 'GND', '7': n + 'H', '6': n + 'L'}, M('TI TCAN3404DDFRQ1'))
    C(c, x + 30.48, 45.72, '100nF', 'C1525', '+3V3')
    add(d, 'Power_Protection', 'NUP2105L', x - 7.62, 73.66, 'SZNUP2105L', SOT23, 'C233494', {'1': n + 'H', '2': n + 'L', '3': 'GND'}, M('onsemi SZNUP2105LT1G'))
    R(r, x + 15.24, 73.66, '120R', 'C22787', n + 'H', n + 'TERM', R0603)
    add(jp, 'Jumper', 'SolderJumper_2_Open', x + 33.02, 73.66, 'TERM CAN%d' % ch, 'Jumper:SolderJumper-2_P1.3mm_Open_TrianglePad1.0x1.5mm', '', {'1': n + 'TERM', '2': n + 'L'})

# ================= Switch inputs (close to GND): 24 V clamp and 4.7k pull-up at the wire hole, 47k + 10 nF into the module.
# A short to battery feeds under 3 mA into +3V3 and under 0.3 mA into the pin.
for k in range(4):
    x = 33.02 + 48.26 * k; n = 'SW%d' % (k + 1)
    R('R%d' % (12 + 2 * k), x, 238.76, '4.7k', 'C25900', '+3V3', n + '_IN')
    R('R%d' % (13 + 2 * k), x + 12.7, 238.76, '47k', 'C25792', n + '_IN', n)
    C('C%d' % (17 + k), x + 25.4, 238.76, '10nF', 'C1524', n)
for k, d in enumerate(['D8', 'D9']):
    add(d, 'Power_Protection', 'NUP2105L', 238.76 + 25.4 * k, 215.9, 'SZNUP2105L', SOT23, 'C233494', {'1': 'SW%d_IN' % (2 * k + 1), '2': 'SW%d_IN' % (2 * k + 2), '3': 'GND'}, M('onsemi SZNUP2105LT1G'))

# ================= USB-C: flashing, serial console, bench power
USBN = {'A4': 'VBUS', 'A9': 'VBUS', 'B4': 'VBUS', 'B9': 'VBUS', 'A1': 'GND', 'A12': 'GND', 'B1': 'GND', 'B12': 'GND', 'SH': 'GND',
        'A5': 'USB_CC1', 'B5': 'USB_CC2', 'A6': 'USB_DP', 'B6': 'USB_DP', 'A7': 'USB_DN', 'B7': 'USB_DN'}
add('J3', 'Connector', 'USB_C_Receptacle_USB2.0_16P', 266.7, 246.38, 'USB-C', 'Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12', 'C165948',
    USBN, M('HRO TYPE-C-31-M-12'), nc=['A8', 'B8'])
R('R20', 299.72, 238.76, '5.1k', 'C25905', 'USB_CC1', 'GND')
R('R21', 309.88, 238.76, '5.1k', 'C25905', 'USB_CC2', 'GND')
add('U5', 'Power_Protection', 'USBLC6-2SC6', 332.74, 243.84, 'USBLC6-2SC6', 'Package_TO_SOT_SMD:SOT-23-6', 'C2687116',
    {'1': 'USB_DP', '6': 'USB_DP', '3': 'USB_DN', '4': 'USB_DN', '5': 'VBUS', '2': 'GND'}, M('USBLC6-2SC6'))
C('C21', 358.14, 243.84, '1uF', 'C52923', 'VBUS')

for k, net in enumerate(['GND', '+12V', 'VIN_L', '+3V3', 'VBUS', 'VIN_B']):
    add('#FLG0%d' % (k + 1), 'power', 'PWR_FLAG', 33.02 + 15.24 * k, 279.4, 'PWR_FLAG', '', '', {'1': net})

libs = {}
for p in parts:
    key = p['lib'] + ':' + p['name']
    if key not in libs: libs[key] = get_sym(p['lib'], p['name'])

def fmt_prop(name, val, x, y, hide=False):
    return ('\t\t(property "%s" "%s"\n\t\t\t(at %.2f %.2f 0)\n\t\t\t(effects\n\t\t\t\t(font\n\t\t\t\t\t(size 1.27 1.27)\n\t\t\t\t)%s\n\t\t\t)\n\t\t)'
            % (name, val, x, y, '\n\t\t\t\t(hide yes)' if hide else ''))

out = ['(kicad_sch', '\t(version 20250114)', '\t(generator "eeschema")', '\t(generator_version "9.0")', '\t(uuid "%s")' % SHEET,
       '\t(paper "A2")',
       '\t(title_block\n\t\t(title "Automotive gauge controller for HD371001C40 (ESP32-S31 / ESP32-S3 WROOM-1U)")\n\t\t(rev "A")\n'
       '\t\t(comment 1 "J1 DuraClik 6-way: 1 +12V, 2 GND, 3 CAN1-H, 4 CAN1-L, 5 CAN2-H, 6 CAN2-L. J4 holes: next screen, trip reset, trip switch, spare, GND.")\n'
       '\t\t(comment 2 "J2: connector pad n = panel pin 41-n, because the panel tail is folded back behind the panel.")\n'
       '\t\t(comment 3 "U3 pads are shared by both modules; GPIO numbers differ (see gauge_pins.h). S31 inner lands 42-64 are not connected.")\n'
       '\t\t(comment 4 "LCD SPI: SCK shares LCD_B0, SDA shares LCD_B1. Send the ST7701 init before starting the RGB peripheral.")\n\t)',
       '\t(lib_symbols']
for k, b in libs.items():
    out.append('\t\t' + b.replace('\n', '\n\t'))
out.append('\t)')

HAND_FIT = ('JP1', 'JP2', 'J4')   # copper only: solder jumpers and wire holes
labels = []; ncs = []
for p in parts:
    b = libs[p['lib'] + ':' + p['name']]
    pp = pins(b)
    x, y = p['x'], p['y']
    hide_ref = p['ref'].startswith('#')
    lines = ['\t(symbol', '\t\t(lib_id "%s:%s")' % (p['lib'], p['name']), '\t\t(at %.2f %.2f 0)' % (x, y), '\t\t(unit 1)',
             '\t\t(exclude_from_sim no)', '\t\t(in_bom %s)' % ('no' if hide_ref or p['ref'] in HAND_FIT else 'yes'),
             '\t\t(on_board %s)' % ('no' if hide_ref else 'yes'), '\t\t(dnp no)', '\t\t(uuid "%s")' % p['uuid'],
             fmt_prop('Reference', p['ref'], x + 2.54, y - 6.35, hide_ref), fmt_prop('Value', p['value'], x + 2.54, y + 6.35),
             fmt_prop('Footprint', p['fp'], x, y, True), fmt_prop('Datasheet', '~', x, y, True), fmt_prop('Description', '', x, y, True)]
    if p['lcsc']: lines.append(fmt_prop('LCSC', p['lcsc'], x, y, True))
    for k2, v in p['extra'].items(): lines.append(fmt_prop(k2, v, x, y, True))
    for num in pp: lines.append('\t\t(pin "%s"\n\t\t\t(uuid "%s")\n\t\t)' % (num, U()))
    lines.append('\t\t(instances\n\t\t\t(project "%s"\n\t\t\t\t(path "/%s"\n\t\t\t\t\t(reference "%s")\n\t\t\t\t\t(unit 1)\n\t\t\t\t)\n\t\t\t)\n\t\t)' % (PROJ, SHEET, p['ref']))
    lines.append('\t)')
    out.append('\n'.join(lines))
    covered = set(p['nets']) | set(p['nc'])
    missing = [n for n in pp if n not in covered]
    assert not missing or p['ref'].startswith('#'), (p['ref'], 'unassigned pins', missing)
    for num in p['nc']:
        px, py, ang, typ = pp[num]
        ncs.append((round(x + px, 2), round(y - py, 2)))
    if p['ref'].startswith('#FLG'):
        px, py, ang, typ = pp['1']
        labels.append((list(p['nets'].values())[0], round(x + px, 2), round(y - py, 2), 270))
        continue
    for num, net in p['nets'].items():
        px, py, ang, typ = pp[num]
        labels.append((net, round(x + px, 2), round(y - py, 2), (ang + 180) % 360))

for net, lx, ly, la in labels:
    just = {0: 'left', 180: 'right', 90: 'left', 270: 'right'}[la]
    out.append('\t(global_label "%s"\n\t\t(shape passive)\n\t\t(at %.2f %.2f %d)\n\t\t(fields_autoplaced yes)\n\t\t(effects\n\t\t\t(font\n\t\t\t\t(size 1.27 1.27)\n\t\t\t)\n\t\t\t(justify %s)\n\t\t)\n\t\t(uuid "%s")\n\t\t(property "Intersheetrefs" "${INTERSHEET_REFS}"\n\t\t\t(at %.2f %.2f 0)\n\t\t\t(effects\n\t\t\t\t(font\n\t\t\t\t\t(size 1.27 1.27)\n\t\t\t\t)\n\t\t\t\t(hide yes)\n\t\t\t)\n\t\t)\n\t)'
               % (net, lx, ly, la, just, U(), lx, ly))
for nx, ny in ncs:
    out.append('\t(no_connect\n\t\t(at %.2f %.2f)\n\t\t(uuid "%s")\n\t)' % (nx, ny, U()))

out.append('\t(sheet_instances\n\t\t(path "/"\n\t\t\t(page "1")\n\t\t)\n\t)')
out.append('\t(embedded_fonts no)')
out.append(')')
open(OUT + PROJ + '.kicad_sch', 'w').write('\n'.join(out) + '\n')
json.dump(dict(sheet=SHEET, parts=parts), open(os.path.join(HERE, 'gen_parts.json'), 'w'), indent=1)
refs = [p['ref'] for p in parts]
assert len(refs) == len(set(refs)), 'duplicate references'
print('symbols', len(parts), 'labels', len(labels), 'no-connects', len(ncs))
print('parts without LCSC:', [p['ref'] for p in parts if not p['lcsc'] and not p['ref'].startswith('#')])
