"""Style metrics M1..M11, the comfort gate C, S, T and J of ADR-046 section 3, from the dump JSON of the real-layout test
(-YohakuArrangeDump=<dir>; the same files tools/check_arrangement.py reads).

The C++ planner (apps/ue/Source/YohakuCore/Private/ArrangementStyle.cpp) computes the same numbers with the same formulas. With --check the
values it wrote into the dump ("metrics", "style", "comfort", "rank") are compared with these (+-0.02) and the exit code says whether they agree.
Pure Python (no numpy), so it runs with any python3:  python3 -I tools/style_metrics.py [--check] <dump dir or json files>"""
import argparse
import glob
import json
import math
import os
import sys

NAMES = ['M1', 'M2', 'M3', 'M4', 'M5', 'M6', 'M7', 'M8', 'M9', 'M10', 'M11']
WEIGHTS = {'existing': [0.15, 0.10, 0.15, 0.12, 0.06, 0.10, 0.10, 0.10, 0.07, 0.05, 0.0],
           'select': [0.12, 0.08, 0.12, 0.10, 0.05, 0.08, 0.08, 0.08, 0.05, 0.10, 0.14]}
COMFORT = ('circulation', 'clearances', 'conversation_distance', 'coffee_table', 'tv_glare', 'desk_window', 'kitchen_dining_distance',
           'fridge_door', 'no_back_to_door', 'tall_near_door', 'window_low', 'pendant_over_table', 'light_colour_temp', 'light_wall_wash')
TASTES = ['natural', 'scandinavian', 'modern', 'minimal', 'industrial', 'vintage', 'japanese', 'midcentury', 'classic']
# the primary styles (ADR-046 section 2): name, taste vector, symmetry target sigma* of M5
TARGETS = [('natural_nordic', {'natural': 1.0, 'scandinavian': 1.0}, 0.5),
           ('minimal', {'minimal': 1.0, 'modern': 1.0}, 0.8),
           ('japanese', {'japanese': 1.0, 'natural': 0.5}, 0.6)]
GRID = 50.0
TOL = 0.02
SEATS = ('sofa', 'armchair')
STORAGE = ('open_shelf', 'cabinet', 'wardrobe', 'tv_board')


def clamp(v, lo=0.0, hi=1.0):
    return lo if v < lo else hi if v > hi else v


def trap(x, a, b, c, d, e):
    """0 up to a, rises to 1 at b, 1 up to c, goes to e at d, e after."""
    if x <= a:
        return 0.0
    if x < b:
        return (x - a) / (b - a)
    if x <= c:
        return 1.0
    if x < d:
        return 1.0 + (e - 1.0) * (x - c) / (d - c)
    return e


def mix(parts):
    """Weighted mean of the parts that could be measured ((weight, value or None)); None when none could."""
    w = sum(p for p, v in parts if v is not None)
    return None if w <= 0 else sum(p * v for p, v in parts if v is not None) / w


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1]


def cross(a, b):
    return a[0] * b[1] - a[1] * b[0]


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1])


def add(a, b, s=1.0):
    return (a[0] + b[0] * s, a[1] + b[1] * s)


def length(a):
    return math.hypot(a[0], a[1])


def unit(a):
    n = length(a)
    return (a[0] / n, a[1] / n) if n > 1e-12 else (0.0, 0.0)


class Item:
    def __init__(self, j):
        self.cat = j.get('cat', 'other')
        self.c = (float(j['x']), float(j['z']))
        self.yaw = float(j['yaw'])
        self.sx, self.sy, self.h = float(j['sx']), float(j['sy']), float(j['sz'])
        self.base = float(j.get('base', 0.0))
        self.top = self.base + self.h
        self.locked = bool(j.get('locked', False))
        s = 1.0 if j.get('frontPositiveY', True) else -1.0
        self.ex = (math.cos(self.yaw), -math.sin(self.yaw))
        self.ey = (math.sin(self.yaw), math.cos(self.yaw))
        self.f = (self.ey[0] * s, self.ey[1] * s)
        self.labs = [tuple(float(x) for x in v) for v in j.get('lab', [])]  # (L, a, b, share)
        total = sum(v[3] for v in self.labs)
        if total > 0:
            self.labs = [(v[0], v[1], v[2], v[3] / total) for v in self.labs]
        self.tastes = {k: float(v) for k, v in (j.get('tastes') or {}).items() if k in TASTES}
        self.area = self.sx * self.sy / 1e6  # m2
        self.floor = self.base <= 1.0

    def local(self, p):
        d = sub(p, self.c)
        return dot(d, self.ex), dot(d, self.ey)

    def corners(self):
        hx, hy = self.sx / 2, self.sy / 2
        return [add(add(self.c, self.ex, sx * hx), self.ey, sy * hy) for sx, sy in ((-1, -1), (1, -1), (1, 1), (-1, 1))]

    def contains(self, p):
        x, y = self.local(p)
        return abs(x) <= self.sx / 2 and abs(y) <= self.sy / 2

    def dist(self, p):
        x, y = self.local(p)
        return math.hypot(max(abs(x) - self.sx / 2, 0.0), max(abs(y) - self.sy / 2, 0.0))

    def lightness(self):
        return sum(v[0] * v[3] for v in self.labs) if self.labs else 50.0

    def weight(self):
        """M2: the visual weight (area m2, height, darkness)."""
        return self.area * (0.5 + self.top / 2000.0) * (1.0 + 0.5 * (1.0 - self.lightness() / 100.0))


def ray_box(p, d, it):
    """Entry distance of the ray p + t d (t >= 0) into the box, or None."""
    o = it.local(p)
    v = (dot(d, it.ex), dot(d, it.ey))
    t0, t1 = 0.0, float('inf')
    for k, h in ((0, it.sx / 2), (1, it.sy / 2)):
        if abs(v[k]) < 1e-12:
            if abs(o[k]) > h:
                return None
            continue
        a, b = (-h - o[k]) / v[k], (h - o[k]) / v[k]
        if a > b:
            a, b = b, a
        t0, t1 = max(t0, a), min(t1, b)
        if t0 > t1:
            return None
    return t0


def segment_hits(p, q, it):
    d = sub(q, p)
    n = length(d)
    if n < 1e-9:
        return it.contains(p)
    t = ray_box(p, (d[0] / n, d[1] / n), it)
    return t is not None and t <= n


def seg_dist(p, a, b):
    ab = sub(b, a)
    l2 = dot(ab, ab)
    t = clamp(dot(sub(p, a), ab) / l2) if l2 > 1e-12 else 0.0
    return length(sub(p, add(a, ab, t)))


def overlap(a, b):
    """Separating axis test of two boxes (2D)."""
    for axis in (a.ex, a.ey, b.ex, b.ey):
        pa = [dot(c, axis) for c in a.corners()]
        pb = [dot(c, axis) for c in b.corners()]
        if max(pa) < min(pb) or max(pb) < min(pa):
            return False
    return True


def gap(a, b):
    if overlap(a, b):
        return 0.0
    return min(min(b.dist(c) for c in a.corners()), min(a.dist(c) for c in b.corners()))


def poly_area(pts):
    return abs(sum(cross(pts[i], pts[(i + 1) % len(pts)]) for i in range(len(pts)))) / 2 if len(pts) >= 3 else 0.0


def inside(p, poly):
    """Even-odd rule."""
    r = False
    n = len(poly)
    for i in range(n):
        a, b = poly[i], poly[(i + 1) % n]
        if (a[1] > p[1]) != (b[1] > p[1]):
            x = a[0] + (p[1] - a[1]) * (b[0] - a[0]) / (b[1] - a[1])
            if p[0] < x:
                r = not r
    return r


def hull(pts):
    """Convex hull, counter-clockwise (monotone chain)."""
    pts = sorted(set(pts))
    if len(pts) < 3:
        return pts
    lo, hi = [], []
    for p in pts:
        while len(lo) >= 2 and cross(sub(lo[-1], lo[-2]), sub(p, lo[-2])) <= 0:
            lo.pop()
        lo.append(p)
    for p in reversed(pts):
        while len(hi) >= 2 and cross(sub(hi[-1], hi[-2]), sub(p, hi[-2])) <= 0:
            hi.pop()
        hi.append(p)
    return lo[:-1] + hi[:-1]


def clip(subject, clipper):
    """Sutherland-Hodgman: subject clipped by a convex counter-clockwise polygon."""
    out = subject
    for i in range(len(clipper)):
        a, b = clipper[i], clipper[(i + 1) % len(clipper)]
        src, out = out, []
        if not src:
            break
        for j in range(len(src)):
            p, q = src[j], src[(j + 1) % len(src)]
            pin, qin = cross(sub(b, a), sub(p, a)) >= 0, cross(sub(b, a), sub(q, a)) >= 0
            if pin:
                out.append(p)
            if pin != qin:
                d = sub(q, p)
                den = cross(sub(b, a), d)
                if abs(den) > 1e-12:
                    t = -cross(sub(b, a), sub(p, a)) / den
                    out.append(add(p, d, t))
    return out


class Scene:
    def __init__(self, room, state, mode):
        self.mode = 'select' if mode == 'select' else 'existing'
        self.poly = [(float(p[0]), float(p[1])) for p in room['polygon']]
        n = len(self.poly)
        built = room.get('built') or [True] * n
        self.height = float(room.get('height', 2400.0))
        self.area = poly_area(self.poly)  # mm2
        a2, cx, cz = 0.0, 0.0, 0.0
        for i in range(n):
            p, q = self.poly[i], self.poly[(i + 1) % n]
            c = cross(p, q)
            a2, cx, cz = a2 + c, cx + (p[0] + q[0]) * c, cz + (p[1] + q[1]) * c
        self.centroid = (cx / (3 * a2), cz / (3 * a2)) if abs(a2) > 1e-6 else self.poly[0]
        self.edges = []  # (a, b, t, n, length) of built walls
        for i in range(n):
            a, b = self.poly[i], self.poly[(i + 1) % n]
            L = length(sub(b, a))
            if L < 1 or not built[i]:
                continue
            t = unit(sub(b, a))
            nn = (-t[1], t[0])
            if not inside(((a[0] + b[0]) / 2 + nn[0] * 15, (a[1] + b[1]) / 2 + nn[1] * 15), self.poly):
                nn = (-nn[0], -nn[1])
            self.edges.append((a, b, t, nn, L))
        self.doors = [d for d in room.get('doors', [])]
        self.windows = [w for w in room.get('windows', [])]
        self.items = [Item(j) for j in state.get('items', [])]
        self.solid = [it for it in self.items if it.cat != 'rug']
        self.lights = state.get('lights', [])
        self.floor_lab = tuple(room['floorLab']) if room.get('floorLab') else None
        self.floor_wood = bool(room.get('floorWood', False))
        self.walls = [tuple(w) for w in room.get('walls', [])]  # (L, a, b, length mm)
        self.select = self.mode == 'select'
        # the eye at the main door: the widest openable door, 300mm inside
        eye, best = None, -1.0
        for d in self.doors:
            if d.get('openable', True) and float(d['w']) > best + 1e-9:
                best = float(d['w'])
                eye = (float(d['x']) + float(d['nx']) * 300.0, float(d['z']) + float(d['nz']) * 300.0)
        self.eye = eye
        self.base = self.base_item()
        self.focus = self.find_focus()

    def largest(self, cat):
        best = None
        for it in self.items:
            if it.cat == cat and (best is None or it.sx * it.sy > best.sx * best.sy + 1e-9):
                best = it
        return best

    def base_item(self):
        for cat in ('sofa', 'armchair', 'bed', 'desk', 'dining_table'):
            it = self.largest(cat)
            if it:
                return it
        return None

    def find_focus(self):
        """(centre, width, tangent, item or None, kind)"""
        tv = self.largest('tv') or self.largest('tv_board')
        if tv:
            return (tv.c, tv.sx, tv.ex, tv, 'tv')
        living = any(it.cat in SEATS for it in self.items)
        if living and self.windows:
            w = None
            for x in self.windows:
                if w is None or float(x['w']) > float(w['w']) + 1e-9:
                    w = x
            return ((float(w['x']), float(w['z'])), float(w['w']), (float(w['tx']), float(w['tz'])), None, 'window')
        if self.base:
            return (self.base.c, self.base.sx, self.base.ex, self.base, 'base')
        return None

    def blocked(self, p, q, skip=()):
        return any(it.top > 1100 and it not in skip and segment_hits(p, q, it) for it in self.solid)

    # ---- M1
    def m1(self):
        F = self.focus
        if not F:
            return None
        fc, fw, ft, fit, kind = F
        q_face = q_ctr = q_vis = None
        if kind != 'base':
            seats = [it for it in self.items if it.cat in SEATS]
            if seats:
                c45 = math.cos(math.pi / 4)
                q_face = sum(clamp((dot(it.f, unit(sub(fc, it.c))) - c45) / (1 - c45)) for it in seats) / len(seats)
            if self.base and self.base is not fit:
                q_ctr = 1.0 - clamp(abs(dot(sub(self.base.c, fc), ft)) / (0.15 * fw)) if fw > 0 else None
        if self.eye:
            skip = [it for it in self.solid if it is fit or it.contains(fc)]
            pts = [add(fc, ft, fw * (k / 8.0 - 0.5)) for k in range(9)]
            q_vis = sum(0 if self.blocked(self.eye, p, skip) else 1 for p in pts) / 9.0
        return mix([(0.4, q_face), (0.3, q_vis), (0.3, q_ctr)])

    # ---- M2
    def m2(self):
        if not self.eye:
            return None
        target = self.focus[0] if self.focus else self.centroid
        a = unit(sub(target, self.eye))
        if a == (0.0, 0.0):
            return None
        lat = [cross(a, sub(v, self.eye)) for v in self.poly]
        W = max(lat) - min(lat)
        depth = max(dot(a, sub(v, self.eye)) for v in self.poly)
        items = [(it.weight(), it) for it in self.solid]
        sw = sum(w for w, _ in items)
        if sw <= 0 or W <= 0 or depth <= 0:
            return None
        tau = abs(sum(w * cross(a, sub(it.c, self.eye)) for w, it in items)) / (sw * W / 2)
        rho = sum(w * (1 - clamp(dot(a, sub(it.c, self.eye)) / depth)) for w, it in items) / sw
        return 0.7 * (1 - clamp(tau / 0.35)) + 0.3 * (1 - clamp((rho - 0.5) / 0.3))

    # ---- M3
    def grid(self):
        xs, zs = [p[0] for p in self.poly], [p[1] for p in self.poly]
        x0, z0 = min(xs), min(zs)
        nx, nz = int(math.ceil((max(xs) - x0) / GRID)), int(math.ceil((max(zs) - z0) / GRID))
        free = [[False] * nx for _ in range(nz)]
        for j in range(nz):
            for i in range(nx):
                p = (x0 + (i + 0.5) * GRID, z0 + (j + 0.5) * GRID)
                free[j][i] = inside(p, self.poly) and not any(it.contains(p) for it in self.solid)
        return free, nx, nz

    def m3(self):
        free, nx, nz = self.grid()
        INF, D1, D2 = 1e18, GRID, GRID * math.sqrt(2.0)
        d = [[INF if free[j][i] else 0.0 for i in range(nx)] for j in range(nz)]

        def at(i, j):
            return d[j][i] if 0 <= i < nx and 0 <= j < nz else 0.0
        for j in range(nz):
            for i in range(nx):
                if d[j][i] > 0:
                    d[j][i] = min(d[j][i], at(i - 1, j) + D1, at(i - 1, j - 1) + D2, at(i, j - 1) + D1, at(i + 1, j - 1) + D2)
        for j in range(nz - 1, -1, -1):
            for i in range(nx - 1, -1, -1):
                if d[j][i] > 0:
                    d[j][i] = min(d[j][i], at(i + 1, j) + D1, at(i + 1, j + 1) + D2, at(i, j + 1) + D1, at(i - 1, j + 1) + D2)
        cells = sum(1 for j in range(nz) for i in range(nx) if free[j][i])
        if cells == 0:
            return None
        q_open = sum(1 for j in range(nz) for i in range(nx) if free[j][i] and d[j][i] >= 450.0) / cells
        runx = [[0] * nx for _ in range(nz)]
        runz = [[0] * nx for _ in range(nz)]
        for j in range(nz):
            i = 0
            while i < nx:
                if not free[j][i]:
                    i += 1
                    continue
                k = i
                while k < nx and free[j][k]:
                    k += 1
                for m in range(i, k):
                    runx[j][m] = k - i
                i = k
        for i in range(nx):
            j = 0
            while j < nz:
                if not free[j][i]:
                    j += 1
                    continue
                k = j
                while k < nz and free[k][i]:
                    k += 1
                for m in range(j, k):
                    runz[m][i] = k - j
                j = k
        sliver = sum(1 for j in range(nz) for i in range(nx) if free[j][i] and 100.0 <= min(runx[j][i], runz[j][i]) * GRID <= 300.0)
        q_sliver = 1 - clamp(sliver * GRID * GRID / (0.05 * self.area)) if self.area > 0 else None
        usable = bare = 0
        openings = self.doors + self.windows
        for a, b, t, n, L in self.edges:
            for m in range(int(math.floor(L / GRID))):
                p = add(a, t, (m + 0.5) * GRID)
                if any(seg_dist((float(o['x']), float(o['z'])), a, b) <= 100.0 and abs(dot(sub(p, (float(o['x']), float(o['z']))), t)) <= float(o['w']) / 2
                       for o in openings):
                    continue
                usable += 1
                q = add(p, n, 100.0)
                if not any(it.dist(q) <= 100.0 for it in self.solid):
                    bare += 1
        q_wall = trap(bare / usable, 0.20, 0.35, 0.65, 0.85, 0.5) if usable else None
        if not self.select:
            return mix([(0.45, q_open), (0.30, q_sliver), (0.25, q_wall)])
        kappa = sum(it.sx * it.sy for it in self.solid if it.floor) / self.area if self.area > 0 else 0.0
        q_cover = trap(kappa, 0.05, 0.20, 0.33, 0.45, 0.0)
        return mix([(0.35, q_open), (0.20, q_sliver), (0.20, q_wall), (0.25, q_cover)])

    # ---- M4
    def backed_edge(self, it):
        """The wall the item stands with its back against (within 100mm), or None."""
        back = add(it.c, it.f, -it.sy / 2)
        for e in self.edges:
            a, b, t, n, L = e
            if dot(it.f, n) >= 0.99 and seg_dist(back, a, b) <= 100.0:
                return e
        return None

    def m4(self):
        qs = []

        def rel(delta, tol):
            qs.append(1.0 if delta <= tol else 0.0 if delta < 150.0 else 0.6)
        sofa = self.largest('sofa')
        if sofa:
            tvs = [it for it in self.items if it.cat == 'tv'] or [it for it in self.items if it.cat == 'tv_board']
            others = [it for it in self.items if it.cat == 'coffee_table'] + tvs
            rug = self.largest('rug')
            if rug:
                others.append(rug)
            for o in others:
                if length(sub(o.c, sofa.c)) <= 4000.0:
                    rel(abs(dot(sub(o.c, sofa.c), sofa.ex)), 30.0)
        for it in self.items:
            if it.cat in ('sofa', 'bed', 'tv_board', 'desk'):
                e = self.backed_edge(it)
                if e:
                    a, b, t, n, L = e
                    cands = [abs(dot(sub(it.c, ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)), t))]
                    for w in self.windows:
                        wc = (float(w['x']), float(w['z']))
                        if seg_dist(wc, a, b) <= 100.0:
                            cands.append(abs(dot(sub(it.c, wc), t)))
                    rel(min(cands), 30.0)
        rows = {}
        for idx, it in enumerate(self.items):
            if it.cat in STORAGE:
                e = self.backed_edge(it)
                if e:
                    rows.setdefault(self.edges.index(e), []).append(it)
        for k in sorted(rows):
            a, b, t, n, L = self.edges[k]
            fronts = [dot(sub(it.c, a), n) + it.sy / 2 for it in rows[k]]
            for i in range(len(fronts)):
                for j in range(i + 1, len(fronts)):
                    rel(abs(fronts[i] - fronts[j]), 20.0)
        low = [it for it in self.solid if it.floor and it.top < 1200.0]
        for i in range(len(low)):
            for j in range(i + 1, len(low)):
                if gap(low[i], low[j]) <= 300.0:
                    rel(abs(low[i].top - low[j].top), 20.0)
        return sum(qs) / len(qs) if qs else None

    # ---- M5
    def m5(self, sigma):
        B = self.base
        if not B:
            return None
        members = [it for it in self.solid if it is not B and length(sub(it.c, B.c)) <= 3000.0]
        if not members:
            return None
        ds = []
        for it in members:
            r = add(it.c, B.ex, -2.0 * dot(sub(it.c, B.c), B.ex))
            ds.append(min(length(sub(r, o.c)) for o in members if o.cat == it.cat))
        q_sym = 1 - sum(clamp(x / 600.0) for x in ds) / len(ds)
        return 1 - clamp(abs(q_sym - sigma) / 0.5)

    # ---- M6
    def zones(self):
        z = {'relax': [], 'dine': [], 'work': [], 'sleep': []}
        tables = [it for it in self.items if it.cat == 'dining_table']
        desks = [it for it in self.items if it.cat == 'desk']
        for it in self.items:
            if it.cat in ('sofa', 'armchair', 'coffee_table', 'tv_board', 'tv'):
                z['relax'].append(it)
            elif it.cat == 'dining_table':
                z['dine'].append(it)
            elif it.cat == 'desk':
                z['work'].append(it)
            elif it.cat == 'bed':
                z['sleep'].append(it)
            elif it.cat in ('chair', 'stool'):
                if any(t.dist(it.c) <= 1200.0 for t in tables):
                    z['dine'].append(it)
                elif any(t.dist(it.c) <= 1200.0 for t in desks):
                    z['work'].append(it)
            elif it.cat == 'side_table':
                best, bd = None, 1500.0
                for o in self.items:
                    if o.cat in ('sofa', 'bed'):
                        dd = length(sub(o.c, it.c))
                        if dd <= bd + 1e-9 and (best is None or dd < bd - 1e-9):
                            best, bd = o, dd
                if best:
                    z['relax' if best.cat == 'sofa' else 'sleep'].append(it)
        out = []
        for name in ('relax', 'dine', 'work', 'sleep'):
            its = z[name]
            if not its:
                continue
            pts = []
            for it in its:
                pts += it.corners()
                use = 600.0 if it.cat in ('sofa', 'armchair', 'chair') else 750.0 if it.cat == 'desk' else 0.0
                if use > 0:
                    fc = add(it.c, it.f, it.sy / 2 + use / 2)
                    for sx, sy in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                        pts.append(add(add(fc, it.ex, sx * it.sx / 2), it.f, sy * use / 2))
            h = hull([(round(p[0], 6), round(p[1], 6)) for p in pts])
            out.append((name, its, h, poly_area(h)))
        return out

    def m6(self):
        zs = self.zones()
        if len(zs) < 2:
            return None
        kap = sum(clamp((sum(it.sx * it.sy for it in its) / ar if ar > 0 else 0.0) / 0.5) for _, its, _, ar in zs) / len(zs)
        o = 0.0
        for i in range(len(zs)):
            for j in range(i + 1, len(zs)):
                if len(zs[i][2]) >= 3 and len(zs[j][2]) >= 3:
                    o += poly_area(clip(zs[i][2], zs[j][2]))
        return 0.5 * kap + 0.5 * (1 - clamp(o / (0.1 * self.area))) if self.area > 0 else None

    # ---- M7
    def ray_walls(self, p, d):
        best = float('inf')
        n = len(self.poly)
        for i in range(n):
            a, b = self.poly[i], self.poly[(i + 1) % n]
            e = sub(b, a)
            den = cross(d, e)
            if abs(den) < 1e-12:
                continue
            t = cross(sub(a, p), e) / den
            u = cross(sub(a, p), d) / den
            if t > 1e-6 and -1e-9 <= u <= 1 + 1e-9:
                best = min(best, t)
        return best

    def m7(self):
        q_depth = q_view = None
        if self.eye:
            d0 = unit(sub(self.centroid, self.eye))
            if d0 != (0.0, 0.0):
                tot, totw = 0.0, 0.0
                for k in range(31):
                    ang = math.radians(-45.0 + 3.0 * k)
                    d = (d0[0] * math.cos(ang) - d0[1] * math.sin(ang), d0[0] * math.sin(ang) + d0[1] * math.cos(ang))
                    lw = self.ray_walls(self.eye, d)
                    if lw == float('inf'):
                        continue
                    li = lw
                    for it in self.solid:
                        if it.top > 1100:
                            t = ray_box(self.eye, d, it)
                            if t is not None:
                                li = min(li, t)
                    tot, totw = tot + li, totw + lw
                q_depth = min(1.0, tot / totw) if totw > 0 else None
        B = self.base
        if B and self.windows:
            s = add(B.c, B.f, B.sy / 2 + 400.0) if B.cat == 'desk' else B.c
            seen = 0
            for w in self.windows:
                wc, wt = (float(w['x']), float(w['z'])), (float(w['tx']), float(w['tz']))
                for k in range(9):
                    p = add(wc, wt, float(w['w']) * (k / 8.0 - 0.5))
                    if dot(B.f, unit(sub(p, s))) >= 0.5 and not self.blocked(s, p, [B]):
                        seen += 1
            q_view = seen / (9.0 * len(self.windows))
        return mix([(0.6, q_depth), (0.4, q_view)])

    # ---- M8
    def m8(self):
        sofa = self.largest('sofa')
        rug = self.largest('rug')
        q_rug = None
        if sofa and rug:
            seats = [it for it in self.items if it.cat in SEATS and length(sub(it.c, rug.c)) <= 3000.0]
            on = [rug.contains(add(it.c, it.f, it.sy / 2 - 150.0)) for it in seats]
            c1 = 1.0 if (all(on) or not any(on)) else 0.0
            c2 = 1.0 if abs(dot(sub(rug.c, sofa.c), sofa.ex)) <= 50.0 else 0.0
            margin = float('inf')
            for a, b, t, n, L in self.edges:
                for c in rug.corners():
                    margin = min(margin, seg_dist(c, a, b))
            for v in self.poly:
                margin = min(margin, rug.dist(v))
            c3 = 1.0 if 200.0 <= margin <= 600.0 else 0.0
            c4 = 1.0 if abs(dot(sofa.ex, rug.ex)) * rug.sx + abs(dot(sofa.ex, rug.ey)) * rug.sy >= 0.8 * sofa.sx else 0.0
            q_rug = (c1 + c2 + c3 + c4) / 4.0
        elif sofa and self.select:
            q_rug = 0.0
        near = [it for it in self.items if it.cat in ('sofa', 'armchair', 'desk', 'bed')]
        layers, points = set(), []
        for l in self.lights:
            p = (float(l['x']), float(l['z']))
            points.append(p)
            if l.get('ceiling') or l.get('pendant'):
                layers.add('ceiling')
            else:
                layers.add('task' if any(it.dist(p) <= 300.0 for it in near) else 'accent')
        for it in self.items:
            if it.cat == 'lamp':
                points.append(it.c)
                layers.add('task' if any(gap(it, o) <= 300.0 for o in near) else 'accent')
        q_light = None
        if points:
            tri = 0.0
            for i in range(len(points)):
                for j in range(i + 1, len(points)):
                    for k in range(j + 1, len(points)):
                        tri = max(tri, abs(cross(sub(points[j], points[i]), sub(points[k], points[i]))) / 2)
            zs = self.zones()
            area = zs[0][3] if zs else 0.0
            q_light = len(layers) / 3.0 * (clamp(tri / (0.25 * area)) if area > 0 else 0.0)
        elif self.select:
            q_light = 0.0
        return mix([(0.5, q_rug), (0.5, q_light)])

    # ---- M9
    def m9(self):
        floor = [it for it in self.solid if it.floor]
        cvs = []
        for a, b, t, n, L in self.edges:
            tops = [it.top for it in floor if min(seg_dist(c, a, b) for c in it.corners()) <= 100.0]
            if len(tops) >= 2:
                mean = sum(tops) / len(tops)
                sd = math.sqrt(sum((x - mean) ** 2 for x in tops) / len(tops))
                cvs.append(trap(sd / mean if mean > 0 else 0.0, 0.15, 0.3, 0.6, 0.9, 0.5))
        q_var = sum(cvs) / len(cvs) if cvs else None
        pairs = good = 0
        for i in range(len(floor)):
            for j in range(i + 1, len(floor)):
                if gap(floor[i], floor[j]) <= 300.0:
                    pairs += 1
                    dt = abs(floor[i].top - floor[j].top)
                    good += 1 if (dt <= 20.0 or dt >= 150.0) else 0
        q_tops = good / pairs if pairs else None
        tall = [it for it in self.solid if it.top >= 1500.0]
        q_corner = None
        if tall:
            ok = 0
            for it in tall:
                if min(it.dist(v) for v in self.poly) <= 600.0:
                    ok += 1
                    continue
                if self.focus:
                    fc, ft = self.focus[0], self.focus[2]
                    a = dot(sub(it.c, fc), ft)
                    if any(o is not it and abs(o.top - it.top) <= 100.0 and a * dot(sub(o.c, fc), ft) < 0 and abs(abs(a) - abs(dot(sub(o.c, fc), ft))) <= 300.0
                           for o in tall):
                        ok += 1
            q_corner = ok / len(tall)
        return mix([(0.4, q_var), (0.35, q_tops), (0.25, q_corner)])

    # ---- M10
    def m10(self):
        if not any(it.labs for it in self.items):
            return None
        patches = []
        if self.floor_lab:
            covered = sum(it.sx * it.sy for it in self.items if it.floor)
            patches.append((self.floor_lab, max(0.0, self.area - covered)))
        for w in self.walls:
            patches.append(((w[0], w[1], w[2]), w[3] * self.height * 0.5))
        for it in self.items:
            vis = it.sx * it.sy if it.cat == 'rug' else it.sx * it.h + it.sx * it.sy
            for L, a, b, s in it.labs:
                patches.append(((L, a, b), vis * s))
        order = sorted(range(len(patches)), key=lambda k: (-patches[k][1], k))
        clusters = []  # [sumL, suma, sumb, area]
        for k in order:
            lab, ar = patches[k]
            if ar <= 0:
                continue
            for c in clusters:
                m = (c[0] / c[3], c[1] / c[3], c[2] / c[3])
                if math.dist(m, lab) < 10.0:
                    c[0] += lab[0] * ar
                    c[1] += lab[1] * ar
                    c[2] += lab[2] * ar
                    c[3] += ar
                    break
            else:
                clusters.append([lab[0] * ar, lab[1] * ar, lab[2] * ar, ar])
        if not clusters:
            return None
        clusters.sort(key=lambda c: -c[3])
        top = [c[3] for c in clusters[:3]] + [0.0] * (3 - min(3, len(clusters)))
        s = [x / sum(top) for x in top]
        q_6031 = 1 - (abs(s[0] - 0.6) + abs(s[1] - 0.3) + abs(s[2] - 0.1)) / 1.2
        total = sum(c[3] for c in clusters)
        accents = [c for c in clusters if math.hypot(c[1] / c[3], c[2] / c[3]) >= 30.0 and c[3] / total <= 0.10]
        q_rep = None
        if accents:
            c = accents[0]
            m = (c[0] / c[3], c[1] / c[3], c[2] / c[3])
            car = [it for it in self.solid if any(math.dist(m, v[:3]) < 10.0 and v[3] >= 0.1 for v in it.labs)]
            n = len(car)
            if n <= 1:
                q_rep = 0.3
            elif n == 2:
                q_rep = 1.0 if length(sub(car[0].c, car[1].c)) >= 1000.0 else 0.7
            elif n == 3:
                far = all(length(sub(car[i].c, car[j].c)) >= 1000.0 for i in range(3) for j in range(i + 1, 3))
                tri = abs(cross(sub(car[1].c, car[0].c), sub(car[2].c, car[0].c))) / 2
                q_rep = 1.0 if far and tri >= 0.5e6 else 0.7
            else:
                q_rep = 0.6
        woods = []
        for it in self.solid:
            if not it.labs:
                continue
            L, a, b, sh = max(it.labs, key=lambda v: v[3])
            hue = math.degrees(math.atan2(b, a))
            ch = math.hypot(a, b)
            if 20.0 <= hue <= 90.0 and 10.0 <= ch <= 60.0 and 20.0 <= L <= 80.0:
                woods.append((L, a, b))
        q_wood = None
        if woods:
            groups = []  # [sumL, suma, sumb, n]
            for w in woods:
                for g in groups:
                    if math.dist((g[0] / g[3], g[1] / g[3], g[2] / g[3]), w) < 10.0:
                        g[0] += w[0]
                        g[1] += w[1]
                        g[2] += w[2]
                        g[3] += 1
                        break
                else:
                    groups.append([w[0], w[1], w[2], 1])
            part1 = 1.0 if len(groups) <= 3 else 0.0
            if self.floor_wood and self.floor_lab:
                part2 = sum(1 for w in woods if math.dist(w, self.floor_lab) <= 5.0 or math.dist(w, self.floor_lab) >= 12.0) / len(woods)
                q_wood = 0.5 * part1 + 0.5 * part2
            else:
                q_wood = part1
        return mix([(0.4, q_6031), (0.3, q_rep), (0.3, q_wood)])

    # ---- M11
    def m11(self, target):
        if not self.select:
            return None
        tv = target_vector(target)
        num = den = 0.0
        mass = {k: 0.0 for k in TASTES}
        for it in self.solid:
            if not it.tastes:
                continue
            tot = sum(it.tastes.values())
            if tot <= 0:
                continue
            v = {k: it.tastes.get(k, 0.0) / tot for k in TASTES}
            w = it.weight()
            num += w * cosine(v, tv)
            den += w
            for k in TASTES:
                mass[k] += w * v[k]
        if den <= 0:
            return None
        m = num / den
        if sum(1 for k in TASTES if mass[k] / den >= 0.25) >= 3:
            m *= 0.8
        return m


def target_vector(name):
    for n, v, s in TARGETS:
        if n == name:
            return {k: v.get(k, 0.0) for k in TASTES}
    return {k: TARGETS[0][1].get(k, 0.0) for k in TASTES}


def sigma_of(name):
    for n, v, s in TARGETS:
        if n == name:
            return s
    return TARGETS[0][2]


def cosine(a, b):
    na = math.sqrt(sum(a[k] * a[k] for k in TASTES))
    nb = math.sqrt(sum(b[k] * b[k] for k in TASTES))
    return sum(a[k] * b[k] for k in TASTES) / (na * nb) if na > 0 and nb > 0 else 0.0


def choose_target(scene):
    """The primary style nearest to the weighted taste of the furniture (natural_nordic when nothing is known)."""
    m = {k: 0.0 for k in TASTES}
    for it in scene.solid:
        tot = sum(it.tastes.values())
        if tot > 0:
            w = it.weight()
            for k in TASTES:
                m[k] += w * it.tastes.get(k, 0.0) / tot
    if sum(m.values()) <= 0:
        return TARGETS[0][0]
    best, bc = TARGETS[0][0], -2.0
    for n, v, s in TARGETS:
        c = cosine(m, {k: v.get(k, 0.0) for k in TASTES})
        if c > bc + 1e-12:
            best, bc = n, c
    return best


def comfort(rules):
    num = den = 0.0
    for r in rules or []:
        if r.get('key') in COMFORT and r.get('state') == 'scored' and float(r.get('weight', 0.0)) > 0:
            w = float(r['weight'])
            num += w * (clamp(float(r.get('raw', 0.0)) / 10.0, -1.0, 1.0) + 1.0) / 2.0
            den += w
    return num / den if den > 0 else 1.0


def learned(rules, select):
    if not select:
        return 0.0
    for r in rules or []:
        if r.get('key') == 'taste_learned' and r.get('state') == 'scored':
            return 0.1 * clamp(float(r.get('raw', 0.0)) / 10.0, -1.0, 1.0)
    return 0.0


def score(room, state, mode):
    """{'metrics': [M1..M11 or None], 'style': S, 'comfort': C, 'learned': T, 'rank': J, 'target': name}"""
    sc = Scene(room, state, state.get('mode', mode))
    target = state.get('target') or choose_target(sc)
    ms = [sc.m1(), sc.m2(), sc.m3(), sc.m4(), sc.m5(sigma_of(target)), sc.m6(), sc.m7(), sc.m8(), sc.m9(), sc.m10(), sc.m11(target)]
    w = WEIGHTS[sc.mode]
    den = sum(w[k] for k in range(11) if ms[k] is not None and w[k] > 0)
    S = sum(w[k] * ms[k] for k in range(11) if ms[k] is not None and w[k] > 0) / den if den > 0 else 0.5
    C = comfort(state.get('rules'))
    T = learned(state.get('rules'), sc.select)
    return {'metrics': ms, 'style': S, 'comfort': C, 'learned': T, 'rank': S + 0.3 * C + T, 'target': target}


def compare(mine, theirs):
    """The differences beyond TOL between this module's values and the planner's (empty when they agree)."""
    out = []
    tm = theirs.get('metrics')
    if tm is not None:
        for k in range(11):
            a, b = mine['metrics'][k], tm[k] if k < len(tm) else None
            if (a is None) != (b is None) or (a is not None and abs(a - b) > TOL):
                out.append('%s: python %s, planner %s' % (NAMES[k], 'n/a' if a is None else '%.3f' % a, 'n/a' if b is None else '%.3f' % b))
    for key in ('style', 'comfort', 'rank'):
        if key in theirs and abs(mine[key] - float(theirs[key])) > TOL:
            out.append('%s: python %.3f, planner %.3f' % (key, mine[key], float(theirs[key])))
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('paths', nargs='+', help='dump folders (every *.json) or json files')
    ap.add_argument('--check', action='store_true', help='compare with the values the planner wrote (exit 1 on a difference)')
    a = ap.parse_args(argv)
    files = []
    for p in a.paths:
        files += sorted(glob.glob(os.path.join(p, '*.json'))) if os.path.isdir(p) else [p]
    bad = 0
    for path in files:
        with open(path, encoding='utf-8') as f:
            dump = json.load(f)
        mode = dump.get('mode', 'existing')
        print('== %s (%s)' % (os.path.basename(path), mode))
        for st in dump.get('states', []):
            r = score(dump['room'], st, mode)
            cells = ' '.join('%s=%s' % (NAMES[k], '-' if v is None else '%.2f' % v) for k, v in enumerate(r['metrics']))
            print('  %-8s %-6s %-4s S=%.3f C=%.3f J=%.3f  %s' % (st.get('name', '?'), st.get('engine', ''), st.get('layout', ''), r['style'],
                                                             r['comfort'], r['rank'], cells))
            if a.check and ('metrics' in st or 'style' in st):
                diff = compare(r, st)
                for d in diff:
                    print('    MISMATCH ' + d)
                bad += 1 if diff else 0
    if a.check:
        print('mismatching states: %d' % bad)
    return 1 if (a.check and bad) else 0


if __name__ == '__main__':
    sys.exit(main())
