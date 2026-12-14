#!/usr/bin/env python
"""Independent check and top-down pictures of the recommended-layout plans (ADR-044 sections 3, 15, 15.2 and 16).

Input: the JSON files written by the native test with -YohakuArrangeDump=<folder> (Yohaku.Native.ArrangeRealLayout and
...Select). The conditions are written again here, on the dumped geometry only, so they do not share code with the planner.

  python tools/check_arrangement.py <dump folder> [--png-dir <folder>] [--prefix arrange-fix]

Prints, for every room, mode and state (the present layout and every plan), the violations of the conditions; exit code 1
when a plan (not the present layout) has any. Pictures: <png-dir>/<prefix>-<mode>-<room>.png (top-down, all states).
"""
import argparse, glob, json, math, os, re, sys
import numpy as np
from scipy import ndimage
from matplotlib.path import Path as MPath

GAP = 0.5  # mm: overlaps deeper than this count (the planner keeps 1mm between pieces)


def box(it):
    c, s = math.cos(it['yaw']), math.sin(it['yaw'])
    ex, ey = np.array([c, -s]), np.array([s, c])
    fy = 1.0 if it['frontPositiveY'] else -1.0
    return dict(c=np.array([it['x'], it['z']]), ex=ex, ey=ey, hx=it['sx'] / 2, hy=it['sy'] / 2,
                front=ey * fy, z0=it['base'], z1=it['base'] + it['sz'])


def corners(b):
    return np.array([b['c'] - b['ex'] * b['hx'] - b['ey'] * b['hy'], b['c'] + b['ex'] * b['hx'] - b['ey'] * b['hy'],
                     b['c'] + b['ex'] * b['hx'] + b['ey'] * b['hy'], b['c'] - b['ex'] * b['hx'] + b['ey'] * b['hy']])


def rect(c, u, hu, v, hv, z0=0, z1=2500):
    return dict(c=np.array(c, float), ex=np.array(u, float), ey=np.array(v, float), hx=hu, hy=hv, front=np.array(v, float), z0=z0, z1=z1)


def depth(a, b):
    """Penetration depth of two oriented boxes (SAT); 0 when they do not overlap or their heights do not."""
    if a['z1'] <= b['z0'] + 0.5 or b['z1'] <= a['z0'] + 0.5:
        return 0.0
    d = b['c'] - a['c']
    best = 1e18
    for ax in (a['ex'], a['ey'], b['ex'], b['ey']):
        ra = a['hx'] * abs(ax @ a['ex']) + a['hy'] * abs(ax @ a['ey'])
        rb = b['hx'] * abs(ax @ b['ex']) + b['hy'] * abs(ax @ b['ey'])
        o = ra + rb - abs(d @ ax)
        if o <= 1e-3:
            return 0.0
        best = min(best, o)
    return best


def front_box(b, dep, width=None):
    w = b['hx'] if width is None else width / 2
    return rect(b['c'] + b['front'] * (b['hy'] + dep / 2), b['ex'], w, b['ey'], dep / 2)


def back_box(b, dep, width=None):
    w = b['hx'] if width is None else width / 2
    return rect(b['c'] - b['front'] * (b['hy'] + dep / 2), b['ex'], w, b['ey'], dep / 2)


def seg_box_dist(p, q, b):
    """distance between segment pq and box b (0 when they touch)"""
    pts = corners(b)
    ok = MPath(pts)
    if ok.contains_point(p) or ok.contains_point(q):
        return 0.0
    def seg_seg(a0, a1, b0, b1):
        def cr(u, v): return u[0] * v[1] - u[1] * v[0]
        d1, d2 = a1 - a0, b1 - b0
        den = cr(d1, d2)
        if abs(den) > 1e-12:
            t = cr(b0 - a0, d2) / den
            u = cr(b0 - a0, d1) / den
            if 0 <= t <= 1 and 0 <= u <= 1:
                return 0.0
        return min(pt_seg(a0, b0, b1), pt_seg(a1, b0, b1), pt_seg(b0, a0, a1), pt_seg(b1, a0, a1))
    def pt_seg(x, a, b2):
        d = b2 - a
        l2 = d @ d
        t = 0 if l2 < 1e-12 else max(0, min(1, ((x - a) @ d) / l2))
        return float(np.linalg.norm(x - (a + d * t)))
    return min(seg_seg(p, q, pts[i], pts[(i + 1) % 4]) for i in range(4))


class Room:
    def __init__(self, r):
        self.name = r['name']
        self.poly = np.array(r['polygon'], float)
        self.built = r['built']
        self.path = MPath(self.poly)
        self.doors = r['doors']
        self.windows = r['windows']
        self.zones = []  # door swings (every door but sliding) and the 600mm in front of openable doors
        for d in self.doors:
            if d['sliding']:
                continue
            t = np.array([d['ptx'], d['ptz']])
            n = np.array([d['swx'], d['swz']])
            h = np.array([d['hx'], d['hz']])
            leaves = [(False, d['w'] / 2), (True, d['w'] / 2)] if d['pair'] else [(d['hingeAtEnd'], d['w'])]
            for at_end, leaf in leaves:
                hh = np.array([d['hx'], d['hz']]) if not d['pair'] else (h - t * (d['w'] if d['hingeAtEnd'] else 0) + t * (d['w'] if at_end else 0))
                along = t * (-1.0 if at_end else 1.0)
                c = hh + (along + n) * leaf / 2
                self.zones.append(('swing', rect(c, along, leaf / 2, [-along[1], along[0]], leaf / 2, 0, 2000)))
        for d in self.doors:
            if d['openable']:
                tm = np.array([d['tx'], d['tz']])
                nm = np.array([d['nx'], d['nz']])
                self.zones.append(('front', rect(np.array([d['x'], d['z']]) + nm * 350, tm, d['w'] / 2, nm, 300, 0, 2500)))

    def inside(self, pts):
        return self.path.contains_points(pts, radius=-1e-6) | self.path.contains_points(pts, radius=1e-6)

    def violation(self, b):
        """how far (mm) a box sticks out of the room or into a built wall (face 50mm from the outline)"""
        pts = corners(b)
        v = 0.0
        if not all(self.path.contains_point(p, radius=-1e-3) or self.path.contains_point(p, radius=1e-3) for p in pts):
            v += 50.0
        n = len(self.poly)
        for i in range(n):
            inset = 50.0 if self.built[i] else 0.5
            d = seg_box_dist(self.poly[i], self.poly[(i + 1) % n], b)
            if d < inset - 1.0:
                v += inset - d
        return v


def tuck_allowed(a, ia, b, ib, ca, cb):
    """ADR-044 15 (1): chair/stool under dining table/desk"""
    seat, top = (a, b) if ca in ('chair', 'stool') and cb in ('dining_table', 'desk') else (b, a) if cb in ('chair', 'stool') and ca in ('dining_table', 'desk') else (None, None)
    if seat is None:
        return False
    sb, tb = box(seat), box(top)
    if tb['z1'] < 550:
        return False
    if seat is b and False:
        pass
    cat = ca if seat is a else cb
    if cat == 'stool':
        return True
    to = tb['c'] - sb['c']
    if np.linalg.norm(to) > 1e-9 and sb['front'] @ (to / np.linalg.norm(to)) < 0.7 - 1e-6:
        return False
    rear = rect(sb['c'] - sb['front'] * (sb['hy'] - sb['hy'] * 0.45), sb['ex'], sb['hx'], sb['ey'], sb['hy'] * 0.45, sb['z0'], sb['z1'])
    return depth(rear, tb) <= 1e-3


def stacked(a, ab, b, bb):
    """a stands on b (or the reverse)"""
    for x, xb, y, yb in ((a, ab, b, bb), (b, bb, a, ab)):
        if x['base'] > 0 and yb['z1'] <= x['base'] + 1 and MPath(corners(yb)).contains_point(xb['c']):
            return True
    return False


# 2026-12-13: a small-room plan may relax a few conditions and says so in its "relaxed" lines ("収納の前の空き 600→450mm");
# the check then uses the relaxed distances for those and the ADR's for everything else.
RELAX_KEYS = {'収納の前の空き': 'storage', 'テレビ台の前の空き': 'tvboard', '椅子を引く空き': 'chair_back', '椅子と壁の間': 'chair_wall'}


def relax_from(lines):
    out = {}
    for line in lines or []:
        m = re.match(r'(.+?) (\d+)→(\d+)mm$', line)
        if m and m.group(1) in RELAX_KEYS:
            out[RELAX_KEYS[m.group(1)]] = float(m.group(3))
        elif line.startswith('テレビを見る範囲'):
            out['view'] = False
        elif line.startswith('掃き出し窓の前の空き'):
            out['exit_window'] = False
    return out


# ADR-046 section 4.2: in a room over 20 m2, a walk-through (balcony) window keeps min(900, width) of its width clear for 900mm in front of the
# wall face (50mm inside the outline); rugs do not count, locked pieces are not moved (a window they alone block is not asked for).
EXIT_WINDOW_MM = 900.0
SMALL_ROOM_M2 = 20.0
WALL_FACE_MM = 50.0


def _clip_strip(pts, c, t, n, half, d0, d1):
    """The part of the polygon pts inside the strip |(p-c).t| <= half, d0 <= (p-c).n <= d1, as (along, depth) points."""
    poly = [((p[0] - c[0]) * t[0] + (p[1] - c[1]) * t[1], (p[0] - c[0]) * n[0] + (p[1] - c[1]) * n[1]) for p in pts]
    for axis, lim, keep_below in ((0, half, True), (0, -half, False), (1, d1, True), (1, d0, False)):
        src, poly = poly, []
        for i in range(len(src)):
            p, q = src[i], src[(i + 1) % len(src)]
            pin = p[axis] <= lim if keep_below else p[axis] >= lim
            qin = q[axis] <= lim if keep_below else q[axis] >= lim
            if pin:
                poly.append(p)
            if pin != qin:
                k = (lim - p[axis]) / (q[axis] - p[axis])
                poly.append((p[0] + (q[0] - p[0]) * k, p[1] + (q[1] - p[1]) * k))
        if not poly:
            break
    return poly


def _item_corners(it):
    import math as _m
    ex, ey = (_m.cos(it['yaw']), -_m.sin(it['yaw'])), (_m.sin(it['yaw']), _m.cos(it['yaw']))
    hx, hy = it['sx'] / 2, it['sy'] / 2
    return [(it['x'] + ex[0] * a * hx + ey[0] * b * hy, it['z'] + ex[1] * a * hx + ey[1] * b * hy) for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1))]


def _largest_gap(width, spans):
    half, best, at = width / 2, 0.0, -width / 2
    for lo, hi in sorted(spans):
        if lo > at:
            best = max(best, lo - at)
        at = max(at, hi)
    return max(best, half - at)


def exit_window_violations(room, items):
    """room: the dump's room object; items: one state's items. One message per walk-through window that is not kept clear."""
    poly = room['polygon']
    area = abs(sum(poly[i][0] * poly[(i + 1) % len(poly)][1] - poly[(i + 1) % len(poly)][0] * poly[i][1] for i in range(len(poly)))) / 2 / 1e6
    if area <= SMALL_ROOM_M2:
        return []
    out = []
    for w in room.get('windows', []):
        if not w.get('exit'):
            continue
        c, t, n, width = (w['x'], w['z']), (w['tx'], w['tz']), (w['nx'], w['nz']), w['w']
        need = min(EXIT_WINDOW_MM, width)
        spans = {True: [], False: []}  # locked only / every piece
        for it in items:
            if it['cat'] == 'rug':
                continue
            part = _clip_strip(_item_corners(it), c, t, n, width / 2, WALL_FACE_MM, WALL_FACE_MM + EXIT_WINDOW_MM)
            if len(part) >= 3:
                span = (min(p[0] for p in part), max(p[0] for p in part))
                if span[1] - span[0] > 1.0:
                    spans[False].append(span)
                    if it['locked']:
                        spans[True].append(span)
        if _largest_gap(width, spans[True]) < need - 1.0:
            continue  # the fixed pieces alone block it: not asked for
        free = _largest_gap(width, spans[False])
        if free < need - 1.0:
            out.append('17 walk-through window: %.0fmm of %.0fmm clear in front (must-keep, ADR-046)' % (free, need))
    return out


def check(room, items, doors_only_note=None, storage=600, tvboard=300, chair_back=300, chair_wall=300):
    out = []
    bx = [box(i) for i in items]
    cat = [i['cat'] for i in items]
    n = len(items)
    # 1 walls, door swings, pairs
    for k in range(n):
        if items[k]['locked']:
            continue
        v = room.violation(bx[k])
        if v > 1.0:
            out.append('1 %s sticks out of the room/wall (%.0f)' % (items[k]['name'], v))
        for kind, z in room.zones:
            if kind == 'swing' and depth(bx[k], z) > GAP:
                # ADR-046 section 4.1: a rug in a door swing is named on its own (it is not relaxed in small rooms either)
                out.append(('2 rug %s in a door swing (must-keep, ADR-046)' if cat[k] == 'rug' else '2 %s in a door swing') % items[k]['name'])
    for a in range(n):
        for b in range(a + 1, n):
            if items[a]['locked'] and items[b]['locked']:
                continue
            d = depth(bx[a], bx[b])
            if d <= GAP or stacked(items[a], bx[a], items[b], bx[b]):
                continue
            if tuck_allowed(items[a], a, items[b], b, cat[a], cat[b]):
                continue
            out.append('1 %s overlaps %s (%.0f)' % (items[a]['name'], items[b]['name'], d))
    # helper: things in a region
    def hits(region, owner, ignore=lambda c: False, only_not_locked_pair=True, allow=lambda j: False):
        res = []
        for k in range(n):
            if k == owner or stacked(items[owner], bx[owner], items[k], bx[k]) or cat[k] == 'rug' or ignore(cat[k]) or allow(k):
                continue
            if items[owner]['locked'] and items[k]['locked']:
                continue
            if depth(region, bx[k]) > GAP:
                res.append(k)
        return res
    has_table = any(c in ('dining_table', 'desk') for c in cat)
    for k in range(n):
        it, b, c = items[k], bx[k], cat[k]
        if it['base'] > 0:
            continue
        # 4 storage fronts
        if c in ('cabinet', 'wardrobe', 'tv_board'):
            for j in hits(front_box(b, tvboard if c == 'tv_board' else storage), k):
                out.append('4 %s front blocked by %s' % (it['name'], items[j]['name']))
        # 15 (2) front of sofa / armchair, (3) of an appliance
        if c in ('sofa', 'armchair'):
            for j in hits(front_box(b, 600), k, ignore=lambda x: x in ('coffee_table', 'side_table', 'lamp', 'plant'), allow=lambda j: cat[j] == 'dining_table' and items[j]['sz'] < 550):  # a table under 550mm is a low table
                out.append('15-2 %s in front of %s' % (items[j]['name'], it['name']))
        if c == 'appliance':
            dep = 900 if it['sx'] >= 1200 else 600
            for j in hits(front_box(b, dep), k):
                out.append('15-3 %s in front of %s' % (items[j]['name'], it['name']))
        # 5 space to use
        if c == 'bed':
            free = False
            long_x = it['sx'] >= it['sy']
            for side in (-1, 1):
                if long_x:
                    r = rect(b['c'] + b['ey'] * side * (b['hy'] + 250), b['ex'], b['hx'], b['ey'], 250)
                else:
                    r = rect(b['c'] + b['ex'] * side * (b['hx'] + 250), b['ex'], 250, b['ey'], b['hy'])
                if room.violation(r) <= 1.0 and not hits(r, k):
                    free = True
            if not free and not it['locked']:
                out.append('5 bed %s has no free long side (500mm)' % it['name'])
        if c == 'desk':
            r = front_box(b, 750)
            h = hits(r, k, ignore=lambda x: x in ('chair', 'stool'))
            if (room.violation(r) > 1.0 and not it['locked']) or h:
                out.append('5 desk %s front (750mm) blocked%s' % (it['name'], ' by ' + items[h[0]]['name'] if h else ' (wall)'))
        if c == 'chair':
            # 6 destination
            reach = front_box(b, 600)
            tgt = None
            for j in range(n):
                if cat[j] in ('dining_table', 'desk') and depth(reach, bx[j]) > GAP:
                    to = bx[j]['c'] - b['c']
                    if b['front'] @ (to / max(np.linalg.norm(to), 1e-9)) >= 0.7 - 1e-6:
                        tgt = j
            if tgt is None and has_table and not it['locked']:
                out.append('6 chair %s has no table or desk to face' % it['name'])
            if tgt is not None and cat[tgt] == 'dining_table':
                r = back_box(b, chair_back)
                if (room.violation(r) > 1.0 and not it['locked']) or hits(r, k):
                    out.append('5 dining chair %s has no %.0fmm behind it' % (it['name'], chair_back))
        if c in ('chair', 'armchair') and not it['locked'] and room.violation(front_box(b, chair_wall)) > 1.0:
            out.append('6 %s faces a wall within %.0fmm' % (it['name'], chair_wall))
        # 8 tipping
        if it['sz'] >= 1200:
            zone = front_box(b, it['sz'])
            for j in range(n):
                if j != k and cat[j] in ('bed', 'sofa', 'armchair') and not (it['locked'] and items[j]['locked']) and depth(zone, bx[j]) > GAP:
                    out.append('8 %s tips onto %s' % (it['name'], items[j]['name']))
            if not it['locked']:
                for kind, z in room.zones:
                    if depth(zone, z) > GAP:
                        out.append('8 %s tips onto a door (%s)' % (it['name'], kind))
    # 3 and 7 walking
    out += walking(room, items, bx, cat)
    return sorted(set(out))


def walking(room, items, bx, cat):
    step = 25.0  # ADR-044 16.3: true clearance on a fine lattice, 8-neighbour steps
    lo = room.poly.min(0) - 100
    hi = room.poly.max(0) + 100
    xs = np.arange(lo[0], hi[0], step)
    zs = np.arange(lo[1], hi[1], step)
    gx, gz = np.meshgrid(xs, zs)
    pts = np.stack([gx.ravel(), gz.ravel()], 1)
    inside = room.path.contains_points(pts).reshape(gx.shape)
    # distance to the walls
    wall_d = np.full(len(pts), 1e9)
    for i in range(len(room.poly)):
        a, b2 = room.poly[i], room.poly[(i + 1) % len(room.poly)]
        d = b2 - a
        l2 = d @ d
        t = np.clip(((pts - a) @ d) / l2, 0, 1)
        wall_d = np.minimum(wall_d, np.linalg.norm(pts - (a + np.outer(t, d)), axis=1) - (50.0 if room.built[i] else 0.0))
    wall_ok = (wall_d.reshape(gx.shape) >= 225)

    def box_dist(poly, pts):
        """exact distance from every point to a convex quadrilateral (0 inside)"""
        best = np.full(len(pts), 1e9)
        sign = np.ones(len(pts), bool)
        for i in range(4):
            a, b2 = poly[i], poly[(i + 1) % 4]
            d = b2 - a
            l2 = max(d @ d, 1e-9)
            t = np.clip(((pts - a) @ d) / l2, 0, 1)
            best = np.minimum(best, np.linalg.norm(pts - (a + np.outer(t, d)), axis=1))
        return np.where(MPath(poly).contains_points(pts), 0.0, best)

    def free_mask(subset):
        dist = np.full(len(pts), 1e9)
        for k in subset:
            if bx[k]['z0'] >= 1800:
                continue
            dist = np.minimum(dist, box_dist(corners(bx[k]), pts))
        for d in room.doors:  # the opened leaf stands in the room like an obstacle (Passage() models it the same way)
            if not d['openable'] or d['sliding'] or d['pair']:
                continue
            h = np.array([d['hx'], d['hz']])
            n = np.array([d['swx'], d['swz']])
            t = np.array([-n[1], n[0]]) * 20.0
            leaf = np.array([h - t, h + t, h + t + n * d['w'], h - t + n * d['w']])
            dist = np.minimum(dist, box_dist(leaf, pts))
        return inside & wall_ok & (dist.reshape(gx.shape) >= 225)

    def comp_of(free, p):
        lab, _ = ndimage.label(free)
        for r in (400, 500, 600, 800, 1000):
            q = p * 1.0
            return lab, None
        return lab, None

    def cell(p):
        return int(round((p[1] - lo[1]) / step)), int(round((p[0] - lo[0]) / step))

    def near_cells(lab, comp, region_poly, reach):
        """is there a cell of component comp within reach of the polygon"""
        pth = MPath(region_poly)
        c = region_poly.mean(0)
        rad = np.max(np.linalg.norm(region_poly - c, axis=1)) + reach
        sel = (np.abs(pts[:, 0] - c[0]) < rad) & (np.abs(pts[:, 1] - c[1]) < rad) & (lab.ravel() == comp)
        if not sel.any():
            return False
        cand = pts[sel]
        inside_p = pth.contains_points(cand)
        if inside_p.any():
            return True
        best = 1e9
        for i in range(4):
            a, b2 = region_poly[i], region_poly[(i + 1) % 4]
            d = b2 - a
            l2 = d @ d
            t = np.clip(((cand - a) @ d) / max(l2, 1e-9), 0, 1)
            best = min(best, np.min(np.linalg.norm(cand - (a + np.outer(t, d)), axis=1)))
        return best <= reach

    results = []
    fixed_ids = [k for k in range(len(items)) if items[k]['locked']]
    masks = {'all': free_mask(range(len(items))), 'fixed': free_mask(fixed_ids)}
    labs = {k: ndimage.label(m, structure=np.ones((3, 3)))[0] for k, m in masks.items()}
    starts = {}
    for di, d in enumerate(room.doors):
        if not d['openable']:
            continue
        nm = np.array([d['nx'], d['nz']])
        c = np.array([d['x'], d['z']])
        for key in masks:
            starts[(di, key)] = None
            for dist in (400, 500, 600, 800, 1000):
                i, j = cell(c + nm * dist)
                if 0 <= i < gx.shape[0] and 0 <= j < gx.shape[1] and masks[key][i, j]:
                    starts[(di, key)] = labs[key][i, j]
                    break
    targets = []
    for k in range(len(items)):
        if items[k]['base'] > 0:
            continue
        c = cat[k]
        if c in ('sofa', 'armchair', 'chair', 'stool', 'bed', 'desk'):
            targets.append(('3 ' + items[k]['name'], corners(bx[k]), 600, k))
        if c in ('appliance', 'cabinet', 'wardrobe', 'tv_board'):
            fb = front_box(bx[k], 100, items[k]['sx'])
            targets.append(('7 front of ' + items[k]['name'], corners(fb), 400, k))
    for wi, w in enumerate(room.windows):
        if w.get('exit'):
            tm = np.array([w['tx'], w['tz']])
            nm = np.array([w['nx'], w['nz']])
            r = rect(np.array([w['x'], w['z']]) + nm * 150, tm, w['w'] / 2, nm, 100)
            targets.append(('7 balcony window %d' % wi, corners(r), 300, None))
    for di, d in enumerate(room.doors):
        if not d['openable']:
            continue
        for dj, d2 in enumerate(room.doors):
            if dj <= di or not d2['openable']:
                continue
            nm = np.array([d2['nx'], d2['nz']])
            c = np.array([d2['x'], d2['z']]) + nm * 300
            r = rect(c, [1, 0], 50, [0, 1], 50)
            targets.append(('7 door %d -> door %d' % (di, dj), corners(r), 250, ('door', di, dj)))
    for di, d in enumerate(room.doors):
        if not d['openable']:
            continue
        for (name, poly, reach, k) in targets:
            if isinstance(k, tuple) and k[1] != di:
                continue
            if isinstance(k, tuple) and k[0] == 'door':
                pass
            sa, sf = starts.get((di, 'all')), starts.get((di, 'fixed'))
            if sf is None:
                continue
            reach_fixed = near_cells(labs['fixed'], sf, poly, reach)
            if not reach_fixed:
                continue  # cannot be reached even without the movable furniture: not asked
            if sa is None or not near_cells(labs['all'], sa, poly, reach):
                results.append('%s unreachable from door %d at 450mm' % (name, di))
    return results


# ---------------------------------------------------------------- ADR-044 section 16 (furniture placed as groups)
WALL_PIECES = ('cabinet', 'wardrobe', 'tv_board', 'open_shelf', 'appliance', 'desk', 'bed')
FREE_PIECES = ('sofa', 'armchair', 'chair', 'stool', 'coffee_table', 'side_table', 'dining_table', 'lamp', 'plant', 'rug', 'tv', 'other')


def room_edges(room):
    out = []
    n = len(room.poly)
    for i in range(n):
        a, b = room.poly[i], room.poly[(i + 1) % n]
        L = float(np.linalg.norm(b - a))
        if L < 1e-6:
            continue
        t = (b - a) / L
        nn = np.array([-t[1], t[0]])
        if not room.path.contains_point((a + b) / 2 + nn * 15):
            nn = -nn
        out.append(dict(a=a, b=b, t=t, n=nn, L=L, built=bool(room.built[i])))
    return out


def check16(room, items, has_tv_in_room=False, mode='existing', view=True):
    """Returns (messages, status). status: sofa_tv, chairs, wall, diagonal, floating, fronts, view -> 'ok' / 'NG' / '-' (does not apply)"""
    msgs = []
    st = {k: '-' for k in ('sofa_tv', 'chairs', 'wall', 'diagonal', 'floating', 'fronts', 'view')}
    edges = room_edges(room)
    bx = [box(i) for i in items]
    cat = [i['cat'] for i in items]
    n = len(items)
    # (2) turned only along the walls
    allowed = {0.0}
    for e in edges:
        allowed.add(math.atan2(e['t'][1], e['t'][0]) % (math.pi / 2))
    st['diagonal'] = 'ok'
    for k in range(n):
        if items[k]['locked']:
            continue
        f = bx[k]['front']
        ang = math.atan2(f[1], f[0]) % (math.pi / 2)
        if not any(min(abs(ang - a), math.pi / 2 - abs(ang - a)) < 2e-3 for a in allowed):
            msgs.append('16-2 %s is turned %.1f degrees (not along a wall)' % (items[k]['name'][:24], math.degrees(ang)))
            st['diagonal'] = 'NG'
    # (1) wall pieces and floating
    wall_checked = 0
    for k in range(n):
        it, b, c = items[k], bx[k], cat[k]
        if it['locked'] or it['base'] > 0 or c not in WALL_PIECES:
            continue
        wall_checked += 1
        back = b['c'] - b['front'] * b['hy']
        ok = False
        for e in edges:
            if not e['built'] or e['n'] @ b['front'] < 0.9999:
                continue
            gap = (back - e['a']) @ e['n'] - 50.0
            along = (back - e['a']) @ e['t']
            if -0.6 <= gap <= 50.6 and -1 <= along <= e['L'] + 1:
                ok = True
        if not ok:
            msgs.append('16-1 %s is not against a wall' % it['name'][:24])
            st['wall'] = 'NG'
            st['floating'] = 'NG'
    if wall_checked:
        st['wall'] = st['wall'] if st['wall'] == 'NG' else 'ok'
        st['floating'] = st['floating'] if st['floating'] == 'NG' else 'ok'
    # the relaxing group
    base = [k for k in range(n) if items[k]['base'] <= 0]
    sofa = next((k for k in base if cat[k] == 'sofa'), None)
    board = next((k for k in base if cat[k] == 'tv_board'), None)
    tv = next((k for k in range(n) if cat[k] == 'tv' and items[k]['base'] > 0), None)
    if mode == 'select' and has_tv_in_room and (board is None or tv is None) and any(c in ('sofa', 'armchair') for c in cat):
        msgs.append('16-3 the room has a TV but the plan has no TV board with a TV on it')
        st['sofa_tv'] = 'NG'
    if sofa is not None and board is not None:
        S, B = bx[sofa], bx[board]
        ok = True
        if S['front'] @ -B['front'] < 0.9999:
            msgs.append('16-3 the sofa does not face the TV board')
            ok = False
        centre = bx[tv]['c'] if tv is not None else B['c']
        right = np.array([-S['front'][1], S['front'][0]])
        if abs((centre - S['c']) @ right) > 150 + 1e-6:
            msgs.append('16-3 the TV is %.0fmm off the sofa centre line' % abs((centre - S['c']) @ right))
            ok = False
        gap = (S['c'] @ B['front'] - S['hy']) - (B['c'] @ B['front'] + B['hy'])
        if gap < 1500 - 1 or gap > 3000 + 1:
            msgs.append('16-3 sofa front to board front is %.0f (1500-3000)' % gap)
            ok = False
        if not items[sofa]['locked'] or not items[board]['locked']:
            st['sofa_tv'] = 'ok' if ok and st['sofa_tv'] != 'NG' else 'NG'
    coffee = next((k for k in base if cat[k] == 'coffee_table' or (cat[k] == 'dining_table' and items[k]['sz'] < 550)), None)
    if sofa is not None and coffee is not None and not items[coffee]['locked']:
        S = bx[sofa]
        lo = min((p - S['c']) @ S['front'] for p in corners(bx[coffee])) - S['hy']
        right = np.array([-S['front'][1], S['front'][0]])
        if lo < 400 - 1 or lo > 450 + 1:
            msgs.append('16-3 the coffee table is %.0f from the sofa front (400-450)' % lo)
        if abs((bx[coffee]['c'] - S['c']) @ right) > 20:
            msgs.append('16-3 the coffee table is not on the sofa centre line')
        for k in base:
            if cat[k] == 'armchair' and not items[k]['locked']:
                to = bx[coffee]['c'] - bx[k]['c']
                to = to / max(np.linalg.norm(to), 1e-9)
                if bx[k]['front'] @ to < 0.99 or abs(bx[k]['front'] @ S['front']) > 1e-3 or abs((bx[k]['c'] - bx[coffee]['c']) @ S['front']) > 5:
                    msgs.append('16-3 an armchair is not beside the coffee table facing it')
    # the eating group
    chairs_seen = 0
    owner = {}
    for k in base:
        if cat[k] != 'chair' or items[k]['locked']:
            continue
        best = None
        for ti in base:
            if cat[ti] != 'dining_table' or items[ti]['sz'] < 550:
                continue
            d = bx[ti]['c'] - bx[k]['c']
            dist = float(np.linalg.norm(d))
            if dist <= 1500 and bx[k]['front'] @ (d / max(dist, 1e-9)) >= 0.6 and (best is None or dist < best[0]):
                best = (dist, ti)
        if best:
            owner[k] = best[1]
    for ti in base:
        if cat[ti] != 'dining_table' or items[ti]['sz'] < 550:
            continue
        T = bx[ti]
        sides = {}
        long_on_y = items[ti]['sx'] >= items[ti]['sy']
        normals = [T['ey'], -T['ey'], T['ex'], -T['ex']]
        for k in base:
            if cat[k] != 'chair' or items[k]['locked'] or owner.get(k) != ti:
                continue
            Ch = bx[k]
            chairs_seen += 1
            side = -1
            for q in range(4):
                if (-Ch['front']) @ normals[q] > 0.9999:
                    side = q
            if side < 0:
                msgs.append('16-4 %s does not face a side of its table' % items[k]['name'][:20])
                st['chairs'] = 'NG'
                continue
            N = normals[side]
            tn = np.array([-N[1], N[0]])
            half = T['hy'] if side < 2 else T['hx']
            length = items[ti]['sx'] if side < 2 else items[ti]['sy']
            along = (Ch['c'] - T['c']) @ N
            lat = (Ch['c'] - T['c']) @ tn
            tuck = half + Ch['hy'] - along
            if tuck < 100 - 1 or tuck > 150 + 1:
                msgs.append('16-4 a chair is tucked %.0fmm (100-150)' % tuck)
                st['chairs'] = 'NG'
            if abs(lat) + Ch['hx'] > length / 2 + 1:
                msgs.append('16-4 a chair is at the corner of the table, not along a side')
                st['chairs'] = 'NG'
            sides.setdefault(side, []).append((lat, Ch['hx'] * 2))
        for sd, lst in sides.items():
            lats = sorted(l for l, _ in lst)
            if abs(sum(lats) / len(lats)) > 1.0:
                msgs.append('16-4 the chairs of a side are not centred')
                st['chairs'] = 'NG'
            ps = [lats[i] - lats[i - 1] for i in range(1, len(lats))]
            if ps and max(ps) - min(ps) > 1.0:
                msgs.append('16-4 the chairs of a side are not evenly spaced')
                st['chairs'] = 'NG'
        on_short = sum(len(v) for sd, v in sides.items() if (sd < 2) != long_on_y)
        if on_short:
            for sd in range(4):
                if (sd < 2) == long_on_y:
                    cap = int(max(items[ti]['sx'], items[ti]['sy']) // (450.0 + 40.0))
                    if len(sides.get(sd, [])) < cap:
                        msgs.append('16-4 a chair is at the end of the table while a long side still has room')
                        st['chairs'] = 'NG'
    if chairs_seen:
        st['chairs'] = 'NG' if st['chairs'] == 'NG' else 'ok'
    # chairs that face no table at all (loose chairs of a room with a dining table or desk)
    for k in base:
        if cat[k] == 'chair' and not items[k]['locked'] and any(c in ('dining_table', 'desk') for c in cat):
            tgt = False
            for ti in base:
                if cat[ti] in ('dining_table', 'desk'):
                    d = bx[ti]['c'] - bx[k]['c']
                    if np.linalg.norm(d) < 1500 and bx[k]['front'] @ (d / max(np.linalg.norm(d), 1e-9)) >= 0.6:
                        tgt = True
            if not tgt:
                msgs.append('16-4 chair %s stands at no table' % items[k]['name'][:20])
                st['chairs'] = 'NG'
    # the sleeping and working groups
    for k in base:
        if cat[k] == 'bed' and not items[k]['locked']:
            for j in base:
                if cat[j] == 'side_table' and np.linalg.norm(bx[j]['c'] - bx[k]['c']) < 1600:
                    B, Sd = bx[k], bx[j]
                    right = np.array([-B['front'][1], B['front'][0]])
                    if Sd['front'] @ B['front'] < 0.9999 or abs((Sd['c'] - B['c']) @ B['front'] + (B['hy'] - Sd['hy'])) > 1 or abs(abs((Sd['c'] - B['c']) @ right) - (B['hx'] + Sd['hx'] + 30)) > 1:
                        msgs.append('16-5 the side table is not beside the head of the bed')
        if cat[k] == 'desk' and not items[k]['locked']:
            for j in base:
                if cat[j] == 'chair' and np.linalg.norm(bx[j]['c'] - bx[k]['c']) < 1000 and bx[j]['front'] @ -bx[k]['front'] > 0.9:
                    D, Ch = bx[k], bx[j]
                    tuck = D['hy'] + Ch['hy'] - (Ch['c'] - D['c']) @ D['front']
                    right = np.array([-D['front'][1], D['front'][0]])
                    if bx[j]['front'] @ -D['front'] < 0.9999 or tuck < 99 or tuck > 151 or abs((Ch['c'] - D['c']) @ right) > 1:
                        msgs.append('16-5 the desk chair is not tucked in front of the middle of the desk')
    # fronts: the doors (600mm), the exit windows (300mm), the kitchen (900 / 600mm, existing check 15-3)
    front_ok = True
    for kind, z in room.zones:
        if kind != 'front':
            continue
        for k in range(n):
            if not items[k]['locked'] and items[k]['base'] <= 0 and cat[k] != 'rug' and depth(z, bx[k]) > GAP:
                msgs.append('16-6 %s stands in front of a door' % items[k]['name'][:24])
                front_ok = False
    for w in room.windows:
        if not w.get('exit'):
            continue
        t = np.array([w['tx'], w['tz']])
        nn = np.array([w['nx'], w['nz']])
        free = 0.0
        steps = int(w['w'] // 50)
        for q in range(steps):
            c = np.array([w['x'], w['z']]) + t * (-w['w'] / 2 + 25 + 50 * q)
            z = rect(c + nn * 150, t, 25, nn, 150, 0, 2500)
            if not any(items[k]['base'] <= 0 and cat[k] != 'rug' and depth(z, bx[k]) > GAP for k in range(n)):
                free += 50
        if free < min(900.0, w['w'] / 2):
            msgs.append('16-6 only %.0fmm of the exit window (%.0fmm) is free in front' % (free, w['w']))
            front_ok = False
    for k in range(n):
        if cat[k] == 'appliance' and items[k]['base'] <= 0:
            dep = 900 if items[k]['sx'] >= 1200 else 600
            for j in range(n):
                if j != k and items[j]['base'] <= 0 and cat[j] != 'rug' and depth(front_box(bx[k], dep), bx[j]) > GAP and not (items[k]['locked'] and items[j]['locked']):
                    front_ok = False
    st['fronts'] = 'ok' if front_ok else 'NG'
    # (12) the viewing range: nothing but a coffee table, a rug, a low table (under 550mm) and pieces up to 400mm high between the sofa and the TV
    vq = view_quad(items)
    if vq is not None:
        sk, tk, quad = vq
        st['view'] = 'ok'
        movable = not (items[sk]['locked'] and items[tk]['locked'])
        for k in range(n):
            it = items[k]
            if k in (sk, tk) or cat[k] in ('rug', 'coffee_table') or (cat[k] == 'dining_table' and it['sz'] < 550) or it['base'] + it['sz'] <= 400:
                continue
            if abs(((bx[tk]['c'] - bx[k]['c']) @ bx[k]['ex'])) <= bx[k]['hx'] and abs(((bx[tk]['c'] - bx[k]['c']) @ bx[k]['ey'])) <= bx[k]['hy']:
                continue  # what the TV stands on
            if it['locked'] and items[sk]['locked'] and items[tk]['locked']:
                continue
            d = poly_box_overlap(quad, bx[k])
            if d > 1.0 and view:
                msgs.append('16-7 %s stands in the viewing range between the sofa and the TV (%.0fmm)' % (it['name'][:24], d))
                st['view'] = 'NG'
    return msgs, st


def poly_box_overlap(q, b):
    """Overlap depth (SAT) of a convex polygon q (list of corners) and an oriented box in plan; 0 when apart."""
    bc = corners(b)
    best = 1e18
    axes = [b['ex'], b['ey']]
    for i in range(len(q)):
        e = q[(i + 1) % len(q)] - q[i]
        nrm = np.array([-e[1], e[0]])
        if np.linalg.norm(nrm) > 1e-9:
            axes.append(nrm / np.linalg.norm(nrm))
    for ax in axes:
        qa = [p @ ax for p in q]
        ba = [p @ ax for p in bc]
        best = min(best, min(max(qa), max(ba)) - max(min(qa), min(ba)))
        if best <= 0:
            return 0.0
    return best


def view_quad(items):
    """ADR-044 16.2 (12): the quadrilateral from the front edge of the sofa (the armchair when there is no sofa) to the TV screen it faces.
    Returns (seat index, tv index, corners) or None."""
    n = len(items)
    cat = [i['cat'] for i in items]
    tvs = [k for k in range(n) if cat[k] == 'tv']
    if not tvs:
        return None
    seats = [k for k in range(n) if cat[k] == 'sofa' and items[k]['base'] <= 0] or [k for k in range(n) if cat[k] == 'armchair' and items[k]['base'] <= 0]
    for sk in seats:
        S = box(items[sk])
        for tk in tvs:
            T = box(items[tk])
            to = T['c'] - S['c']
            if np.linalg.norm(to) < 1:
                continue
            to = to / np.linalg.norm(to)
            if S['front'] @ to < 0.9 or T['front'] @ -to < 0.5:
                continue
            sf = S['c'] + S['front'] * S['hy']
            tf = T['c'] + T['front'] * T['hy']
            sr = S['ex'] * S['hx']
            tr = T['ex'] * T['hx'] * (-1 if T['ex'] @ S['ex'] < 0 else 1)
            return sk, tk, [sf - sr, sf + sr, tf + tr, tf - tr]
    return None


def render(path, room, states, title):
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt
    from matplotlib.patches import Polygon as MPoly
    plt.rcParams['font.family'] = ['Yu Gothic', 'Meiryo', 'MS Gothic', 'DejaVu Sans']
    cols = {'sofa': '#6a7f98', 'armchair': '#7f98b0', 'chair': '#c9a46a', 'stool': '#d8b97c', 'dining_table': '#a0743c', 'coffee_table': '#b48c5c',
            'side_table': '#b9996e', 'desk': '#8a6a4a', 'tv_board': '#6f5a48', 'tv': '#202020', 'open_shelf': '#9aa07a', 'cabinet': '#a7ad8a',
            'wardrobe': '#8f9670', 'bed': '#c58fa0', 'lamp': '#f2d36b', 'plant': '#5da05d', 'rug': '#d7cdbd', 'appliance': '#9aa4ad', 'other': '#bbbbbb'}
    n = len(states)
    cols_n = min(n, 2)
    rows_n = (n + 1) // 2
    fig, axs = plt.subplots(rows_n, cols_n, figsize=(7.2 * cols_n, 6.2 * rows_n), squeeze=False)
    for ax in axs.ravel():
        ax.axis('off')
    for ax, st in zip(axs.ravel(), states):
        ax.axis('on')
        ax.set_aspect('equal')
        ax.invert_yaxis()
        ax.add_patch(MPoly(room.poly, closed=True, fill=False, ec='k', lw=2))
        for kind, z in room.zones:
            ax.add_patch(MPoly(corners(z), closed=True, fill=True, fc='#ffd0d0' if kind == 'swing' else '#fff0c0', ec='none', alpha=.45, zorder=0))
        for d in room.doors:
            ax.plot([d['x'] - d['tx'] * d['w'] / 2, d['x'] + d['tx'] * d['w'] / 2], [d['z'] - d['tz'] * d['w'] / 2, d['z'] + d['tz'] * d['w'] / 2], color='#c0392b', lw=5)
        for w in room.windows:
            ax.plot([w['x'] - w['tx'] * w['w'] / 2, w['x'] + w['tx'] * w['w'] / 2], [w['z'] - w['tz'] * w['w'] / 2, w['z'] + w['tz'] * w['w'] / 2], color='#2e86c1', lw=5)
        order = sorted(st['items'], key=lambda i: i['base'])
        for it in order:
            b = box(it)
            ax.add_patch(MPoly(corners(b), closed=True, fc=cols.get(it['cat'], '#bbb'), ec='#333', lw=1.4 if it['locked'] else .8,
                               hatch='////' if it['locked'] else None, alpha=.9, zorder=2 + (1 if it['base'] > 0 else 0)))
            tip = b['c'] + b['front'] * (b['hy'] + 150)
            ax.annotate('', xy=tip, xytext=b['c'], arrowprops=dict(arrowstyle='->', color='#111', lw=1.1), zorder=5)
            ax.text(b['c'][0], b['c'][1], it['name'][:9], fontsize=5.5, ha='center', va='center', zorder=6)
        vq = view_quad(st['items']) if st['name'] != 'current' else None
        if vq is not None:
            ax.add_patch(MPoly(np.array(vq[2]), closed=True, fill=True, fc='#9be59b', ec='#2e8b57', lw=1.0, ls='--', alpha=.25, zorder=1))
        for L in st.get('lights', []):
            ax.plot(L['x'], L['z'], marker='*' if L['pendant'] else 'o', color='#e6b800', ms=8, zorder=7)
        v = st.get('violations', [])
        ax.set_title('%s  %.1f pt  %s%s' % (st['name'], st['total'], st.get('type', ''), '' if not v else '   VIOLATIONS %d' % len(v)), fontsize=9, color='#b00020' if v else 'k')
        x0, z0 = room.poly.min(0) - 150
        x1, z1 = room.poly.max(0) + 150
        ax.set_xlim(x0, x1)
        ax.set_ylim(z1, z0)
        ax.tick_params(labelsize=6)
        if v:
            ax.text(x0 + 20, z1 - 20, '\n'.join(v[:4]), fontsize=5.5, color='#b00020', va='bottom', zorder=9)
    fig.suptitle(title, fontsize=11)
    fig.tight_layout()
    fig.savefig(path, dpi=110)
    plt.close(fig)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('dump')
    ap.add_argument('--png-dir')
    ap.add_argument('--prefix', default='arrange-fix')
    ap.add_argument('--report')
    a = ap.parse_args()
    bad = 0
    lines = []
    for f in sorted(glob.glob(os.path.join(a.dump, '*.json'))):
        d = json.load(open(f, encoding='utf-8'))
        room = Room(d['room'])
        states = d['states']
        cur = next((x for x in states if x['name'] == 'current'), states[0])
        has_tv = any(i['cat'] in ('tv', 'tv_board') for i in cur['items'])
        for st in states:
            relax = relax_from(st.get('relaxed'))
            view = relax.pop('view', True)
            exit_window = relax.pop('exit_window', True)
            st['violations'] = check(room, st['items'], **relax)
            if exit_window and st['name'] != 'current':
                st['violations'] += exit_window_violations(d['room'], st['items'])
            if st['name'] != 'current':
                m16, st['s16'] = check16(room, st['items'], has_tv, d['mode'], view=view)
                st['violations'] += m16
        tag = '%s %s (%s, %.2fs)' % (d['mode'], room.name, os.path.basename(f), d['seconds'])
        lines.append(tag)
        for st in states:
            lines.append('  %-8s %6.1f pt  %-10s violations: %d' % (st['name'], st['total'], st.get('type', ''), len(st['violations'])))
            if 's16' in st:
                lines.append('      checklist: ' + ' '.join('%s=%s' % kv for kv in st['s16'].items()))
            for v in st['violations']:
                lines.append('      ' + v)
            for r in st.get('removed', []):
                lines.append('      - ' + r)
            for r in st.get('relaxed', []):
                lines.append('      relaxed: ' + r)
            if st['name'] != 'current' and st['violations']:
                bad += 1
        if a.png_dir and len(states) > 0 and any(len(s['items']) for s in states):
            os.makedirs(a.png_dir, exist_ok=True)
            render(os.path.join(a.png_dir, '%s-%s-%s.png' % (a.prefix, d['mode'], os.path.basename(f).split('-')[-1].split('.')[0])), room, states, tag)
    text = '\n'.join(lines)
    print(text)
    if a.report:
        open(a.report, 'w', encoding='utf-8').write(text)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
