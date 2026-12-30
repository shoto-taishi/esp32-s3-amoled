"""Short, soft baby hair: grow() combs strands from the crown over the head that baby.py makes."""
import numpy as np, baby
from scipy.spatial import cKDTree
CROWN = np.array([1.2, 14.2, -2.5])


def where(p):                                   # how thick the hair is at a point of the head, 0 to 1
    x, y, z = p.T; a = np.abs(x)
    line = 11.4 - .012 * a ** 2 + .35 * np.sin(x * 1.7 + .6) - 7.0 * baby.ss(6.4, 9.0, a) * baby.ss(8, 3, z)  # the hairline, down to the ears
    line = np.where(z < 1.5, 1.5 - 6 * baby.ss(1.5, -2, z), line)
    ear = (a > 7.9) & (y < 4.8) & (z < 5) & (z > -4.6) | (y < -1.5)
    return baby.ss(-1.0, 2.0, y - line) * ~ear


def skin_of(rnd, count, thick):                 # roots on the skin, and a way to find the skin near a point
    p = baby.head()
    f = [q for q, m in zip(baby.F, baby.MAT) if m in ('M_Face', 'M_BackHead')]
    t = np.array([[q[0], q[i], q[i + 1]] for q in f for i in range(1, len(q) - 1)])
    n = np.cross(p[t[:, 1]] - p[t[:, 0]], p[t[:, 2]] - p[t[:, 0]]); area = np.linalg.norm(n, axis=1)
    vn = np.zeros_like(p)
    for i in range(3): np.add.at(vn, t[:, i], n)
    vn /= np.linalg.norm(vn, axis=1)[:, None] + 1e-9
    use = np.unique(t); tree = cKDTree(p[use]); pu, nu = p[use], vn[use]
    k = rnd.choice(len(t), count * 6, p=area / area.sum()); u, v = rnd.random((2, len(k))); o = u + v > 1; u[o], v[o] = 1 - u[o], 1 - v[o]
    at = p[t[k, 0]] * (1 - u - v)[:, None] + p[t[k, 1]] * u[:, None] + p[t[k, 2]] * v[:, None]

    def near(q):
        d, i = tree.query(q, k=6); w = 1 / (d + .05) ** 2; w /= w.sum(1)[:, None]
        nn = (nu[i] * w[..., None]).sum(1); nn /= np.linalg.norm(nn, axis=1)[:, None]
        return nn, ((q - (pu[i] * w[..., None]).sum(1)) * nn).sum(1)
    ok = np.where(rnd.random(len(at)) < thick(at))[0][:count]
    global ROOT; ROOT = t[k[ok]], np.stack([1 - u - v, u, v], 1)[ok], at[ok]
    return at[ok], near


def moved(p):                                   # how far each strand goes along with the face
    t, b, at = ROOT
    return ((p[t] * b[..., None]).sum(1) - at)[:, None, :]


def follow(at, near, comb, long, turn, lift, steps, rise):      # each strand runs over the skin the way it is combed
    out = np.empty((len(at), steps, 3)); out[:, 0] = at; q = at.copy()
    for s in range(1, steps):
        nn, h = near(q)
        away = comb(q); away -= nn * (away * nn).sum(1)[:, None]; away /= np.linalg.norm(away, axis=1)[:, None] + 1e-6
        side = np.cross(nn, away); go = away * np.cos(turn)[:, None] + side * np.sin(turn)[:, None]
        q = q + go * (long / steps)[:, None] + nn * (lift * rise(s) - h)[:, None] * .5; out[:, s] = q
    return out.astype('f4')


def grow(count, steps=9):
    rnd = np.random.default_rng(3)
    at, near = skin_of(rnd, count, lambda p: where(p) ** 1.5 * (.7 + .3 * np.sin(p[:, 0] * 2.3 + p[:, 2]) ** 2)); thick = where(at); m = len(at)
    long = (1.1 + 1.5 * rnd.random(m) ** 2) * (.5 + .5 * thick) * np.where(np.abs(at[:, 0]) > 7, .5, 1)
    clump = np.sin(at @ np.array([[1.9, .7], [.4, 1.3], [1.1, -1.7]]) + [0, 2]) * .16
    turn = rnd.normal(0, .17, m) + clump[:, 0] + .25; lift = .10 + .22 * rnd.random(m) + .5 * np.maximum(clump[:, 1], 0)
    return follow(at, near, lambda q: q - CROWN, long, turn, lift, steps, lambda s: np.sin(np.pi * min(1, s / steps * .8 + .1))), np.tile(np.linspace(.017, .004, steps), (m, 1)).astype('f4')
