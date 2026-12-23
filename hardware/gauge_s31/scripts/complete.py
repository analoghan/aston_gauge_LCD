# Finishes signal connections the autorouter left open: shortest F/B path with vias, on the board as routed.
# complete(b, net) adds 0.15 mm tracks / 0.5 mm vias and returns True, or returns False when no legal path exists.
import heapq, pcbnew
from pcb_lib import mm, V, F, B, X0, Y0, X1, Y1
S = 0.05; NX, NY = int((X1 - X0) / S) + 1, int((Y1 - Y0) / S) + 1

def _raster(poly, val, grid):
    bb = poly.BBox(); x0, x1 = max(0, int(pcbnew.ToMM(bb.GetLeft()) / S)), min(NX - 1, int(pcbnew.ToMM(bb.GetRight()) / S) + 1)
    for iy in range(max(0, int(pcbnew.ToMM(bb.GetTop()) / S)), min(NY - 1, int(pcbnew.ToMM(bb.GetBottom()) / S) + 1) + 1):
        for ix in range(x0, x1 + 1):
            if poly.Contains(pcbnew.VECTOR2I(mm(ix * S), mm(iy * S))): grid[iy * NX + ix] = val

def _shape(it, layer, grow):
    p = pcbnew.SHAPE_POLY_SET(); it.TransformShapeToPolygon(p, layer, mm(grow), mm(0.01), pcbnew.ERROR_OUTSIDE); return p

def complete(b, net, w=0.15, clr=0.155, vd=0.5):
    code = b.FindNet(net).GetNetCode(); b.BuildConnectivity(); cn = b.GetConnectivity()
    pads = [p for f in b.GetFootprints() for p in f.Pads()]; items = pads + list(b.GetTracks())
    mine = [i for i in items if i.GetNetCode() == code]
    group = {}                                                      # clusters of connected copper
    def key(i): return i.m_Uuid.AsString()
    todo = {key(i): i for i in mine}; clusters = []
    while todo:
        k, i = todo.popitem(); c = [i]; st = [i]
        while st:
            for j in cn.GetConnectedItems(st.pop()):
                if key(j) in todo: todo.pop(key(j)); c.append(j); st.append(j)
        clusters.append(c)
    if len(clusters) < 2: return True
    n = NX * NY; block = {F: bytearray(n), B: bytearray(n)}; vblock = bytearray(n)
    e = 0.31 + w / 2; ev = 0.31 + vd / 2
    for iy in range(NY):
        for ix in range(NX):
            d = min(ix, NX - 1 - ix, iy, NY - 1 - iy) * S
            if d < ev:
                vblock[iy * NX + ix] = 1
                if d < e: block[F][iy * NX + ix] = block[B][iy * NX + ix] = 1
    cls = lambda i: max(clr, 0.205) if i.GetNetname() in ('+12V', 'VIN_F', 'VIN_L', 'VIN_B', 'BUCK_SW', 'LED_A', 'BL_SW', 'LED_K') else clr
    for i in items:
        same = i.GetNetCode() == code; hole = i.Type() == pcbnew.PCB_VIA_T or (i.Type() == pcbnew.PCB_PAD_T and i.GetDrillSizeX())
        for l in (F, B):
            if i.IsOnLayer(l) and not same:
                _raster(_shape(i, l, cls(i) + w / 2), 1, block[l]); _raster(_shape(i, l, cls(i) + vd / 2), 1, vblock)
            elif i.IsOnLayer(l) and i.Type() == pcbnew.PCB_PAD_T: _raster(_shape(i, l, vd / 2 - 0.05), 1, vblock)
        if i.Type() == pcbnew.PCB_PAD_T and i.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH:
            for l in (F, B): _raster(_shape(i, l, 0.205 + w / 2), 1, block[l])
            _raster(_shape(i, F, 0.21 + vd / 2), 1, vblock)
        if i.Type() == pcbnew.PCB_TRACE_T and i.GetLayer() not in (F, B): _raster(_shape(i, i.GetLayer(), 0.205 + vd / 2), 1, vblock)
        if hole and same: _raster(_shape(i, F, 0.3), 1, vblock)
    for f in b.GetFootprints():
        for z in f.Zones():
            p = pcbnew.SHAPE_POLY_SET(z.Outline()); _raster(p, 1, block[F]); q = pcbnew.SHAPE_POLY_SET(z.Outline())
            q.Inflate(mm(vd / 2), pcbnew.CORNER_STRATEGY_CHAMFER_ALL_CORNERS, mm(0.01)); _raster(q, 1, vblock)
            r = pcbnew.SHAPE_POLY_SET(z.Outline()); r.Inflate(mm(w / 2), pcbnew.CORNER_STRATEGY_CHAMFER_ALL_CORNERS, mm(0.01)); _raster(r, 1, block[F])
    clusters.sort(key=len); src, dst = clusters[0], [i for c in clusters[1:] for i in c]
    def cells(lst):
        out = {F: bytearray(n), B: bytearray(n)}
        for i in lst:
            for l in (F, B):
                if i.IsOnLayer(l): _raster(_shape(i, l, -0.02), 1, out[l])
        return out
    s, t = cells(src), cells(dst); L = (F, B); dist = {}; prev = {}; h = []
    for li, l in enumerate(L):
        for c in range(n):
            if s[l][c] and not block[l][c]: dist[(li, c)] = 0; h.append((0, li, c))
    heapq.heapify(h); end = None
    while h:
        d, li, c = heapq.heappop(h)
        if d > dist[(li, c)]: continue
        if t[L[li]][c]: end = (li, c); break
        for dx, dy, k in ((1, 0, 10), (-1, 0, 10), (0, 1, 10), (0, -1, 10), (1, 1, 14), (1, -1, 14), (-1, 1, 14), (-1, -1, 14)):
            c2 = c + dy * NX + dx
            if 0 <= c2 < n and not block[L[li]][c2] and d + k < dist.get((li, c2), 1 << 60):
                dist[(li, c2)] = d + k; prev[(li, c2)] = (li, c); heapq.heappush(h, (d + k, li, c2))
        if not vblock[c] and not block[L[1 - li]][c] and d + 600 < dist.get((1 - li, c), 1 << 60):
            dist[(1 - li, c)] = d + 600; prev[(1 - li, c)] = (li, c); heapq.heappush(h, (d + 600, 1 - li, c))
    if end is None: return False
    path = [end]
    while path[-1] in prev: path.append(prev[path[-1]])
    xy = lambda c: (round((c % NX) * S, 3), round((c // NX) * S, 3))
    netinfo = b.FindNet(net); i = 0; length = 0
    while i < len(path) - 1:
        (l1, c1), (l2, c2) = path[i], path[i + 1]
        if l1 != l2:
            v = pcbnew.PCB_VIA(b); v.SetPosition(V(*xy(c1))); v.SetDrill(mm(0.3)); v.SetWidth(mm(vd)); v.SetNet(netinfo); b.Add(v); i += 1; continue
        j = i + 1; step = c2 - c1
        while j < len(path) - 1 and path[j + 1][0] == l1 and path[j + 1][1] - path[j][1] == step: j += 1
        k = pcbnew.PCB_TRACK(b); k.SetStart(V(*xy(c1))); k.SetEnd(V(*xy(path[j][1]))); k.SetWidth(mm(w)); k.SetLayer(L[l1]); k.SetNet(netinfo); b.Add(k); i = j
    return True

def complete_all(b):
    skip = ('GND', '+3V3')
    for net in sorted({p.GetNetname() for f in b.GetFootprints() for p in f.Pads()} - set(skip)):
        if not net or net.startswith('unconnected-'): continue
        for _ in range(4):
            n0 = len(list(b.GetTracks())); ok = complete(b, net) if _open(b, net) else True
            if not ok: print('STILL OPEN', net); break
            if len(list(b.GetTracks())) == n0: break
            print('completed', net)

def _open(b, net):
    b.BuildConnectivity(); cn = b.GetConnectivity(); code = b.FindNet(net).GetNetCode()
    return cn.GetUnconnectedCount(False) and _clusters(b, cn, code) > 1

def _clusters(b, cn, code):
    items = {i.m_Uuid.AsString(): i for i in [p for f in b.GetFootprints() for p in f.Pads()] + list(b.GetTracks()) if i.GetNetCode() == code}; n = 0
    while items:
        _, i = items.popitem(); st = [i]; n += 1
        while st:
            for j in cn.GetConnectedItems(st.pop()):
                if j.m_Uuid.AsString() in items: items.pop(j.m_Uuid.AsString()); st.append(j)
    return n
