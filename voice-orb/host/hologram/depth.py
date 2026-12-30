"""How far each point of the pictures moves to the side when the head turns by one step."""
import numpy as np, baby
from scipy.ndimage import distance_transform_edt, gaussian_filter
FW, FH, GRID = 192, 244, 4


def moves(sides):
    p = baby.head()
    f = [q for q, m in zip(baby.F, baby.MAT) if m in ('M_Face', 'M_BackHead')]
    t = np.array([[q[0], q[i], q[i + 1]] for q in f for i in range(1, len(q) - 1)])
    u, v = [a.ravel() for a in np.meshgrid(np.linspace(0, 1, 7), np.linspace(0, 1, 7))]; ok = u + v <= 1; u, v = u[ok], v[ok]
    pts = np.concatenate([p[t[:, 0]] * (1 - a - b) + p[t[:, 1]] * a + p[t[:, 2]] * b for a, b in zip(u, v)])
    lens = 143 / 36 * FH                        # as in render.py

    def seen(deg):
        a = np.radians(deg); x, z = pts[:, 0] * np.cos(a) + pts[:, 2] * np.sin(a), pts[:, 2] * np.cos(a) - pts[:, 0] * np.sin(a)
        return FW / 2 + lens * x / (108 - z), FH / 2 - lens * (pts[:, 1] - 3.4) / (108 - z) - .039 * FH, z
    out = []
    for s in sides:
        x, y, z = seen(5 * s)
        d = (seen(5 * s + 5)[0] - seen(5 * s - 5)[0]) / 2
        i = np.argsort(z); xi, yi = x[i].astype(int), y[i].astype(int); d = d[i]
        k = (xi >= 0) & (xi < FW) & (yi >= 0) & (yi < FH)
        m = np.full((FH, FW), np.nan); m[yi[k], xi[k]] = d[k]
        near = distance_transform_edt(np.isnan(m), return_distances=False, return_indices=True)
        m = gaussian_filter(m[tuple(near)], 2.5)
        m = np.pad(m, ((0, GRID + 1), (0, GRID + 1)), 'edge')
        out.append(np.clip(np.round(m[::GRID, ::GRID][:FH // GRID + 1, :FW // GRID + 1] * 8), -127, 127).astype(int))
    return out
