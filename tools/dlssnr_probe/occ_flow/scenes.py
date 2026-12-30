"""Scenes made up for OccFGv3's network, in the form of windows.py's: layers that each move by a known amount.

    python scenes.py <out> <files> [--windows 16] [--seed 1] --pieces <folder of windows.py's>

What films seldom show enough of, and Optical Flow takes wrongly: facades of windows all alike, from the front and from the
side, bricks, blinds, railings; pieces of film cut out and laid over them; and titles that stay where they are. Each layer has
its own motion -- a slide, a turn, a zoom, a perspective, a little faster or slower at the end -- and the five pictures are drawn
from it, some with the shutter's blur and some with grain. Then `python windows.py vectors <out>`."""
import argparse
import glob
import json
import math
import os
import random

import numpy as np
import torch
import torch.nn.functional as F

import vectors
from windows import PAIRS, SIZE

FINE = 2                    # samples a pixel each way
D = "cuda"


def scattered(i, j, s):
    v = torch.sin(i * 127.1 + j * 311.7 + s * 74.7) * 43758.5453
    return v - torch.floor(v)


def piece(r, windows):
    """a picture of a film, enlarged a little or not"""
    from network import pictures
    w = np.load(r.choice(windows), mmap_mode="r")
    k = r.randrange(len(w))
    t = pictures(torch.from_numpy(np.array(w[k:k + 1])).to(D))[0, r.randrange(5)][None]
    scale = r.uniform(0.8, 2.0)

    def paint(q):
        g = (q / scale / SIZE) * 2 - 1
        return F.grid_sample(t, g.permute(1, 2, 0)[None], mode="bicubic", padding_mode="reflection", align_corners=False)[0].clamp(0, 1)
    return paint


def facade(r):
    px, py = r.uniform(6, 60), r.uniform(6, 60)
    if r.random() < 0.3:
        px = py * r.uniform(0.8, 1.25)
    kind = r.choice(["windows", "windows", "windows", "rows", "columns", "brick", "curtain"])
    fx, fy, soft, seed = r.uniform(0.3, 0.85), r.uniform(0.3, 0.85), r.uniform(0.6, 2.5), r.random() * 100
    b = r.uniform(0.05, 0.95)

    def tint(b):
        return torch.tensor([min(1, max(0, b * r.uniform(0.85, 1.15))) for _ in range(3)], device=D)[:, None, None]
    wall = tint(b)
    pane = tint(b * r.uniform(0.1, 0.7) if r.random() < 0.7 else min(1, b + r.uniform(0.2, 0.6)))
    lit, storeys, every = r.choice([0, 0.05, 0.15, 0.5]), r.choice([0, 0.05, 0.12]), r.choice([0, 0, 3, 4, 5, 8, 12])
    lx, ly = r.uniform(-1, 1) * 4e-4, r.uniform(-1, 1) * 4e-4

    def paint(q):
        u, v = q[0] / px, q[1] / py
        if kind == "brick":
            u = u + 0.5 * (torch.floor(v) % 2)
        i, j = torch.floor(u), torch.floor(v)
        a, c = (u - i - 0.5).abs(), (v - j - 0.5).abs()
        across, down = ((fx / 2 - a) * px / soft + 0.5).clamp(0, 1), ((fy / 2 - c) * py / soft + 0.5).clamp(0, 1)
        m = torch.ones_like(u)
        if kind != "rows":
            m = m * across
        if kind != "columns":
            m = m * down
        if kind == "curtain":
            m = torch.maximum(across, ((fy / 6 - c) * py / soft + 0.5).clamp(0, 1))
        w = pane * (1 + lit * (scattered(i, j, seed) * 2 - 1)[None])
        z = wall * (1 + storeys * (scattered(torch.floor(j / max(every, 1)), j * 0, seed + 3) * 2 - 1)[None])
        o = z * (1 - m) + w * m
        if every:
            o = o * (1 - 0.35 * ((j % every) == 0).float()[None])
        return (o * (1 + lx * q[0] + ly * q[1])).clamp(0, 1)
    return paint


def seen_from_the_side(r):
    if r.random() < 0.4:
        return lambda q: q
    a, b, g = r.gauss(0, 0.15), r.gauss(0, 0.25), r.gauss(0, 3e-4)
    return lambda q: torch.stack([q[0] + a * q[1], q[1] + b * q[0]]) / (1 + (g * (q[0] - SIZE / 2)).clamp(-0.5, 0.5))


def everywhere(q):
    return torch.full_like(q[0], 99.0)


def outline(r):
    """how far inside a shape a point is, in pixels"""
    kind = r.choice(["box", "box", "box", "polygon", "blob", "bars", "all"])
    cx, cy = r.uniform(0.1, 0.9) * SIZE, r.uniform(0.1, 0.9) * SIZE
    if kind == "box":
        w, h, a = r.uniform(40, 330), r.uniform(60, 420), r.gauss(0, 0.05)
        ca, sa = math.cos(a), math.sin(a)
        return lambda q: torch.minimum(w - ((q[0] - cx) * ca + (q[1] - cy) * sa).abs(), h - (-(q[0] - cx) * sa + (q[1] - cy) * ca).abs())
    if kind == "polygon":
        sides = [(r.uniform(0, 6.283), r.uniform(40, 300)) for _ in range(6)]
        return lambda q: torch.stack([d - ((q[0] - cx) * math.cos(a) + (q[1] - cy) * math.sin(a)) for a, d in sides]).amin(0)
    if kind == "blob":
        radius, waves = r.uniform(30, 220), [(r.uniform(-0.25, 0.25), r.uniform(0, 6.28)) for _ in range(4)]

        def blob(q):
            a = torch.atan2(q[1] - cy, q[0] - cx)
            return radius * (1 + sum(g * torch.sin((i + 2) * a + p) for i, (g, p) in enumerate(waves))) - torch.hypot(q[0] - cx, q[1] - cy)
        return blob
    if kind == "bars":
        p, w, a, length = r.uniform(12, 90), r.uniform(1.5, 10), r.choice([0, math.pi / 2, r.uniform(0, 3.14)]), r.uniform(100, 500)
        ca, sa = math.cos(a), math.sin(a)

        def bars(q):
            u = (q[0] * ca + q[1] * sa) / p
            return torch.minimum(w / 2 - ((u - torch.floor(u) - 0.5).abs() * p), length - (-q[0] * sa + q[1] * ca - SIZE / 2).abs())
        return bars
    return everywhere


def motion(r, reach, common):
    """where in its layer the point shown at q at the time t, 0 to 1, lies"""
    tx, ty = ((common[0] + r.gauss(0, reach * 0.5), common[1] + r.gauss(0, reach * 0.5)) if r.random() < 0.8
              else (r.gauss(0, reach), r.gauss(0, reach)))
    turn, zoom = r.gauss(0, 0.012) * (r.random() < 0.6), r.gauss(0, 0.025) * (r.random() < 0.7)
    hx, hy = r.gauss(0, 2.5e-5) * (r.random() < 0.4), r.gauss(0, 2.5e-5) * (r.random() < 0.4)
    cx, cy, quicker = r.uniform(0, SIZE), r.uniform(0, SIZE), r.gauss(0, 0.06)

    def place(q, t):
        t = t + quicker * t * (1 - t)
        x, y = q[0] - cx - tx * t, q[1] - cy - ty * t
        w = (1 + (hx * x + hy * y) * t) * (1 + zoom * t)
        x, y, ca, sa = x / w, y / w, math.cos(turn * t), math.sin(turn * t)
        return torch.stack([x * ca + y * sa + cx, -x * sa + y * ca + cy])
    return place


def title(r):
    strokes = [(r.uniform(60, 700), r.uniform(60, 700), r.uniform(2, 40), r.uniform(2, 9)) for _ in range(r.randrange(4, 40))]
    shade, top = r.choice([1.0, 0.95, 0.1]), r.uniform(80, 680)

    def inside(q):
        return torch.stack([torch.minimum((w if k % 2 else h) - (q[0] - x).abs(), (h if k % 2 else w) - (q[1] - (top + y % 60)).abs())
                            for k, (x, y, w, h) in enumerate(strokes)]).amax(0)
    return (lambda q: torch.full((3,) + q[0].shape, shade, device=D), lambda q: q, inside, lambda q, t: q, 0.7)


def scene(r, windows, points):
    reach = r.choice([3, 8, 8, 16, 16, 30, 50])
    common = (r.gauss(0, reach), r.gauss(0, reach * 0.5))
    layers = []
    for i in range(r.choice([1, 2, 3, 3, 4, 5, 6])):
        paint, side = (facade(r), seen_from_the_side(r)) if r.random() < 0.55 else (piece(r, windows), lambda q: q)
        layers.append((paint, side, outline(r) if i else everywhere, motion(r, reach, common), r.uniform(0.5, 1.5)))
    if r.random() < 0.3:
        layers.append(title(r))
    shutter, grain = r.choice([0, 0, 0.12, 0.25]), r.choice([0, 0, 0.006, 0.015])
    out = []
    for k in range(5):
        whole = 0
        instants = [k / 4 + shutter * s for s in (-0.25, 0, 0.25)] if shutter else [k / 4]
        for t in instants:
            o = None
            for paint, side, inside, place, soft in layers:
                q = place(points, t)
                colour = paint(side(q))
                a = (inside(q) / soft + 0.5).clamp(0, 1)[None]
                o = colour if o is None else o * (1 - a) + colour * a
            whole = whole + o
        o = F.avg_pool2d((whole / len(instants))[None], FINE)[0]
        out.append((o + grain * torch.randn(1, SIZE, SIZE, device=D) if grain else o).clamp(0, 1))
    return torch.stack(out)


def planes(p):
    red, green, blue = p[:, 0], p[:, 1], p[:, 2]
    y = 0.2126 * red + 0.7152 * green + 0.0722 * blue
    uv = F.avg_pool2d(torch.stack([(blue - y) / 1.8556, (red - y) / 1.5748], 1), 2)
    a = torch.zeros(5, SIZE * 3 // 2, SIZE, device=D)
    a[:, :SIZE] = y * 219 + 16
    a[:, SIZE:, :SIZE // 2], a[:, SIZE:, SIZE // 2:] = uv[:, 0] * 224 + 128, uv[:, 1] * 224 + 128
    return a.round().clamp(0, 255).byte().cpu().numpy()


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("files", type=int)
    ap.add_argument("--windows", type=int, default=16)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--pieces", required=True)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    windows = sorted(glob.glob(os.path.join(a.pieces, "*_p.npy")))
    y, x = torch.meshgrid(torch.arange(SIZE * FINE, device=D), torch.arange(SIZE * FINE, device=D), indexing="ij")
    points = torch.stack([(x + 0.5) / FINE, (y + 0.5) / FINE])
    for f in range(a.files):
        name = os.path.join(a.out, "s%04d" % (a.seed * 1000 + f))
        if os.path.exists(name + ".json"):
            continue
        r = random.Random(a.seed * 100000 + f)
        torch.manual_seed(a.seed * 100000 + f)
        p = []
        with torch.no_grad():
            while len(p) < a.windows:
                q = planes(scene(r, windows, points))
                if q[2, :SIZE].std() >= 8:
                    p.append(q)
        p = np.stack(p)
        small = vectors.reduced(np.clip((p[:, :, :SIZE].astype(np.float32) - 16) * (255 / 219), 0, 255), 2)
        back, fore, _, _ = vectors.measure(np.concatenate([np.stack([s[i], s[j]]) for s in small for i, j in PAIRS]), SIZE // 2, SIZE // 2)
        n = SIZE // 8
        v = np.concatenate([back, fore], -1).reshape(len(p), len(PAIRS), n, n, 4).transpose(0, 1, 4, 2, 3)
        np.save(name + "_p.npy", p)
        np.save(name + "_f.npy", np.round(v * 32).astype(np.int16))
        json.dump([dict(film=-1, moves=0)] * len(p), open(name + ".json", "w"))
        print(name, flush=True)
