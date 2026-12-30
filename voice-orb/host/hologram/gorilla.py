"""An original gorilla's head: the average adult of ICT-FaceKit, reshaped by the rules in warp(), with fur."""
import numpy as np, baby
from baby import g, ss, EYE, SW, L

TOP, SIZE = np.array([0, 15.2, 0]), .86


def warp(p):
    q = p.copy()
    for _ in range(9): q = q + (L @ q - q) * SW[:, None] * .6
    # small eyes, close together and deep under the brow
    for e in EYE:
        s = np.sign(e[0]); w = np.exp(-(((q - e) / [2.5, 2.4, 3.4]) ** 2).sum(1) ** 1.5)[:, None]
        q = q - (q - e) * w * [.02, -.06, .02] + w * [-s * .62, -.1, -.25]
    # a wide, flat nose with big nostrils
    w = np.exp(-(((q - [0, -.3, 11.6]) / [3.3, 2.3, 3.2]) ** 2).sum(1) ** 1.5)
    q[:, 0] *= 1 + .62 * w; q[:, 2] -= w * np.clip(q[:, 2] - 10.6, 0, 9) * .50; q[:, 1] = -.3 + (q[:, 1] + .3) * (1 + .22 * w) + .25 * w
    q[:, 0] *= 1 + .30 * g(q, [0, 2.4, 11], [2, 1.8, 2.5])
    # the muzzle: a long upper lip, a wide thin mouth, far in front; the chin falls back
    y = q[:, 1]; k = ss(-1.3, -3.3, y) * ss(4, 8, q[:, 2]); q[:, 1] -= 1.35 * k
    w = np.exp(-(((q - [0, -4.8, 10.5]) / [4.8, 2.4, 5]) ** 2).sum(1) ** 1.5); q[:, 0] *= 1 + .42 * w; q[:, 1] = -4.8 + (q[:, 1] + 4.8) * (1 - .22 * w)
    w = np.exp(-(((q - [0, -3.9, 9.5]) / [6.2, 5.0, 6.5]) ** 2).sum(1) ** 1.05); q[:, 2] += 3.1 * w
    q[:, 2] += .5 * g(q, [0, -3.6, 13], [3.6, 1.2, 3])
    q[:, 2] -= 1.5 * g(q, [0, -9.2, 10], [4, 1.8, 4]); q[:, 0] *= 1 + .16 * g(q, [0, -7.6, 8], [9, 2.6, 7])
    # nostrils: big round holes with thick wings
    for s in (1, -1):
        r = np.hypot((q[:, 0] - s * 1.42) / 1.0, (q[:, 1] + .98 - .30 * s * (q[:, 0] - s * 1.42)) / .66); k = ss(8.5, 10.5, q[:, 2])
        q[:, 2] += k * (.55 * np.exp(-((r - 1.25) / .42) ** 2) - 1.5 * np.exp(-(r / .8) ** 4))
    # folds: under the eyes and beside the nose
    for s in (1, -1):
        r = np.hypot((q[:, 0] - s * 2.5) / 1.5, q[:, 1] - 3.6); q[:, 2] += .10 * np.sin((r - 1.4) * 7) * ss(1.3, 1.7, r) * ss(3.4, 2.2, r) * ss(3.4, 2.4, q[:, 1]) * ss(6, 8, q[:, 2])
    # the brow: one heavy bar, then the head runs back to a high crest
    x = q[:, 0]; bar = np.exp(-(np.abs(x) / 5.7) ** 4) * (1 - .16 * np.exp(-(x / 1.0) ** 2)); yy = 5.75 - .035 * np.abs(x) ** 1.6
    q[:, 2] += (2.35 + .055 * x * x) * bar * np.exp(-((q[:, 1] - yy) / 1.15) ** 2) * ss(2, 6, q[:, 2])
    q[:, 2] -= ss(6.6, 13, q[:, 1]) * ss(-3, 6, q[:, 2]) * 3.2
    q[:, 1] += 1.2 * g(q, [0, 13, -1.5], [3.6, 4.5, 6.5])
    for s in (1, -1):
        q[:, 0] += s * 1.0 * g(q, [s * 8.0, 0, 2], [3, 8, 6])                              # jaw muscles
        q[:, 2] += .55 * g(q, [s * 4.6, 1.2, 9.4], [1.7, 1.3, 3])                            # cheek bones
        w = g(q, [s * 9.8, .6, -.5], [1.8, 3.6, 3]); q[:, 1] = 1.6 + (q[:, 1] - 1.6) * (1 - .3 * w); q[:, 0] -= s * .5 * w
    # a neck as wide as the head
    k = ss(-5, -11, q[:, 1]); q[:, 0] *= 1 + .55 * k; q[:, 2] = np.where(q[:, 2] < 3, q[:, 2] - 2 * k, q[:, 2])
    # it all fits into the same picture
    for _ in range(4): q = q + (L @ q - q) * SW[:, None] * .5
    return TOP + (q - TOP) * SIZE - [0, .45, 0]


def bare(q):                                    # 1 where the dark skin of the face shows
    x, y, z = q.T; a = np.abs(x)
    half = np.interp(y, [-8.5, -7, -4.5, -2, 0, 2, 4, 5.6, 6.6], [1.0, 3.2, 4.7, 4.3, 4.6, 5.0, 5.3, 5.3, 4.6])
    return ss(.5, -.5, a - half) * ss(7.9, 6.9, y + .05 * a) * ss(-8.2, -7.0, y) * ss(4, 6, z)


def where(q):
    x, y, z = q.T; ear = (np.abs(x) > 8.3) & (y < 4.2) & (y > -1.5) & (z < 3) & (z > -4)
    return (1 - bare(q)) * ~ear


def comb(q):                                    # which way the fur lies
    x, y, z = q.T; a = np.abs(x); up = ss(3, 7, y)[:, None]
    top = np.stack([x * .22, .9 + 0 * x, -1.0 + 0 * x], 1); side = np.stack([np.sign(x) * .55 * ss(0, 2, a), -1 + 0 * x, -.75 + 0 * x], 1)
    return top * up + side * (1 - up)


def fur(count, steps=9):
    from hair import skin_of, follow
    rnd = np.random.default_rng(5); at, near = skin_of(rnd, count, lambda p: where(plain(p)))
    q = plain(at); m = len(at); y = q[:, 1]
    edge = 1 - ss(.0, 1.0, where(q))
    face = ss(9, 5, np.hypot(q[:, 0] * .8, y - 1)) * ss(3, 7, q[:, 2])                      # short fur next to the face
    long = (2.0 + 1.6 * rnd.random(m)) * (1 - .55 * face) * (1 + .5 * ss(-2, -8, y)) * (1 - .3 * ss(8, 12, y))
    lock = np.sin(q @ np.array([[1.7, .6, 2.9], [.5, 1.1, .8], [1.2, -1.5, 1.9]]) + [0, 2, 1])
    turn = rnd.normal(0, .16, m) + .17 * lock[:, 0] + .10 * lock[:, 2]; lift = (.35 + .45 * rnd.random(m) + .30 * np.maximum(lock[:, 1], 0)) * (1 - .4 * face)
    return follow(at, near, lambda p: comb(plain(p)), long, turn, lift, steps, lambda s: min(1, .25 + 1.1 * s / steps)), np.tile(np.linspace(.026, .005, steps), (m, 1)).astype('f4')


def plain(p): return TOP + (p + [0, .45, 0] - TOP) / SIZE


def tones(P):
    t = np.tile([.075, .062, .058], (len(P), 1)).astype(float); q = plain(warp(P))
    def mix(w, c):
        nonlocal t
        t = t * (1 - w[:, None]) + np.array(c) * w[:, None]
    for s in (1, -1): mix(.6 * g(P, [s * 3.3, 3.4, 10], [2.8, 1.9, 4]), [.15, .12, .11])
    mix(.5 * g(q, [0, -3.0, 14], [4, 1.6, 4]), [.12, .098, .09])
    for s in (1, -1): mix(ss(1.05, .7, np.hypot((q[:, 0] - s * 1.42) / 1.0, (q[:, 1] + .98 - .30 * s * (q[:, 0] - s * 1.42)) / .66)) * ss(8, 9, q[:, 2]), [.006, .005, .005])
    mix(.9 * where(q), [.02, .016, .014])
    for lo, hi, e in ((21451, 23021, EYE[0]), (23021, 24591, EYE[1])):
        v = P[lo:hi] - e; r = np.hypot(v[:, 0], v[:, 1]); a = np.arctan2(v[:, 1], v[:, 0]); k = np.clip(r / 1.1, 0, 1); front = v[:, 2] > 0
        c = np.tile([.07, .045, .034], (hi - lo, 1)); i = front & (r < 1.1)
        c[i] = (np.array([.075, .032, .013]) * (.75 + .25 * np.sin(a * 23 + 3 * np.sin(a * 7)))[:, None] * (1 - .8 * ss(.8, 1, k))[:, None])[i]; c[front & (r < .42)] = .004
        t[lo:hi] = c
    return t


FACE = {'eyeWide_L': .35, 'eyeWide_R': .35}
LIGHTS = [((-22, -46, 34), 12, 52000), ((44, -34, 6), 22, 9000), ((-40, 20, 14), 22, 48000), ((40, 22, 16), 22, 58000), ((0, 16, 50), 16, 26000), ((-8, -70, 8), 9, 24000), ((-16, -62, 12), 3, 9000)]


def glint(P):                                   # the brow keeps the lamps off the eyes: they get their spark here
    out = np.zeros(len(P))
    for lo, hi, e in ((21451, 23021, EYE[0]), (23021, 24591, EYE[1])):
        v = P[lo:hi] - e; out[lo:hi] = 3 * (v[:, 2] > 0) * np.exp(-(np.hypot(v[:, 0] + .42, v[:, 1] - .30) / .13) ** 2)
    return out
