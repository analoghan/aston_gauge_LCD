# Import the Freerouting session, add planes, power pours, stitching and silkscreen, fill, save.
# Usage: <kicad python> finish_pcb.py <session.ses>
import sys, os, re, subprocess, tempfile
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pcb_lib import *

b = pcbnew.LoadBoard(PCB); N = b.FindNet
n0 = len(list(b.GetTracks())); ok = pcbnew.ImportSpecctraSES(b, sys.argv[1])
print('SES import', ok, 'tracks before', n0, 'after', len(list(b.GetTracks())))
# ground vias inside a module keepout go (the pour connects those pads)
kz = [z for f in b.GetFootprints() for z in f.Zones()]
drop = [t for t in b.GetTracks() if t.Type() == pcbnew.PCB_VIA_T and t.GetNetname() == 'GND' and any(z.Outline().Collide(t.GetPosition(), mm(0.25)) for z in kz)]
drop += [t for t in b.GetTracks() if t.Type() == pcbnew.PCB_TRACE_T and any(v.GetPosition() in (t.GetStart(), t.GetEnd()) for v in drop)]
for t in drop: b.Remove(t)
print('removed from keepouts', len(drop))
from complete import complete_all
complete_all(b)
fps = {f.GetReference(): f for f in b.GetFootprints()}
for z in list(b.Zones()): b.Remove(z)

def zone(layer, net, pts, prio=0, clr=0.2, full=True):
    z = pcbnew.ZONE(b); z.SetLayer(layer); z.SetNet(N(net)); o = z.Outline(); o.NewOutline()
    for x, y in pts: o.Append(mm(x), mm(y))
    z.SetLocalClearance(mm(clr)); z.SetMinThickness(mm(0.2)); z.SetAssignedPriority(prio)
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL if full else pcbnew.ZONE_CONNECTION_THERMAL)
    z.SetThermalReliefGap(mm(0.2)); z.SetThermalReliefSpokeWidth(mm(0.3))
    z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS); b.Add(z); return z
box = lambda x0, y0, x1, y1: [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]
edge = box(X0 + .3, Y0 + .3, X1 - .3, Y1 - .3)
zone(F, 'GND', edge, full=False); zone(B, 'GND', edge); zone(IN1, 'GND', edge); zone(IN2, '+3V3', edge)
# power pours over the hand routes (cooler, lower impedance)
zone(F, '+3V3', [(4.6, 24.6), (8.75, 24.6), (8.75, 31.3), (2.0, 31.3), (2.0, 30.6), (2.9, 30.1), (2.2, 29.2), (2.2, 27.6), (4.6, 27.6)], 5)
zone(F, 'BUCK_SW', [(10.8, 24.4), (12.4, 24.4), (12.4, 26.75), (14.7, 26.75), (14.7, 30.1), (12.9, 30.1), (12.9, 28.6), (10.8, 28.6)], 6)
zone(F, 'VIN_F', box(19.0, 11.2, 23.2, 13.7), 5)
zone(F, 'VIN_B', box(19.9, 22.9, 22.7, 26.9), 5)
for r in ('U1', 'U5', 'C20', 'C1', 'C2', 'D1', 'D4', 'C7', 'C8', 'C9'):      # GND pads that carry current or heat join the pour solidly
    for p in fps[r].Pads():
        if p.GetNetname() == 'GND': p.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)

for p in fps['J4'].Pads(): p.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_THERMAL)      # hand-soldered

# no-connect pins get the schematic's 'unconnected-(...)' nets (keeps schematic parity clean)
NET = os.path.join(tempfile.mkdtemp(), 'parity.net')
subprocess.run(['/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli', 'sch', 'export', 'netlist', '-o', NET, G + SCH], capture_output=True)
nl = open(NET).read()
for m in re.finditer(r'\(net\s*\(code "?\d+"?\)\s*\(name "(unconnected-[^"]*)"\)(.*?)(?=\(net\s*\(code|\Z)', nl, re.S):
    for ref, pnum in re.findall(r'\(ref "([^"]*)"\)\s*\(pin "([^"]*)"\)', m.group(2)):
        if ref in fps:
            ni = N(m.group(1))
            if ni is None: ni = pcbnew.NETINFO_ITEM(b, m.group(1)); b.Add(ni)
            for p in fps[ref].Pads():
                if p.GetNumber() == pnum: p.SetNet(ni)

# GND stitching: a grid of candidate vias, kept only where the F, B and In1 pours all reach
filler = pcbnew.ZONE_FILLER(b); filler.Fill(b.Zones())
items = list(b.GetTracks()) + [p for f in b.GetFootprints() for p in f.Pads()]
gz = [z for z in b.Zones() if z.GetNetname() == 'GND']; pz = [z for z in b.Zones() if z.GetNetname() != 'GND' and z.GetLayer() != IN2]
def clear(x, y):
    pt = V(x, y)
    for it in items:
        if it.Type() == pcbnew.PCB_VIA_T and (it.GetPosition() - pt).EuclideanNorm() < mm(0.9): return False
        if it.HitTest(pt, mm(0.25 + 0.2)): return False
    if any(z.HitTestFilledArea(z.GetLayer(), pt, mm(0.4)) for z in pz): return False
    return all(z.HitTestFilledArea(z.GetLayer(), pt) for z in gz)
added = 0; yy = 0.8
while yy < Y1 - 0.6:
    xx = 0.8
    while xx < X1 - 0.6:
        if clear(xx, yy):
            v = pcbnew.PCB_VIA(b); v.SetPosition(V(xx, yy)); v.SetDrill(mm(.3)); v.SetWidth(mm(.5)); v.SetNet(N('GND')); b.Add(v); items.append(v); added += 1
        xx += 1.8
    yy += 1.8
print('stitching vias', added)

# every F/B ground fragment needs its own via to the In1 plane
def link():
    filler.Fill(b.Zones()); n = 0
    vs = [t.GetPosition() for t in b.GetTracks() if t.Type() == pcbnew.PCB_VIA_T and t.GetNetname() == 'GND']
    vs += [p.GetPosition() for f in b.GetFootprints() for p in f.Pads() if p.GetNetname() == 'GND' and p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH]
    for z in gz:
        poly = z.GetFilledPolysList(z.GetLayer())
        for i in range(poly.OutlineCount()):
            one = pcbnew.SHAPE_POLY_SET(); one.AddOutline(poly.Outline(i))
            for h in range(poly.HoleCount(i)): one.AddHole(poly.Hole(i, h))
            if any(one.Contains(v) for v in vs): continue
            bb = one.BBox(); spot = None; y = pcbnew.ToMM(bb.GetTop())
            while y < pcbnew.ToMM(bb.GetBottom()) and not spot:
                x = pcbnew.ToMM(bb.GetLeft())
                while x < pcbnew.ToMM(bb.GetRight()) and not spot:
                    pt = V(x, y)
                    if one.Contains(pt) and X0 + .55 < x < X1 - .55 and Y0 + .55 < y < Y1 - .55 and not any(
                        (it.GetNetname() != 'GND' and it.HitTest(pt, mm(0.25 + 0.21))) or (it.Type() == pcbnew.PCB_VIA_T and (it.GetPosition() - pt).EuclideanNorm() < mm(0.6))
                        or (it.Type() == pcbnew.PCB_PAD_T and it.HitTest(pt, mm(0.26))) for it in items): spot = (x, y)
                    x += 0.1
                y += 0.1
            if spot:
                v = pcbnew.PCB_VIA(b); v.SetPosition(V(*spot)); v.SetDrill(mm(.3)); v.SetWidth(mm(.5)); v.SetNet(N('GND')); b.Add(v); items.append(v); n += 1
            else: print('GND fragment without via near', [round(q, 2) for q in pcbnew.ToMM(bb.Centre())], pcbnew.LayerName(z.GetLayer()), 'mm2', round(one.Area() / 1e12, 2))
    return n
for k in range(3):
    n = link(); print('GND link vias', n)
    if not n: break

# ------------------------------------------------------------------ silkscreen
def txt(s, x, y, size=0.8, layer=pcbnew.F_SilkS, rot=0, th=None):
    t = pcbnew.PCB_TEXT(b); t.SetText(s); t.SetPosition(V(x, y)); t.SetLayer(layer); t.SetTextAngleDegrees(rot)
    t.SetTextSize(V(size, size)); t.SetTextThickness(mm(th or size * 0.15)); t.SetMirrored(layer == pcbnew.B_SilkS); b.Add(t)
for f in fps.values(): f.Reference().SetVisible(False)      # too dense for references: see fab/ assembly drawing
exec(open(HERE + '/silk.py').read())
tb = b.GetTitleBlock(); tb.SetTitle('Gauge controller, HD371001C40, ESP32-S31/S3'); tb.SetRevision('A'); b.SetTitleBlock(tb)
filler.Fill(b.Zones()); b.Save(PCB); print('saved')
