"""What OccFGv3's network learns on: moments of films, and scenes made up (scenes.py), with the vectors the filter would have.

    python windows.py films <out> <folder of films..> [--windows 60] [--seed 1] [--hold text,text] [--jobs 1]
    python windows.py vectors <out..>          the rest of what a window needs, for those that have none yet

A window is 768 x 768 pixels of five pictures in a row, 4:2:0, at the size the film has (a 4K one is reduced to 1080p, an
HDR one brought to SDR): half of them drawn at random, half the ones that move most. --hold: films whose name has one of
these are left alone, to judge on. For each window, beside <name>.json which says where it was taken:

    _p.npy   the pictures: 5, 1152, 768 (luma, then the two chromas side by side)
    _f.npy   Optical Flow's vectors for six pairs of them, PAIRS, now -> before then before -> now, measured on the whole picture
    _q.npy   the same on the window reduced four times; _g.npy between neighbours, which show the hidden picture's own motion
    _m.npy   the contest's motions, for each of the ten ways to hide one picture between two others, WAYS
    _ok.npy  how far the picture hidden is from where its time says: a film that shows a picture twice, or two steps at once,
             teaches that a motion is not what it is. Under 0.35 pixel, and 0.04 of how unlike the two halves are, it is used

FFmpeg on the path, numpy and torch. The films are read and never written."""
import argparse
import glob
import json
import os
import random
import subprocess
import threading
from concurrent.futures import ThreadPoolExecutor

import numpy as np

import vectors

SIZE = 768
PAIRS = [(0, 2), (1, 3), (2, 4), (0, 3), (1, 4), (0, 4)]
WAYS = [(0, 1), (1, 2), (2, 3), (3, 1), (3, 2), (4, 2), (4, 3), (5, 1), (5, 2), (5, 3)]     # a pair, and the picture hidden
SDR = ("zscale=t=linear:npl=203:tin=smpte2084:min=bt2020nc:pin=bt2020,format=gbrpf32le,zscale=p=bt709,"
       "tonemap=mobius:param=0.5:desat=0,zscale=t=bt709:m=bt709:r=tv,")
one_at_a_time = threading.Lock()        # the harness


def survey(folders, hold):
    films = []
    for folder in folders:
        for path in sorted(glob.glob(os.path.join(folder, "**", "*"), recursive=True)):
            if not path.lower().endswith((".mkv", ".mp4", ".m2ts", ".ts")) or any(x and x in os.path.basename(path) for x in hold):
                continue
            r = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                                "stream=width,height,color_transfer,field_order:format=duration", "-of", "json", path],
                               capture_output=True, text=True, encoding="utf-8", errors="replace")
            try:
                d = json.loads(r.stdout)
                s, length = d["streams"][0], float(d["format"]["duration"])
            except (ValueError, KeyError, IndexError):
                continue
            interlaced = s.get("field_order", "progressive") not in ("progressive", "unknown")
            if s["width"] >= 1900 and length > 400 and not interlaced and s.get("color_transfer") != "arib-std-b67":
                films.append(dict(path=path, w=s["width"], h=s["height"], hdr=s.get("color_transfer") == "smpte2084", length=length))
    return films


def moment(film, t, w, h):
    chain = ("scale=%d:%d:flags=lanczos," % (w, h) if film["w"] != w else "") + (SDR if film["hdr"] else "") + "format=yuv420p"
    try:
        d = subprocess.run(["ffmpeg", "-v", "error", "-threads", "4", "-ss", "%.3f" % t, "-i", film["path"], "-an", "-sn", "-frames:v", "5",
                            "-vf", chain, "-f", "rawvideo", "-"], capture_output=True, timeout=60).stdout
    except subprocess.TimeoutExpired:
        return None
    return np.frombuffer(d, np.uint8).reshape(5, -1) if len(d) == w * h * 3 // 2 * 5 else None


def full_range(y):
    return np.clip((y.astype(np.float32) - 16) * (255 / 219), 0, 255)


def window(film, t, w, h, r):
    d = moment(film, t, w, h)
    if d is None:
        return None
    y = d[:, :w * h].reshape(5, h, w)
    s = y[:, 4::8, 4::8].astype(np.float32)
    if s[2].std() < 6:
        return None
    step = np.abs(np.diff(s, axis=0)).mean((1, 2))
    if step.min() < 0.25 or step.max() > 28 or step.max() > 4 * step.min() + 4:
        return None             # a still, a cut, or a picture shown twice
    places = []
    for _ in range(3):          # where it moves most, of three places
        cy, cx = r.randrange(0, (h - SIZE) // 8 + 1) * 8, r.randrange(0, (w - SIZE) // 8 + 1) * 8
        a, b = [y[k, cy:cy + SIZE:8, cx:cx + SIZE:8].astype(np.float32) for k in (0, 4)]
        places.append((float(np.abs(a - b).mean()), cy, cx))
    moves, cy, cx = max(places)
    u = d[:, w * h:w * h * 5 // 4].reshape(5, h // 2, w // 2)
    v = d[:, w * h * 5 // 4:].reshape(5, h // 2, w // 2)
    p = np.zeros((5, SIZE * 3 // 2, SIZE), np.uint8)
    p[:, :SIZE] = y[:, cy:cy + SIZE, cx:cx + SIZE]
    half = (slice(None), slice(cy // 2, (cy + SIZE) // 2), slice(cx // 2, (cx + SIZE) // 2))
    p[:, SIZE:, :SIZE // 2], p[:, SIZE:, SIZE // 2:] = u[half], v[half]
    return p, vectors.reduced(full_range(y[:, :h // 2 * 2, :w // 2 * 2]), 2), dict(t=t, y=cy, x=cx, moves=moves)


def film_windows(k, film, a):
    name = os.path.join(a.out, "f%03d" % k)
    if os.path.exists(name + ".json"):
        return 0
    r = random.Random(a.seed * 1000 + k)
    w, h = (film["w"] // 2 * 2, film["h"] // 2 * 2) if film["w"] <= 2000 else (1920, int(film["h"] * 1920 / film["w"]) // 2 * 2)
    found = []
    if h >= SIZE:
        times = [r.uniform(60, film["length"] - 240) for _ in range(int(a.windows * 2.2))]
        with ThreadPoolExecutor(4) as e:
            found = [x for x in e.map(lambda t: window(film, t, w, h, r), times) if x]
    r.shuffle(found)
    half = found[:a.windows // 2]
    found = half + sorted(found[a.windows // 2:], key=lambda x: -x[2]["moves"])[:a.windows - len(half)]
    if found:
        with one_at_a_time:
            back, fore, _, _ = vectors.measure(np.concatenate([np.stack([x[1][i], x[1][j]]) for x in found for i, j in PAIRS]), w // 2, h // 2)
        n = SIZE // 8
        f = np.zeros((len(found), len(PAIRS), 4, n, n), np.int16)
        for i, x in enumerate(found):
            at = (slice(x[2]["y"] // 8, x[2]["y"] // 8 + n), slice(x[2]["x"] // 8, x[2]["x"] // 8 + n))
            for j in range(len(PAIRS)):
                q = i * len(PAIRS) + j
                f[i, j] = np.round(np.concatenate([back[q][at], fore[q][at]], -1) * 32).transpose(2, 0, 1)
        np.save(name + "_p.npy", np.stack([x[0] for x in found]))
        np.save(name + "_f.npy", f)
    json.dump([dict(film=k, w=w, h=h, **x[2]) for x in found], open(name + ".json", "w"))
    return len(found)


def finish(name):
    """the vectors on the window reduced, those between neighbours, the contest's motions, and how far each picture is from its time"""
    import torch
    from contest import contest
    from network import pictures
    p = np.load(name + "_p.npy", mmap_mode="r")
    y = full_range(p[:, :, :SIZE])
    n = len(p)
    for end, k, pairs in (("_q.npy", 4, PAIRS), ("_g.npy", 2, [(a, a + 1) for a in range(4)])):
        s = SIZE // k
        small = vectors.reduced(y, k)
        back, fore, _, _ = vectors.measure(np.concatenate([np.stack([small[i, a], small[i, b]]) for i in range(n) for a, b in pairs]), s, s)
        f = np.concatenate([back, fore], -1).reshape(n, len(pairs), s // 4, s // 4, 4).transpose(0, 1, 4, 2, 3)
        np.save(name + end, np.round(f * 32).astype(np.int16))
    f, q, g = [np.load(name + end) for end in ("_f.npy", "_q.npy", "_g.npy")]
    m = np.zeros((n, len(WAYS), 2, SIZE // 16, SIZE // 16), np.int16)
    for i in range(n):
        half = torch.nn.functional.avg_pool2d(pictures(torch.from_numpy(p[i:i + 1].copy()).cuda())[0], 2)
        before, now = half[[PAIRS[k][0] for k, _ in WAYS]], half[[PAIRS[k][1] for k, _ in WAYS]]
        v = [torch.from_numpy(z[i][[k for k, _ in WAYS], o:o + 2]).cuda().float() / d for z, o, d in ((f, 2, 16), (f, 0, 16), (q, 2, 8), (q, 0, 8))]
        t = torch.tensor([(hidden - PAIRS[k][0]) / (PAIRS[k][1] - PAIRS[k][0]) for k, hidden in WAYS]).cuda()[:, None, None, None]
        m[i] = (contest(before, now, *v, t) * 32).round().clamp(-32000, 32000).short().cpu().numpy()
    np.save(name + "_m.npy", m)
    f, g = [z[:, :, :, ::2, ::2].astype(np.float32) / 16 for z in (f, g)]
    ok = np.zeros((n, len(WAYS), 2), np.float32)
    for j, (pair, hidden) in enumerate(WAYS):
        a, c = PAIRS[pair]
        t = (hidden - a) / (c - a)
        to_a = (g[:, a] if hidden == a + 1 else f[:, PAIRS.index((a, hidden))])[:, 0:2]
        to_c = (g[:, hidden] if c == hidden + 1 else f[:, PAIRS.index((hidden, c))])[:, 2:4]
        ok[:, j, 0] = np.median(np.linalg.norm((1 - t) * to_a + t * to_c, axis=1).reshape(n, -1), -1)
        ok[:, j, 1] = np.median(np.linalg.norm(to_c - to_a, axis=1).reshape(n, -1), -1)
    np.save(name + "_ok.npy", ok)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("what", choices=("films", "vectors"))
    p.add_argument("out")
    p.add_argument("folders", nargs="*")
    p.add_argument("--windows", type=int, default=60)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--hold", default="")
    p.add_argument("--jobs", type=int, default=1)
    a = p.parse_args()
    if a.what == "films":
        os.makedirs(a.out, exist_ok=True)
        films = survey(a.folders, a.hold.split(","))
        with ThreadPoolExecutor(a.jobs) as e:
            for i, n in enumerate(e.map(lambda k: film_windows(k, films[k], a), range(len(films)))):
                print("%d of %d films, %d windows" % (i + 1, len(films), n), flush=True)
    for folder in [a.out] + (a.folders if a.what == "vectors" else []):
        for path in sorted(glob.glob(os.path.join(folder, "*.json"))):
            if json.load(open(path)) and not os.path.exists(path[:-5] + "_ok.npy"):
                finish(path[:-5])
                print(path, flush=True)
