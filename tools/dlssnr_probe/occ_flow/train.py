"""Trains OccFGv3's network on windows.py's and scenes.py's.

    python train.py <name.pt> <steps> --learn <folder,folder..> [--from other.pt] [--judge name=film.rgb@first:count,first:count]
    python train.py <name.pt> <steps> --learn .. --rife rules    OccFGv3 + RIFE: the two rules that weigh RIFE's motion too, behind
                                                                 the network the filter has, or --from's (windows.py rife first)

Each step takes twelve extracts of 512 x 512, hides one picture between two others -- half way, a third, a quarter -- and has
the network make it: first by the cells alone at half size, then a region of 256 x 256 as the filter draws it. An extract counts
by what the contest alone leaves to do there, so that a hopeless one does not drown the others; a difference counts once it is
more than a film's own grain. One in four has a channel's mark or a line of titles laid over it, the same in the three pictures,
seen through or not: what stands still over what moves. Extracts are turned over, turned about, played backwards, their colours
exchanged; a window that touches an edge of its film is cut there more often than not, where motions come from out of sight.

What is kept is the mean of the last thousand steps' weights. It goes on where it was stopped. --judge: raw 1920x1080 RGB frames
and the stretches of it to judge on, one picture in two hidden: the whole picture's PSNR, a mean of the pictures', and that of the
places Optical Flow finds otherwise one way round and the other. Then: python to_hlsl.py <name.pt>."""
import argparse
import glob
import json
import math
import os
import queue
import random
import threading
import time

import numpy as np
import torch
import torch.nn.functional as F

import vectors
from contest import contest, near, up, warp
from network import Network, make, pictures, products
from windows import OFTEN, PAIRS, SIZE, WAYS, usable

CROP, REGION, BATCH = 512, 256, 12
TRAINED = os.path.join(os.path.dirname(os.path.abspath(__file__)), "trained.npz")
QUIET = 5 / 255


class Windows:
    """a few hundred windows in memory, one replaced after the other: a disk is slow, and a window has many extracts to give"""

    def __init__(self, folders, rife=False, held=700):
        self.all, self.pool, self.held, self.rife = [], [], held, rife
        for folder in folders:
            for path in sorted(glob.glob(os.path.join(folder, "*.json"))):
                name, where = path[:-5], json.load(open(path))
                if not where or not os.path.exists(name + ("_rw.npy" if rife else "_ok.npy")):
                    continue
                a = [np.load(name + e, mmap_mode="r") for e in ("_p.npy", "_f.npy", "_q.npy", "_g.npy", "_m.npy") + (("_r.npy", "_rw.npy") if rife else ())]
                ok = usable(name, where)
                if rife:            # the ways it was asked for its motion
                    ok = (a[6][:, None] == np.arange(len(WAYS))[None, :, None]).any(-1)
                for i, w in enumerate(where):
                    if ok[i].any():
                        edge = (w.get("y") == 0, w.get("y", 0) + SIZE == w.get("h"), w.get("x") == 0, w.get("x", 0) + SIZE == w.get("w"))
                        self.all.append((a, i, np.flatnonzero(ok[i]).tolist(), edge if w["film"] >= 0 else (False,) * 4))

    def extract(self, r):
        (p, f, q, g, m, *rife), ways, (top, bottom, left, right) = r.choice(self.pool)
        way = r.choices(ways, [OFTEN[k] for k in ways])[0]
        pair, hidden = WAYS[way]
        a, c = PAIRS[pair]
        last = (SIZE - CROP) // 16

        def place(first, end):
            return (0 if first else last if end else r.randrange(last + 1)) * 16 if (first or end) and r.random() < 0.7 else r.randrange(last + 1) * 16
        y, x = place(top, bottom), place(left, right)
        n, h = CROP, CROP // 2
        planes = np.zeros((3, n * 3 // 2, n), np.uint8)
        for k, i in enumerate((a, hidden, c)):
            planes[k, :n] = p[i, y:y + n, x:x + n]
            planes[k, n:, :h] = p[i, SIZE + y // 2:SIZE + y // 2 + h, x // 2:x // 2 + h]
            planes[k, n:, h:] = p[i, SIZE + y // 2:SIZE + y // 2 + h, SIZE // 2 + x // 2:SIZE // 2 + x // 2 + h]

        def cut(v, k):
            return v[:, y // k:(y + n) // k, x // k:(x + n) // k]

        def between(i, j):
            return cut(g[i] if j == i + 1 else f[PAIRS.index((i, j))], 8)
        true = np.concatenate([between(a, hidden)[0:2], between(hidden, c)[2:4]])       # from the hidden picture to each of the others
        its = cut(rife[0][rife[1].tolist().index(way)], 2) if rife else np.zeros(0, np.float16)
        return planes, cut(f[pair], 8), true, cut(m[way], 16), its, (hidden - a) / (c - a)

    def batches(self, seed):
        ready, enough = queue.Queue(6), threading.Event()

        def read(seed):
            r = random.Random(seed)
            while True:
                a, i, ways, edge = r.choice(self.all)
                w = [np.array(x[i]) for x in a], ways, edge
                if len(self.pool) < min(self.held, len(self.all)):
                    self.pool.append(w)
                else:
                    self.pool[r.randrange(len(self.pool))] = w
                    time.sleep(0.25)
                if len(self.pool) >= min(200, len(self.all)):
                    enough.set()

        def give(seed):
            r = random.Random(seed)
            enough.wait()
            while True:
                x = [self.extract(r) for _ in range(BATCH)]
                ready.put([torch.from_numpy(np.stack([e[k] for e in x])) for k in range(5)] + [torch.tensor([e[5] for e in x], dtype=torch.float32)])
        for k in range(8):
            threading.Thread(target=read if k < 3 else give, args=(seed * 100 + k,), daemon=True).start()
        while True:
            yield ready.get()


def mark(p, share):
    """letters: a stem or two and a few bars, or a ring"""
    b, n = p.shape[0], p.shape[-1]
    y, x = torch.meshgrid(torch.arange(n, device=p.device) + 0.5, torch.arange(n, device=p.device) + 0.5, indexing="ij")
    r = random.uniform
    for i in range(b):
        if random.random() >= share:
            continue
        h = r(8, 60)
        w, left, top, m = h * r(0.12, 0.3), r(10, n - 60), r(4, n - h - 4), torch.zeros_like(x)
        end = min(left + h * r(1, 9), n - 4)
        while left < end:
            u = h * r(0.4, 0.8)
            if random.random() < 0.3:
                d = (((x - left - u / 2) / (u / 2)) ** 2 + ((y - top - h / 2) / (h / 2)) ** 2).sqrt()
                m = torch.maximum(m, ((1 - d) * u / 2 + 0.5).clamp(0, 1) * ((d - 1) * u / 2 + w + 0.5).clamp(0, 1))
            else:
                bars = [(left, top, w, h)] + ([(left + u - w, top, w, h)] if random.random() < 0.4 else [])
                bars += [(left, top + r(0, 1) * (h - w), u, w) for _ in range(random.randrange(3))]
                for bx, by, bw, bh in bars:
                    m = torch.maximum(m, torch.minimum(torch.minimum(x - bx, bx + bw - x), torch.minimum(y - by, by + bh - y)).add(0.5).clamp(0, 1))
            left += u + w
        a = random.choice([1.0, 1.0, r(0.35, 0.9)])
        c = p.new_tensor([r(0.75, 1)] * 3 if random.random() < 0.8 else [r(0, 1) for _ in range(3)])[None, :, None, None]
        p[i] = ((p[i] * (1 - a * m) + c * a * m) * 255).round() / 255
    return p


def turned(batch):
    """to the card, in the units the network has, and turned over at random"""
    planes, f, true, g, r, t = [x.cuda(non_blocking=True) for x in batch]
    r = r.float() if r.shape[1] else None
    p = mark(pictures(planes), 0.25)
    before, truth, now = p.unbind(1)
    f, true, g, t = f.float() / 16, true.float() / 16, g.float() / 32, t[:, None, None, None]
    fc, fa, to_before, to_now = f[:, 0:2], f[:, 2:4], true[:, 0:2], true[:, 2:4]
    if random.random() < 0.5:
        before, now, fa, fc, to_before, to_now, t, g = now, before, fc, fa, to_now, to_before, 1 - t, -g
        r = r if r is None else torch.cat([r[:, 2:4], r[:, 0:2], -r[:, 4:5]], 1)
    for axis, sign in ((3, (-1, 1)), (2, (1, -1))):
        if random.random() < 0.5:
            s = p.new_tensor(sign)[None, :, None, None]
            before, truth, now = [x.flip(axis) for x in (before, truth, now)]
            fa, fc, to_before, to_now, g = [x.flip(axis) * s for x in (fa, fc, to_before, to_now, g)]
            r = r if r is None else r.flip(axis) * p.new_tensor(sign * 2 + (1,))[None, :, None, None]
    if random.random() < 0.5:
        before, truth, now = [x.transpose(2, 3) for x in (before, truth, now)]
        fa, fc, to_before, to_now, g = [x.transpose(2, 3).flip(1) for x in (fa, fc, to_before, to_now, g)]
        r = r if r is None else r.transpose(2, 3)[:, [1, 0, 3, 2, 4]]
    if random.random() < 0.3:
        c = torch.randperm(3).tolist()
        before, truth, now = [x[:, c] for x in (before, truth, now)]
    return before, truth, now, fa, fc, to_before, to_now, g, r, t


def away(made, truth):
    d = made - truth
    return 40 * ((d * d + QUIET * QUIET).sqrt() - QUIET).mean((1, 2, 3))


class Shot:
    """a shot never learned from: whole pictures, one in two hidden"""

    def __init__(self, text, rife=False):
        self.name, rest = text.split("=", 1)
        path, stretches = rest.rsplit("@", 1)
        v = np.memmap(path, np.uint8, "r").reshape(-1, 1080, 1920, 3)
        self.pairs = [(k, k + 1, k + 2) for a, n in (map(int, s.split(":")) for s in stretches.split(",")) for k in range(a, a + n - 2, 2)]
        self.pairs = [p for p in self.pairs if not any(np.abs(v[k, ::8, ::8, 1].astype(int) - v[k + 1, ::8, ::8, 1]).mean() > 20 for k in p[:2])]
        self.v = v

        def luma(k):
            return v[k].astype(np.float32) @ np.array([0.2126, 0.7152, 0.0722], np.float32)
        y = [np.stack([luma(a), luma(c)]) for a, _, c in self.pairs]
        self.fields = [vectors.measure(np.concatenate([vectors.reduced(x, k) for x in y]), 1920 // k, 1080 // k)[:2] for k in (2, 4)]
        self.rife = []
        for i in range(0, len(self.pairs) if rife else 0, 24):
            import rife as asked
            some = self.pairs[i:i + 24]
            frames = sorted({k for a, _, c in some for k in (a, c)})
            self.rife += list(asked.measure(v[frames], [(frames.index(a), frames.index(c), 0.5) for a, _, c in some]))

    def score(self, network):
        whole, parted, places = [], 0.0, 0
        for i, frames in enumerate(self.pairs):
            before, truth, now = [torch.from_numpy(np.array(self.v[k])).cuda().permute(2, 0, 1)[None].float() / 255 for k in frames]
            (fc, fa), (qc, qa) = [[torch.from_numpy(x[i]).cuda().permute(2, 0, 1)[None] * k for x in f] for f, k in zip(self.fields, (2, 4))]
            r = torch.from_numpy(self.rife[i]).cuda().float()[None] if self.rife else None
            e = ((make(network, before, now, fa, fc, qa, qc, 0.5, r=r).clamp(0, 1) * 255).round() / 255 - truth).pow(2)
            whole.append(-10 * math.log10(float(e.mean())))
            m = [((x + warp(y, x)).norm(dim=1, keepdim=True) >= 2).float() for x, y in ((up(fc, 8), up(fa, 8)), (up(fa, 8), up(fc, 8)))]
            m = F.max_pool2d(torch.maximum(*m), 9, 1, 4)
            parted, places = parted + float((e * m).sum()), places + 3 * int(m.sum())
        return "%s %.2f/%.2f" % (self.name, sum(whole) / len(whole), -10 * math.log10(parted / places))


def train(a):
    torch.manual_seed(a.seed)
    random.seed(a.seed)
    torch.backends.cudnn.benchmark = True
    network = Network(rife=a.rife).cuda()
    if a.start or a.rife:
        known = torch.load(a.start, weights_only=False)["n"] if a.start else {k: torch.from_numpy(v.astype(np.float32)) for k, v in np.load(TRAINED).items()}
        network.load_state_dict(known, strict=not a.rife)
        if a.rife and "rcell0.weight" not in known:
            network.with_rife()
    learns = [v for k, v in network.named_parameters() if a.rife != "rules" or k.startswith("r")]
    for v in network.parameters() if a.rife == "rules" else ():
        v.requires_grad = any(v is x for x in learns)
    mean = {k: v.detach().clone() for k, v in network.state_dict().items()}
    windows = Windows(a.learn.split(","), bool(a.rife))
    batches = windows.batches(a.seed)
    shots = [Shot(s, bool(a.rife)) for s in a.judge]
    rule = torch.optim.AdamW(learns, lr=a.rate, weight_decay=1e-4, betas=(0.9, 0.99))
    left, done = a.out + ".state", 0
    if os.path.exists(left):
        z = torch.load(left, weights_only=False)
        network.load_state_dict(z["n"])
        rule.load_state_dict(z["rule"])
        mean, done = z["mean"], z["done"]
    print("%d weights, %.2f thousand million products at 1080p, %d windows" % (sum(p.numel() for p in network.parameters()), products(network), len(windows.all)), flush=True)

    def judge():
        now = {k: v.detach().clone() for k, v in network.state_dict().items()}
        network.load_state_dict(mean)
        network.eval()
        with torch.no_grad():
            said = "  ".join(s.score(network) for s in shots)
        network.load_state_dict(now)
        network.train()
        return said
    print("before:", judge(), flush=True)
    clock, run = time.time(), 0.0
    for step in range(done + 1, a.steps + 1):
        for g in rule.param_groups:
            g["lr"] = a.rate * min(1, step / 500) * (0.02 + 0.98 * 0.5 * (1 + math.cos(math.pi * step / a.steps)))
        before, truth, now, fa, fc, to_before, to_now, g, r, t = turned(next(batches))
        ha, hc, ht = [F.avg_pool2d(x, 2) for x in (before, now, truth)]
        with torch.no_grad():
            u = near(g, 8) / 2
            counts = 0.15 / (away((1 - t) * warp(ha, -t * u) + t * warp(hc, (1 - t) * u), ht) + 0.03)
        ma, mc, shown = network(before, now, fa, fc, t, g, r=r)
        s = torch.sigmoid(up(shown, 4))
        loss = 0.4 * (away(warp(ha, up(ma, 4) / 2) * s + warp(hc, up(mc, 4) / 2) * (1 - s), ht) * counts).mean()
        # the region drawn: of three places, the one the cells leave the most to do in
        with torch.no_grad():
            d = (warp(ha, up(ma, 4) / 2) * s + warp(hc, up(mc, 4) / 2) * (1 - s) - ht).abs() * counts.view(-1, 1, 1, 1)
            d = F.avg_pool2d(d.mean((0, 1))[None, None], REGION // 2, 16)[0, 0]
            y, x = max([(random.randrange(d.shape[0]), random.randrange(d.shape[1])) for _ in range(3)], key=lambda q: float(d[q]))
            y, x = y * 32, x * 32
        loss = loss + (away(network.draw(before, now, y, x, REGION, REGION), truth[:, :, y:y + REGION, x:x + REGION]) * counts).mean()
        loss = loss + network.lesson(truth, to_before, to_now, counts)
        rule.zero_grad(set_to_none=True)
        loss.backward()
        torch.nn.utils.clip_grad_norm_(learns, 1.0)
        rule.step()
        run += float(loss.detach()) if step % 20 == 0 else 0
        with torch.no_grad():
            torch._foreach_lerp_(list(mean.values()), [v.detach() for v in network.state_dict().values()], 1 - min(0.999, step / (step + 50)))
        if step % a.every == 0 or step == a.steps:
            print("%6d  %.4f  %s  %.0f s" % (step, run * 20 / a.every, judge(), time.time() - clock), flush=True)
            run = 0.0
            torch.save(dict(n=mean, shape=network.shape), a.out)
            torch.save(dict(n=network.state_dict(), rule=rule.state_dict(), mean=mean, done=step), left)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("out")
    p.add_argument("steps", type=int)
    p.add_argument("--learn", required=True)
    p.add_argument("--from", dest="start")
    p.add_argument("--rife", choices=("rules", "all"))
    p.add_argument("--judge", action="append", default=[])
    p.add_argument("--rate", type=float, default=4e-4)
    p.add_argument("--every", type=int, default=1000)
    p.add_argument("--seed", type=int, default=1)
    train(p.parse_args())
    os._exit(0)         # the threads that read are not waited for
