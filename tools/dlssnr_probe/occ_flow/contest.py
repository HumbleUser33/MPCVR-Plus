"""The contest OccFGv3's motions come from, as cs_occ3_motion.hlsl runs it: what the network is trained behind.

One motion, from the picture before to this one, for each block of 16 pixels of the picture made. Pictures are b,3,h,w in
0..1, half the size of a 1080p one; motions are in 1080p pixels, b,2,h,w, x then y."""
import torch
import torch.nn.functional as F

ROUNDS32, ROUNDS16 = 12, 2      # of settling, as to_hlsl.py writes them for the filter
PAST = 4.0                      # a point this little past an edge still counts, as the edge itself


def near(x, k):
    return F.interpolate(x, scale_factor=k, mode="nearest")


def up(x, k):
    return F.interpolate(x, scale_factor=k, mode="bilinear", align_corners=False)


def lattice(h, w, device, step=1.0, first=0.0):
    y, x = torch.meshgrid(torch.arange(h, device=device), torch.arange(w, device=device), indexing="ij")
    return torch.stack([x * step + first, y * step + first]).float()


def warp(image, flow):
    """image sampled at each place moved by flow, in the image's own pixels"""
    h, w = flow.shape[2:]
    p = lattice(h, w, flow.device)[None] + flow
    g = torch.stack([(p[:, 0] + 0.5) * 2 / image.shape[3] - 1, (p[:, 1] + 0.5) * 2 / image.shape[2] - 1], -1)
    return F.grid_sample(image, g, mode="bilinear", padding_mode="border", align_corners=False)


def medoid(k):
    """b,2,n,h,w: of n motions the one nearest all the others"""
    d = (k[:, :, :, None] - k[:, :, None]).abs().sum(1).clamp(max=24).sum(2)
    return k.gather(2, d.argmin(1, True)[:, None].expand(-1, 2, -1, -1, -1))[:, :, 0]


def strewn(n, reach, device):
    """n points over a square of half-side reach, on no lattice: kPoint of the shader"""
    i = torch.arange(n, device=device, dtype=torch.float32) + 0.5
    g = 1.32471795724
    return torch.stack([((i / g) % 1) * 2 - 1, ((i / g / g) % 1) * 2 - 1], -1) * reach


def refine(before, now, tried, t, reach, steps, cell, real, points=16):
    """tried b,k,2,hb,wb: each motion moved to where the two pictures agree best near it; and how far they still are"""
    b, k, _, hb, wb = tried.shape
    device = tried.device
    h, w = before.shape[2:]
    rh, rw = real or (2 * h, 2 * w)
    c = lattice(hb, wb, device, cell, (cell - 1) / 2).permute(1, 2, 0)
    p = (c[:, :, None] + strewn(points, reach, device)).reshape(1, hb * wb * points, 1, 2)

    def inside(q):
        return (q[..., 0] >= -PAST) & (q[..., 0] < rw + PAST) & (q[..., 1] >= -PAST) & (q[..., 1] < rh + PAST)

    def at(image, q):
        g = torch.stack([(q[..., 0] + 0.5) / w - 1, (q[..., 1] + 0.5) / h - 1], -1)
        return F.grid_sample(image, g, mode="bilinear", padding_mode="border", align_corners=False)

    def cost(m):
        j = m.shape[1]
        u = m.permute(0, 3, 4, 1, 2).reshape(b, hb * wb, 1, j, 2).expand(-1, -1, points, -1, -1).reshape(b, -1, j, 2)
        qa, qc = p - t.view(b, 1, 1, 1) * u, p + (1 - t.view(b, 1, 1, 1)) * u
        d = (at(before, qa) - at(now, qc)).abs().mean(1).clamp(max=0.25)
        n = (inside(p.expand(b, -1, j, -1)) & inside(qa) & inside(qc)).float()
        d, n = [x.view(b, hb, wb, points, j).sum(3) for x in (d * n, n)]
        return torch.where(n > points / 6, d / n.clamp(min=1), torch.full_like(d, 0.12)).permute(0, 3, 1, 2)

    best = cost(tried)
    for s in steps:
        o = torch.tensor([(1, 0), (-1, 0), (0, 1), (0, -1)], device=device, dtype=torch.float32) * s
        m = (tried[:, :, None] + o[None, None, :, :, None, None])
        e, i = cost(m.flatten(1, 2)).view(b, k, 4, hb, wb).min(2)
        moved = m.gather(2, i[:, :, None, None].expand(-1, -1, 1, 2, -1, -1))[:, :, 0]
        tried = torch.where((e < best)[:, :, None], moved, tried)
        best = torch.minimum(e, best)
    return tried, best


def settle(tried, cost, tie, rounds, tau=8.0):
    """blocks and their four neighbours settle on motions that go together (min-sum): what each then thinks of each motion"""
    b, k, _, h, w = tried.shape
    ways, back = [(0, 1), (0, -1), (1, 0), (-1, 0)], [1, 0, 3, 2]

    def beside(x, dy, dx, fill):
        return F.pad(x, (1, 1, 1, 1), value=fill)[..., 1 + dy:1 + dy + h, 1 + dx:1 + dx + w]

    apart = []
    for dy, dx in ways:
        there = beside(tried.flatten(1, 2), dy, dx, 1e6).view(b, k, 2, h, w)
        d = (tried[:, :, None] - there[:, None]).abs().sum(3)
        apart.append(tie * (d / tau).clamp(max=1) * beside(torch.ones(b, 1, h, w, device=tried.device), dy, dx, 0.0)[:, :, None])
    said = [torch.zeros_like(cost) for _ in ways]
    for _ in range(rounds):
        whole = cost + sum(said)
        new = []
        for i, (dy, dx) in enumerate(ways):
            m = (beside(whole - said[back[i]], dy, dx, 0.0)[:, None] + apart[i]).amin(2)
            new.append(m - m.amin(1, True))
        said = new
    return cost + sum(said)


def cross(r):
    return [(0, r), (r, 0), (0, -r), (-r, 0)]


FAR = [(0, 0)] + cross(1) + cross(4) + [(2, 2), (2, -2), (-2, 2), (-2, -2)]     # blocks of 32
NEAR = [(0, 0)] + cross(1) + cross(2)                                           # of 16


def around(m, ring):
    h, w = m.shape[-2:]
    r = max(max(abs(y), abs(x)) for y, x in ring)
    q = F.pad(m, (r,) * 4, mode="replicate")
    return torch.stack([q[:, :, r + y:r + y + h, r + x:r + x + w] for y, x in ring], 1)


def take(tried, belief):
    return tried.gather(1, belief.argmin(1)[:, None, None].expand(-1, 1, 2, -1, -1))[:, 0]


def with_none(tried):       # and no motion at all: a title, a channel's mark
    return torch.cat([tried, torch.zeros_like(tried[:, :1])], 1)


@torch.no_grad()
def contest(before, now, fa, fc, qa, qc, t, real=None):
    """fa: before -> now and fc: now -> before, a vector for 8 x 8 pixels; qa, qc: the same found on the pictures reduced,
    for 16 x 16; t b,1,1,1. The pictures' sizes whole numbers of blocks of 32, real: the part of them that is the film's."""
    def way(f, g, k):
        return warp(f, -t * f * k), -warp(g, -(1 - t) * g * k)
    k = [F.pixel_unshuffle(x, 4).unflatten(1, (2, 16)) for x in way(fa, fc, 1 / 8)]
    k += [F.pixel_unshuffle(x, 2).unflatten(1, (2, 4)) for x in way(qa, qc, 1 / 16)] * 2
    m = medoid(torch.cat(k, 2))

    def luma(x):
        return ((x * x.new_tensor([0.299, 0.587, 0.114]).view(1, 3, 1, 1)).sum(1, True) * 255).round() / 255
    before, now = luma(before), luma(now)
    tried, cost = refine(before, now, with_none(around(m, FAR)), t, 36.0, (3.0, 1.5, 0.75), 32, real)
    m = take(tried, settle(tried, cost, 0.034, ROUNDS32))
    tried, cost = refine(before, now, with_none(around(near(m, 2), NEAR)), t, 11.0, (1.0, 0.5), 16, real)
    return take(tried, settle(tried, cost, 0.026, ROUNDS16))
