"""Square up generated furniture meshes.

Image-to-3D meshes round every sharp edge into a small fillet and make flat faces wavy.
``square_up`` flattens genuinely planar faces and rebuilds the sharp edges where planes meet,
without touching genuinely curved surfaces (the plane acceptance test rejects them).

    vertices, faces, report = square_up(vertices, faces)

Units are arbitrary but all tolerances are relative to S, the longest bounding-box side.
"""
import numpy as np
from scipy import sparse
from scipy.spatial import cKDTree
from scipy.sparse.csgraph import connected_components
from scipy.sparse.linalg import splu, cg, LinearOperator

GROW_ANGLE_DEG = 10.0      # face normal vs region mean normal
GROW_DIST = 0.004          # face centroid to region plane, fraction of S
MIN_AREA_SHARE = 0.01      # plane must carry this share of the surface area
MINOR_AREA_SHARE = 0.0025  # smaller flat patches are kept as wall references only (no fillet band)
P95_DIST = 0.003           # 95th percentile vertex distance to plane, fraction of S
BAND_DEG = 20.0            # vertex normal deviation that marks a fillet vertex
BAND_R = 0.015             # fillet band half height, fraction of S
THICK_FRAC = 0.4           # band limited to this share of the board thickness
# ADR-041: the wall of a real fillet is right beside it. Searching 8 R away let a shallow drawer pull (SALA, 10 mm deep,
# inside the 18 mm band) snap to a distant wall and break; only a wall within this reach (x R) squares a band vertex.
WALL_REACH = 2.5
NARROW_REACH = 2.0          # x R: a facing wall this close marks a groove or a thin protrusion
NARROW_DOT = 0.8
WALL_SMOOTH_R = 2.0
SOLVER = 'smooth'          # 'smooth': one global least-squares displacement; 'snap': per-vertex targets (old path)
DETAIL_KEEP_MM = 30.0      # plane term: detail narrower than this (grooves, gaps) is kept, broad waviness removed
W_PLANE = 10.0
W_EDGE = 50.0
W_SMOOTH = 1.0
W_ANCHOR = 0.004           # x W_SMOOTH: weak pull of every displacement to zero (bounds the drift of free regions)
EDGE_WALL_SHARE = 0.05     # an edge target needs an accepted wall plane with this area share ...
EDGE_CURVED_REACH = 2.0    # ... or a curved wall that continues this many band radii away from the plane
SOLVE_ROUNDS = 3
RESTORE_RADIUS = 0.0       # x BAND_R*S: moved vertices this close to a blocked one are put back as well
ISLAND_WALL_DOT = 0.5      # |n . nP| below this marks a wall-like neighbour of a fillet band
WALL_N = 0.25              # |n . nP| below this is "wall like"
BAND_GROW_RINGS = 3
TIER_MARGIN = 0.5
WALL_PLANE_TOL = 0.002
BAND_GROW_SLACK = 0.0005
WALL_RMIN, WALL_RMAX = 1.0, 4.0
MAX_MOVE_R = 1.5           # displacement cap, in band radii
DEGENERATE_RATIO = 0.01
BOW_MAX = 0.0015          # curvature of an accepted plane (quadratic sag over its extent), fraction of S
GROW_MIN_DEV_DEG = 8.0     # gap vertices between a plane and its band must be at least this tilted
VERTEX_PLANE_DIST = 0.008  # vertices of a plane's faces further than this (x S) are not projected
PANEL_DIST = 0.02          # a bowed flat panel may sag this much (x S) ...
PANEL_ANGLE_DEG = 12.0
# ADR-041: off. Flattening a generated bulge moved Porto's panel edges up to 15 mm; its front photo pose search then
# failed, and a pose fitted on the unflattened shape misplaced the photo on the flattened panel (front detail 0.225 -> 0.146).
BOWED_PANELS = False
PANEL_OUTER_PCT = 98.0    # bowed panels flatten to their outer face (percentile along the outward normal)
PANEL_MIN_AREA = 0.03      # ... if it carries at least this share of the surface ...
PANEL_SHARP_FRAC = 0.7     # ... and this share of its boundary length ends at a sharp turn
PANEL_SHARP_DEG = 45.0
_DEBUG = None             # tests/diagnostics may set a dict to receive internals
SLIVER_H = 2e-4            # triangle height below this (x S) counts as a sliver


def _clean(V, F):
    ok = (F[:, 0] != F[:, 1]) & (F[:, 1] != F[:, 2]) & (F[:, 2] != F[:, 0])
    F = F[ok]
    used = np.zeros(len(V), bool)
    used[F.ravel()] = True
    remap = np.cumsum(used) - 1
    return V[used], remap[F]


def _geometry(V, F):
    cr = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
    a2 = np.linalg.norm(cr, axis=1)
    fn = cr / np.maximum(a2, 1e-300)[:, None]
    return cr, a2 / 2.0, fn, V[F].mean(axis=1)


def _face_adjacency(F):
    M = len(F)
    e = F[:, [0, 1, 1, 2, 2, 0]].reshape(-1, 2)
    e = np.sort(e, axis=1)
    key = e[:, 0] * (F.max() + 1) + e[:, 1]
    order = np.argsort(key, kind="stable")
    ks = key[order]
    same = np.flatnonzero(ks[1:] == ks[:-1])
    a = order[same] // 3
    b = order[same + 1] // 3
    nb = [[] for _ in range(M)]
    for x, y in zip(a.tolist(), b.tolist()):
        if x != y:
            nb[x].append(y)
            nb[y].append(x)
    return nb


def _boundary_sharpness(V, F, inreg, fn, n, cen, S, reach):
    """Share (by length) of a region's boundary that ends at faces turned more than PANEL_SHARP_DEG."""
    e = F[:, [0, 1, 1, 2, 2, 0]].reshape(-1, 2)
    fid = np.repeat(np.arange(len(F)), 3)
    es = np.sort(e, axis=1)
    key = es[:, 0] * (F.max() + 1) + es[:, 1]
    order = np.argsort(key, kind="stable")
    ks = key[order]
    same = np.flatnonzero(ks[1:] == ks[:-1])
    ia, ib = order[same], order[same + 1]
    fa, fb = fid[ia], fid[ib]
    bd = inreg[fa] != inreg[fb]
    if not bd.any():
        return 0.0
    ia, ib, fa, fb = ia[bd], ib[bd], fa[bd], fb[bd]
    outside = np.where(inreg[fa], fb, fa)
    p, q = V[e[ia, 0]], V[e[ia, 1]]
    mid, ln = 0.5 * (p + q), np.linalg.norm(q - p, axis=1)
    sharp = (~inreg) & (fn @ n < np.cos(np.radians(PANEL_SHARP_DEG)))
    if not sharp.any():
        return 0.0
    dd, _ = cKDTree(cen[sharp]).query(mid)
    return float(ln[dd <= reach].sum() / max(ln.sum(), 1e-300))


def _pca_plane(cen, w, nref):
    c = (cen * w[:, None]).sum(0) / w.sum()
    X = (cen - c) * np.sqrt(w)[:, None]
    if len(X) < 3:
        n = nref / np.linalg.norm(nref)
    else:
        _, _, vt = np.linalg.svd(X, full_matrices=False)
        n = vt[-1]
        if n @ nref < 0:
            n = -n
    return n, float(n @ c)


def _grow(fn, area, cen, nbrs, tol, cosang, label, allowed_fn, seeds_order, start_label):
    """Region growing. label is modified in place. Returns number of regions created."""
    fnx, fny, fnz = fn[:, 0].tolist(), fn[:, 1].tolist(), fn[:, 2].tolist()
    cx, cy, cz = cen[:, 0].tolist(), cen[:, 1].tolist(), cen[:, 2].tolist()
    ar = area.tolist()
    lab = label
    rid = start_label
    for s in seeds_order:
        if lab[s] != -1 or ar[s] <= 1e-12:
            continue
        sa = ar[s]
        san = np.array([fnx[s], fny[s], fnz[s]]) * sa
        for g in nbrs[s]:
            if lab[g] == -1 and fnx[s] * fnx[g] + fny[s] * fny[g] + fnz[s] * fnz[g] >= cosang:
                sa += ar[g]
                san += np.array([fnx[g], fny[g], fnz[g]]) * ar[g]
        n = san / np.linalg.norm(san)
        nx, ny, nz = n.tolist()
        d = nx * cx[s] + ny * cy[s] + nz * cz[s]
        san = np.array([fnx[s], fny[s], fnz[s]]) * ar[s]
        sac = np.array([cx[s], cy[s], cz[s]]) * ar[s]
        sa = ar[s]
        lab[s] = rid
        stack = [s]
        cnt = 1
        nxt = 6
        while stack:
            f = stack.pop()
            for g in nbrs[f]:
                if lab[g] != -1:
                    continue
                if fnx[g] * nx + fny[g] * ny + fnz[g] * nz < cosang:
                    continue
                if abs(nx * cx[g] + ny * cy[g] + nz * cz[g] - d) > tol:
                    continue
                lab[g] = rid
                a = ar[g]
                sa += a
                san[0] += fnx[g] * a; san[1] += fny[g] * a; san[2] += fnz[g] * a
                sac[0] += cx[g] * a; sac[1] += cy[g] * a; sac[2] += cz[g] * a
                stack.append(g)
                cnt += 1
                if cnt >= nxt:
                    nn = np.linalg.norm(san)
                    if nn > 0:
                        nx, ny, nz = (san / nn).tolist()
                        d = (nx * sac[0] + ny * sac[1] + nz * sac[2]) / sa
                    nxt = int(cnt * 1.25) + 1
        rid += 1
    return rid - start_label


def _regrow(fn, area, cen, nbrs, tol, cosang, label, rid, n, d, protected):
    """Grow region rid on the fixed plane (n,d) into faces that are free or in unprotected regions."""
    stack = np.flatnonzero(label == rid).tolist()
    while stack:
        f = stack.pop()
        for g in nbrs[f]:
            if label[g] == rid:
                continue
            lg = label[g]
            if lg != -1 and protected[lg]:
                continue
            if fn[g] @ n < cosang or abs(cen[g] @ n - d) > tol:
                continue
            label[g] = rid
            stack.append(g)


def _bow(P, n):
    """Half peak-to-peak of the quadratic (curvature) part of the height field of P over the plane."""
    a = np.array([1.0, 0, 0]) if abs(n[0]) < 0.9 else np.array([0, 1.0, 0])
    u = np.cross(n, a); u /= np.linalg.norm(u)
    w = np.cross(n, u)
    c = P.mean(0)
    x, y, z = (P - c) @ u, (P - c) @ w, (P - c) @ n
    if len(P) < 8 or np.ptp(x) < 1e-9 or np.ptp(y) < 1e-9:
        return 0.0
    sx, sy = np.ptp(x) / 2, np.ptp(y) / 2
    xs, ys = x / sx, y / sy
    M = np.stack([np.ones_like(xs), xs, ys, xs * xs, xs * ys, ys * ys], 1)
    coef = np.linalg.lstsq(M, z, rcond=None)[0]
    q = M[:, 3:] @ coef[3:]
    return float(0.5 * np.ptp(q))


def _detect_planes(V, F, fn, area, cen, S):
    total = area.sum()
    nbrs = _face_adjacency(F)
    cosang = np.cos(np.radians(GROW_ANGLE_DEG))
    tol = GROW_DIST * S
    label = [-1] * len(F)
    order = np.argsort(-area, kind="stable").tolist()
    nreg = _grow(fn, area, cen, nbrs, tol, cosang, label, None, order, 0)
    label = np.array(label, dtype=np.int64)
    ra = np.bincount(label[label >= 0], weights=area[label >= 0], minlength=nreg)
    cand = [int(r) for r in np.argsort(-ra) if ra[r] >= 0.5 * MINOR_AREA_SHARE * total]
    protected = np.zeros(max(nreg, 1), bool)
    protected[cand] = True
    planes = []
    for r in cand:
        idx = np.flatnonzero(label == r)
        nref = (fn[idx] * area[idx, None]).sum(0)
        n, d = _pca_plane(cen[idx], area[idx], nref)
        for _ in range(2):
            _regrow(fn, area, cen, nbrs, tol, cosang, label, r, n, d, protected)
            idx = np.flatnonzero(label == r)
            nref = (fn[idx] * area[idx, None]).sum(0)
            n, d = _pca_plane(cen[idx], area[idx], nref)
        planes.append([r, n, d])
    keep = []
    for r, n, d in planes:
        idx = np.flatnonzero(label == r)
        if area[idx].sum() < MINOR_AREA_SHARE * total:
            label[idx] = -1
            continue
        vi = np.unique(F[idx].ravel())
        dist = np.abs(V[vi] @ n - d)
        if np.percentile(dist, 95) > P95_DIST * S or _bow(V[vi], n) > BOW_MAX * S:
            label[idx] = -1
            continue
        keep.append((r, n, d, bool(area[idx].sum() < MIN_AREA_SHARE * total)))
    # compact labels
    face_plane = np.full(len(F), -1, np.int64)
    out, minor, sag = [], [], []
    for k, (r, n, d, mn) in enumerate(keep):
        face_plane[label == r] = k
        out.append((n, d))
        minor.append(mn)
        sag.append(0.0)
    # bowed flat panels: loose growth over the remaining faces (and over fragments of ordinary planes that
    # are too small to count as a panel); accepted only when a large region ends at sharp turns on most of its
    # boundary (a cylinder strip or dome continues gradually). Fragments inside an accepted panel are absorbed.
    plane_area = np.array([area[face_plane == k].sum() for k in range(len(out))])
    small = np.zeros(len(out) + 1, bool)
    small[:len(out)] = plane_area < PANEL_MIN_AREA * total
    pool = (face_plane < 0) | small[face_plane]
    if BOWED_PANELS and area[pool].sum() >= PANEL_MIN_AREA * total:
        lab2 = [-1 if f else 1 << 40 for f in pool.tolist()]
        order2 = [i for i in order if pool[i] and area[i] > 1e-12]
        n2 = _grow(fn, area, cen, nbrs, PANEL_DIST * S, np.cos(np.radians(PANEL_ANGLE_DEG)), lab2, None, order2, 0)
        lab2 = np.array(lab2, dtype=np.int64)
        ok2 = (lab2 >= 0) & (lab2 < n2)
        ra2 = np.bincount(lab2[ok2], weights=area[ok2], minlength=max(n2, 1))
        dead = set()
        panels = []
        for r in np.argsort(-ra2):
            if ra2[r] < PANEL_MIN_AREA * total:
                break
            idx = np.flatnonzero(lab2 == r)
            n, d = _pca_plane(cen[idx], area[idx], (fn[idx] * area[idx, None]).sum(0))
            vi = np.unique(F[idx].ravel())
            sg = float(np.percentile(np.abs(V[vi] @ n - d), 99))
            if sg > 1.25 * PANEL_DIST * S:
                continue
            if _boundary_sharpness(V, F, lab2 == r, fn, n, cen, S, 2.0 * BAND_R * S) >= PANEL_SHARP_FRAC:
                # ADR-041: the real panel is flat at its outer face (the listed size, the photo outline); the generated
                # bulge rose to it in the middle. Flattening to the least-squares plane narrowed Porto by 5 mm and its
                # front photo no longer matched; flatten to the outer face instead.
                d_out = float(np.percentile(V[vi] @ n, PANEL_OUTER_PCT))
                sg = float(np.percentile(np.abs(V[vi] @ n - d_out), 99))
                panels.append((idx, n, d_out, sg))
                for k in np.unique(face_plane[idx]):
                    if k >= 0 and (face_plane[idx] == k).sum() >= 0.5 * (face_plane == k).sum():
                        dead.add(int(k))
        if panels:
            fp2 = np.where(np.isin(face_plane, list(dead)), -1, face_plane)
            keep_k = [k for k in range(len(out)) if k not in dead]
            remap = np.full(len(out) + 1, -1)
            for new_k, k in enumerate(keep_k):
                remap[k] = new_k
            fp2 = np.where(fp2 >= 0, remap[np.maximum(fp2, 0)], -1)
            out = [out[k] for k in keep_k]
            minor = [minor[k] for k in keep_k]
            sag = [sag[k] for k in keep_k]
            face_plane = fp2
            for idx, n, d, sg in panels:
                face_plane[idx] = len(out)
                out.append((n, d)); minor.append(False); sag.append(sg)
    return out, face_plane, np.array(minor, bool), np.array(sag)


def _thickness_limited_R(planes, face_plane, V, F, S, minor):
    """Per-plane band radius R, limited to THICK_FRAC of the board thickness behind the plane."""
    K = len(planes)
    Rfull = BAND_R * S
    verts = [np.unique(F[face_plane == k].ravel()) for k in range(K)]
    frames = []
    for k in range(K):
        n = planes[k][0]
        a = np.array([1.0, 0, 0]) if abs(n[0]) < 0.9 else np.array([0, 1.0, 0])
        u = np.cross(n, a); u /= np.linalg.norm(u)
        w = np.cross(n, u)
        P = V[verts[k]]
        c = np.stack([P @ u, P @ w], 1)
        frames.append((u, w, c.min(0), c.max(0)))
    R = np.full(K, Rfull)
    thickness = np.full(K, np.inf)
    for k in range(K):
        n, d = planes[k]
        u, w, lo, hi = frames[k]
        for j in range(K):
            if j == k or minor[j] or planes[j][0] @ n >= -0.95:
                continue
            Q = V[verts[j]]
            t = float((Q @ n).mean() - d)
            if t >= -1e-9:
                continue
            c = np.stack([Q @ u, Q @ w], 1)
            qlo, qhi = c.min(0), c.max(0)
            if np.all(np.minimum(hi, qhi) - np.maximum(lo, qlo) > 0):
                thickness[k] = min(thickness[k], -t)
        if np.isfinite(thickness[k]):
            R[k] = min(Rfull, THICK_FRAC * thickness[k])
    return R, verts, thickness


def _weld(V, F, decimals):
    uniq, inv = np.unique(np.round(V, decimals), axis=0, return_inverse=True)
    inv = np.asarray(inv).reshape(-1)
    return uniq, inv[F]


def _vertex_faces(F, N):
    order = np.argsort(F.ravel(), kind="stable")
    starts = np.searchsorted(F.ravel()[order], np.arange(N + 1))
    return order // 3, starts


def _feasible_moves(V, Vt, F, fn, sweeps=20, phases=4):
    """Move V towards Vt without flipping any triangle (every move keeps all incident triangles oriented as in
    the input). Vertices blocked by free neighbours drag those neighbours along (Laplacian target).
    Returns (positions, number of vertices left unmoved)."""
    N = len(V)
    Vt = Vt.copy()
    movers = np.flatnonzero(np.linalg.norm(Vt - V, axis=1) > 1e-12)
    if movers.size == 0:
        return V.copy(), 0
    fof, starts = _vertex_faces(F, N)

    def flips_at(Y):
        cr = np.cross(Y[F[:, 1]] - Y[F[:, 0]], Y[F[:, 2]] - Y[F[:, 0]])
        return bool((((cr * fn).sum(1)) < -1e-9).any())

    # start from the furthest point of the straight path V -> Vt that is still free of fold-overs
    X = Vt.copy()
    if flips_at(Vt):
        lo, hi = 0.0, 1.0
        for _ in range(14):
            mid = 0.5 * (lo + hi)
            if flips_at(V + mid * (Vt - V)):
                hi = mid
            else:
                lo = mid
        X = V + lo * (Vt - V)

    def color(vs):
        col = {}
        for v in vs.tolist():
            used = set()
            for f in fof[starts[v]:starts[v + 1]].tolist():
                for u in F[f].tolist():
                    c = col.get(u)
                    if c is not None:
                        used.add(c)
            c = 0
            while c in used:
                c += 1
            col[v] = c
        cs = np.array([col[v] for v in vs.tolist()])
        return [vs[cs == c] for c in range(int(cs.max()) + 1)]

    def ok_moves(vs, cand):
        cnt = starts[vs + 1] - starts[vs]
        rep_v = np.repeat(np.arange(len(vs)), cnt)
        off = np.arange(cnt.sum()) - np.repeat(np.cumsum(cnt) - cnt, cnt)
        ff = fof[np.repeat(starts[vs], cnt) + off]
        P = X[F[ff]].copy()                                   # (m, 3, 3)
        mask = F[ff] == vs[rep_v][:, None]
        P[mask] = cand[rep_v]
        cr = np.cross(P[:, 1] - P[:, 0], P[:, 2] - P[:, 0])
        good = (cr * fn[ff]).sum(1) >= -1e-9
        badc = np.bincount(rep_v[~good], minlength=len(vs))
        return badc == 0

    base_movers = movers.copy()
    for phase in range(phases):
        classes = color(movers)
        for sw in range(sweeps):
            before = X[movers].copy()
            for cls in (classes if sw % 2 == 0 else classes[::-1]):
                rem = cls[np.linalg.norm(Vt[cls] - X[cls], axis=1) > 1e-12]
                for frac in (1.0, 0.7, 0.5, 0.35, 0.25, 0.12, 0.06):
                    if rem.size == 0:
                        break
                    cand = X[rem] + frac * (Vt[rem] - X[rem])
                    ok = ok_moves(rem, cand)
                    X[rem[ok]] = cand[ok]
                    rem = rem[~ok]
            if np.abs(X[movers] - before).max() < 1e-6:
                break
        left = base_movers[np.linalg.norm(Vt[base_movers] - X[base_movers], axis=1) > 1e-6]
        if left.size == 0 or phase == phases - 1:
            break
        # free neighbours of blocked vertices follow their surroundings
        nbv = np.unique(F[np.unique(fof[np.concatenate([np.arange(starts[v], starts[v + 1]) for v in left])])].ravel())
        helpers = np.setdiff1d(nbv, left)
        helpers = helpers[np.linalg.norm(Vt[helpers] - V[helpers], axis=1) < 1e-12]
        if helpers.size == 0:
            break
        for h in helpers.tolist():
            nb = np.unique(F[fof[starts[h]:starts[h + 1]]].ravel())
            nb = nb[nb != h]
            Vt[h] = 0.5 * X[h] + 0.5 * X[nb].mean(0)
        movers = np.unique(np.concatenate([left, helpers]))
    stuck = int((np.linalg.norm(X[base_movers] - V[base_movers], axis=1) < 1e-12).sum())
    return X, stuck


def _all_or_nothing(V, Vt, X, F, fn, tol=0.5, clear_r=0.0):
    """Every moved vertex ends within tol of its target or within tol of its input position. A vertex stopped
    part-way by the fold-free rule is put back to its input; if that folds a triangle, the moved vertices of that
    triangle are put back too (locally, repeated). Returns (positions, restored vertex count)."""
    X = X.copy()
    movers = np.linalg.norm(Vt - V, axis=1) > 1e-9
    de = np.linalg.norm(X - Vt, axis=1)
    dn = np.linalg.norm(X - V, axis=1)
    part = movers & (de > tol) & (dn > tol)
    restored = part.copy()
    if clear_r > 0 and part.any():
        # an isolated vertex left behind among squared neighbours makes a spike: clear the moved ones around it
        tree = cKDTree(V[movers])
        mi = np.flatnonzero(movers)
        for lst in tree.query_ball_point(V[part], clear_r):
            restored[mi[lst]] = True
    X[restored] = V[restored]
    for _ in range(40):
        P0, P1, P2 = X[F[:, 0]], X[F[:, 1]], X[F[:, 2]]
        bad = (((np.cross(P1 - P0, P2 - P0)) * fn).sum(1)) < -1e-9
        if not bad.any():
            break
        vs = np.unique(F[bad].ravel())
        vs = vs[np.linalg.norm(X[vs] - V[vs], axis=1) > 1e-12]
        if vs.size == 0:
            break
        X[vs] = V[vs]
        restored[vs] = True
    return X, int(restored.sum())


def _jagged_faces(Vin, Vout, F, fn_in, face_plane, planes, minor, sgn, hmin):
    """Roughness: faces of an accepted plane's region whose normal is more than 10 degrees off the plane normal.
    before: counted on the input over all region faces; after: over region faces whose input normal was within
    10 degrees (so the output must not make them rougher)."""
    cos10 = np.cos(np.radians(10.0))
    sel = (face_plane >= 0) & ~minor[np.maximum(face_plane, 0)]
    if not sel.any():
        return 0, 0
    nk = np.array([planes[k][0] for k in range(len(planes))])[face_plane[sel]]
    fin = fn_in[sel] * sgn
    ok_in = (fin * nk).sum(1) >= cos10
    cr = np.cross(Vout[F[sel, 1]] - Vout[F[sel, 0]], Vout[F[sel, 2]] - Vout[F[sel, 0]])
    an = np.linalg.norm(cr, axis=1)
    le = np.maximum.reduce([np.linalg.norm(Vout[F[sel, 1]] - Vout[F[sel, 0]], axis=1),
                            np.linalg.norm(Vout[F[sel, 2]] - Vout[F[sel, 1]], axis=1),
                            np.linalg.norm(Vout[F[sel, 0]] - Vout[F[sel, 2]], axis=1)])
    valid = an / np.maximum(le, 1e-300) > hmin
    fout = cr / np.maximum(an, 1e-300)[:, None] * sgn
    bad_out = valid & ok_in & ((fout * nk).sum(1) < cos10)
    return int((~ok_in).sum()), int(bad_out.sum())


def _target_points(V, cons, capv, default_cap, min_prio=0):
    """Least-norm point satisfying each vertex's constraint rows (priority >= min_prio). Returns {vertex: point}."""
    out = {}
    for v, lst in cons.items():
        lst = [t for t in lst if t[0] >= min_prio]
        if not lst:
            continue
        lst.sort(key=lambda t: (t[0], t[1]))
        basis, rows, rd = [], [], []
        for _, _, nn, dd in lst:
            r = nn.copy()
            for e in basis:
                r = r - e * (e @ nn)
            ln = np.linalg.norm(r)
            if ln > 0.5:
                basis.append(r / ln)
                rows.append(nn)
                rd.append(dd)
                if len(rows) == 3:
                    break
        cap = capv.get(v, default_cap)
        m_min = 2 if (len(rows) >= 2 and any(t[0] >= 1 for t in lst)) else 1
        for m in range(len(rows), m_min - 1, -1):
            Nm = np.array(rows[:m])
            dv = np.array(rd[:m])
            x = V[v] + Nm.T @ np.linalg.solve(Nm @ Nm.T, dv - Nm @ V[v])
            if np.linalg.norm(x - V[v]) <= cap:
                out[v] = x
                break
    return out


def _detail_offsets(V, vs, n, d, radius):
    """Target normal displacement of plane vertices vs: minus the local mean (within radius, over the same
    vertices) of their signed distance to the plane, so detail narrower than radius keeps its depth."""
    dist = V[vs] @ n - d
    tree = cKDTree(V[vs])
    pr = tree.query_pairs(radius, output_type="ndarray")
    sm = dist.copy()
    cnt = np.ones(len(vs))
    if len(pr):
        np.add.at(sm, pr[:, 0], dist[pr[:, 1]])
        np.add.at(sm, pr[:, 1], dist[pr[:, 0]])
        np.add.at(cnt, pr[:, 0], 1.0)
        np.add.at(cnt, pr[:, 1], 1.0)
    return -(sm / cnt)


def _mesh_edges(F):
    return np.unique(np.sort(F[:, [0, 1, 1, 2, 2, 0]].reshape(-1, 2), axis=1), axis=0)


def _smooth_displacement(V, e, plane_v, plane_n, plane_r, edge_v, edge_d, wedge_scale, ew_scale):
    """Displacement D (N x 3) minimising
         W_PLANE sum (n.D - r)^2 + W_EDGE sum |D - t|^2 + W_SMOOTH sum_edges w |D_i - D_j|^2 + anchor |D|^2,
    e: unique mesh edges, ew_scale: per-edge smoothness multipliers. Unknowns are ordered [Dx; Dy; Dz]; the plane
    term couples the axes, so the system is solved by conjugate gradients preconditioned with the axis-decoupled
    operator (three sparse LU factorisations)."""
    N = len(V)
    ne = len(e)
    A = sparse.coo_matrix((np.concatenate([np.ones(ne), -np.ones(ne)]),
                           (np.concatenate([np.arange(ne), np.arange(ne)]), np.concatenate([e[:, 0], e[:, 1]]))), shape=(ne, N)).tocsr()
    L = (A.T @ sparse.diags(W_SMOOTH * ew_scale) @ A).tocsr()
    base_diag = np.full(N, W_ANCHOR * W_SMOOTH + 1e-9)
    if len(edge_v):
        np.add.at(base_diag, edge_v, W_EDGE * wedge_scale)
    # coupling blocks C[c1][c2] = diag(W_PLANE n_c1 n_c2) on plane vertices
    C = [[None] * 3 for _ in range(3)]
    for c1 in range(3):
        for c2 in range(3):
            dg = np.zeros(N)
            if len(plane_v):
                np.add.at(dg, plane_v, W_PLANE * plane_n[:, c1] * plane_n[:, c2])
            C[c1][c2] = dg
    blocks = [[(L + sparse.diags(base_diag + (C[c][c] if True else 0))) if c1 == c2 else sparse.diags(C[c1][c2])
               for c2 in range(3)] for c1 in range(3) for c in [c1]]
    K = sparse.bmat(blocks, format="csr")
    b = np.zeros(3 * N)
    if len(plane_v):
        for c in range(3):
            np.add.at(b[c * N:(c + 1) * N], plane_v, W_PLANE * plane_r * plane_n[:, c])
    if len(edge_v):
        for c in range(3):
            np.add.at(b[c * N:(c + 1) * N], edge_v, W_EDGE * wedge_scale * edge_d[:, c])
    lus = [splu((L + sparse.diags(base_diag + C[c][c])).tocsc()) for c in range(3)]

    def prec(x):
        return np.concatenate([lus[c].solve(x[c * N:(c + 1) * N]) for c in range(3)])

    M = LinearOperator((3 * N, 3 * N), matvec=prec)
    x, info = cg(K, b, M=M, rtol=1e-7, atol=0.0, maxiter=300)
    return x.reshape(3, N).T.copy()


def _open_edges(V, F, decimals=4):
    """Edges used by exactly one triangle after welding at round(v, decimals)."""
    _, inv = np.unique(np.round(V, decimals), axis=0, return_inverse=True)
    G = np.asarray(inv).reshape(-1)[F]
    G = G[(G[:, 0] != G[:, 1]) & (G[:, 1] != G[:, 2]) & (G[:, 2] != G[:, 0])]
    if len(G) == 0:
        return 0
    e = np.sort(G[:, [0, 1, 1, 2, 2, 0]].reshape(-1, 2), axis=1)
    _, cnt = np.unique(e[:, 0] * (e.max() + 1) + e[:, 1], return_counts=True)
    return int((cnt == 1).sum())


def _cross(a, b):
    """np.cross for (..., 3) arrays without its per-call overhead."""
    out = np.empty(np.broadcast(a, b).shape)
    out[..., 0] = a[..., 1] * b[..., 2] - a[..., 2] * b[..., 1]
    out[..., 1] = a[..., 2] * b[..., 0] - a[..., 0] * b[..., 2]
    out[..., 2] = a[..., 0] * b[..., 1] - a[..., 1] * b[..., 0]
    return out


def _remove_slivers(V, F, hmin, fn):
    """Collapse collinear slivers: the middle vertex c of a sliver a-b-c (c near the long edge a-b) is merged
    into its nearer end. Both triangles at the collapsed edge vanish and their neighbours are glued, so no
    crack opens. Returns (faces, removed count, flipped count versus the original normals fn)."""
    fid = np.arange(len(F))
    n0 = len(F)
    blocked = set()
    refused = {}
    for _ in range(60):
        ok = (F[:, 0] != F[:, 1]) & (F[:, 1] != F[:, 2]) & (F[:, 2] != F[:, 0])
        F, fid = F[ok], fid[ok]
        P0, P1, P2 = V[F[:, 0]], V[F[:, 1]], V[F[:, 2]]
        L = np.stack([np.linalg.norm(P1 - P0, axis=1), np.linalg.norm(P2 - P1, axis=1), np.linalg.norm(P0 - P2, axis=1)], 1)
        h = np.linalg.norm(_cross(P1 - P0, P2 - P0), axis=1) / np.maximum(L.max(1), 1e-300)
        sl = np.flatnonzero(h <= hmin)
        if sl.size == 0:
            break
        kk = L[sl].argmax(1)
        ra = np.arange(sl.size)
        A = F[sl, kk]
        B = F[sl, (kk + 1) % 3]
        C = F[sl, (kk + 2) % 3]
        toA = np.linalg.norm(V[C] - V[A], axis=1) <= np.linalg.norm(V[C] - V[B], axis=1)
        T = np.where(toA, A, B)
        remap = np.arange(len(V))
        touched = set()
        order = np.argsort(F.ravel(), kind="stable")
        starts = np.searchsorted(F.ravel()[order], np.arange(len(V) + 1))
        for c, a_, b_, ta in zip(C.tolist(), A.tolist(), B.tolist(), toA.tolist()):
            if c in touched or c in blocked:
                continue
            tried = 0
            for t in ((a_, b_) if ta else (b_, a_)):
                if t in touched:
                    continue
                tried += 1
                fs = order[starts[c]:starts[c + 1]] // 3          # triangles at c; those with t vanish
                fs = fs[~(F[fs] == t).any(1)]
                if len(fs):
                    P = V[F[fs]].copy()
                    P[F[fs] == c] = V[t]
                    crs = _cross(P[:, 1] - P[:, 0], P[:, 2] - P[:, 0])
                    if ((crs * fn[fid[fs]]).sum(1) < -1e-9).any():
                        refused[c] = refused.get(c, 0) + 1
                        if refused[c] >= 2:
                            blocked.add(c)
                        continue
                remap[c] = t
                touched.add(c)
                touched.add(t)
                break
        if len(touched) == 0:
            break
        for _chk in range(4):                              # simultaneous collapses must not fold anything either
            F2 = remap[F]
            live = (F2[:, 0] != F2[:, 1]) & (F2[:, 1] != F2[:, 2]) & (F2[:, 2] != F2[:, 0])
            Q0, Q1, Q2 = V[F2[:, 0]], V[F2[:, 1]], V[F2[:, 2]]
            cq = _cross(Q1 - Q0, Q2 - Q0)
            aq = np.linalg.norm(cq, axis=1)
            lq = np.maximum.reduce([np.linalg.norm(Q1 - Q0, axis=1), np.linalg.norm(Q2 - Q1, axis=1), np.linalg.norm(Q0 - Q2, axis=1)])
            badq = live & (aq / np.maximum(lq, 1e-300) > hmin) & ((cq * fn[fid]).sum(1) < 0)
            if not badq.any():
                break
            vs = np.unique(F[badq].ravel())
            vs = vs[remap[vs] != vs]
            if vs.size == 0:
                break
            remap[vs] = vs
            blocked.update(vs.tolist())
        F = remap[F]
    # leftovers that could not be collapsed without folding: split the neighbour across the long edge at c
    for _ in range(4):
        ok = (F[:, 0] != F[:, 1]) & (F[:, 1] != F[:, 2]) & (F[:, 2] != F[:, 0])
        F, fid = F[ok], fid[ok]
        P0, P1, P2 = V[F[:, 0]], V[F[:, 1]], V[F[:, 2]]
        L = np.stack([np.linalg.norm(P1 - P0, axis=1), np.linalg.norm(P2 - P1, axis=1), np.linalg.norm(P0 - P2, axis=1)], 1)
        h = np.linalg.norm(_cross(P1 - P0, P2 - P0), axis=1) / np.maximum(L.max(1), 1e-300)
        sl = np.flatnonzero(h <= hmin)
        if sl.size == 0:
            break
        order = np.argsort(F.ravel(), kind="stable")
        starts = np.searchsorted(F.ravel()[order], np.arange(len(V) + 1))
        dead, new_f, new_id = set(), [], []
        for i in sl.tolist():
            if i in dead:
                continue
            k = int(L[i].argmax())
            a, b, c = int(F[i, k]), int(F[i, (k + 1) % 3]), int(F[i, (k + 2) % 3])
            ga = set((order[starts[a]:starts[a + 1]] // 3).tolist())
            gb = set((order[starts[b]:starts[b + 1]] // 3).tolist())
            nb = [g for g in (ga & gb) if g != i and g not in dead]
            if len(nb) != 1 or c in F[nb[0]].tolist():
                continue                                   # cannot be removed without a crack: keep it
            g = nb[0]
            gf = F[g].tolist()
            j = [t for t in range(3) if gf[t] == a and gf[(t + 1) % 3] == b]
            if j:
                d = gf[(j[0] + 2) % 3]
                nw = [(a, c, d), (c, b, d)]
            else:
                j = [t for t in range(3) if gf[t] == b and gf[(t + 1) % 3] == a]
                if not j:
                    continue
                d = gf[(j[0] + 2) % 3]
                nw = [(b, c, d), (c, a, d)]
            fine = True
            for nf in nw:
                q = _cross(V[nf[1]] - V[nf[0]], V[nf[2]] - V[nf[0]])
                if q @ fn[fid[g]] < 0:
                    fine = False
            if not fine:
                continue
            dead.add(i)
            dead.add(g)
            new_f += nw
            new_id += [int(fid[g])] * 2
        keepm = np.ones(len(F), bool)
        keepm[list(dead)] = False
        if new_f:
            F = np.concatenate([F[keepm], np.array(new_f, dtype=np.int64)])
            fid = np.concatenate([fid[keepm], np.array(new_id, dtype=np.int64)])
        else:
            F, fid = F[keepm], fid[keepm]
    ok = (F[:, 0] != F[:, 1]) & (F[:, 1] != F[:, 2]) & (F[:, 2] != F[:, 0])
    F, fid = F[ok], fid[ok]
    P0, P1, P2 = V[F[:, 0]], V[F[:, 1]], V[F[:, 2]]
    cr = _cross(P1 - P0, P2 - P0)
    an = np.linalg.norm(cr, axis=1)
    le = np.maximum.reduce([np.linalg.norm(P1 - P0, axis=1), np.linalg.norm(P2 - P1, axis=1), np.linalg.norm(P0 - P2, axis=1)])
    good = an / np.maximum(le, 1e-300) > hmin
    badf = good & ((cr / np.maximum(an, 1e-300)[:, None] * fn[fid]).sum(1) < 0)
    flips = int(badf.sum())
    return F, n0 - len(F), flips


def square_up(vertices, faces):
    V0 = np.asarray(vertices, dtype=np.float64).reshape(-1, 3)
    F0 = np.asarray(faces, dtype=np.int64).reshape(-1, 3)
    V, F = _weld(V0, F0, 6)
    open_before = _open_edges(V0, F0)
    V, F = _clean(V, F)
    cr, area, fn, cen = _geometry(V, F)
    N, M = len(V), len(F)
    S = float(np.ptp(V, axis=0).max())
    total = float(area.sum())
    report = {"planes": [], "movedVertices": 0, "maxMoveMm": 0.0, "p95MoveMm": 0.0,
              "removedTriangles": 0, "bandVertices": 0, "flippedTriangles": 0, "planeCount": 0,
              "revertedVertices": 0, "openEdgesBefore": open_before, "openEdgesAfter": open_before}
    if M == 0 or S <= 0:
        return V, F, report

    # logical orientation: make "outward" the side face normals point to
    vol = float(np.einsum("ij,ij->i", V[F[:, 0]], np.cross(V[F[:, 1]], V[F[:, 2]])).sum() / 6.0)
    sgn = 1.0 if vol >= 0 else -1.0
    fn_l = fn * sgn

    planes, face_plane, minor, sag = _detect_planes(V, F, fn_l, area, cen, S)
    K = len(planes)
    report["planeCount"] = int((~minor).sum())
    report["planes"] = [{"normal": [float(x) for x in n], "offset": float(d),
                         "areaShare": float(area[face_plane == k].sum() / total)}
                        for k, (n, d) in enumerate(planes) if not minor[k]]

    # vertex normals / incidence
    vn = np.zeros((N, 3))
    for c in range(3):
        np.add.at(vn, F[:, c], cr * 1.0)
    vn = vn * sgn
    vn /= np.maximum(np.linalg.norm(vn, axis=1), 1e-300)[:, None]
    deg = np.bincount(F.ravel(), minlength=N)
    cons = {}          # vertex -> list of (priority, dist, n, d)
    capv = {}          # vertex -> displacement cap
    band_all = set()

    def add(v, pr, dist, n, d):
        cons.setdefault(int(v), []).append((pr, float(dist), n, float(d)))

    if K:
        fi = np.flatnonzero(face_plane >= 0)
        A = sparse.csr_matrix((np.ones(3 * len(fi)), (F[fi].ravel(), np.repeat(face_plane[fi], 3))),
                              shape=(N, K))
        Amax = np.asarray(A.max(axis=1).todense()).ravel()
        Aarg = np.asarray(A.argmax(axis=1)).ravel()
        interior = np.where((Amax == deg) & (deg > 0), Aarg, -1)
        Acsc = A.tocsc()
        R, pverts, thickness = _thickness_limited_R(planes, face_plane, V, F, S, minor)
        R = R + sag                                   # bowed panels: the rim sits up to a sag off the plane
        wall_cache = {}
        wall_src = {}
        share = np.array([area[face_plane == k].sum() / total for k in range(K)])
        narrow_skipped = 0
        island_skipped = 0
        wall_skipped = 0

        # a) vertices of a plane's faces: project onto the plane
        for k in range(K):
            if minor[k]:
                continue
            n, d = planes[k]
            vk = Acsc.indices[Acsc.indptr[k]:Acsc.indptr[k + 1]]
            dist = np.abs(V[vk] @ n - d)
            lim = max(VERTEX_PLANE_DIST * S, 1.3 * sag[k])
            for v, dd in zip(vk[dist <= lim].tolist(), dist[dist <= lim].tolist()):
                add(v, 0, dd, n, d)
                if sag[k] > 0:
                    capv[v] = max(capv.get(v, 0.0), max(MAX_MOVE_R * BAND_R * S, 0.6 * sag[k]))

        cosdev = np.cos(np.radians(BAND_DEG))
        ee = np.concatenate([F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]])
        ee = np.concatenate([ee, ee[:, ::-1]])
        Fflat = F.ravel()
        # flat vertices: belong to a plane or have incident faces coherent with the vertex normal
        fc = np.full(N, 1.0)
        for c in range(3):
            np.minimum.at(fc, F[:, c], np.einsum('ij,ij->i', fn_l, vn[F[:, c]]))
        vflat = (fc >= np.cos(np.radians(6.0))) | (Amax > 0)
        vplane = interior >= 0
        interior_major = np.where((interior >= 0) & ~minor[np.maximum(interior, 0)], interior, -1)

        # b) fillet band candidates of every major plane
        bands = {}
        for k in range(K):
            if minor[k]:
                continue
            n, d = planes[k]
            Rk = R[k]
            dist = V @ n - d
            adist = np.abs(dist)
            cand = np.flatnonzero((adist < Rk) & (vn @ n <= cosdev) & (interior_major < 0))
            if cand.size == 0:
                continue
            tree = cKDTree(V[pverts[k]])
            dd, _ = tree.query(V[cand])
            cand = cand[dd <= 2.0 * Rk]
            if cand.size == 0:
                continue
            if cand.size:
                # close the gap between the plane and the band: nearly flat vertices that touch the band
                eligible = (adist < Rk) & (interior_major < 0) & ((A[:, k].toarray().ravel() > 0) | (vn @ n <= np.cos(np.radians(GROW_MIN_DEV_DEG))))
                eligible[cand] = False
                inband = np.zeros(N, bool)
                inband[cand] = True
                for _ in range(BAND_GROW_RINGS):
                    m = inband[ee[:, 0]] & ~inband[ee[:, 1]] & eligible[ee[:, 1]] &                         (adist[ee[:, 1]] <= adist[ee[:, 0]] + BAND_GROW_SLACK * S)      # towards the plane only
                    if not m.any():
                        break
                    inband[ee[m, 1]] = True
                # a fillet ends at a wall; a band component whose outside neighbours are all plane-like is an island
                # standing proud of the plane (a finger pull, a lip): it is not a fillet, leave it alone
                both_in = inband[ee[:, 0]] & inband[ee[:, 1]]
                G = sparse.coo_matrix((np.ones(int(both_in.sum())), (ee[both_in, 0], ee[both_in, 1])), shape=(N, N))
                _, comp = connected_components(G, directed=False)
                out_nb = inband[ee[:, 0]] & ~inband[ee[:, 1]]
                wall_nb = out_nb & (np.abs(vn[ee[:, 1]] @ n) < ISLAND_WALL_DOT)
                has_wall = np.zeros(comp.max() + 1, bool)
                has_wall[comp[ee[wall_nb, 0]]] = True
                keep_v = inband & has_wall[comp]
                island_skipped += int(inband.sum() - keep_v.sum())
                cand = np.flatnonzero(keep_v)
                if cand.size == 0:
                    continue
                bands[k] = (cand, adist)
                band_all.update(cand.tolist())
        isband_any = np.zeros(N, bool)
        if band_all:
            isband_any[list(band_all)] = True

        # c) wall surfaces and constraints
        for k, (cand, adist) in bands.items():
            n, d = planes[k]
            Rk = R[k]
            dist_all = np.abs(V @ n - d)
            wc = np.flatnonzero((np.abs(vn @ n) < WALL_N) & (dist_all >= WALL_RMIN * Rk) & (dist_all <= WALL_RMAX * Rk))
            tiers, tier_plane = [], []       # preference: plane interior, flat, any (never band vertices first)
            for pool in (wc[~isband_any[wc]], wc):
                for ti, mask in enumerate((vplane[pool], vflat[pool], np.ones(len(pool), bool))):
                    sel = pool[mask]
                    if sel.size:
                        tiers.append(sel)
                        tier_plane.append(ti == 0)
            if not tiers:
                continue
            ttrees = [cKDTree(V[t]) for t in tiers]

            alltree, allidx = ttrees[-1], tiers[-1]

            def local_plane(w):
                # tangent plane of the wall vertex, smoothed over its flat neighbours
                nT, dT = vn[w], float(vn[w] @ V[w])
                near = alltree.query_ball_point(V[w], 1.5 * Rk)
                if len(near) >= 6:
                    ids = allidx[np.array(near)]
                    ids = ids[vn[ids] @ vn[w] > 0.96]
                    if len(ids) >= 6:
                        c = V[ids].mean(0)
                        _, _, vt = np.linalg.svd(V[ids] - c, full_matrices=False)
                        nn = vt[-1] if vt[-1] @ vn[w] > 0 else -vt[-1]
                        if nn @ vn[w] > 0.96:
                            nT, dT = nn, float(nn @ c)
                return nT, dT

            def wall_plane(w):
                key = (k, w)
                T = wall_cache.get(key)
                if T is None:
                    col = A.getrow(w)
                    best = None
                    for q, cnt in zip(col.indices.tolist(), col.data.tolist()):
                        if abs(planes[q][0] @ n) < 0.5 and abs(V[w] @ planes[q][0] - planes[q][1]) <= max(WALL_PLANE_TOL * S, 1.3 * sag[q]) \
                                and (best is None or cnt > best[0]):
                            best = (cnt, q)
                    if best is not None:
                        nT, dT = planes[best[1]]
                        wall_src[key] = best[1]
                    else:
                        nT, dT = local_plane(w)
                        wall_src[key] = -1
                    T = (nT, dT)
                    wall_cache[key] = T
                return T

            chosen = []
            pending = []                     # band vertices whose own wall is not trusted (see EDGE_WALL_SHARE)
            for b in cand.tolist():
                best = None
                for ti, (t, tt) in enumerate(zip(tiers, ttrees)):
                    dd, ii = tt.query(V[b])
                    # a better tier wins unless it is much further away than the best so far
                    if best is None:
                        best = (dd, int(t[ii]), ti)
                    elif dd + TIER_MARGIN * Rk < best[0]:
                        best = (dd, int(t[ii]), ti)
                if best is None or best[0] > WALL_REACH * Rk:
                    continue
                w = best[1]
                T = wall_plane(w)
                # ADR-041: a narrow feature (a drawer gap, a finger pull) has a second wall facing the first within a
                # couple of band widths; snapping it to plane/wall lines broke SALA's pulls into ragged lines. Leave it.
                near = alltree.query_ball_point(V[b], NARROW_REACH * Rk)
                if near and np.any(vn[allidx[np.array(near)]] @ T[0] < -NARROW_DOT):
                    narrow_skipped += 1
                    continue
                if SOLVER == 'smooth':
                    q = wall_src[(k, w)]
                    ok_wall = q >= 0 and share[q] >= EDGE_WALL_SHARE
                    if not ok_wall:                      # a curved wall must continue away from the plane beside the vertex
                        nr = alltree.query_ball_point(V[b], 2.5 * Rk)
                        ok_wall = len(nr) > 0 and int((dist_all[allidx[np.array(nr)]] >= EDGE_CURVED_REACH * Rk).sum()) >= 3
                    if not ok_wall:
                        pending.append((b, T))
                        continue
                chosen.append((b, T))
            if pending:
                # a band stays consistent: untrusted vertices next to trusted ones follow their wall, the rest are left free
                if chosen:
                    ctree = cKDTree(V[[c[0] for c in chosen]])
                    dd_, ii_ = ctree.query(V[[c[0] for c in pending]])
                    for (b, T), dd1, ii1 in zip(pending, dd_.tolist(), ii_.tolist()):
                        T1 = chosen[ii1][1]
                        if dd1 <= 2.0 * Rk and T1[0] @ T[0] > 0.7:
                            chosen.append((b, T1))
                        else:
                            wall_skipped += 1
                else:
                    wall_skipped += len(pending)
            # smooth the wall plane over neighbouring band vertices: noisy tangent planes make the sharp edge wobble
            if chosen:
                Bs = np.array([c[0] for c in chosen])
                Ns = np.array([c[1][0] for c in chosen])
                Qs = np.array([V[c[0]] - (V[c[0]] @ c[1][0] - c[1][1]) * c[1][0] for c in chosen])
                btree = cKDTree(V[Bs])
                sm = []
                for i, (b, T) in enumerate(chosen):
                    nb = np.array(btree.query_ball_point(V[b], WALL_SMOOTH_R * Rk), dtype=np.int64)
                    nb = nb[Ns[nb] @ Ns[i] > 0.9]
                    if len(nb) >= 3:
                        nbar = Ns[nb].mean(0)
                        nbar /= np.linalg.norm(nbar)
                        sm.append((nbar, float(nbar @ Qs[nb].mean(0))))
                    else:
                        sm.append(T)
                chosen = [(c[0], t) for c, t in zip(chosen, sm)]
            for b, T in chosen:
                add(b, 1, adist[b], n, d)
                add(b, 2, abs(V[b] @ T[0] - T[1]), T[0], T[1])
                capv[b] = max(capv.get(b, 0.0), MAX_MOVE_R * Rk)
                # corner: a second wall (independent of P and T) that the vertex is also close to
                e1 = n
                e2 = T[0] - e1 * (e1 @ T[0])
                ln = np.linalg.norm(e2)
                if ln < 0.3:
                    continue
                e2 /= ln
                for t, tt, isp in zip(tiers, ttrees, tier_plane):
                    if not isp:
                        continue
                    near = np.array(tt.query_ball_point(V[b], 3.0 * Rk), dtype=np.int64)
                    if near.size == 0:
                        continue
                    cw = t[near]
                    nw = vn[cw]
                    res = nw - np.outer(nw @ e1, e1) - np.outer(nw @ e2, e2)
                    ok = np.linalg.norm(res, axis=1) > 0.5
                    if not ok.any():
                        continue
                    cw = cw[ok]
                    dd2 = np.linalg.norm(V[cw] - V[b], axis=1)
                    found = False
                    for w2 in cw[np.argsort(dd2)][:3].tolist():
                        T2 = wall_plane(w2)
                        dist2 = abs(V[b] @ T2[0] - T2[1])
                        if dist2 < Rk:
                            add(b, 2, dist2 + 1e-3, T2[0], T2[1])
                            found = True
                            break
                    if found:
                        break

    default_cap = MAX_MOVE_R * BAND_R * S
    hmin = SLIVER_H * S
    report["solver"] = SOLVER
    report["revertedVertices"] = 0
    report["restoredVertices"] = 0
    report["partialVertices"] = 0
    if SOLVER == 'smooth':
        Vn = V.copy()
        if K:
            tg = _target_points(V, cons, capv, default_cap, min_prio=1)
            ev = np.array(sorted(tg.keys()), dtype=np.int64)
            ed = np.array([tg[v] - V[v] for v in ev.tolist()]).reshape(-1, 3)
            is_edge = np.zeros(N, bool)
            is_edge[ev] = True
            pv, pn, pr_ = [], [], []
            for k in range(K):                       # plane term: vertices of the plane's faces, detail-preserving offsets
                if minor[k]:
                    continue
                n, d = planes[k]
                vs = Acsc.indices[Acsc.indptr[k]:Acsc.indptr[k + 1]]
                vs = vs[~is_edge[vs]]
                if vs.size:
                    vs = vs[np.abs(V[vs] @ n - d) <= max(VERTEX_PLANE_DIST * S, 1.3 * sag[k])]
                if vs.size == 0:
                    continue
                pv.append(vs)
                pn.append(np.tile(n, (len(vs), 1)))
                pr_.append(_detail_offsets(V, vs, n, d, DETAIL_KEEP_MM))
            pv = np.concatenate(pv) if pv else np.zeros(0, np.int64)
            pn = np.concatenate(pn) if pn else np.zeros((0, 3))
            pr_ = np.concatenate(pr_) if pr_ else np.zeros(0)
            report["planeVertices"] = int(len(pv))
            report["edgeTargets"] = int(len(ev))
            eu = _mesh_edges(F)
            ew = np.ones(len(eu))
            wscale = np.ones(len(ev))
            for rnd in range(SOLVE_ROUNDS):
                D = _smooth_displacement(V, eu, pv, pn, pr_, ev, ed, wscale, ew)
                res = np.linalg.norm(D[ev] - ed, axis=1) if len(ev) else np.zeros(0)
                if len(ev) and (res > 0.5).any() and rnd < SOLVE_ROUNDS - 1:
                    wscale = np.where(res > 0.5, wscale * 4.0, wscale)
                    continue
                break
            Vn = V + D

            def flipped(X):
                _, an, fnn, _ = _geometry(X, F)
                le = np.maximum.reduce([np.linalg.norm(X[F[:, 0]] - X[F[:, 1]], axis=1),
                                        np.linalg.norm(X[F[:, 1]] - X[F[:, 2]], axis=1),
                                        np.linalg.norm(X[F[:, 2]] - X[F[:, 0]], axis=1)])
                return (an / np.maximum(le, 1e-300) > hmin) & ((fnn * fn).sum(1) < 0)

            bad = flipped(Vn)
            report["flipsBeforeStiffening"] = int(bad.sum())
            adj = sparse.coo_matrix((np.ones(len(eu)), (eu[:, 0], eu[:, 1])), shape=(N, N)).tocsr()
            adj = adj + adj.T
            for _ in range(3):                       # stiffen the smoothness around fold-overs and solve again
                if not bad.any():
                    break
                ring = np.zeros(N, bool)
                ring[F[bad].ravel()] = True
                for _r in range(2):
                    ring = (adj @ ring.astype(float) > 0) | ring
                ew = np.where(ring[eu[:, 0]] | ring[eu[:, 1]], ew * 10.0, ew)
                D = _smooth_displacement(V, eu, pv, pn, pr_, ev, ed, wscale, ew)
                Vn = V + D
                bad = flipped(Vn)
            if bad.any():                            # what is left moves only as far as it can without folding
                Vn, left = _feasible_moves(V, Vn, F, fn)
                report["revertedVertices"] = left
    else:
        Vn = V.copy()
        tg = _target_points(V, cons, capv, default_cap)
        for v, x in tg.items():
            Vn[v] = x
        Vt = Vn
        Vn, reverted = _feasible_moves(V, Vt, F, fn)
        report["revertedVertices"] = reverted
        Vn, restored = _all_or_nothing(V, Vt, Vn, F, fn, clear_r=RESTORE_RADIUS * BAND_R * S)
        movers_ = np.linalg.norm(Vt - V, axis=1) > 1e-9
        report["restoredVertices"] = restored
        report["partialVertices"] = int((movers_ & (np.linalg.norm(Vn - Vt, axis=1) > 0.5) & (np.linalg.norm(Vn - V, axis=1) > 0.5)).sum())
    if _DEBUG is not None:
        _DEBUG.update(V=V, F=F, Vn=Vn, fn=fn, face_plane=face_plane, planes=planes, minor=minor, cons=cons, sgn=sgn)
    jb, ja = _jagged_faces(V, Vn, F, fn, face_plane, planes, minor, sgn, hmin) if K else (0, 0)
    report["jaggedFacesBefore"], report["jaggedFacesAfter"] = jb, ja

    disp = np.linalg.norm(Vn - V, axis=1)
    moved = disp > 1e-9
    if moved.any():
        report["movedVertices"] = int(moved.sum())
        report["maxMoveMm"] = float(disp.max())
        report["p95MoveMm"] = float(np.percentile(disp[moved], 95))
    report["bandVertices"] = len(band_all)
    report["narrowSkipped"] = int(locals().get("narrow_skipped", 0))
    report["islandSkipped"] = int(locals().get("island_skipped", 0))
    report["wallSkipped"] = int(locals().get("wall_skipped", 0))

    # merge coincident vertices, then remove slivers without opening cracks
    uniq, inv = np.unique(np.round(Vn, 4), axis=0, return_inverse=True)
    inv = np.asarray(inv).reshape(-1)
    Vm = np.zeros_like(uniq)
    Vm[inv] = Vn
    Fm, nrem, nflip = _remove_slivers(Vm, inv[F], hmin, fn)
    report["removedTriangles"] = int(nrem)
    report["flippedTriangles"] = int(nflip)
    Vo, Fo = _clean(Vm, Fm)
    report["openEdgesAfter"] = _open_edges(Vo, Fo)
    return Vo.astype(np.float64), Fo.astype(np.int64), report
