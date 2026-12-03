"""A film's shots and how each moves, to pick the passages the bench measures on.

    python clip_shots.py <film> [--width 480] [--from s] [--for s]

The film is decoded small (ffmpeg, grey, <width> pixels wide) and cut into shots where
the picture changes at once. In each shot every frame is registered against the one
before, cell by cell on a 4 x 4 grid: sixteen translations, by phase correlation, then the
similarity that fits them -- a shift of the whole picture and a zoom about its centre --
fitted again twice without the cells it leaves more than a pixel off. What is left after
that, block by block, says whether something moves on its own.

One line a shot: where it starts and ends (seconds), how far the picture moves a frame
(pan) and how much of that goes one way over the shot (net), how much it grows or shrinks a
frame at its corners (zoom), all in the film's own pixels, the share of cells the motion
fits (fit), and the share of blocks that move against the rest (subject). Shots under two
seconds are left out. Then the class it falls in, which is what passages are chosen by:

    still    the camera holds (pan under 0.15 px, zoom under 0.15 px a frame)
    weave    holds but for a jitter under 1 px with no direction: a film's weave
    pan      moves 0.5 px a frame or more, the same way
    shake    moves a pixel a frame or more, with no direction
    zoom     grows or shrinks 0.4 px a frame or more at the corners
    subject  still or weave, with a tenth or more of the picture moving on its own
    unsure   no motion of the whole picture fits half its cells: too fast, dark or busy

Read-only on the film; ffmpeg and ffprobe on PATH, and numpy.
"""

import subprocess
import sys

import numpy as np


def probe(film):
    out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                          "stream=width,height,r_frame_rate", "-of", "csv=p=0", film],
                         capture_output=True, text=True).stdout.strip().split(",")
    num, den = out[2].split("/")
    return int(out[0]), int(out[1]), float(num) / float(den)


def frames(film, width, start, length):
    w, h, fps = probe(film)
    sw = width
    sh = int(round(h * sw / w / 2)) * 2
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error"]
    if start:
        cmd += ["-ss", str(start)]
    cmd += ["-i", film]
    if length:
        cmd += ["-t", str(length)]
    cmd += ["-vf", f"scale={sw}:{sh}:flags=area,format=gray", "-f", "rawvideo", "-"]
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE)
    size = sw * sh
    while True:
        buf = p.stdout.read(size)
        if len(buf) < size:
            break
        yield np.frombuffer(buf, np.uint8).reshape(sh, sw).astype(np.float32) / 255.0
    p.wait()


def phase_shift(a, b):
    """The shift that brings b onto a, by phase correlation with a parabola on the peak."""
    win = np.outer(np.hanning(a.shape[0]), np.hanning(a.shape[1])).astype(np.float32)
    fa = np.fft.rfft2((a - a.mean()) * win)
    fb = np.fft.rfft2((b - b.mean()) * win)
    r = fa * np.conj(fb)
    r /= np.abs(r) + 1e-9
    c = np.fft.irfft2(r, s=a.shape)
    iy, ix = np.unravel_index(np.argmax(c), c.shape)

    def sub(cm, c0, cp):
        d = cm - 2 * c0 + cp
        return 0.0 if abs(d) < 1e-12 else 0.5 * (cm - cp) / d
    h, w = c.shape
    dy = iy + sub(c[(iy - 1) % h, ix], c[iy, ix], c[(iy + 1) % h, ix])
    dx = ix + sub(c[iy, (ix - 1) % w], c[iy, ix], c[iy, (ix + 1) % w])
    if dy > h / 2:
        dy -= h
    if dx > w / 2:
        dx -= w
    return dx, dy, float(c[iy, ix])


GRID = 4   # cells a side


def similarity(prev, cur):
    """Shift (sx, sy) and zoom s about the centre that bring prev onto cur, from a 4 x 4
    grid of cells: each cell's shift by phase correlation, then the similarity fitted to
    them, twice more without the cells it leaves more than a pixel off -- what moves on its
    own -- and the share of cells it kept."""
    h, w = cur.shape
    qh, qw = h // GRID, w // GRID
    pts, shifts = [], []
    for qy in range(GRID):
        for qx in range(GRID):
            a = cur[qy * qh:(qy + 1) * qh, qx * qw:(qx + 1) * qw]
            b = prev[qy * qh:(qy + 1) * qh, qx * qw:(qx + 1) * qw]
            dx, dy, peak = phase_shift(a, b)
            pts.append(((qx + 0.5) * qw - w / 2, (qy + 0.5) * qh - h / 2))
            shifts.append((dx, dy))
    pts = np.array(pts)
    shifts = np.array(shifts)
    keep = np.ones(len(pts), bool)
    sol = np.zeros(3)
    for _ in range(3):
        idx = np.flatnonzero(keep)
        if len(idx) < 4:
            break
        # shift_q = t + s * p_q, least squares over both axes.
        A = np.zeros((2 * len(idx), 3))
        y = np.zeros(2 * len(idx))
        for j, i in enumerate(idx):
            A[2 * j] = (1, 0, pts[i, 0])
            A[2 * j + 1] = (0, 1, pts[i, 1])
            y[2 * j], y[2 * j + 1] = shifts[i]
        sol, *_ = np.linalg.lstsq(A, y, rcond=None)
        fit = np.stack([sol[0] + sol[2] * pts[:, 0], sol[1] + sol[2] * pts[:, 1]], axis=1)
        keep = np.hypot(*(shifts - fit).T) < 1.0
    return sol[0], sol[1], sol[2], float(keep.mean())


def residual_share(prev, cur, sx, sy, s, block=16):
    """The share of blocks whose difference after the similarity passes 3 times the median."""
    h, w = cur.shape
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    cx, cy = w / 2, h / 2
    # Where each pixel of cur came from in prev: x - (t + s (x - c)).
    px = np.clip(xx - (sx + s * (xx - cx)), 0, w - 1.001)
    py = np.clip(yy - (sy + s * (yy - cy)), 0, h - 1.001)
    x0, y0 = px.astype(np.int32), py.astype(np.int32)
    fx, fy = px - x0, py - y0
    warped = ((prev[y0, x0] * (1 - fx) + prev[y0, x0 + 1] * fx) * (1 - fy)
              + (prev[y0 + 1, x0] * (1 - fx) + prev[y0 + 1, x0 + 1] * fx) * fy)
    d = (cur - warped) ** 2
    bh, bw = h // block, w // block
    m = d[:bh * block, :bw * block].reshape(bh, block, bw, block).mean(axis=(1, 3))[1:-1, 1:-1]
    med = np.median(m)
    return float((m > 3 * med + 1e-5).mean())


def main():
    args = sys.argv[1:]
    if not args:
        sys.exit(__doc__)
    film = args[0]
    width, start, length = 480, 0.0, 0.0
    if "--width" in args:
        width = int(args[args.index("--width") + 1])
    if "--from" in args:
        start = float(args[args.index("--from") + 1])
    if "--for" in args:
        length = float(args[args.index("--for") + 1])
    W, H, fps = probe(film)
    k = W / width   # the film's pixels per analysed pixel

    shots = []
    cur_shot = None
    prev = None
    n = 0
    for f in frames(film, width, start, length):
        t = start + n / fps
        if prev is not None:
            diff = float(np.abs(f - prev).mean())
            sx, sy, s, inliers = similarity(prev, f)
            cut = diff > 0.12 or (cur_shot and diff > 4 * max(cur_shot["diffs"][-1:] or [0.01]) and diff > 0.05)
            if cut:
                cur_shot = None
            else:
                if cur_shot is None:
                    cur_shot = {"start": t - 1 / fps, "pans": [], "zooms": [], "subjects": [], "diffs": [], "dirs": [],
                                "inliers": []}
                    shots.append(cur_shot)
                cur_shot["end"] = t
                corner = np.hypot(f.shape[1] / 2, f.shape[0] / 2)
                cur_shot["pans"].append(np.hypot(sx, sy) * k)
                cur_shot["dirs"].append((sx * k, sy * k))
                cur_shot["zooms"].append(abs(s) * corner * k)
                cur_shot["diffs"].append(diff)
                cur_shot["inliers"].append(inliers)
                if n % 4 == 0:
                    cur_shot["subjects"].append(residual_share(prev, f, sx, sy, s))
        prev = f
        n += 1

    print(f"{film}: {W}x{H} at {fps:.3f} fps, analysed at {width} px wide, {n} frames")
    print(f"{'start':>8} {'end':>8} {'len':>6} {'pan':>6} {'net':>6} {'zoom':>6} {'fit':>5} {'subject':>8}  class")
    for s in shots:
        length = s["end"] - s["start"]
        if length < 2.0:
            continue
        pan = float(np.median(s["pans"]))
        d = np.array(s["dirs"])
        net = float(np.hypot(*d.mean(axis=0)))   # how much of it goes one way
        zoom = float(np.median(s["zooms"]))
        subject = float(np.median(s["subjects"])) if s["subjects"] else 0.0
        fit = float(np.median(s["inliers"]))
        if fit < 0.5:
            cls = "unsure"   # no motion of the whole picture fits most of it: too fast, too dark, too busy
        elif zoom >= 0.4:
            cls = "zoom"
        elif net >= 0.5:
            cls = "pan"
        elif pan < 0.15 and zoom < 0.15:
            cls = "still"
        elif pan < 1.0:
            cls = "weave"
        else:
            cls = "shake"
        if cls in ("still", "weave") and subject >= 0.1:
            cls += "+subject"
        print(f"{s['start']:8.2f} {s['end']:8.2f} {length:6.2f} {pan:6.2f} {net:6.2f} {zoom:6.2f} {fit:5.2f} {subject:8.2f}  {cls}")


if __name__ == "__main__":
    main()
