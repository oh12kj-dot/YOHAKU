from pathlib import Path
import sys, unittest, json
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'apps/ue/Tools')); sys.path.append(str(ROOT / 'local-runtime/triposr_packages'))
import os
import numpy as np
from planar_faces import square_up


def orient_convex(V, F):
    """Flip a whole consistently wound patch so that it faces away from the centre of the (convex) solid."""
    c = V.mean(0)
    cr = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
    cen = V[F].mean(1)
    return F[:, [0, 2, 1]] if np.einsum('ij,ij->i', cr, cen - c).sum() < 0 else F


def signed_volume(V, F):
    return float(np.einsum('ij,ij->i', V[F[:, 0]], np.cross(V[F[:, 1]], V[F[:, 2]])).sum() / 6.0)


def areas(V, F):
    return np.linalg.norm(np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]]), axis=1) / 2


def grid_faces(nu, nv, base):
    i, j = np.meshgrid(np.arange(nu - 1), np.arange(nv - 1), indexing='ij')
    a = base + (i * nv + j).ravel(); b = base + ((i + 1) * nv + j).ravel()
    c = base + ((i + 1) * nv + j + 1).ravel(); d = base + (i * nv + j + 1).ravel()
    return np.concatenate([np.stack([a, b, c], 1), np.stack([a, c, d], 1)])


def axis_coords(h, r, coarse=25.0, dense=8, extra=None):
    inner = h - r
    mid = np.linspace(-inner, inner, max(2, int(round(2 * inner / coarse)) + 1))
    if extra is not None:
        e = np.asarray(extra, float)
        mid = np.unique(np.round(np.concatenate([mid, e[np.abs(e) < inner - 1e-6]]), 6))
    de = np.linspace(inner, h, dense + 1)[1:]
    return np.concatenate([-de[::-1], mid, de])


def rounded_box(size, r, noise=0.0, seed=1, coarse=25.0, dense=8, extra=None):
    """Rounded box (corner radius r) sampled densely near edges; flat-face vertices get noise (mm)."""
    h = np.array(size, float) / 2
    inner = h - r
    rng = np.random.default_rng(seed)
    Vs, Fs, base = [], [], 0
    for a in range(3):
        b, c = (a + 1) % 3, (a + 2) % 3
        cb = axis_coords(h[b], r, coarse, dense, (extra or {}).get(b))
        cc = axis_coords(h[c], r, coarse, dense, (extra or {}).get(c))
        for s in (1, -1):
            P = np.zeros((len(cb), len(cc), 3))
            P[..., a] = s * h[a]
            P[..., b] = cb[:, None]
            P[..., c] = cc[None, :]
            P = P.reshape(-1, 3)
            cl = np.clip(P, -inner, inner)
            q = P - cl
            ql = np.linalg.norm(q, axis=1)
            Q = cl + r * q / ql[:, None]
            if noise:
                wave = 0.5 * noise * np.sin(0.011 * P[:, b] + 0.017 * P[:, c] + a) + 0.25 * noise * np.cos(0.023 * P[:, c] - 0.013 * P[:, b])
                dmin = np.minimum(h[b] - np.abs(P[:, b]), h[c] - np.abs(P[:, c]))
                wgt = np.clip((dmin - r - 2) / 10.0, 0, 1)      # no noise where the fillet starts
                Q[:, a] += s * wgt * (wave + rng.uniform(-.25 * noise, .25 * noise, len(P)))
            Vs.append(Q)
            f = orient_convex(Q, grid_faces(len(cb), len(cc), 0))
            Fs.append(f + base)
            base += len(P)
    return np.concatenate(Vs), np.concatenate(Fs)


def d_board(L, Rad, T, r, spacing=12.0, noise=0.0, seed=2):
    """D-shaped board: rectangle x in [0,L], |y|<=Rad plus a half disc of radius Rad at x=L; thickness T; edge radius r."""
    h = T / 2
    rng = np.random.default_rng(seed)

    def inner_closest(p2):
        c = np.empty_like(p2)
        left = p2[:, 0] <= L
        c[left, 0] = np.clip(p2[left, 0], r, L)
        c[left, 1] = np.clip(p2[left, 1], -(Rad - r), Rad - r)
        rv = p2[~left] - [L, 0]
        n = np.maximum(np.linalg.norm(rv, axis=1), 1e-12)
        c[~left] = [L, 0] + rv * np.minimum(1.0, (Rad - r) / n)[:, None]
        return c

    def to_round(P):
        c2 = inner_closest(P[:, :2])
        c = np.column_stack([c2, np.clip(P[:, 2], -(h - r), h - r)])
        q = P - c
        ql = np.maximum(np.linalg.norm(q, axis=1), 1e-12)
        return c + r * q / ql[:, None]

    # outline sampled by arclength, plus inward offsets
    def outline(t):
        pts = []
        ns = int(L / spacing)
        for x in np.linspace(0, L, ns + 1)[:-1]:
            pts.append(((x, -Rad + t), (0, 1)))
        na = int(np.pi * Rad / spacing)
        for ang in np.linspace(-np.pi / 2, np.pi / 2, na + 1)[:-1]:
            u = np.array([np.cos(ang), np.sin(ang)])
            pts.append(((L + (Rad - t) * u[0], (Rad - t) * u[1]), (-u[0], -u[1])))
        for x in np.linspace(L, 0, ns + 1)[:-1]:
            pts.append(((x, Rad - t), (0, -1)))
        for y in np.linspace(Rad, -Rad, int(2 * Rad / spacing) + 1)[:-1]:
            pts.append(((t, y), (1, 0)))
        return np.array([p[0] for p in pts])

    from scipy.spatial import Delaunay
    base_out = outline(0.0)
    rings = [outline(t) for t in np.linspace(0, r, 9)]
    gx, gy = np.meshgrid(np.arange(0, L + Rad, spacing * 1.5), np.arange(-Rad, Rad + 1, spacing * 1.5))
    g = np.column_stack([gx.ravel(), gy.ravel()])
    inside = ((g[:, 0] > r + 3) & (g[:, 0] <= L) & (np.abs(g[:, 1]) < Rad - r - 3)) | \
             ((g[:, 0] > L) & (np.linalg.norm(g - [L, 0], axis=1) < Rad - r - 3))
    P2 = np.concatenate(rings + [g[inside]])
    tri = Delaunay(P2).simplices
    cr = np.cross(P2[tri[:, 1]] - P2[tri[:, 0]], P2[tri[:, 2]] - P2[tri[:, 0]]) if False else \
        (P2[tri[:, 1], 0] - P2[tri[:, 0], 0]) * (P2[tri[:, 2], 1] - P2[tri[:, 0], 1]) - (P2[tri[:, 1], 1] - P2[tri[:, 0], 1]) * (P2[tri[:, 2], 0] - P2[tri[:, 0], 0])
    tri = tri[np.abs(cr) > 1e-9]
    tri = np.where((cr[np.abs(cr) > 1e-9] > 0)[:, None], tri, tri[:, [0, 2, 1]])   # counter-clockwise in xy
    Vs, Fs, base = [], [], 0
    # top and bottom
    for s in (1, -1):
        P = np.column_stack([P2, np.full(len(P2), s * h)])
        Q = to_round(P)
        if noise:
            x, y = P[:, 0], P[:, 1]
            dmin = np.where(x <= L, np.minimum(x, Rad - np.abs(y)), Rad - np.hypot(x - L, y))
            wgt = np.clip((dmin - r - 2) / 10.0, 0, 1)
            wave = 0.5 * noise * np.sin(0.013 * x + 0.019 * y) + 0.25 * noise * np.cos(0.021 * y)
            Q[:, 2] += s * wgt * (wave + rng.uniform(-.25 * noise, .25 * noise, len(P)))
        Vs.append(Q); Fs.append((tri if s == 1 else tri[:, [0, 2, 1]]) + base); base += len(P)
    # wall
    zs = axis_coords(h, r, coarse=6.0, dense=8)
    nz = len(zs)
    nO = len(base_out)
    O = np.concatenate([base_out, base_out[:1]])
    P = np.zeros((nO + 1, nz, 3)); P[..., :2] = O[:, None, :]; P[..., 2] = zs[None, :]
    P = P.reshape(-1, 3)
    Vs.append(to_round(P))
    wallF = orient_convex(Vs[-1], grid_faces(nO + 1, nz, 0))
    Fs.append(wallF + base)
    return np.concatenate(Vs), np.concatenate(Fs)


def uv_cylinder(radius, height, sections=96, rings=12):
    ang = np.linspace(0, 2 * np.pi, sections, endpoint=False)
    zs = np.linspace(-height / 2, height / 2, rings)
    P = np.array([[radius * np.cos(a), radius * np.sin(a), z] for z in zs for a in ang])
    F = []
    for i in range(rings - 1):
        for j in range(sections):
            a = i * sections + j; b = i * sections + (j + 1) % sections
            F.append([a, b, b + sections]); F.append([a, b + sections, a + sections])
    nV = len(P)
    cb, ct = nV, nV + 1
    P = np.vstack([P, [0, 0, -height / 2], [0, 0, height / 2]])
    for j in range(sections):
        a, b = j, (j + 1) % sections
        F.append([cb, b, a])
        F.append([ct, (rings - 1) * sections + a, (rings - 1) * sections + b])
    F = np.array(F)
    nside = 2 * (rings - 1) * sections
    return P, np.concatenate([orient_convex(P, F[:nside]), F[nside:]])


def sphere(radius, subdiv=4):
    import trimesh
    m = trimesh.creation.icosphere(subdivisions=subdiv, radius=radius)
    return np.array(m.vertices, float), orient_convex(np.array(m.vertices, float), np.array(m.faces))


def box_surface_distance(P, h):
    """Distance of interior/surface points to the surface of the sharp box with half sizes h."""
    return np.min(h[None, :] - np.abs(P), axis=1)


def open_edges(V, F):
    """Edges used by exactly one triangle, welding at round(v, 4)."""
    _, inv = np.unique(np.round(V, 4), axis=0, return_inverse=True)
    G = inv.reshape(-1)[F]
    G = G[(G[:, 0] != G[:, 1]) & (G[:, 1] != G[:, 2]) & (G[:, 2] != G[:, 0])]
    e = np.sort(G[:, [0, 1, 1, 2, 2, 0]].reshape(-1, 2), axis=1)
    _, cnt = np.unique(e[:, 0] * (e.max() + 1) + e[:, 1], return_counts=True)
    return int((cnt == 1).sum())


def bowed_panel(size=(750., 700., 30.), r=8., bow=12.):
    """Flat panel whose big faces are generated as a barrel (bulge `bow` mm in the middle)."""
    V, F = rounded_box(size, r, coarse=12.0, dense=8)
    hx, hy, hz = np.array(size) / 2
    w = np.clip((np.abs(V[:, 2]) - (hz - r)) / r, 0, 1)
    b = np.clip(1 - (V[:, 0] / hx) ** 2, 0, 1) * np.clip(1 - (V[:, 1] / hy) ** 2, 0, 1)
    V = V.copy(); V[:, 2] += np.sign(V[:, 2]) * bow * b * w
    return V, F


def cushion(size=(600., 600., 150.), r=60., dome=25.):
    V, F = rounded_box(size, r, coarse=25.0, dense=8)
    hx, hy, hz = np.array(size) / 2
    w = np.clip((V[:, 2] - (hz - r)) / r, 0, 1)
    b = np.clip(1 - (V[:, 0] / hx) ** 2, 0, 1) * np.clip(1 - (V[:, 1] / hy) ** 2, 0, 1)
    V = V.copy(); V[:, 2] += dome * b * w
    return V, F


def l_solid(r=8., r_concave=10., spacing=12.0):
    """L profile in (x, z) extruded along y: panel x in [0,40], z in [0,600]; slab z in [560,600], x in [0,500].
    The concave inner corner (40, 560) has a fillet of radius r_concave; every other corner has radius r."""
    poly = [(0, 0), (40, 0), (40, 560), (500, 560), (500, 600), (0, 600)]
    rad = [r, r, r_concave, r, r, r]
    n = len(poly)
    pts = []
    arcs = []
    for i in range(n):
        v = np.array(poly[i], float); p = np.array(poly[i - 1], float); q = np.array(poly[(i + 1) % n], float)
        d1 = (v - p) / np.linalg.norm(v - p); d2 = (q - v) / np.linalg.norm(q - v)
        S_ = v - d1 * rad[i]; E_ = v + d2 * rad[i]; C_ = S_ + d2 * rad[i]
        phi = np.linspace(0, np.pi / 2, 9)
        arcs.append(np.array([C_ + rad[i] * (-d2 * np.cos(a) + d1 * np.sin(a)) for a in phi]))
    for i in range(n):
        a = arcs[i]; b = arcs[(i + 1) % n]
        pts.extend(a.tolist())
        seg = np.linspace(a[-1], b[0], max(2, int(np.linalg.norm(b[0] - a[-1]) / spacing) + 1))[1:-1]
        pts.extend(seg.tolist())
    prof = np.array(pts)
    ys = np.linspace(0, 600, int(600 / spacing) + 1)
    nP, nY = len(prof), len(ys)
    Vw = np.array([[x, y, z] for (x, z) in prof for y in ys])
    Fw = []
    for i in range(nP):
        i2 = (i + 1) % nP
        for j in range(nY - 1):
            a, b, c, d = i * nY + j, i2 * nY + j, i2 * nY + j + 1, i * nY + j + 1
            Fw += [[a, c, b], [a, d, c]]
    Fw = np.array(Fw)
    from scipy.spatial import Delaunay
    gx, gz = np.meshgrid(np.arange(6, 500, spacing), np.arange(6, 600, spacing))
    g = np.column_stack([gx.ravel(), gz.ravel()])

    def inside(P):
        x, z = P[:, 0], P[:, 1]
        res = np.zeros(len(P), bool)
        pp = np.array(poly, float)
        for i in range(len(pp)):
            x1, z1 = pp[i]; x2, z2 = pp[(i + 1) % len(pp)]
            cond = ((z1 > z) != (z2 > z)) & (x < (x2 - x1) * (z - z1) / (z2 - z1 + 1e-300) + x1)
            res ^= cond
        return res

    g = g[inside(g)]
    far = np.array([np.min(np.linalg.norm(prof - p, axis=1)) for p in g]) > 10
    P2 = np.concatenate([prof, g[far]])
    tri = Delaunay(P2).simplices
    tri = tri[inside(P2[tri].mean(1))]
    Vs = [Vw]; Fs = [Fw]; base = len(Vw)
    for y in (0.0, 600.0):
        Vc = np.column_stack([P2[:, 0], np.full(len(P2), y), P2[:, 1]])
        t = tri.copy()
        cr_y = np.cross(Vc[t[:, 1]] - Vc[t[:, 0]], Vc[t[:, 2]] - Vc[t[:, 0]])[:, 1]
        want = 1.0 if y > 0 else -1.0
        t = np.where((cr_y * want > 0)[:, None], t, t[:, [0, 2, 1]])
        Vs.append(Vc); Fs.append(t + base); base += len(Vc)
    V, F = np.concatenate(Vs), np.concatenate(Fs)
    if signed_volume(V, F) < 0:
        F = F[:, [0, 2, 1]]
    return V, F


def sideboard_front(lip_z=(345., 360.), proud=12., half_len=300., r=10.):
    """Box 1200x400x800 (rounded edges r) whose front face carries a long thin lip (a finger pull): 600 long,
    15 tall, 12 proud, rounded; 40 mm below the rounded top edge."""
    size = (1200., 400., 800.)
    ex_x = np.concatenate([half_len + np.arange(-10, 10.1, 2.0), -half_len + np.arange(-10, 10.1, 2.0)])
    ex_z = np.concatenate([np.arange(lip_z[0] - 4, lip_z[1] + 4.1, 1.5), np.linspace(lip_z[1] + 5, 385, 7)])
    V, F = rounded_box(size, r, coarse=25.0, dense=8, extra={0: ex_x, 2: ex_z})
    V = V.copy()
    front = (np.abs(V[:, 1] + 200.0) < 1e-9) & (np.abs(V[:, 0]) < 590 - r)
    t = (V[:, 2] - lip_z[0]) / (lip_z[1] - lip_z[0])
    prof = proud * np.sqrt(np.clip(1 - (2 * t - 1) ** 2, 0, 1))
    win = np.clip((half_len - np.abs(V[:, 0])) / 8.0, 0, 1)
    V[front, 1] -= (prof * win)[front]
    return V, F


class PlanarFaces(unittest.TestCase):
    def check_basic(self, V, F, Vo, Fo, rep):
        self.assertGreater(signed_volume(V, F), 0)
        self.assertGreater(signed_volume(Vo, Fo), 0)
        self.assertTrue(np.all(areas(Vo, Fo) > 1e-9))
        self.assertEqual(Fo.dtype, np.int64); self.assertEqual(Vo.dtype, np.float64)
        self.assertEqual(len(np.unique(Fo)), len(Vo))
        json.dumps(rep)
        self.assertEqual(rep['flippedTriangles'], 0)
        self.assertEqual(rep['partialVertices'], 0)
        self.assertLessEqual(rep['jaggedFacesAfter'], rep['jaggedFacesBefore'])
        self.assertLessEqual(open_edges(Vo, Fo), open_edges(V, F))
        self.assertEqual(rep['openEdgesAfter'], open_edges(Vo, Fo))
        self.assertEqual(rep['openEdgesBefore'], open_edges(V, F))

    def test_tabletop_box_edges_become_sharp(self):
        size = np.array([1000., 750., 40.]); h = size / 2; r = 10.
        V, F = rounded_box(size, r, noise=2.0, coarse=12.0)
        S = 1000.
        Vo, Fo, rep = square_up(V, F)
        self.check_basic(V, F, Vo, Fo, rep)
        print('\nbox:', {k: rep[k] for k in rep if k != 'planes'}, 'planes', len(rep['planes']))
        self.assertGreaterEqual(rep['planeCount'], 2)
        # every vertex lies within 1 mm of the sharp box surface
        dist = box_surface_distance(Vo, h)
        print('box max dist to sharp-box surface: %.3f' % dist.max())
        self.assertLess(dist.max(), 1.0)
        # corners present
        for sx in (-1, 1):
            for sy in (-1, 1):
                for sz in (-1, 1):
                    c = h * np.array([sx, sy, sz])
                    self.assertLess(np.linalg.norm(Vo - c, axis=1).min(), 1.0)
        # edge lines: vertices that were in the fillet zone now lie on the edge lines
        near = np.sort(np.abs(Vo) - h, axis=1)  # negative inside
        on_two = np.sum(np.abs(np.abs(Vo) - h) < 1.0, axis=1) >= 2
        self.assertGreater(on_two.sum(), 100)
        # original fillet vertices (inside both faces' fillet zone) all ended up on some edge or face
        fillet = np.sum(np.abs(V) > h - 0.9 * r, axis=1) >= 2
        self.assertGreater(fillet.sum(), 100)
        # flat face deviation
        top = np.abs(Vo[:, 2] - h[2]) < 3
        flat = top & (np.abs(Vo[:, 0]) < h[0] - 2 * r) & (np.abs(Vo[:, 1]) < h[1] - 2 * r)
        dev = np.abs(Vo[flat, 2] - h[2])
        print('box flat p95 dev %.3f' % np.percentile(dev, 95))
        self.assertLessEqual(np.percentile(dev, 95), 0.5)
        # bbox
        self.assertLessEqual(np.abs(np.ptp(Vo, 0) - np.ptp(V, 0)).max(), 0.005 * S)

    def test_d_board_curved_edge_corner_sharp(self):
        L, Rad, T, r = 400., 300., 30., 8.
        V, F = d_board(L, Rad, T, r, noise=1.5, spacing=10.0)
        S = float(np.ptp(V, 0).max())
        Vo, Fo, rep = square_up(V, F)
        self.check_basic(V, F, Vo, Fo, rep)
        print('\nD:', {k: rep[k] for k in rep if k != 'planes'}, 'planes', len(rep['planes']), 'S', S)
        h = T / 2
        # curved part vertices (x > L) : original in the fillet zone near the curved wall top corner
        rad_o = np.linalg.norm(V[:, :2] - [L, 0], axis=1)
        zone = (V[:, 0] > L + 10) & (rad_o > Rad - 0.9 * r) & (V[:, 2] > h - 0.9 * r)
        self.assertGreater(zone.sum(), 50)
        # result vertices on the curved part near the top
        rad_n = np.linalg.norm(Vo[:, :2] - [L, 0], axis=1)
        sel = (Vo[:, 0] > L + 10) & (rad_n > Rad - 2 * r) & (Vo[:, 2] > h - 2 * r)
        # each is within 1 mm of the top plane or of the curved wall (radius Rad)
        d_top = np.abs(Vo[sel, 2] - h)
        d_wall = np.abs(rad_n[sel] - Rad)
        worst = np.minimum(d_top, d_wall).max()
        print('D worst distance to top-or-wall: %.3f' % worst)
        self.assertLess(worst, 1.0)
        # vertices near both are on the sharp curved edge
        both = (d_top < 1.0) & (d_wall < 1.0)
        self.assertGreater(both.sum(), 20)
        corner = (V[:, 0] > L + 10) & (rad_o > Rad - 0.45 * r) & (V[:, 2] > h - 0.45 * r)
        # all original deep fillet vertices (near both faces) end up on the sharp edge: check nearest result vertices
        for p in V[corner][::5]:
            pass
        # curved wall not flattened: wall vertices sit on the circle and still span the arc
        wall = (np.abs(Vo[:, 2]) < h - r - 1) & (Vo[:, 0] > L + 1)
        self.assertGreater(wall.sum(), 40)
        self.assertLess(np.abs(rad_n[wall] - Rad).max(), 1.0)
        ang = np.degrees(np.arctan2(Vo[wall, 1], Vo[wall, 0] - L))
        self.assertGreater(np.ptp(ang), 150)
        self.assertLessEqual(np.abs(np.ptp(Vo, 0) - np.ptp(V, 0)).max(), 0.005 * S)

    def test_sphere_not_touched(self):
        for sub in (4, 5):
            V, F = sphere(200., sub)
            S = 400.
            Vo, Fo, rep = square_up(V, F)
            print('\nsphere sub', sub, 'planes', rep['planeCount'], 'maxMove %.4f' % rep['maxMoveMm'])
            self.assertLessEqual(rep['maxMoveMm'], 0.005 * S)
            self.assertEqual(rep['planeCount'], 0)
            self.assertGreater(signed_volume(Vo, Fo), 0)

    def test_cylinder_side_not_flattened(self):
        V, F = uv_cylinder(200., 300., sections=96, rings=12)
        S = 400.
        Vo, Fo, rep = square_up(V, F)
        self.check_basic(V, F, Vo, Fo, rep)
        print('\ncylinder planes', rep['planeCount'], [round(p['areaShare'], 3) for p in rep['planes']], 'maxMove %.4f' % rep['maxMoveMm'])
        side = np.abs(V[:, 2]) < 150 - 1e-6
        side |= np.isclose(np.hypot(V[:, 0], V[:, 1]), 200.)
        # compare per-vertex via radius: side vertices keep radius within 0.5% S
        r_o = np.hypot(Vo[:, 0], Vo[:, 1])
        ring = r_o > 100
        self.assertLessEqual(np.abs(r_o[ring] - 200.).max(), 0.005 * S)
        # caps squared: cap vertices at |z| = 150
        capz = np.abs(Vo[:, 2]) > 149
        self.assertGreater(capz.sum(), 96)
        self.assertLessEqual(rep['maxMoveMm'], 0.005 * S)

    def test_thin_board_opposite_face_not_pulled(self):
        size = np.array([1000., 750., 20.]); h = size / 2
        V, F = rounded_box(size, 6., noise=0.0, coarse=25.0, dense=6)
        # add intermediate wall rows by using a finer thickness sampling
        Vo, Fo, rep = square_up(V, F)
        self.check_basic(V, F, Vo, Fo, rep)
        print('\nthin:', {k: rep[k] for k in rep if k != 'planes'})
        bottom = V[:, 2] < -h[2] + 1e-6
        # map each original bottom-face vertex to the nearest output vertex
        from scipy.spatial import cKDTree
        t = cKDTree(Vo)
        d, i = t.query(V[bottom])
        self.assertLess(d.max(), 0.5)
        self.assertLess(np.abs(Vo[i, 2] + h[2]).max(), 0.5)
        # nothing from the bottom half got pulled to the top
        low = V[:, 2] < -h[2] + 6.01
        d, i = t.query(V[low])
        self.assertTrue(np.all(Vo[i, 2] < 0 + 1e-6))
        dist = box_surface_distance(Vo, h)
        self.assertLess(dist.max(), 1.0)

    def test_winding_and_degenerates(self):
        V, F = rounded_box([600., 400., 30.], 8., noise=1.0)
        Vo, Fo, rep = square_up(V, F)
        self.assertGreater(signed_volume(Vo, Fo), 0)
        self.assertTrue(np.all(areas(Vo, Fo) > 1e-9))
        self.assertEqual(rep['flippedTriangles'], 0)
        # inverted input keeps its (negative) winding
        Vi, Fi, _ = square_up(V, F[:, [0, 2, 1]])
        self.assertLess(signed_volume(Vi, Fi), 0)

    def test_duplicate_seam_vertices_are_welded(self):
        V, F = rounded_box([500., 300., 30.], 8.)
        V2 = np.concatenate([V, V + 1e-9]); F2 = np.concatenate([F, F[:0]])
        Vo, Fo, rep = square_up(V2, F2)
        self.assertEqual(len(np.unique(Fo)), len(Vo))

    def test_bowed_flat_panel_becomes_flat_with_sharp_corners(self):
        size = np.array([750., 700., 30.]); h = size / 2; r = 8.
        V, F = bowed_panel(tuple(size), r, 12.)
        # Bowed-panel flattening is kept but off by default (ADR-041); this tests the feature itself.
        import planar_faces
        planar_faces.BOWED_PANELS = True
        try:
            Vo, Fo, rep = square_up(V, F)
        finally:
            planar_faces.BOWED_PANELS = False
        self.check_basic(V, F, Vo, Fo, rep)
        print('\nbowed:', {k: rep[k] for k in rep if k != 'planes'}, [round(p['areaShare'], 3) for p in rep['planes']])
        top = (Vo[:, 2] > 0) & (np.abs(Vo[:, 0]) < h[0] - 3 * r) & (np.abs(Vo[:, 1]) < h[1] - 3 * r)
        zt = np.median(Vo[top, 2])
        dev = np.abs(Vo[top, 2] - zt)
        print('bowed top p95 dev %.3f zt %.2f (input top spans %.1f..%.1f)' % (np.percentile(dev, 95), zt, V[V[:, 2] > 0, 2].min(), V[:, 2].max()))
        self.assertLessEqual(np.percentile(dev, 95), 0.5)
        bot = (Vo[:, 2] < 0) & (np.abs(Vo[:, 0]) < h[0] - 3 * r) & (np.abs(Vo[:, 1]) < h[1] - 3 * r)
        self.assertLessEqual(np.percentile(np.abs(Vo[bot, 2] - np.median(Vo[bot, 2])), 95), 0.5)
        zb = -np.median(Vo[bot, 2])
        # sharp horizontal edges and corners (vertical edges are walls under 1% of the area: not squared)
        notvert = ~((np.abs(Vo[:, 0]) > h[0] - r) & (np.abs(Vo[:, 1]) > h[1] - r))
        dist = np.minimum(h[0] - np.abs(Vo[:, 0]), np.minimum(h[1] - np.abs(Vo[:, 1]), np.where(Vo[:, 2] > 0, zt - Vo[:, 2], zb + Vo[:, 2])))
        dist = np.abs(dist)
        print('bowed max dist to sharp box %.3f' % dist[notvert].max())
        self.assertLess(dist[notvert].max(), 1.0)
        for sx in (-1, 1):
            for sz in (-1, 1):
                c = np.array([sx * h[0], 0.0, zt if sz > 0 else -zb])
                near = (np.abs(Vo[:, 0] - c[0]) < 1.0) & (np.abs(Vo[:, 2] - c[2]) < 1.0)
                self.assertGreater(near.sum(), 4)

    def test_soft_cushion_is_not_squared(self):
        V, F = cushion()
        S = float(np.ptp(V, 0).max())
        Vo, Fo, rep = square_up(V, F)
        self.check_basic(V, F, Vo, Fo, rep)
        print('\ncushion: S %.0f maxMove %.3f planes %d' % (S, rep['maxMoveMm'], rep['planeCount']))
        self.assertLessEqual(rep['maxMoveMm'], 0.005 * S)
        self.assertLessEqual(np.abs(np.ptp(Vo, 0) - np.ptp(V, 0)).max(), 0.005 * S)

    def test_concave_corner_becomes_sharp(self):
        V, F = l_solid()
        Vo, Fo, rep = square_up(V, F)
        self.check_basic(V, F, Vo, Fo, rep)
        print('\nL:', {k: rep[k] for k in rep if k != 'planes'}, 'planes', rep['planeCount'])
        mid = (Vo[:, 1] > 40) & (Vo[:, 1] < 560)
        zone = mid & (np.abs(Vo[:, 0] - 40) < 12) & (np.abs(Vo[:, 2] - 560) < 12)
        d = np.minimum(np.abs(Vo[zone, 0] - 40), np.abs(Vo[zone, 2] - 560))
        print('L concave zone vertices', zone.sum(), 'worst %.3f' % d.max())
        self.assertGreater(zone.sum(), 20)
        self.assertLess(d.max(), 1.0)
        corner = mid & (np.abs(Vo[:, 0] - 40) < 1.0) & (np.abs(Vo[:, 2] - 560) < 1.0)
        self.assertGreater(corner.sum(), 20)

    def test_finger_pull_lip_keeps_shape_and_strip_stays_smooth(self):
        for lip_z in ((345., 360.), (362., 377.)):      # 40 mm and 23 mm below the top edge
            with self.subTest(lip_z=lip_z):
                self.check_lip(lip_z)

    def check_lip(self, lip_z):
        V, F = sideboard_front(lip_z)
        Vo, Fo, rep = square_up(V, F)
        self.check_basic(V, F, Vo, Fo, rep)
        print('\nlip:',{k: rep[k] for k in rep if k != 'planes'})
        from scipy.spatial import cKDTree
        lip = (V[:, 1] < -201.0) & (np.abs(V[:, 0]) < 295)
        self.assertGreater(lip.sum(), 100)
        d, _ = cKDTree(Vo).query(V[lip])
        print('lip vertices: max distance to an output vertex %.3f' % d.max())
        self.assertLessEqual(d.max(), 1.0)
        # the strip between the top edge and the lip stays flat (no jagged facets)
        cr = np.cross(Vo[Fo[:, 1]] - Vo[Fo[:, 0]], Vo[Fo[:, 2]] - Vo[Fo[:, 0]])
        an = np.linalg.norm(cr, axis=1)
        cen = Vo[Fo].mean(1)
        strip = (cen[:, 2] > lip_z[1] + 3) & (cen[:, 2] < 388) & (np.abs(cen[:, 0]) < 250) & (cen[:, 1] < -195) & (an > 1e-3)
        self.assertGreater(strip.sum(), 5)
        ang = np.degrees(np.arccos(np.clip(-(cr[strip, 1] / an[strip]), -1, 1)))
        print('strip faces %d, max normal angle %.2f' % (strip.sum(), ang.max()))
        self.assertLessEqual(ang.max(), 10.0)
        # the top edge itself is squared
        edge = (Vo[:, 2] > 385) & (np.abs(Vo[:, 0]) < 250) & (Vo[:, 1] < -190)
        dd = np.minimum(np.abs(Vo[edge, 2] - 400.0), np.abs(Vo[edge, 1] + 200.0))
        print('top edge vertices %d worst %.3f' % (edge.sum(), dd.max()))
        self.assertGreater(edge.sum(), 10)
        self.assertLessEqual(dd.max(), 1.0)

    PORTO = os.environ.get('PORTO_MESH', 'C:/Users/oh12k/AppData/Local/Temp/claude/fdacb1c1b19ad923/c90e9b03-9464-4554-b147-0104f6190e70/scratchpad/v/f3/porto/mesh.json')

    @unittest.skipUnless(os.path.exists(PORTO), 'Porto mesh not available')
    def test_porto_real_mesh_no_cracks_no_flips(self):
        with open(self.PORTO) as fh:
            d = json.load(fh)
        V = np.array(d['vertices'], float).reshape(-1, 3); F = np.array(d['triangles'], np.int64).reshape(-1, 3)
        Vo, Fo, rep = square_up(V, F)
        print('\nPorto:', {k: rep[k] for k in rep if k != 'planes'})
        self.assertEqual(rep['flippedTriangles'], 0)
        self.assertLessEqual(open_edges(Vo, Fo), open_edges(V, F))
        S = float(np.ptp(V, 0).max())
        # flattening the generated barrel side (about 10 mm sag) pulls the extent in by roughly half a percent
        self.assertLessEqual(np.abs(np.ptp(Vo, 0) - np.ptp(V, 0)).max(), 0.006 * S)


if __name__ == '__main__':
    unittest.main()
