# Build GaugeS31.kicad_pcb (rev A): 26 x 63 mm, 4 layers (signal / GND / +3V3 / signal), all parts on the top side.
# Run: <KiCad python> gen_pcb.py [place] [dsn <file>]
import sys, math, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pcb_lib import *

ONLY_PLACE = 'place' in sys.argv
bd = Board(); b = bd.b; bd.setup_rules()
trk, via = bd.trk, bd.via
P = {}
def pl(ref, x, y, rot=0): P[ref] = bd.place(ref, x, y, rot); return P[ref]

for row in open(HERE + '/placement.txt'):
    row = row.split('#')[0].split()
    if row: pl(row[0], *map(float, row[1:4]))
missing = sorted(set(bd.parts) - set(P))
if missing: print('NOT PLACED', missing)

r = pcbnew.PCB_SHAPE(b); r.SetShape(pcbnew.SHAPE_T_RECT); r.SetStart(V(X0, Y0)); r.SetEnd(V(X1, Y1))
r.SetLayer(pcbnew.Edge_Cuts); r.SetWidth(mm(0.1)); b.Add(r)

# courtyard overlap check (faster feedback than DRC)
def cy(ref):
    bb = bd.fps[ref].GetCourtyard(pcbnew.F_CrtYd).BBox()
    return [pcbnew.ToMM(v) for v in (bb.GetLeft(), bb.GetTop(), bb.GetRight(), bb.GetBottom())]
refs = sorted(P); box = {r: cy(r) for r in refs}; bad = 0
for i, p in enumerate(refs):
    for q in refs[i + 1:]:
        A, C = bd.fps[p].GetCourtyard(pcbnew.F_CrtYd), bd.fps[q].GetCourtyard(pcbnew.F_CrtYd)
        if A.Collide(C, 0):
            a, c = box[p], box[q]; bad += 1
            print('overlap %-4s %-4s dx %.2f dy %.2f' % (p, q, min(a[2], c[2]) - max(a[0], c[0]), min(a[3], c[3]) - max(a[1], c[1])))
    a = box[p]
    for pd in bd.fps[p].Pads():
        bb = pd.GetBoundingBox(); e = [pcbnew.ToMM(v) for v in (bb.GetLeft(), bb.GetTop(), bb.GetRight(), bb.GetBottom())]
        if (e[0] < X0 + .3 or e[1] < Y0 + .3 or e[2] > X1 - .3 or e[3] > Y1 - .3): print('edge', p, pd.GetNumber(), [round(v, 2) for v in e]); bad += 1; break
print('placed', len(P), 'problems', bad)
if ONLY_PLACE:
    b.Save(PCB); sys.exit()

# ------------------------------------------------------------------ fixed pre-routes (locked; the autorouter keeps them)
def lk(fn, *a, **k):
    n0 = len(list(b.GetTracks())); fn(*a, **k)
    for t in list(b.GetTracks())[n0:]: t.SetLocked(True)
def pn(ref, net): return [v for k, v in P[ref].items() if not k.endswith('*') and bd.parts[ref]['nets'].get(k) == net][0]
def T(net, w, *pts, layer=F): lk(trk, list(pts), w, layer, net)

# 12 V input: J1.1 -> F1 -> D1 / D2 -> C1, FB1 -> C2, C3 -> U1
j, f = P['J1']['1'], pn('F1', '+12V'); T('+12V', 1.0, j, (f[0], j[1]), f)
f, d1, d2 = pn('F1', 'VIN_F'), pn('D1', 'VIN_F'), pn('D2', 'VIN_F')
T('VIN_F', 1.0, f, (d2[0], f[1]), d2); T('VIN_F', 1.0, f, (f[0], 13.4), (d1[0], d1[1]))
d, fb, c = pn('D2', 'VIN_L'), pn('FB1', 'VIN_L'), pn('C1', 'VIN_L')
T('VIN_L', 0.8, d, fb); T('VIN_L', 0.8, d, (21.35, d[1] + 0.6), (21.45, 20.6), c)
fb, c2, c3, u = pn('FB1', 'VIN_B'), pn('C2', 'VIN_B'), pn('C3', 'VIN_B'), P['U1']['2']
T('VIN_B', 0.7, fb, (20.5, 20.7), (20.5, u[1])); T('VIN_B', 0.7, (20.5, c3[1]), c3); T('VIN_B', 0.8, c2, u)
# buck switch node and output
s, l, k = P['U1']['8'], pn('L1', 'BUCK_SW'), pn('D4', 'BUCK_SW'); cs, cb = pn('C4', 'BUCK_SW'), pn('C4', 'BUCK_BOOT')
T('BUCK_SW', 0.6, s, (l[0], s[1])); T('BUCK_SW', 0.8, s, k); T('BUCK_SW', 0.3, (s[0], 28.25), (17.8, 28.25), cs); T('BUCK_BOOT', 0.3, cb, P['U1']['1'])
o, c7, c8 = pn('L1', '+3V3'), pn('C7', '+3V3'), pn('C8', '+3V3')
T('+3V3', 1.0, o, (o[0] - 0.9, c7[1]), c7); T('+3V3', 1.2, o, c8)
c9, c10 = pn('C9', '+3V3'), pn('C10', '+3V3')
T('+3V3', 0.8, c7, (c9[0], c7[1] + 1.75), c9); T('+3V3', 0.8, c10, (c9[0], c10[1] + 1.0)); T('+3V3', 0.4, c9, pn('C11', '+3V3'))
for x in (6.35, 7.0, 8.45): lk(via, x, 29.05, '+3V3', 0.6, 0.3); T('+3V3', 0.5, (x, 29.05), (c8[0], 29.05))
# backlight boost switch node
l, s, a = pn('L2', 'BL_SW'), P['U4']['1'], pn('D5', 'BL_SW')
T('BL_SW', 0.5, l, (24.95, l[1] + 2.2), (24.95, s[1]), a); T('BL_SW', 0.3, s, (24.95, s[1]))
k, c = pn('D5', 'LED_A'), pn('C14', 'LED_A'); T('LED_A', 0.4, k, c)

# CAN pairs: J1 -> clamp -> transceiver. CAN-L crosses under CAN-H on the back.
for n, ph, d, u in (('CAN1_', '3', 'D6', 'U2'), ('CAN2_', '5', 'D7', 'U6')):
    h, l = P['J1'][ph], P['J1'][str(int(ph) + 1)]; d, u = P[d], P[u]; xc = (u['6'][0] + u['7'][0]) / 2
    T(n + 'H', 0.25, h, (h[0], 10.6), d['1'], (xc + 1.3, 12.9), (xc + 1.3, 14.2), (xc + 0.8, 14.7), (u['7'][0] + 0.15, 14.7), (u['7'][0], 14.85), u['7'])
    T(n + 'L', 0.25, l, (l[0], 10.6), d['2'], (xc - 1.15, 13.1)); lk(via, xc - 1.15, 13.1, n + 'L', 0.5, 0.3)
    xv, yv = u['6'][0], 16.85
    T(n + 'L', 0.25, (xc - 1.15, 13.1), (xc - 1.15, yv - (xv - xc + 1.15)), (xv, yv), layer=B); lk(via, xv, yv, n + 'L', 0.5, 0.3); T(n + 'L', 0.25, (xv, yv), u['6'])
    lk(via, u['2'][0], 18.8, 'GND', 0.5, 0.3); T('GND', 0.3, u['2'], (u['2'][0], 18.8))
r = P['R11']['1']; lk(via, 18.0, 10.62, 'CAN1_H', 0.5, 0.3); T('CAN1_H', 0.25, (18.0, 10.62), (10.9, 10.62), layer=B); lk(via, 10.9, 10.62, 'CAN1_H', 0.5, 0.3); T('CAN1_H', 0.25, (10.9, 10.62), r)
q, r = P['J3']['B5'], pn('R21', 'USB_CC2'); T('USB_CC2', 0.15, q, (5.2, q[1]), (4.95, q[1] + 0.25), (4.95, r[1] - 0.24), r)
q, r = P['J3']['A5'], pn('R20', 'USB_CC1'); T('USB_CC1', 0.15, q, (5.5, q[1]), (4.6, q[1] + 0.9), (4.6, 22.6), r)
T('GND', 0.3, pn('C20', 'GND'), (10.3, 21.4), pn('C6', 'GND'))
# USB-C data pads: D+ joined on the inside, D- on the outside, both down to U5 on the back
j = P['J3']
T('USB_DP', 0.15, j['A6'], (6.4, j['A6'][1]), (6.4, j['B6'][1]), j['B6']); T('USB_DN', 0.15, j['A7'], (8.38, j['A7'][1]), (8.38, j['B7'][1]), j['B7'], (6.0, j['B7'][1]))
ym = (j['A6'][1] + j['B6'][1]) / 2; T('USB_DP', 0.15, (6.4, ym), (6.0, ym)); lk(via, 6.0, ym, 'USB_DP', 0.5, 0.3); lk(via, 6.0, j['B7'][1], 'USB_DN', 0.5, 0.3)
T('USB_DP', 0.2, (6.0, ym), (4.8, ym + 1.2), (4.8, 20.5), (4.8 - (P['U5']['1'][1] - 20.5), P['U5']['1'][1]), (2.45, P['U5']['1'][1]), layer=B)
T('USB_DN', 0.2, (6.0, j['B7'][1]), (5.0, j['B7'][1]), (4.1, j['B7'][1] + 0.9), (4.1, 20.4), (3.3, 21.2), (2.0, 21.2), (1.55, 21.65), (1.55, 24.0), (2.5, 24.95), (3.25, 24.95), layer=B)
T('VBUS', 0.3, j['A4'], (8.15, j['A4'][1]), (8.4, 13.9)); lk(via, 8.4, 13.9, 'VBUS', 0.5, 0.3); lk(via, 8.4, 18.75, 'VBUS', 0.5, 0.3)
T('VBUS', 0.3, j['A9'], (8.2, j['A9'][1]), (8.4, 18.75)); T('VBUS', 0.3, (8.4, 18.75), (8.45, 18.8), (8.45, 20.9), (7.9, 21.45), (7.4, 21.45), pn('C21', 'VBUS'))
T('VBUS', 0.3, (8.4, 13.9), (8.4, 21.0), (5.05, 24.35), layer=B); lk(via, 5.05, 24.35, 'VBUS', 0.5, 0.3); T('VBUS', 0.3, (5.05, 24.35), (4.55, 24.35))
# USB supply: D3 -> VIN_L as a track in the +3V3 plane layer
k = pn('D3', 'VIN_L'); lk(via, k[0], 25.1, 'VIN_L', 0.6, 0.3); T('VIN_L', 0.6, k, (k[0], 25.1)); lk(via, 21.4, 19.4, 'VIN_L', 0.6, 0.3)
T('VIN_L', 0.6, (k[0], 25.1), (k[0], 22.0), (1.6, 21.45), (7.8, 21.45), (8.3, 20.95), (20.8, 20.95), (21.4, 20.35), (21.4, 19.4), layer=IN2)

# USB pair under the module on the back; D+ and D- each pass through U5
m, u = P['U3'], P['U5']
T('USB_DN', 0.2, m['13'], (3.25, m['13'][1])); lk(via, 3.25, m['13'][1], 'USB_DN', 0.5, 0.3)
T('USB_DN', 0.2, (3.25, m['13'][1]), (3.25, 24.95), layer=B); lk(via, 3.25, 24.95, 'USB_DN', 0.5, 0.3); T('USB_DN', 0.2, (3.25, 24.95), (3.25, u['4'][1]), u['4']); T('USB_DN', 0.2, u['3'], u['4'])
T('USB_DP', 0.2, m['14'], (3.75, m['14'][1])); lk(via, 3.75, m['14'][1], 'USB_DP', 0.5, 0.3)
T('USB_DP', 0.2, (3.75, m['14'][1]), (3.75, 23.65), (2.45, u['1'][1]), layer=B); lk(via, 2.45, u['1'][1], 'USB_DP', 0.5, 0.3); T('USB_DP', 0.2, u['1'], u['6'])
lk(via, 2.45, 23.45, 'GND', 0.5, 0.3); T('GND', 0.4, u['2'], (2.45, 23.45))
v = pn('D3', 'VBUS'); T('VBUS', 0.3, u['5'], (4.55, u['5'][1]), (4.55, 25.3), (v[0], 26.0), v)
# switch wires: hole -> clamp
for k in range(4):
    T('SW%d_IN' % (k + 1), 0.25, P['J4'][str(k + 1)], P['D8' if k < 2 else 'D9'][str(k % 2 + 1)])
# backlight PWM down the gap between the module and L2
u4 = P['U4']['4']; T('BL_PWM', 0.15, m['35'], (20.21, m['35'][1]), (20.57, m['35'][1] + 0.36), (20.57, u4[1] - 0.3), (20.87, u4[1]), u4)
# BOOT: module pin 27 to R6 / S2 on the back
r = pn('R6', 'BOOT'); T('BOOT', 0.15, m['27'], (18.1, m['27'][1])); lk(via, 18.1, m['27'][1], 'BOOT', 0.5, 0.3)
T('BOOT', 0.15, (18.1, m['27'][1]), (18.1, 37.8), (r[0], 34.62), layer=B); lk(via, r[0], 34.62, 'BOOT', 0.5, 0.3); T('BOOT', 0.15, (r[0], 34.62), r)
# three outermost panel lines round the module's lower left corner
for n, (pin, x, y) in enumerate([('8', 0.40, 55.20), ('9', 0.72, 54.88), ('10', 1.04, 54.56)]):
    a, j = m[pin], P['J2'][str(8 + n)]; net = bd.parts['U3']['nets'][pin]; e = a[0] - 0.9
    T(net, 0.15, a, (e, a[1]), (x, a[1] + e - x), (x, y - 0.6), (x + 0.6, y), (j[0] - 0.4, y), (j[0], y + 0.4), j)

# LCD reset on the back beside BOOT, to its pull-down and the panel tail
a, q, e = m['37'], pn('R8', 'LCD_RST'), P['J2']['35']
T('LCD_RST', 0.15, a, (17.6, a[1])); lk(via, 17.6, a[1], 'LCD_RST', 0.5, 0.3); T('LCD_RST', 0.15, (17.6, a[1]), (17.6, 51.6), (q[0], 51.6 + q[0] - 17.6), (q[0], 54.6), layer=B)
lk(via, q[0], 54.6, 'LCD_RST', 0.5, 0.3); T('LCD_RST', 0.15, q, (q[0], 54.6), (e[0], 54.6 + e[0] - q[0]), e)
# the next two dive under the module's bottom row
for pin, j, x, y in (('11', '11', 4.4, 55.25), ('12', '12', 5.0, 54.6)):
    a, q = m[pin], P['J2'][j]; net = bd.parts['U3']['nets'][pin]
    T(net, 0.15, a, (x, a[1])); lk(via, x, a[1], net, 0.5, 0.3); T(net, 0.15, (x, a[1]), (x, y - (q[0] - x)), (q[0], y), layer=B); lk(via, q[0], y, net, 0.5, 0.3); T(net, 0.15, (q[0], y), q)

# ------------------------------------------------------------------ plane fan-out: a via beside every SMD pad on GND (In1) and +3V3 (In2)
ko = [(-1.5 - 3.15, -.69 - 3.15, -1.5 + 3.15, -.69 + 2.35), (0.9, -11.5, 4.6, -9.8)]     # module keepouts (footprint coordinates)
u3x, u3y = [pcbnew.ToMM(v) for v in (bd.fps['U3'].GetPosition().x, bd.fps['U3'].GetPosition().y)]
allpads = [pd for f in b.GetFootprints() for pd in f.Pads()]
def hit(x, y, r, net, isvia):
    pt = V(x, y)
    if not (X0 + 0.3 + r - 0.15 < x < X1 - 0.3 - r + 0.15 and Y0 + 0.3 + r - 0.15 < y < Y1 - 0.3 - r + 0.15): return True
    for a in ko:
        if u3x + a[0] - r < x < u3x + a[2] + r and u3y + a[1] - r < y < u3y + a[3] + r: return True
    for pd in allpads:
        if pd.GetNetname() != net and pd.HitTest(pt, mm(r + (0.1 if pd.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH else 0))): return True
        if isvia and pd.HitTest(pt, mm(0.27)): return True                    # never via-in-pad
        if isvia and pd.GetDrillSizeX() and (pd.GetPosition() - pt).EuclideanNorm() < pd.GetDrillSizeX() / 2 + mm(0.15 + 0.25): return True
    for t in b.GetTracks():
        if t.GetNetname() != net and t.HitTest(pt, mm(r)): return True
        if isvia and t.Type() == pcbnew.PCB_VIA_T and (t.GetPosition() - pt).EuclideanNorm() < mm(0.65): return True
    return False
def fan(pd, net, n=1):
    px, py = pcbnew.ToMM(pd.GetPosition().x), pcbnew.ToMM(pd.GetPosition().y)
    bb = pd.GetBoundingBox(); hw, hh = pcbnew.ToMM(bb.GetWidth()) / 2, pcbnew.ToMM(bb.GetHeight()) / 2
    w = min(0.4, 2 * min(hw, hh)); done = 0; c = []
    for d in (0.3, 0.4, 0.5, 0.65, 0.8, 1.0, 1.25, 1.5, 1.8):
        for k in range(48):
            a = 2 * math.pi * k / 48; ux, uy = math.cos(a), math.sin(a)
            t = min(hw / abs(ux) if abs(ux) > 1e-6 else 99, hh / abs(uy) if abs(uy) > 1e-6 else 99)
            c.append((d, px + ux * (t + d), py + uy * (t + d)))
    for d, x, y in c:
        x, y = round(x, 2), round(y, 2)
        if hit(x, y, 0.25 + 0.17, net, True): continue
        if any(hit(px + (x - px) * i / 10, py + (y - py) * i / 10, w / 2 + 0.16, net, False) for i in range(1, 11)): continue
        lk(via, x, y, net, 0.5, 0.3); T(net, w, (px, py), (x, y)); done += 1
        if done == n: return True
    return done > 0
MULTI = {('C2', 'GND'): 3, ('C1', 'GND'): 2, ('D1', 'GND'): 4, ('D4', 'GND'): 3, ('C7', 'GND'): 3, ('C8', 'GND'): 3, ('C9', 'GND'): 2, ('C10', '+3V3'): 2,
         ('U3', '+3V3'): 2, ('L2', '+3V3'): 2, ('J1', 'GND'): 2, ('C14', 'GND'): 2, ('C15', '+3V3'): 2}
fails = 0; count = 0
def dens(pd): return min(pd.GetSizeX(), pd.GetSizeY())
for pd in sorted(allpads, key=dens):
    net = pd.GetNetname(); ref = pd.GetParentFootprint().GetReference()
    if net not in ('GND', '+3V3') or pd.GetAttribute() != pcbnew.PAD_ATTRIB_SMD or (ref in ('U1', 'U3') and pd.GetNumber() in ('9', '41')): continue
    if fan(pd, net, MULTI.get((ref, net), 1)): count += 1
    else: fails += 1; print('no via for', ref, pd.GetNumber(), net)
print('plane fan-out pads', count, 'without via', fails)

b.Save(PCB)
if 'dsn' in sys.argv:
    b2 = pcbnew.LoadBoard(PCB)
    for d in b2.GetDrawings():               # smaller outline for the router, so vias and tracks keep the 0.3 mm edge clearance
        if d.GetLayer() == pcbnew.Edge_Cuts: d.SetStart(V(X0 + 0.13, Y0 + 0.13)); d.SetEnd(V(X1 - 0.13, Y1 - 0.13))
    DSN = sys.argv[sys.argv.index('dsn') + 1]
    print('DSN export', pcbnew.ExportSpecctraDSN(b2, DSN))
