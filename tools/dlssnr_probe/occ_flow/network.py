"""OccFGv3's network, as cs_occ3_net.hlsl and the layers of occ3_net run it.

It is given two pictures, b,3,h,w in 0..1, at the size of a 1080p one, the vectors between them and the contest's motions
(contest.py), and makes the picture at t. Motions are in pixels, before -> now, b,2,h,w; cells are of 8 x 8 pixels.

    a cell   26 motions: the contest's there and in the twelve blocks round it, Optical Flow's both ways round, there and where
             they say the cell came from, none at all, and the latter's in the four cells beside. Each is weighed by one small
             rule (cell0, cell1), told what the network sees round there (sketch .. context). The two that count are kept
    a point  one in four pixels weighs those of the four cells round it, their mean, and standing still (point0, point1). The
             three that count are kept, the points beside having their say, and the picture is drawn from the pictures whole

OccFGv3 + RIFE is the same with RIFE's motion (rife.py) among those weighed: a cell has it as each of the two pictures sees it, a
point those two and RIFE's own pair, one motion a side; and each motion is told how far it is from RIFE's, and which picture RIFE
would take. Only the two rules are others (rcell, rpoint): what is seen round a cell is OccFGv3's, and a picture RIFE has no
time for is OccFGv3's to the bit."""
import math

import torch
import torch.nn as nn
import torch.nn.functional as F

from contest import contest, lattice, near, up, warp

RING = [(0, 0)] + [(y, x) for y in (-1, 0, 1) for x in (-1, 0, 1) if y or x] + [(0, 2), (2, 0), (0, -2), (-2, 0)]
BESIDE = [(0, 2), (2, 0), (0, -2), (-2, 0)]
CONTEST, STILL, MOTIONS = 13, 17, 26
FIVE = [(0.0, 0.0), (-1.5, -0.5), (0.5, -1.5), (1.5, 0.5), (-0.5, 1.5)]
UNTOLD = 0.02               # what a motion misses by where a picture does not show it: as the best of the others, this at the least
LEAST_STILL = -6.0          # a cell that moves does not rule out that a point of it stands still
RIFES = 0.2                 # what RIFE's motion counts for at a point before it is weighed


def lg(x):
    return torch.log2(1 + x) * 0.5


def apart(a, b):
    return (a - b).norm(dim=1)


def sample(image, q, size, mode="bilinear"):
    """image at the points q, b,n,2,h,w in pixels of a picture of size (h, w) -> b,c,n,h,w"""
    b, n, _, h, w = q.shape
    g = torch.stack([(q[:, :, 0] + 0.5) * 2 / size[1] - 1, (q[:, :, 1] + 0.5) * 2 / size[0] - 1], -1).reshape(b, n * h, w, 2)
    return F.grid_sample(image, g, mode=mode, padding_mode="border", align_corners=False).view(b, -1, n, h, w)


def inside(q, real):
    return ((q[:, :, 0] >= -0.5) & (q[:, :, 0] <= real[1] - 0.5) & (q[:, :, 1] >= -0.5) & (q[:, :, 1] <= real[0] - 0.5)).float()


def told(miss, seen):
    """a motion out of sight misses by what the best of the others does: neither for nor against it"""
    least = torch.where(seen, miss, torch.full_like(miss, 9.0)).amin(1, True)
    return torch.where(seen, miss, torch.where(least < 8, least, least * 0).clamp(min=UNTOLD).expand_as(miss))


def misses(before, now, m, t, real):
    """how far from each other the two half-size pictures are in each cell under each motion, m b,k,2,h,w: four points a cell"""
    b, k, _, h, w = m.shape
    size = (8 * h, 8 * w)
    p = lattice(2 * h, 2 * w, m.device, 4, 1.5)[None, None]
    u = near(m.flatten(0, 1), 2).view(b, k, 2, 2 * h, 2 * w)
    tt = t[:, :, None]
    qa, qc = p - tt * u, p + (1 - tt) * u
    n = inside(qa, real) * inside(qc, real)
    d = (sample(before, qa, size) - sample(now, qc, size)).abs().mean(1) * n
    d, n = [F.avg_pool2d(x.view(b * k, 1, 2 * h, 2 * w), 2).view(b, k, h, w) for x in (d, n)]
    return told(d / n.clamp(min=0.25), n > 0.3)


def own(here, there, f):
    """for 4 x 4 pixels of a picture the motion it has itself, of the four cells' round it and none at all: the one that finds it
    again best in the other picture; and how well. b,3,2h,2w"""
    b, _, h, w = f.shape
    size = (8 * h, 8 * w)
    p = lattice(2 * h, 2 * w, f.device, 4, 1.5)
    c = ((p - 3.5) / 8).floor().long()
    v = [f[:, :, (c[1] + (j >> 1)).clamp(0, h - 1), (c[0] + (j & 1)).clamp(0, w - 1)] for j in range(4)]
    v = torch.stack(v + [torch.zeros_like(v[0])], 1)
    e = 0
    for o in FIVE:
        q = p[None, None] + torch.tensor(o, device=f.device).view(1, 1, 2, 1, 1)
        e = e + (sample(here, q.expand(b, -1, -1, -1, -1), size) - sample(there, v + q, size)).abs().mean(1) / 5
    e = torch.cat([e[:, :4], e[:, 4:] * 1.1 + 0.004], 1)
    e, i = e.min(1, True)
    return torch.cat([v.gather(1, i[:, :, None].expand(-1, -1, 2, -1, -1))[:, 0], e], 1)


def three(m, wa, wc, keep=3):
    """of all the motions the `keep` heaviest, those a third of a pixel apart being one, with what each picture gives for each"""
    whole = wa + wc
    left = torch.ones_like(whole)
    out = [], [], []
    for _ in range(keep):
        i = (whole * left).detach().argmax(1, True)
        first = m.gather(1, i[:, :, None].expand(-1, -1, m.shape[2], -1, -1))
        same = ((m - first).abs().amax(2) < 0.35).float() * left
        q = same * whole
        out[0].append((m * q[:, :, None]).sum(1) / (q.sum(1, True) + 1e-12))
        out[1].append((wa * same).sum(1))
        out[2].append((wc * same).sum(1))
        left = left * (1 - same)
    m, wa, wc = [torch.stack(x, 1) for x in out]
    whole = (wa + wc).sum(1, True) + 1e-9
    return m, wa / whole, wc / whole


def two(m, wa, wc):
    """of a cell's motions the two that count, each the mean of those within a pixel of the heaviest; the weights, logarithms"""
    whole, left = torch.logaddexp(wa, wc), torch.zeros_like(wa)
    none = whole.new_tensor(-40.0)
    out = [], [], []
    for _ in range(2):
        i = (whole + left).detach().argmax(1, True)
        same = ((m - m.gather(1, i[:, :, None].expand(-1, -1, 2, -1, -1))).abs().amax(2) <= 1) & (left > -1)
        p = torch.softmax(torch.where(same, whole, none), 1)
        out[0].append((m * p[:, :, None]).sum(1))
        out[1].append(torch.logsumexp(torch.where(same, wa, none), 1))
        out[2].append(torch.logsumexp(torch.where(same, wc, none), 1))
        left = torch.where(same, left.new_tensor(-60.0), left)
    return [torch.stack(x, 1) for x in out]


def conv3(i, o, stride=1, spread=1):
    return nn.Sequential(nn.Conv2d(i, o, 3, stride, spread, spread), nn.LeakyReLU(0.1, True))


class Network(nn.Module):
    def __init__(self, widths=(32, 40, 40), deep=2, sketch=16, rife=None):
        super().__init__()
        self.shape = dict(widths=widths, deep=deep, sketch=sketch, rife=rife)
        a, b, d = widths
        self.sketch0, self.sketch1 = conv3(48, sketch), nn.Conv2d(sketch, sketch, 3, 1, 1)
        self.look = conv3(2 * sketch + 30, a)
        self.down16, self.mid16, self.down32 = conv3(a, b, 2), conv3(b, b), conv3(b, d, 2)
        self.deep = nn.Sequential(*[conv3(d, d, 1, 1 + k % 2) for k in range(deep)])
        self.up16, self.join16, self.up8 = nn.Conv2d(d, b, 1), conv3(b, b), nn.Conv2d(b, a, 1)
        self.join8, self.last8 = conv3(a, a), conv3(a, a)
        self.correct = nn.Conv2d(a, 5, 3, 1, 1)         # each side's correction, and which picture shows the cell
        self.context = nn.Conv2d(a, 20, 1)              # 12 for the cell's rule, 8 for the point's
        self.cell0, self.cell1 = nn.Conv2d(28, 24, 1), nn.Conv2d(24, 3, 1)
        self.point0, self.point1 = nn.Conv2d(28, 16, 1), nn.Conv2d(16, 3, 1)
        if rife:
            self.rcell0, self.rcell1 = nn.Conv2d(32, 24, 1), nn.Conv2d(24, 3, 1)
            self.rpoint0, self.rpoint1 = nn.Conv2d(32, 16, 1), nn.Conv2d(16, 3, 1)
        if rife == "all":           # what is seen round a cell has RIFE's motion in it too
            self.rlook = nn.Conv2d(8, a, 3, 1, 1, bias=False)
            nn.init.zeros_(self.rlook.weight)
        for m in (self.correct, self.cell1, self.point1):
            nn.init.zeros_(m.weight)
            nn.init.zeros_(m.bias)

    def with_rife(self):
        """the rules that weigh RIFE's motion too begin as those that do not: told nothing more, and of no opinion"""
        with torch.no_grad():
            for name in ("cell", "point"):
                for k in "01":
                    new, old = getattr(self, "r" + name + k), getattr(self, name + k)
                    new.weight.zero_()
                    new.weight[:, :old.weight.shape[1]] = old.weight
                    new.bias.copy_(old.bias)
        return self

    def forward(self, before, now, fa, fc, t, g, real=None, r=None):
        """the cells' part. Sizes whole numbers of blocks of 32, real: the part of the pictures that is the film's. r: RIFE's motion,
        b,5,h/2,w/2 (rife.py), or none"""
        real = real or tuple(before.shape[2:])
        ha, hc = F.avg_pool2d(before, 2), F.avg_pool2d(now, 2)
        h, w = fa.shape[2:]
        ring = F.pad(g, (2,) * 4, mode="replicate")
        ring = [near(ring[:, :, 2 + y:2 + y + h // 2, 2 + x:2 + x + w // 2], 2) for y, x in RING]
        way = warp(fa, -t * fa / 8), -warp(fc, -(1 - t) * fc / 8)
        wide = [F.pad(x, (2,) * 4, mode="replicate") for x in way]
        beside = [x[:, :, 2 + dy:2 + dy + h, 2 + dx:2 + dx + w] for x in wide for dy, dx in BESIDE]
        m = torch.stack(ring + [fa, -fc, *way, torch.zeros_like(fa)] + beside, 1)
        if r is not None:
            c = F.avg_pool2d(r[:, :, 1:-1, 1:-1], 2, 4)       # the four points in the middle of a cell
            m = torch.cat([m, torch.stack([-c[:, 0:2] / t, c[:, 2:4] / (1 - t)], 1)], 1)
        e = misses(ha, hc, m, t, real)
        low, g8 = e[:, :MOTIONS].amin(1, True), ring[0]
        oa, oc = own(ha, hc, fa), own(hc, ha, fc)
        oc = torch.cat([-oc[:, :2], oc[:, 2:]], 1)

        ea, ec = [self.sketch1(self.sketch0(F.pixel_unshuffle(x, 4))) for x in (ha, hc)]
        x = [warp(ea, -t * g8 / 8), warp(ec, (1 - t) * g8 / 8), torch.stack([g8, fa, -fc, *way], 1).flatten(1, 2) / 32,
             torch.log1p((e[:, :18] - low) * 60), torch.log1p(low * 30), t.expand(-1, 1, h, w)]
        x0 = self.look[0](torch.cat(x, 1))
        if r is not None and hasattr(self, "rlook"):
            ua, uc = m[:, MOTIONS], m[:, MOTIONS + 1]
            x0 = x0 + self.rlook(torch.cat([ua / 32, uc / 32, c[:, 4:5].clamp(-8, 8) / 8, torch.log1p((e[:, MOTIONS:] - low).clamp(min=0) * 60),
                                            lg((ua - uc).norm(dim=1, keepdim=True))], 1))
        x0 = self.look[1](x0)
        x1 = self.mid16(self.down16(x0))
        x2 = self.down32(x1)
        x1 = self.join16(x1 + up(self.up16(x2 + self.deep(x2)), 2))
        y = self.last8(self.join8(x0 + up(self.up8(x1), 2)))
        fix, context = self.correct(y), self.context(y)
        lean = 0.5 * fix[:, 4:5]

        facts, first, second, low = self.cell_facts(m, e, oa, oc, context[:, :12], t, real), self.cell0, self.cell1, e.amin(1, True)
        if r is not None:
            facts = self.of_rife(facts, m, m[:, MOTIONS:MOTIONS + 1], m[:, MOTIONS + 1:], c[:, 4:5], MOTIONS)
            first, second = self.rcell0, self.rcell1
        said = second(F.leaky_relu(first(facts), 0.1)).view(-1, m.shape[1], 3, h, w)
        base = said[:, :, 0] - 2 * torch.log1p((e - low) * 60)
        wa, wc = base + said[:, :, 1], base + said[:, :, 2]
        if self.training:
            self.weighed = m, torch.softmax(wa, 1), torch.softmax(wc, 1), ha, hc, t, fix
        wa, wc = wa + lean, wc - lean
        shown = torch.logsumexp(wa, 1, True) - torch.logsumexp(wc, 1, True)
        z = torch.logsumexp(torch.cat([wa, wc], 1), 1, True)
        wa, wc = wa - z, wc - z
        self.now = dict(r=r, ha=ha, hc=hc, oa=oa, oc=oc, t=t, two=two(m, wa, wc), fix=fix[:, :4] * 8, context=context[:, 12:], real=real,
                        still=torch.cat([wa[:, STILL:STILL + 1], wc[:, STILL:STILL + 1]], 1).clamp(min=LEAST_STILL))
        return self.sides(shown)

    def cell_facts(self, m, e, oa, oc, context, t, real):
        b, k, _, h, w = m.shape
        p, tt, u = lattice(h, w, m.device)[None, None], t[:, None], m.transpose(1, 2)
        qa, qc = p - tt * m / 8, p + (1 - tt) * m / 8

        def of(o, q):           # the 4 x 4 pixels nearest the middle of where it comes from
            return sample(o, q * 2 + 0.5, (2 * h, 2 * w), "nearest")

        def in_sight(q):
            return ((q[:, :, 0] > -0.6) & (q[:, :, 0] < real[1] / 8 - 0.4) & (q[:, :, 1] > -0.6) & (q[:, :, 1] < real[0] / 8 - 0.4)).float()
        a, c = of(oa, qa), of(oc, qc)
        round_ = F.avg_pool2d(F.pad(e, (1,) * 4, mode="replicate"), 3, 1)
        found, none = torch.zeros_like(e), torch.zeros_like(e)
        found[:, CONTEST:], none[:, STILL] = 1, 1
        da, dc = lg(apart(a[:, :2], u)), lg(apart(c[:, :2], u))
        f = [lg(e * 60), lg((e - e.amin(1, True)) * 120), lg(round_ * 60), lg((round_ - round_.amin(1, True)) * 120), da, dc,
             lg(a[:, 2] * 60), lg(c[:, 2] * 60), in_sight(qa), in_sight(qc), lg(u.norm(dim=1)), lg(apart(u, u[:, :, :1])), found, none]
        more = [torch.minimum(da, dc), lg(e[:, STILL:STILL + 1] * 60).expand_as(e)]
        return torch.cat([torch.stack(f, 2), context[:, None].expand(-1, k, -1, -1, -1), torch.stack(more, 2)], 2).flatten(0, 1)

    @staticmethod
    def of_rife(facts, m, a, c, side, first):
        """what each motion is told of RIFE's: how far it is from the one each picture sees, which picture it would take, and whether it is its own"""
        b, k, _, h, w = m.shape
        its = torch.zeros_like(m[:, :, 0])
        its[:, first:] = 1
        more = [lg((m[:, :, :a.shape[2]] - a).norm(dim=2)), lg((m[:, :, -c.shape[2]:] - c).norm(dim=2)), side.clamp(-8, 8).expand(-1, k, -1, -1) * 0.25, its]
        return torch.cat([facts.view(b, k, -1, h, w), torch.stack(more, 2)], 2).flatten(0, 1)

    def sides(self, shown):
        """in training: what the cells alone say, a motion each side and the share of the picture before"""
        if not self.training:
            return None
        m, pa, pc, _, _, t, fix = self.weighed
        ma, mc = [(m * p[:, :, None]).sum(1) + fix[:, o:o + 2] * 8 for p, o in ((pa, 0), (pc, 2))]
        self.weighed = self.weighed[:6] + (ma, mc)
        return -t * ma, (1 - t) * mc, shown

    def draw(self, before, now, y0, x0, h, w):
        """h x w pixels of the picture from (y0, x0), even numbers all"""
        s = self.now
        t, size, real = s["t"], before.shape[2:], s["real"]
        b, device = before.shape[0], before.device
        # a point for 2 x 2 pixels, and two more all round, for their say
        p = lattice(h // 2 + 4, w // 2 + 4, device, 2) + torch.tensor([x0 - 3.5, y0 - 3.5], device=device).view(2, 1, 1)
        p = torch.stack([p[0].clamp(0.5, size[1] - 1.5), p[1].clamp(0.5, size[0] - 1.5)])
        m, wa, wc = self.judged(before, now, p, size, real)
        parts = []
        for dy, sy in ((-1, 0.25), (0, 0.5), (1, 0.25)):
            for dx, sx in ((-1, 0.25), (0, 0.5), (1, 0.25)):
                at = (Ellipsis, slice(1 + dy, m.shape[3] - 1 + dy), slice(1 + dx, m.shape[4] - 1 + dx))
                parts.append((m[at], wa[at] * sy * sx, wc[at] * sy * sx))
        m, wa, wc = three(*[torch.cat(x, 1) for x in zip(*parts)])
        # each pixel drawn as the four points round it say, mixed as a picture enlarged is
        q = (lattice(h, w, device) + torch.tensor([x0, y0], device=device).view(2, 1, 1))[None, None]
        rows, columns = torch.arange(h, device=device), torch.arange(w, device=device)
        out = 0
        for dy in (0, 1):
            for dx in (0, 1):
                i, j = (rows + 1) // 2 + dy, (columns + 1) // 2 + dx
                share = torch.where((rows % 2 == 0) ^ (dy == 1), 0.25, 0.75)[:, None] * torch.where((columns % 2 == 0) ^ (dx == 1), 0.25, 0.75)
                mm, a, c = [x[..., i, :][..., j] for x in (m, wa, wc)]
                out = out + share * ((sample(before, q + mm[:, :, 0:2], size) * a[:, None]).sum(2) + (sample(now, q + mm[:, :, 2:4], size) * c[:, None]).sum(2))
        return out

    def judged(self, before, now, p, size, real):
        s = self.now
        t, (both, wa2, wc2) = s["t"], s["two"]
        ha, hc, oa, oc = s["ha"], s["hc"], s["oa"], s["oc"]
        b, (h, w) = before.shape[0], both.shape[3:]
        g = (p - 3.5) / 8
        i, f = g.floor().long(), g - g.floor()
        m, la, lc, mean, still = [], [], [], 0, 0
        for j in range(4):
            y, x = (i[1] + (j >> 1)).clamp(0, h - 1), (i[0] + (j & 1)).clamp(0, w - 1)
            share = (f[0] if j & 1 else 1 - f[0]) * (f[1] if j >> 1 else 1 - f[1])
            fix = s["fix"][:, :, y, x]
            still = still + share * s["still"][:, :, y, x]
            for k in range(2):
                u = both[:, k][:, :, y, x]
                v = torch.cat([-t * (u + fix[:, 0:2]), (1 - t) * (u + fix[:, 2:4])], 1)
                a, c = wa2[:, k][:, y, x], wc2[:, k][:, y, x]
                m.append(v)
                la.append(a + torch.log(share + 1e-3))
                lc.append(c + torch.log(share + 1e-3))
                if k == 0:
                    mean = mean + share * torch.cat([v, a[:, None], c[:, None]], 1)
        m = torch.stack(m + [mean[:, :4], torch.zeros_like(mean[:, :4])], 1)       # b,10,4: where it comes from in each picture
        la, lc = torch.stack(la + [mean[:, 4], still[:, 0]], 1), torch.stack(lc + [mean[:, 5], still[:, 1]], 1)
        if s["r"] is not None:      # RIFE's own pair, then the motion of each side alone, carried on to the other
            i2 = ((p - 0.5) / 2).round().long()
            r = s["r"][:, :, i2[1].clamp(0, s["r"].shape[2] - 1), i2[0].clamp(0, s["r"].shape[3] - 1)]
            ra, rc, side = r[:, 0:2], r[:, 2:4], r[:, 4:5]
            m = torch.cat([m, torch.stack([r[:, :4], torch.cat([ra, -ra * (1 - t) / t], 1), torch.cat([-rc * t / (1 - t), rc], 1)], 1)], 1)
            la, lc = [torch.cat([x, (F.logsigmoid(y) + math.log(RIFES)).expand(-1, 3, -1, -1)], 1) for x, y in ((la, side), (lc, -side))]
        n = m.shape[1]
        qa, qc = p[None, None] + m[:, :, 0:2], p[None, None] + m[:, :, 2:4]
        u = (m[:, :, 2:4] - m[:, :, 0:2]).transpose(1, 2)
        ia, ic = inside(qa, real), inside(qc, real)
        e1 = sum((sample(before, qa + o, size) - sample(now, qc + o, size)).abs().mean(1) for o in p.new_tensor(FIVE).view(5, 1, 1, 2, 1, 1)) / 5
        e2 = (sample(ha, qa, size) - sample(hc, qc, size)).abs().mean(1)
        e3 = (sample(F.avg_pool2d(ha, 2), qa, size) - sample(F.avg_pool2d(hc, 2), qc, size)).abs().mean(1)
        e = [told(x, ia * ic > 0.5) * 255 for x in (e1, e2, e3)]
        a, c = sample(oa, qa, size, "nearest"), sample(oc, qc, size, "nearest")
        da, dc = lg(apart(a[:, :2], u)), lg(apart(c[:, :2], u))
        here = [lg(sample(o[:, :2], p[None, None].expand(b, -1, -1, -1, -1), size, "nearest").norm(dim=1)).expand_as(la) for o in (oa, oc)]
        near_y, near_x = (i[1] + (f[1] > 0.5)).clamp(0, h - 1), (i[0] + (f[0] > 0.5)).clamp(0, w - 1)
        facts = [*[lg(x) for x in e], *[lg(x - x.amin(1, True)) for x in e], da, dc, lg(a[:, 2] * 255), lg(c[:, 2] * 255), ia, ic,
                 lg(u.norm(dim=1)), lg(apart(u, u[:, :, 8:9])), la.clamp(-12, 3) * 0.25, lc.clamp(-12, 3) * 0.25]
        more = [torch.minimum(da, dc), lg(e[0][:, 9:10]).expand_as(la), *here]
        facts = torch.cat([torch.stack(facts, 2), s["context"][:, :, near_y, near_x][:, None].expand(-1, n, -1, -1, -1), torch.stack(more, 2)], 2)
        facts, first, second = facts.flatten(0, 1), self.point0, self.point1
        if s["r"] is not None:
            facts, first, second = self.of_rife(facts, m, ra[:, None], rc[:, None], side, 10), self.rpoint0, self.rpoint1
        said = second(F.leaky_relu(first(facts), 0.1)).view(b, n, 3, *p.shape[1:])
        base = said[:, :, 0] - 1.5 * lg(e[1])
        q = torch.softmax(torch.cat([base + said[:, :, 1] + la + torch.log(ia + 1e-4), base + said[:, :, 2] + lc + torch.log(ic + 1e-4)], 1), 1)
        return three(m, q[:, :n], q[:, n:])

    def lesson(self, truth, to_before, to_now, counts):
        """the cells' weighing taught by what each motion makes of the picture hidden, and their motions by the best of them"""
        m, pa, pc, ha, hc, t, ma, mc = self.weighed
        half, loss = F.avg_pool2d(truth, 2), 0
        counts = counts.view(-1, 1, 1, 1)
        for p, image, s, true, made in ((pa, ha, -t, to_before, ma), (pc, hc, 1 - t, to_now, mc)):
            with torch.no_grad():
                tried = torch.cat([m, (true / s)[:, None], made[:, None]], 1)
                b, k, _, h, w = tried.shape
                q = lattice(4 * h, 4 * w, m.device)[None, None] + near(tried.flatten(0, 1), 4).view(b, k, 2, 4 * h, 4 * w) * 0.5 * s[:, :, None]
                e = (sample(image, q, (4 * h, 4 * w)) - half[:, :, None]).abs().mean(1)
                e = F.avg_pool2d(F.pad(F.avg_pool2d(e, 4), (1,) * 4, mode="replicate"), 3, 1)
                best, i = e[:, :-1].min(1, True)
                sure = ((e[:, -1:] - best) / (best + 0.01) - 0.1).clamp(0, 1)
                best = tried.gather(1, i[:, :, None].expand(-1, -1, 2, -1, -1))[:, 0]
                e = e[:, :-2] - e[:, :-2].amin(1, True)
            loss = loss + ((p * e).sum(1, True) * counts).mean()
            loss = loss + 0.02 * (counts * sure * torch.sqrt(((made - best) * s).pow(2).sum(1, True) + 0.1)).mean()
        return loss


def make(network, before, now, fa, fc, qa, qc, t, g=None, r=None):
    """the whole picture, of any size: the vectors for 8 x 8 pixels, and for 16 x 16; RIFE's motion for 2 x 2"""
    h, w = before.shape[2:]

    def whole(x, k):
        return F.pad(x, (0, -x.shape[3] % k, 0, -x.shape[2] % k), mode="replicate")
    before, now, fa, fc = whole(before, 32), whole(now, 32), whole(fa, 4), whole(fc, 4)
    r = r if r is None else whole(r, 16)
    t = torch.full((before.shape[0], 1, 1, 1), float(t), device=before.device)
    if g is None:
        n = before.shape[2] // 16, before.shape[3] // 16
        qa, qc = [F.pad(x, (0, n[1] - x.shape[3], 0, n[0] - x.shape[2]), mode="replicate") for x in (qa, qc)]
        g = contest(F.avg_pool2d(before, 2), F.avg_pool2d(now, 2), fa, fc, qa, qc, t, (h, w))
    network(before, now, fa, fc, t, g, (h, w), r)
    return torch.cat([network.draw(before, now, y, 0, min(272, h - y), w) for y in range(0, h, 272)], 2)


def pictures(planes):
    """windows.py's 4:2:0, b,n,1.5s,s of 8 bits, as the filter has them: RGB of 8 bits, b,n,3,s,s in 0..1"""
    b, n, _, s = planes.shape
    y = (planes[:, :, :s].float() - 16) / 219
    uv = (torch.stack([planes[:, :, s:, :s // 2], planes[:, :, s:, s // 2:]], 2).float() - 128) / 224
    u, v = up(uv.flatten(0, 1), 2).view(b, n, 2, s, s).unbind(2)
    rgb = torch.stack([y + 1.5748 * v, y - 0.18732 * u - 0.46812 * v, y + 1.8556 * u], 2)
    return (rgb.clamp(0, 1) * 255).round() / 255


def products(network, w=1920, h=1080):
    """thousand million products for a picture"""
    every = dict(sketch0=(8, 2), sketch1=(8, 2), down16=(16, 1), mid16=(16, 1), join16=(16, 1), up8=(16, 1), down32=(32, 1), deep=(32, 1), up16=(32, 1),
                 cell0=(8, MOTIONS), cell1=(8, MOTIONS), point0=(2, 10), point1=(2, 10))
    n = 0
    for name, m in network.named_modules():
        if isinstance(m, nn.Conv2d):
            step, times = every.get(name.split(".")[0], (8, 1))
            n += times * m.in_channels * m.out_channels * m.kernel_size[0] ** 2 * w * h / step / step
    return n / 1e9
