"""Trains the deblocking network on the graphics card, and scores it: train.cpp's network, its loss and its scores, and
the one with a third floor (Net, floors=3).

    python train_gpu.py eval  <net> <folder>...  [--level 0.5]         each folder's judge_*.bin and eval.bin
    python train_gpu.py film  <net> <in.yuv> <width> <height> <first> <count> <step> <level> <out.yuv>    8 bits in, 10 out
    python train_gpu.py train <out.net> <iterations> <share:folder>... [--from net] [--floors 3] [--judge folder]... [--lr 2e-3] ...

A share is how much of what is learned on comes from that folder: open_*.bin, soft_*.bin and seg_*.bin of clips.py and
open_clips.py. Two thousand windows of them stand on the card at a time, and a few are replaced with each iteration.

It needs PyTorch with CUDA (about 2.5 GB), which nothing else here does: python -m venv env; env\\Scripts\\pip install torch
--index-url https://download.pytorch.org/whl/cu135; and numpy. Some eight times as fast on an RTX 4060 as
train.cpp on eight cores.

The third floor. A codec's patch is 16 to 64 pixels and a band as wide as the sky lets it be, and the two floors see 40
pixels round one: the errors wider than 33 stayed as they were. So below the floor of 4 x 4 pixels is one of 8 x 8, a
sixteenth of the cells, where three layers, their taps up to 4 apart, see 130 pixels and cost a tenth of the whole. It is told
the mean of its cell against those of 32 and 128 pixels round it, in codes, for what a band is: a step of one code on a
slope of less.

What came of it (December 2026): the filter still ships the network of two floors. One of three, taught in three goes,
155 000 iterations in all, on open_clips.py's clips beside the others, against it at level 3, the default:
    luma, PSNR gained: films in SDR 0.33 dB for 0.33, as television has them 0.65 for 0.67, films in HDR 0.08 for 0.09
    chroma: 0.79 dB for 0.55, 1.47 for 1.00, 0.20 for 0.04
    skies and fades made by open_clips.change: SDR 1.82 dB for 1.71; HDR 0.22 for 0.48, though its steps are lower
    the patches of the manual's car scene: 0.95 for 0.94; at level 5, 0.92 for 0.85
Nothing there is seen, a tenth more work is not free, and the strongest level is weaker. The errors wider than 33 pixels
hardly moved, for all the third floor sees: a codec's error that wide looks like the picture.
A crease (December 2026). Of a fold two codes deep in a car's bumper the network keeps half: it cannot tell it from the step
between two patches. Taught to fear its loss (--keep for the luma, --keepc for Cb and Cr; 10 000 iterations from the one that
ships) it kept 70 % of it, for 0.94 at the patches gone to 1.06 and 0.1 dB of what it gains on films: it only did less. What
tells the two apart is that a crease runs on, further than the network sees, and cs_deblock_net.hlsl looks for that after it
(LINES, BENDS): 84 % for 0.97, and nothing lost on the films. The last column of the scores is what is left of such relief.
Judge at the slider's levels (--level): eval's own, which fits each picture, hid that the second go did harm to HDR.
"""
import argparse
import glob
import os
import queue
import struct
import sys
import threading
import time

import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F

K_OUT = 2.0
C1, C2, SHOWN = 24, 32, 16
MAGIC2, MAGIC3 = 0x334E4244, 0x344E4244          # "DBN3", "DBN4": two floors, three


# ---------------------------------------------------------------------- the network --
def squeeze(v):
    return v / (1 + v.abs() * 0.125) * 0.5


def halve(a):                                    # the last row or column taken twice where there is no other
    if a.shape[2] % 2 or a.shape[3] % 2:
        a = F.pad(a, (0, a.shape[3] % 2, 0, a.shape[2] % 2), mode="replicate")
    return F.avg_pool2d(a, 2)


def enlarged(a, times, h, w):
    """Bilinear, clamped at the edges, as the sampler does it."""
    return F.interpolate(a, scale_factor=times, mode="bilinear", align_corners=False)[:, :, :h, :w]


def show(x):
    """x: eight planes of cells, the four pixels, Cb, Cr less 128 over 64, and the grid. What the network is shown, and
    its third floor."""
    h, w = x.shape[2:]
    own = torch.cat([x[:, :4].mean(1, keepdim=True), x[:, 4:6]], 1) * 64
    m4 = halve(own)
    m8 = halve(m4)
    m16 = halve(m8)
    n8, n16 = enlarged(m8, 4, h, w), enlarged(m16, 8, h, w)
    o = torch.cat([squeeze(x[:, :4] * 64 - own[:, :1]), squeeze(own - n16), own[:, :1] / 64, squeeze(own - n8), x[:, 6:8],
                   torch.zeros_like(x[:, :3])], 1)
    m32 = halve(m16)
    m128 = halve(halve(m32))
    hh, ww = m8.shape[2:]
    far = torch.cat([squeeze(m8 - enlarged(m32, 4, hh, ww)), torch.zeros_like(m8[:, :1]), squeeze(m8 - enlarged(m128, 16, hh, ww)), torch.zeros_like(m8[:, :1])], 1)
    return o, far


class Layer(nn.Module):
    def __init__(self, k, ci, co, d=1, gain=0.7):
        super().__init__()
        self.k, self.ci, self.co, self.d = k, ci, co, d
        self.w = nn.Parameter(torch.randn(co, ci, k, k) * (2.0 / (k * k * ci)) ** 0.5 * gain)
        self.b = nn.Parameter(torch.zeros(co))
        self.s = nn.Parameter(torch.zeros(co))

    def forward(self, x, level):
        if self.k == 3:
            x = F.pad(x, (self.d,) * 4, mode="replicate")
        y = F.conv2d(x, self.w, dilation=self.d)
        return y + (self.b[None] + level[:, None] * self.s[None])[:, :, None, None]


def below(x):                                    # 2 x 2 cells into one, in reading order, each with its features
    if x.shape[2] % 2 or x.shape[3] % 2:
        x = F.pad(x, (0, x.shape[3] % 2, 0, x.shape[2] % 2), mode="replicate")
    return torch.cat([x[:, :, ::2, ::2], x[:, :, ::2, 1::2], x[:, :, 1::2, ::2], x[:, :, 1::2, 1::2]], 1)


class Net(nn.Module):
    def __init__(self, floors=3, dil="12421", low="124"):
        super().__init__()
        self.floors, self.dil, self.low = floors, dil, low
        L = [Layer(3, SHOWN, C1, 1, 1.0), Layer(1, 4 * C1, C2)]
        L += [Layer(3, C2, C2, int(d)) for d in dil]
        L += [Layer(1, C2, C1, gain=0.3), Layer(3, C1, C1), Layer(3, C1, 8, gain=0.05)]
        if floors == 3:
            L += [Layer(1, 4 * C2 + 8, C2)] + [Layer(3, C2, C2, int(d)) for d in low]
        self.l = nn.ModuleList(L)
        with torch.no_grad():
            self.l[len(dil) + 4].w[6:] = 0
            if floors == 3:
                self.l[-1].w *= 0.3

    def forward(self, x, level):
        """The change of each of a cell's six samples, in units of 2 codes. level: one a picture."""
        h, w = x.shape[2:]
        o, far = show(x)
        M = len(self.dil)
        e = F.relu(self.l[0](o, level))
        first = m = F.relu(self.l[1](below(e), level))
        for i in range(M):
            if self.floors == 3 and i == 2:      # the third floor hangs from the second layer and is added before the third
                T = 5 + M
                b0 = b = F.relu(self.l[T](torch.cat([below(m), far], 1), level))
                for k in range(len(self.low)):
                    b = self.l[T + 1 + k](b, level)
                    b = F.relu(b + b0 if k == len(self.low) - 1 else b)
                m = m + enlarged(b, 2, *m.shape[2:])
            m = self.l[2 + i](m, level)
            m = F.relu(m + first if i == M - 1 else m)
        u = self.l[2 + M](m, level)
        d = F.relu(self.l[3 + M](e + enlarged(u, 2, h, w), level))
        return self.l[4 + M](d, level)[:, :6]

    def save(self, path):
        with open(path, "wb") as f:
            f.write(struct.pack("<4i", MAGIC3 if self.floors == 3 else MAGIC2, C1, C2, int(self.dil)))
            if self.floors == 3:
                f.write(struct.pack("<i", int(self.low)))
            for q in self.l:                     # w[ky][kx][ci][co], the biases, what the level adds to them
                f.write(q.w.detach().float().permute(2, 3, 1, 0).contiguous().cpu().numpy().tobytes())
                f.write(q.b.detach().float().cpu().numpy().tobytes())
                f.write(q.s.detach().float().cpu().numpy().tobytes())


def load(path):
    b = open(path, "rb").read()
    head = struct.unpack("<4i", b[:16])
    at = 16
    if head[0] == MAGIC3:
        n = Net(3, str(head[3]), str(struct.unpack("<i", b[16:20])[0]))
        at = 20
    elif head[0] == MAGIC2:
        n = Net(2, str(head[3]))
    else:
        raise SystemExit(path + ": not a network of ours")
    v = np.frombuffer(b, np.float32, offset=at).copy()
    p = 0
    with torch.no_grad():
        for q in n.l:
            k = q.k * q.k * q.ci * q.co
            q.w.copy_(torch.from_numpy(v[p:p + k]).view(q.k, q.k, q.ci, q.co).permute(3, 2, 0, 1))
            q.b.copy_(torch.from_numpy(v[p + k:p + k + q.co]))
            q.s.copy_(torch.from_numpy(v[p + k + q.co:p + k + 2 * q.co]))
            p += k + 2 * q.co
    assert p == len(v), path
    return n


# ------------------------------------------------------------------------- the clips --
def grid_gate(y):
    """Whether there is a codec's grid of 8 x 8, from its corner: train.cpp's GridGate."""
    y = y.astype(np.float32)
    P = 1.0
    for a in (0, 1):
        q = y if a == 0 else y.T
        q = q[8:-8]
        x = np.arange(8, q.shape[1] - 8)
        d = np.minimum(np.abs(9 * (q[:, x] - q[:, x - 1]) - 3 * (q[:, x + 1] - q[:, x - 2])) / 64, 6).mean(0)
        m = np.array([d[(x & 7) == k].mean() for k in range(8)])
        P *= m[0] / max(m[2:7].mean(), 0.02)
    return float(np.clip((P - 1.10) / 0.20, 0, 1))


def level_of(rmse):
    return float(np.clip(np.log2(max(rmse, 0.01) / 0.7) / 3, 0, 1))


def rows(path):
    """(name, rmse, width, height, truth, decoded), planar 4:2:0 in ten bits, from any of the files clips.py writes."""
    size = os.path.getsize(path)
    a = np.memmap(path, np.uint8, "r")
    if struct.unpack("<i", a[:4].tobytes())[0] == 0x324B4244:
        w, h, n = struct.unpack("<3i", a[4:16].tobytes())
        fs, at = w * h * 3, 16
        for _ in range(n):
            if at + 20 + 2 * fs > size:
                return
            name = a[at:at + 16].tobytes().split(b"\0")[0].decode()
            yield name, struct.unpack("<f", a[at + 16:at + 20].tobytes())[0], w, h, a[at + 20:at + 20 + fs].view(np.uint16), a[at + 20 + fs:at + 20 + 2 * fs].view(np.uint16)
            at += 20 + 2 * fs
        return
    base, at = os.path.basename(path), 0
    named = base.startswith(("judge", "eval"))
    while at + 12 <= size:                       # 8 bits, whole pictures
        w, h, n = struct.unpack("<3i", a[at:at + 12].tobytes())
        at += 12
        fs = w * h * 3 // 2
        for _ in range(n):
            name = "old"
            if named:
                name = a[at:at + 16].tobytes().split(b"\0")[0].decode()
                at += 16
            if at + 2 * fs > size:
                return
            t, d = a[at:at + fs], a[at + fs:at + 2 * fs]
            at += 2 * fs
            e = t[:w * h:7].astype(np.float32) - d[:w * h:7]
            yield name, float(np.sqrt((e * e).mean())), w, h, t.astype(np.uint16) * 4, d.astype(np.uint16) * 4


def cells(yuv, h, w, x, y, H, W, grid):
    """yuv: [B, 3 h/2, w] on the card, in ten bits; the window at (x, y), H x W cells. The cells' eight planes."""
    luma = yuv[:, :h].float()
    c = yuv[:, h:].reshape(yuv.shape[0], 2, h // 2, w // 2).float()
    l = luma[:, 2 * y:2 * (y + H), 2 * x:2 * (x + W)]
    four = torch.stack([l[:, ::2, ::2], l[:, ::2, 1::2], l[:, 1::2, ::2], l[:, 1::2, 1::2]], 1)
    p = (torch.cat([four, c[:, :, y:y + H, x:x + W]], 1) - 512) / 256
    at = torch.tensor([1, 0, 0, -.5, .5, 0, 0, -1], device=yuv.device)
    gx = at[(torch.arange(W, device=yuv.device) + x) & 7][None, None, None].expand(len(p), 1, H, W)
    gy = at[(torch.arange(H, device=yuv.device) + y) & 7][None, None, :, None].expand(len(p), 1, H, W)
    g = grid.view(-1, 1, 1, 1)
    return torch.cat([p, gx * g, gy * g], 1)


def turned(x, how):
    """A picture of cells mirrored and transposed, its pixels, its grid and all: train.cpp's Turn."""
    i = [0, 1, 2, 3]
    gx, gy = x[:, 6:7], x[:, 7:8]
    if how & 1:
        x, gx, gy, i = x.flip(3), -gx.flip(3), gy.flip(3), [i[k] for k in (1, 0, 3, 2)]
    if how & 2:
        x, gx, gy, i = x.flip(2), gx.flip(2), -gy.flip(2), [i[k] for k in (2, 3, 0, 1)]
    if how & 4:
        x, gx, gy, i = x.transpose(2, 3), gy.transpose(2, 3), gx.transpose(2, 3), [i[k] for k in (0, 2, 1, 3)]
    return torch.cat([x[:, i], x[:, 4:6], gx, gy], 1)


def plane(c):                                    # the four pixels of the cells as a picture
    return F.pixel_shuffle(c, 2)


# -------------------------------------------------------------------------- the loss --
def box(a, n):                                   # a way at a time: 34 taps for 17 x 17 and not 289
    return F.avg_pool2d(F.avg_pool2d(a, (n, 1), 1, (n // 2, 0), count_include_pad=False), (1, n), 1, (0, n // 2), count_include_pad=False)


def steps(a, d):
    return a[:, :, :, d:] - a[:, :, :, :-d], a[:, :, d:] - a[:, :, :-d]


def char(v, e):
    return (v * v + e * e).sqrt() - e


KEPT = (3, 9), (5, 17)                           # a fold or a crease, two to a dozen pixels wide


def short(d, t, o, n, wide):
    """What is missing, in codes, of the relief the truth has and the decoded picture still shows: a dip or a ridge between
    n and wide pixels, as deep as the shallower of the two. The other terms fear a detail lost no more than a block left,
    and where it cannot tell one from the other a network then answers half of each: a crease two codes deep came out one."""
    of = lambda v: box(v, n) - box(v, wide)
    bt, bd = of(t), of(d)
    want = torch.minimum(bt.abs(), bd.abs()) * (bt * bd > 0)
    return char(F.relu(want - of(o) * bt.sign()), 0.1)


def losses(x, t, r, a):
    """x, t: the cells decoded and true; r: the network's answer. In codes, each weighed by how flat the truth is
    there: train.cpp's three, and the smoothed error again at the size of a codec's largest patch and of a band."""
    yo, yt = plane(x[:, :4]) * 64 + K_OUT * plane(r[:, :4]), plane(t[:, :4]) * 64
    M = a.margin
    e = yo - yt
    soft = box(yt, 5)
    sx, sy = steps(soft, 1)
    act = box(0.5 * (F.pad(sx.abs(), (0, 1)) + F.pad(sy.abs(), (0, 0, 0, 1))), 9)
    m = 1 / (0.35 + act)
    inner = lambda v: v[:, :, 2 * M:-2 * M, 2 * M:-2 * M]
    out = {}
    per = lambda v: v.mean((1, 2, 3))
    out["point"] = per(inner(m * char(e, 0.5)))
    dx, dy = steps(e, 1)
    out["grad"] = a.grad * (per(inner(m * char(F.pad(dx, (0, 1)), 0.2))) + per(inner(m * char(F.pad(dy, (0, 0, 0, 1)), 0.2))))
    low = 0
    for n, d, weight in ((5, 4, a.low), (9, 16, a.wide), (17, 32, a.wide)):
        b = box(e, n)
        mm = m if n == 5 else 1 / (0.35 + box(act, 2 * n + 1))
        bx, by = steps(b, d)
        low = low + weight * (0.5 * per(inner(mm * char(b, 0.1))) + per(inner(mm * char(F.pad(bx, (0, d)), 0.1))) + per(inner(mm * char(F.pad(by, (0, 0, 0, d)), 0.1))))
    out["low"] = low
    ec = x[:, 4:6] * 64 + K_OUT * r[:, 4:6] - t[:, 4:6] * 64
    mc = 1.5 * (0.4 + 0.6 * m[:, :, ::2, ::2])
    c = per((mc * char(ec, 0.5))[:, :, M:-M, M:-M]) * 2
    for n, d in ((5, 4), (9, 16)):
        b = box(ec, n)
        bx, by = steps(b, d)
        c = c + a.chroma * (per((mc * char(b, 0.1))[:, :, M:-M, M:-M]) + per((mc * char(F.pad(bx, (0, d)), 0.1))[:, :, M:-M, M:-M]) + per((mc * char(F.pad(by, (0, 0, 0, d)), 0.1))[:, :, M:-M, M:-M]))
    out["chroma"] = c
    hp, ht = yo - box(yo, 3), yt - box(yt, 3)
    sa, sb = (F.avg_pool2d(inner(hp) ** 2, 8) + 0.04).sqrt(), (F.avg_pool2d(inner(ht) ** 2, 8) + 0.04).sqrt()
    out["texture"] = a.tex * per(char(sa - sb, 0.1) / (0.5 + sb))
    if a.keep or a.keepc:
        k = 0
        for n, wide in KEPT:
            k = k + per(inner(m * short(plane(x[:, :4]) * 64, yt, yo, n, wide)))
        xc, tc = x[:, 4:6] * 64, t[:, 4:6] * 64
        out["kept"] = a.keep * k
        out["keptc"] = a.keepc * per((mc * short(xc, tc, xc + K_OUT * r[:, 4:6], 3, 9))[:, :, M:-M, M:-M])
    return out


# ------------------------------------------------------------------------- the scores --
def rate(y, t):
    """Of one luma, in codes: psnr; the error of flat places smoothed over 5 x 5, 17 x 17 and 49 x 49; its steps 4 apart
    (the codec's patches); the energy of the finest detail over the truth's, in the flat places and in the others."""
    e = y - t
    flat = box(0.5 * (F.pad(steps(box(t, 5), 1)[0].abs(), (0, 1)) + F.pad(steps(box(t, 5), 1)[1].abs(), (0, 0, 0, 1))), 17) < 0.35
    flat = flat & (box(t, 9) > 20)
    B = 24
    cut = lambda v: v[:, :, B:-B, B:-B]
    f = cut(flat)
    n = f.sum().clamp(min=1)
    r = [10 * torch.log10(65025 / (e * e).mean().clamp(min=1e-6))]
    for k in (5, 17, 49):
        r.append(((cut(box(e, k)) ** 2 * f).sum() / n).sqrt())
    b = box(e, 5)
    bx, by = F.pad(steps(b, 4)[0], (0, 4)), F.pad(steps(b, 4)[1], (0, 0, 0, 4))
    r.append(((cut(bx * bx + by * by) * f).sum() / n).sqrt())
    hy, ht = cut(y - box(y, 3)) ** 2, cut(t - box(t, 3)) ** 2
    r.append(((hy * f).sum() / n).sqrt())
    r.append((hy * ~f).sum() / (ht * ~f).sum().clamp(min=1e-3))
    return torch.stack(r), int(f.sum()) > 2000


def relief(y, t, n, wide):
    """How much of the truth's faint relief a plane has, 1 for all of it: where the truth bends by 0.4 to 3 codes and is
    not busy. The two sums, for the pictures to be added before the one is divided by the other."""
    B = 24
    of = lambda v: (box(v, n) - box(v, wide))[:, :, B:-B, B:-B]
    s = box(t, 5)
    calm = (box(0.5 * (F.pad(steps(s, 1)[0].abs(), (0, 1)) + F.pad(steps(s, 1)[1].abs(), (0, 0, 0, 1))), 17) < 1)[:, :, B:-B, B:-B]
    a, b = of(t), of(y)
    f = calm & (a.abs() > 0.4) & (a.abs() < 3)
    return torch.stack([(a * b * f).sum(), (a * a * f).sum()])


def apply(net, d, w, h, level, gate):
    """d: planar 4:2:0 in ten bits, on the card, [1, 3 h/2 , w]. The planes made, in codes."""
    x = cells(d, h, w, 0, 0, h // 2, w // 2, torch.tensor([gate], device=d.device))
    with torch.autocast("cuda", torch.float16):
        r = net(x, torch.tensor([level], device=d.device)).float()
    o = x[:, :6] * 64 + 128 + K_OUT * r
    o = ((o * 4).round() / 4).clamp(0, 255.75)
    return plane(o[:, :4]), o[:, 4:6]


@torch.no_grad()
def judged(net, folders, level=None, brief=False, every=1):
    sums = {}
    for folder in folders:
        for path in sorted(glob.glob(os.path.join(folder, "judge_*.bin")) + glob.glob(os.path.join(folder, "eval*.bin"))):
            for k, (name, rmse, w, h, t, d) in enumerate(rows(path)):
                if k % every or rmse < 0.05:
                    continue
                T, D = (torch.from_numpy(np.array(v).astype(np.int32)).cuda().view(1, h * 3 // 2, w) for v in (t, d))
                yt, yd = T[:, None, :h].float() / 4, D[:, None, :h].float() / 4
                y, c = apply(net, D, w, h, level_of(rmse) if level is None else level, grid_gate(np.array(d[:w * h]).reshape(h, w)))
                ct, cd = (v[:, h:].reshape(1, 2, h // 2, w // 2).float() / 4 for v in (T, D))
                (a, flat), (b, _) = rate(yd, yt), rate(y, yt)
                kept = torch.cat([relief(yd, yt, 5, 17), relief(y, yt, 5, 17)] + [relief(v.view(2, 1, h // 2, w // 2), ct.view(2, 1, h // 2, w // 2), 3, 9) for v in (cd, c)])
                pc = [10 * torch.log10(65025 / ((v - ct) ** 2).mean().clamp(min=1e-6)) for v in (cd, c)]
                group = "HDR" if name.startswith("q_") else os.path.basename(folder)
                for key in ([group] if brief else [group + " " + name, group]) + ["all"]:
                    s = sums.setdefault(key, [torch.zeros(16, device="cuda"), 0, 0, torch.zeros(8, device="cuda")])
                    s[3] += kept
                    s[0][:2] += torch.stack([a[0], b[0]])
                    s[0][2:4] += torch.stack(pc)
                    s[1] += 1
                    if flat:
                        s[0][4:16] += torch.cat([a[1:], b[1:]])
                        s[2] += 1
    print("%-22s %13s %13s | flat places: the error over 5, 17, 49 px, its steps, fine texture | texture elsewhere | faint relief, luma, chroma" % ("", "luma", "chroma"))
    for key, (s, n, f, q) in sums.items():
        v, g = (s / n).tolist(), (s / max(f, 1)).tolist()
        print("%-22s %6.2f %+5.2f  %6.2f %+5.2f | " % (key, v[0], v[1] - v[0], v[2], v[3] - v[2])
              + "  ".join("%.3f>%.3f" % (g[4 + k], g[10 + k]) for k in range(5)) + " | %.2f>%.2f | " % (g[9], g[15]) + "  ".join("%.3f>%.3f" % (q[k] / q[k + 1].clamp(min=1), q[k + 2] / q[k + 3].clamp(min=1)) for k in (0, 4)), flush=True)


# ----------------------------------------------------------------------- the training --
PW, PH = 512, 320


class Pool:
    """Windows of 512 x 320 on the card, a few replaced each iteration by a thread that reads them."""

    def __init__(self, shares, size, seed):
        self.rng = np.random.default_rng(seed)
        self.sets = []
        for s in shares:
            share, folder = s.split(":", 1)
            files = self.files(folder)
            self.sets.append((float(share), folder))
            print("%5.2f %s: %d files" % (float(share), folder, len(files)), flush=True)
        self.p = np.array([s[0] for s in self.sets])
        self.p /= self.p.sum()
        self.size = size
        self.data = torch.zeros(size, 2, PH * 3 // 2, PW, dtype=torch.int16, device="cuda")
        self.rmse, self.grid = torch.zeros(size, device="cuda"), torch.zeros(size, device="cuda")
        self.q = queue.Queue(48)
        self.stop = False
        self.threads = [threading.Thread(target=self.read, args=(seed + 1 + i,), daemon=True) for i in range(3)]
        for t in self.threads:
            t.start()
        t0 = time.time()
        for i in range(size):
            self.put(i)
        print("%d windows on the card in %.0f s" % (size, time.time() - t0), flush=True)
        self.next = 0

    @staticmethod
    def files(folder):
        return [f for p in ("open_", "soft_", "seg_") for f in sorted(glob.glob(os.path.join(folder, p + "*.bin")))]

    @staticmethod
    def places(path):
        """Where each picture of a file lies: (its error or None, width, height, bytes a sample, the truth's offset, the decoded one's)."""
        out, size = [], os.path.getsize(path)
        with open(path, "rb") as f:
            if struct.unpack("<i", f.read(4))[0] == 0x324B4244:
                w, h, n = struct.unpack("<3i", f.read(12))
                fs, at = w * h * 3, 16
                for _ in range(n):
                    f.seek(at + 16)
                    out.append((struct.unpack("<f", f.read(4))[0], w, h, 2, at + 20, at + 20 + fs))
                    at += 20 + 2 * fs
            else:                                # 8 bits, whole pictures
                at = 0
                while at + 12 <= size:
                    f.seek(at)
                    w, h, n = struct.unpack("<3i", f.read(12))
                    at += 12
                    fs = w * h * 3 // 2
                    out += [(None, w, h, 1, at + 2 * k * fs, at + (2 * k + 1) * fs) for k in range(n)]
                    at += 2 * n * fs
        return [q for q in out if q[1] >= PW and q[2] >= PH and q[5] + q[1] * q[2] * 3 // 2 * q[3] <= size and (q[0] is None or 0.2 <= q[0] <= 14)]

    def read(self, seed):
        rng = np.random.default_rng(seed)
        count, lists, known = 0, [], {}
        while not self.stop:
            if count % 500 == 0:                 # clips may still be coming
                lists = [self.files(f) for _, f in self.sets]
            count += 1
            files = lists[rng.choice(len(self.sets), p=self.p)]
            path = files[rng.integers(len(files))]
            try:
                if path not in known:
                    known[path] = self.places(path)
                if not known[path]:
                    continue
                rmse, w, h, wide, *at = known[path][rng.integers(len(known[path]))]
                x, y = int(rng.integers(0, (w - PW) // 16 + 1)) * 16, int(rng.integers(0, (h - PH) // 16 + 1)) * 16
                planes = []
                with open(path, "rb") as f:
                    for o in at:
                        f.seek(o)
                        p = np.frombuffer(f.read(w * h * 3 // 2 * wide), np.uint16 if wide == 2 else np.uint8)
                        if rmse is None:
                            planes.append(p[:w * h:7].astype(np.float32))
                        c = p[w * h:].reshape(2, h // 2, w // 2)[:, y // 2:(y + PH) // 2, x // 2:(x + PW) // 2]
                        planes.append(np.concatenate([p[:w * h].reshape(h, w)[y:y + PH, x:x + PW].reshape(-1), c.reshape(-1)]).astype(np.int16) * (1 if wide == 2 else 4))
                if rmse is None:
                    rmse = float(np.sqrt(((planes[0] - planes[2]) ** 2).mean()))
                    planes = planes[1::2]
                    if not 0.2 <= rmse <= 14:
                        continue
            except (OSError, ValueError):
                continue
            a = np.stack(planes).reshape(2, PH * 3 // 2, PW)
            self.q.put((torch.from_numpy(a), rmse, grid_gate(a[1, :PH])))

    def put(self, i):
        a, rmse, grid = self.q.get()
        self.data[i].copy_(a)
        self.rmse[i], self.grid[i] = rmse, grid

    def turn(self, n):
        for _ in range(n):
            if self.q.empty():
                return
            self.put(self.next)
            self.next = (self.next + 1) % self.size


def busy():
    """The card is somebody's: a player is up."""
    import subprocess
    r = subprocess.run(["tasklist", "/FO", "CSV", "/NH"], capture_output=True, text=True, errors="replace").stdout.lower()
    return any(p in r for p in ('"mpc-hc64.exe"', '"mpc-be64.exe"', '"mpc-hc.exe"', '"vlc.exe"', '"mpv.exe"', '"playback_test.exe"'))


def train(a):
    torch.manual_seed(a.seed)
    net = (load(a.start) if a.start else Net(a.floors, low=a.low_dil)).cuda()
    if a.start and a.floors == 3 and net.floors == 2:       # the third floor hung on a network that has two
        old, net = net, Net(3, net.dil, a.low_dil).cuda()
        with torch.no_grad():
            for q, p in zip(net.l, old.l):
                q.w.copy_(p.w), q.b.copy_(p.b), q.s.copy_(p.s)
            net.l[-1].w *= 0.05
    params = sum(p.numel() for p in net.parameters())
    pool = Pool(a.data, a.pool, a.seed)
    print("%d weights, %d floors" % (params, net.floors), flush=True)
    ema = [p.detach().clone() for p in net.parameters()]
    opt = torch.optim.Adam(net.parameters(), lr=a.lr, betas=(0.9, 0.99), fused=True)
    net_c = net.to(memory_format=torch.channels_last)
    P, B = a.patch, a.batch
    rng = np.random.default_rng(a.seed)
    began, held, seen, count = time.time(), 0.0, {}, 0
    scaler = torch.amp.GradScaler("cuda")
    first = 0
    state = a.out + ".state"
    if os.path.exists(state):
        s = torch.load(state)
        net.load_state_dict(s["net"]), opt.load_state_dict(s["opt"]), scaler.load_state_dict(s["scaler"])
        ema, first = [e.cuda() for e in s["ema"]], s["it"]
        print("taken up again at", first, flush=True)
    for it in range(first + 1, a.its + 1):
        if it % 100 == 0 and a.yield_:
            t0 = time.time()
            while busy():                        # nobody's film is to stutter for this
                if time.time() - t0 < 6:
                    print("a player is up: standing aside", flush=True)
                time.sleep(5)
            held += time.time() - t0
        prog = it / a.its
        lr = a.lr * min(1, it / 500) * (0.01 + 0.99 * 0.5 * (1 + np.cos(np.pi * prog)))
        for g in opt.param_groups:
            g["lr"] = lr
        i = torch.from_numpy(rng.integers(0, a.pool, B)).cuda()
        X, Y, how = int(rng.integers(0, (PW // 2 - P) // 2 + 1)) * 2, int(rng.integers(0, (PH // 2 - P) // 2 + 1)) * 2, int(rng.integers(8))
        clean = torch.rand(B, device="cuda") < 0.125
        grid = torch.where(clean, 0.0, pool.grid[i])
        base = (torch.log2(pool.rmse[i].clamp(min=0.01) / 0.7) / 3).clamp(0, 1)
        # The level is set once and left there, whatever the film: some are told any at all. Taught on the right one only, give or
        # take a quarter, a network does harm where the damage is slight and the level the one that ships.
        any_ = clean | (torch.rand(B, device="cuda") < a.any)
        level = torch.where(any_, torch.rand(B, device="cuda"), base + torch.rand(B, device="cuda") * 0.5 - 0.25).clamp(0, 1)
        T, D = pool.data[i, 0], pool.data[i, 1]
        t = cells(T, PH, PW, X, Y, P, P, grid)
        d = torch.where(clean.view(-1, 1, 1, 1), t, cells(D, PH, PW, X, Y, P, P, grid))
        t, d = turned(t, how), turned(d, how)
        with torch.autocast("cuda", torch.float16):
            r = net_c(d.contiguous(memory_format=torch.channels_last), level)
        parts = losses(d, t, r.float(), a)
        weight = torch.where(clean, a.clean, 1.0)
        loss = (sum(parts.values()) * weight).mean()
        opt.zero_grad(set_to_none=True)
        scaler.scale(loss).backward()
        scaler.unscale_(opt)
        torch.nn.utils.clip_grad_norm_(net.parameters(), a.clip)
        scaler.step(opt)
        scaler.update()
        with torch.no_grad():
            torch._foreach_lerp_(ema, [p.detach() for p in net.parameters()], 1 - min(0.9995, (1 + it) / (10 + it)))
        for k, v in parts.items():
            seen[k] = seen.get(k, 0) + v.detach()[~clean].mean().nan_to_num()
        count += 1
        pool.turn(a.turn)
        if it % a.say == 0 or it == a.its:
            keep = [p.detach().clone() for p in net.parameters()]
            with torch.no_grad():
                for p, e in zip(net.parameters(), ema):
                    p.copy_(e)
            net.save(a.out)
            print("%7d %6.0f s  " % (it, time.time() - began - held) + "  ".join("%s %.3f" % (k, float(v) / count) for k, v in seen.items()), flush=True)
            seen, count = {}, 0
            if a.judge and (it % (a.say * a.judge_every) == 0 or it == a.its):
                judged(net, a.judge, brief=it != a.its, every=1 if it == a.its else 2)
            with torch.no_grad():
                for p, k in zip(net.parameters(), keep):
                    p.copy_(k)
            torch.save({"net": net.state_dict(), "opt": opt.state_dict(), "scaler": scaler.state_dict(), "ema": ema, "it": it}, state)
    pool.stop = True
    os.remove(state)


@torch.no_grad()
def film(net, src, w, h, first, count, step, level, out):
    size = w * h * 3 // 2
    with open(src, "rb") as f, open(out, "wb") as o:
        for k in range(count):
            f.seek(size * (first + k * step))
            b = np.frombuffer(f.read(size), np.uint8)
            d = torch.from_numpy(b.astype(np.int32) * 4).cuda().view(1, h * 3 // 2, w)
            y, c = apply(net, d, w, h, level, grid_gate(b[:w * h].reshape(h, w).astype(np.int32) * 4))
            for v in (y, c):
                o.write((v * 4).round().short().cpu().numpy().tobytes())


def main():
    p = argparse.ArgumentParser()
    p.add_argument("mode", choices=("train", "eval", "film"))
    p.add_argument("net")
    p.add_argument("rest", nargs="*")
    p.add_argument("--level", type=float)
    p.add_argument("--from", dest="start")
    p.add_argument("--floors", type=int, default=3)
    p.add_argument("--low-dil", default="124")
    p.add_argument("--judge", action="append", default=[])
    p.add_argument("--judge-every", type=int, default=5)
    for name, value in (("lr", 2e-3), ("tex", 0.15), ("grad", 0.3), ("low", 3.0), ("wide", 1.5), ("chroma", 0.5), ("clean", 1.5), ("clip", 5.0), ("any", 0.3), ("keep", 0.0), ("keepc", 0.0)):
        p.add_argument("--" + name, type=float, default=value)
    for name, value in (("patch", 128), ("batch", 16), ("pool", 2000), ("turn", 3), ("say", 1000), ("margin", 16), ("seed", 1)):
        p.add_argument("--" + name, type=int, default=value)
    p.add_argument("--yield", dest="yield_", type=int, default=1, help="stand aside while a player is up")
    a = p.parse_args()
    torch.backends.cudnn.benchmark = True
    torch.set_num_threads(2)                     # the processor is for the clips and for whoever is at the machine
    if a.mode == "eval":
        judged(load(a.net).cuda(), a.rest, a.level)
    elif a.mode == "film":
        r = a.rest
        film(load(a.net).cuda(), r[0], *(int(v) for v in r[1:6]), float(r[6]), r[7])
    else:
        a.out, a.its, a.data = a.net, int(a.rest[0]), a.rest[1:]
        train(a)


if __name__ == "__main__":
    main()
