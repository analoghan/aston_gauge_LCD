# Shared helpers for gen_pcb.py / finish_pcb.py (gauge controller rev A). Adapted from the Aston CAN BCM scripts.
# Run under KiCad's bundled python.
import json, os, pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
G = os.path.dirname(HERE) + '/'
SYSFP = '/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints/'
BASE = HERE + '/base.kicad_pcb'        # starting board (setup only); switched to 4 layers below
PROJ = 'GaugeS31'
SCH = PROJ + '.kicad_sch'
PCB = G + PROJ + '.kicad_pcb'
mm = pcbnew.FromMM
V = lambda x, y: pcbnew.VECTOR2I(mm(x), mm(y))
F, B, IN1, IN2 = pcbnew.F_Cu, pcbnew.B_Cu, pcbnew.In1_Cu, pcbnew.In2_Cu
io = pcbnew.PCB_IO_KICAD_SEXPR()

# Board outline (mm). Every part on the top (rear-facing) side; the bare bottom side lies against the panel.
X0, Y0, X1, Y1 = 0.0, 0.0, 26.0, 63.1


class Board:
    def __init__(self):
        data = json.load(open(HERE + '/gen_parts.json'))
        self.parts = {p['ref']: p for p in data['parts'] if not p['ref'].startswith('#')}
        b = pcbnew.LoadBoard(BASE); b.SetCopperLayerCount(4)
        for t in list(b.GetTracks()): b.Remove(t)
        for z in list(b.Zones()): b.Remove(z)
        self._gone = list(b.GetFootprints())            # keep them referenced: freeing them breaks the SWIG wrappers
        for f in self._gone: b.Remove(f)
        nets = sorted({n for p in self.parts.values() for n in p['nets'].values()})
        for n in nets: b.Add(pcbnew.NETINFO_ITEM(b, n))
        self.b = b
        self.fps = {}

    def setup_rules(self):
        ds = self.b.GetDesignSettings()
        ds.m_CopperEdgeClearance = mm(0.3); ds.m_HoleClearance = mm(0.2); ds.m_MinResolvedSpokes = 1
        ds.m_MinSilkTextHeight = mm(0.6)
        ns = ds.m_NetSettings
        d = ns.GetDefaultNetclass(); d.SetTrackWidth(mm(0.15)); d.SetClearance(mm(0.15)); d.SetViaDiameter(mm(0.5)); d.SetViaDrill(mm(0.3))
        ds.m_TrackMinWidth = mm(0.15); ds.m_MinClearance = mm(0.15); ds.m_ViasMinSize = mm(0.5); ds.m_MinThroughDrill = mm(0.2)
        ns.ClearNetclassPatternAssignments()
        for name, w, c, nets in [('PWR12', 0.8, 0.2, ['+12V', 'VIN_F', 'VIN_L', 'VIN_B', 'BUCK_SW']),
                                 ('Power', 0.4, 0.15, ['VBUS']), ('Planes', 0.4, 0.15, ['+3V3', 'GND']), ('LED', 0.25, 0.2, ['LED_A', 'BL_SW', 'LED_K']),
                                 ('CAN', 0.25, 0.15, ['CAN%d_%s' % (c, s) for c in (1, 2) for s in ('H', 'L', 'TERM')]), ('SWIN', 0.2, 0.15, ['SW1_IN', 'SW2_IN', 'SW3_IN', 'SW4_IN'])]:
            nc = pcbnew.NETCLASS(name); nc.SetTrackWidth(mm(w)); nc.SetClearance(mm(c)); nc.SetViaDiameter(mm(0.6)); nc.SetViaDrill(mm(0.3))
            ns.SetNetclass(name, nc)
            for n in nets: ns.SetNetclassPatternAssignment(n, name)
        ns.RecomputeEffectiveNetclasses()
        for l in (IN1, IN2): self.b.SetLayerType(l, pcbnew.LT_POWER)     # planes: the autorouter leaves them alone
        self.b.SetLayerName(IN1, 'In1.Cu'); self.b.SetLayerName(IN2, 'In2.Cu')
        self.b.SynchronizeNetsAndNetClasses(True)

    def N(self, n):
        net = self.b.FindNet(n)
        assert net is not None, n
        return net

    def _link(self, fp, ref, attrs):
        p = self.parts[ref]
        fp.SetReference(ref); fp.SetValue(p['value'])
        fp.SetPath(pcbnew.KIID_PATH('/' + p['uuid']))
        fp.SetSheetname('/'); fp.SetSheetfile(SCH)
        for pad in fp.Pads():
            n = pad.GetNumber()
            if n in p['nets']: pad.SetNet(self.N(p['nets'][n]))
        fp.SetAttributes(attrs)
        if attrs & pcbnew.FP_SMD or not (attrs & pcbnew.FP_EXCLUDE_FROM_BOM):
            if p['lcsc']: fp.SetField('LCSC', p['lcsc'])
            for k, v in p['extra'].items(): fp.SetField(k, v)
        self.fps[ref] = fp

    def place(self, ref, x, y, rot=0, bottom=False, hand=False):
        p = self.parts[ref]
        lib, name = p['fp'].split(':')
        path = (G + 'GaugeS31.pretty') if lib == 'GaugeS31' else (SYSFP + lib + '.pretty')
        fp = io.FootprintLoad(path, name); fp.SetFPID(pcbnew.LIB_ID(lib, name))
        self.b.Add(fp); fp.SetPosition(V(x, y))
        if bottom: fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
        fp.SetOrientationDegrees(rot)
        if hand:   # hand-fitted: left out of JLC's BOM and placement file (an SMD part keeps its LCSC field)
            th = any(pd.GetAttribute() == pcbnew.PAD_ATTRIB_PTH for pd in fp.Pads())
            attrs = (pcbnew.FP_THROUGH_HOLE if th else pcbnew.FP_SMD) | pcbnew.FP_EXCLUDE_FROM_POS_FILES | pcbnew.FP_EXCLUDE_FROM_BOM
        else:
            th = any(pd.GetAttribute() == pcbnew.PAD_ATTRIB_PTH for pd in fp.Pads())
            attrs = pcbnew.FP_THROUGH_HOLE if th else pcbnew.FP_SMD
        for pd in fp.Pads():                    # thermal vias: 0.3 mm holes (no small-drill charge)
            if pd.GetAttribute() == pcbnew.PAD_ATTRIB_PTH and 0 < pd.GetDrillSizeX() < mm(0.3):
                pd.SetDrillSize(V(0.3, 0.3)); pd.SetSize(pcbnew.PADSTACK.ALL_LAYERS, V(max(0.5, pcbnew.ToMM(pd.GetSizeX())), max(0.5, pcbnew.ToMM(pd.GetSizeY()))))
        if ref == 'J4': attrs = pcbnew.FP_THROUGH_HOLE | pcbnew.FP_EXCLUDE_FROM_POS_FILES | pcbnew.FP_EXCLUDE_FROM_BOM
        if ref.startswith('JP'): attrs = pcbnew.FP_SMD | pcbnew.FP_EXCLUDE_FROM_POS_FILES | pcbnew.FP_EXCLUDE_FROM_BOM
        self._link(fp, ref, attrs)
        for fld in fp.GetFields():
            if fld.GetName() != 'Reference': fld.SetVisible(False)
        ref_f = fp.Reference(); ref_f.SetTextSize(V(0.6, 0.6)); ref_f.SetTextThickness(mm(0.1))
        return self.pads(ref)

    def pads(self, ref):
        fp = self.fps[ref]
        out = {}
        for pd in fp.Pads():
            n = pd.GetNumber()
            if not n: continue
            xy = (round(pcbnew.ToMM(pd.GetPosition().x), 3), round(pcbnew.ToMM(pd.GetPosition().y), 3))
            out.setdefault(n, xy)
            out.setdefault(n + '*', []).append(xy)
        return out

    def find(self, nets, prefix='R', fp_contains=None):
        """The one part whose net set is exactly `nets` (and whose ref starts with prefix)."""
        hits = [r for r, p in self.parts.items() if r.startswith(prefix) and set(p['nets'].values()) == set(nets)
                and (fp_contains is None or fp_contains in p['fp'])]
        assert len(hits) == 1, (nets, prefix, hits)
        return hits[0]

    def trk(self, pts, w, layer, net):
        for (x1, y1), (x2, y2) in zip(pts, pts[1:]):
            if (x1, y1) == (x2, y2): continue
            t = pcbnew.PCB_TRACK(self.b); t.SetStart(V(x1, y1)); t.SetEnd(V(x2, y2))
            t.SetWidth(mm(w)); t.SetLayer(layer); t.SetNet(self.N(net)); self.b.Add(t)

    def via(self, x, y, net, d=0.6, drill=0.3):
        v = pcbnew.PCB_VIA(self.b); v.SetPosition(V(x, y)); v.SetDrill(mm(drill)); v.SetWidth(mm(d)); v.SetNet(self.N(net)); self.b.Add(v)
