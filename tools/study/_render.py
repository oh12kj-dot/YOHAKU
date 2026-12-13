"""Shared study rendering helpers: the barycentric software rasterizer and mesh.json
loading that surface-detail-render and photo-match each carried privately
(photo-match previously loaded surface-detail-render by file path just to reuse raster)."""
import json
from pathlib import Path

import numpy as np
from numba import njit


@njit
def raster(p, f, uv, size):
    face = np.full((size, size), -1, np.int64)
    bary = np.zeros((size, size, 3))
    depth = np.full((size, size), -1e20)
    for i in range(len(f)):
        a, b, c = p[f[i, 0]], p[f[i, 1]], p[f[i, 2]]
        den = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1])
        if abs(den) < 1e-8:
            continue
        for y in range(max(0, int(min(a[1], b[1], c[1]))), min(size - 1, int(max(a[1], b[1], c[1])) + 1) + 1):
            for x in range(max(0, int(min(a[0], b[0], c[0]))), min(size - 1, int(max(a[0], b[0], c[0])) + 1) + 1):
                wa = ((b[1] - c[1]) * (x - c[0]) + (c[0] - b[0]) * (y - c[1])) / den
                wb = ((c[1] - a[1]) * (x - c[0]) + (a[0] - c[0]) * (y - c[1])) / den
                wc = 1 - wa - wb
                if wa < 0 or wb < 0 or wc < 0:
                    continue
                z = wa * a[2] + wb * b[2] + wc * c[2]
                if z <= depth[y, x]:
                    continue
                depth[y, x] = z
                face[y, x] = i
                bary[y, x, 0] = wa
                bary[y, x, 1] = wb
                bary[y, x, 2] = wc
    return face, bary


def load_mesh(folder):
    """Reads <folder>/mesh.json into (vertices Nx3 float, triangles Nx3 int64, uvs Nx2 float)."""
    folder = Path(folder)
    m = json.loads((folder / 'mesh.json').read_text(encoding='utf-8'))
    return (np.array(m['vertices'], float).reshape(-1, 3),
            np.array(m['triangles'], np.int64).reshape(-1, 3),
            np.array(m['uvs'], float).reshape(-1, 2))
