"""Clips of films anyone may use, through real encoders, for the deblocking network to learn on and be judged by.

    python open_clips.py learn <folder> [segments, a share of what is listed: 1.0]
    python open_clips.py judge <folder>

clips.py's come from one film and a few short ones. These are of another kind each, read where they are, a second
at a time (Netflix Open Content, opencontent.netflix.com, Creative Commons Attribution 4.0): drawn animation and
computer images as their makers finished them, in SDR and in HDR, and pictures from a camera at 4K, uncompressed or
lightly coded, reduced to half their size or a quarter, which takes an encoder's marks out. Beside them the film of
clips.py and the HDR masters of ..\\..\\TestBattery, through the encoders it did not have.

What it adds to clips.py's soft:
- HDR10: the PQ codes themselves, ten bits, through the encoders that make such files;
- the encoders of the graphics cards (NVENC's H.264, HEVC and AV1), which most recordings and many sites use;
- what makes bands: skies (the picture blurred until nothing else is left), fades to black;
- of each picture two windows, one anywhere and one where the picture is flattest and lit.

The files are clips.py soft's, windows of 640 x 384: open_NNN.bin, and judge_1NN.bin of moments learn stays away
from. FFmpeg with NVENC on the path, and numpy.
"""
import json
import os
import sys
from concurrent.futures import ThreadPoolExecutor

import numpy as np

import clips
from clips import FILM, OTHERS, run, ten_bits, through_ten

# open_sources.json, beside this file and not in the repository: a list of
# {"name", "url", "pq", "rgb": the file is RGB, "size": the truth's, "first": reduced to this before, then enlarged (soft) or null,
#  "start", "end": seconds, "segments": how many learn takes, "judged": the moments that are judge's}
def sources():
    path = os.path.join(HERE, "open_sources.json")
    if not os.path.exists(path):
        raise SystemExit("open_sources.json is missing: the films to read, see SOURCES")
    with open(path, encoding="utf-8") as f:
        rows = json.load(f)
    RGB.update(r["url"] for r in rows if r["rgb"])
    return [(r["name"], r["url"], r["pq"], tuple(r["size"]), r["first"] and tuple(r["first"]), r["start"], r["end"], r["segments"], tuple(r["judged"])) for r in rows]


HERE = os.path.dirname(os.path.abspath(__file__))
RGB = set()
# name, file, PQ, the size of the truth, reduced to first, from and to (s), segments, moments judged
SOURCES = sources() + [("film", FILM, False, (1728, 720), (960, 400), 60, 8200, 70, ())]
N, KEEP, W, H = 30, (9, 19, 27), 640, 384
PQ_TAGS = "setparams=color_primaries=bt2020:color_trc=smpte2084:colorspace=%s:range=%s,"
QUIET = ["-x265-params", "log-level=error:pools=4"]
HDR10 = ["-color_primaries", "bt2020", "-color_trc", "smpte2084", "-colorspace", "bt2020nc"]


def read(src, at, pq, size, first, sdr):
    """The truth: N pictures, 4:2:0, ten bits in uint16. sdr: a PQ source brought to it."""
    vf = "scale=%d:%d:flags=area:out_range=tv," % (first or size)
    if first:
        vf += "scale=%d:%d:flags=lanczos," % size
    if pq and sdr:
        rgb = src in RGB
        vf = PQ_TAGS % (("gbr", "pc") if rgb else ("bt2020nc", "tv")) + clips.SDR + vf
    raw = run(["ffmpeg", "-v", "error", "-ss", "%.3f" % at, "-i", src, "-frames:v", str(N), "-an", "-sn", "-vf", vf + "format=yuv420p10le",
               "-f", "rawvideo", "-"])
    return ten_bits(raw, *size)


def blur(a, sigma):
    """Of a plane, by its spectrum: as wide as one likes for the price of one."""
    fy, fx = np.fft.fftfreq(2 * a.shape[0])[:, None], np.fft.rfftfreq(2 * a.shape[1])[None]
    b = np.pad(a, ((0, a.shape[0]), (0, a.shape[1])), "symmetric")
    return np.fft.irfft2(np.fft.rfft2(b) * np.exp(-2 * (np.pi * sigma) ** 2 * (fx * fx + fy * fy)), b.shape)[:a.shape[0], :a.shape[1]]


def change(t, w, h, rng):
    """Some of the segments made into what a codec finds hardest."""
    how = rng.choice(["", "sky", "fade", "grain"], p=[.62, .14, .10, .14])
    if not how:
        return t, how
    o = t.astype(np.float32)
    y, c = o[:, :w * h].reshape(-1, h, w), o[:, w * h:].reshape(-1, h // 2, w // 2)
    if how == "sky":
        s = float(np.exp(rng.uniform(np.log(12), np.log(60))))
        noise = rng.choice([0, 0, 1.0, 2.5])
        for k in range(len(y)):
            y[k] = blur(y[k], s)
        for k in range(len(c)):
            c[k] = blur(c[k], s / 2)
        if noise:
            y += rng.normal(0, noise, y.shape)
    elif how == "fade":
        f = np.linspace(1, rng.uniform(0.05, 0.4), len(y))[:, None, None]
        y[:] = 64 + (y - 64) * f
        c[:] = 512 + (c - 512) * np.repeat(f, 2, 0)
    else:
        g = rng.normal(0, 1, y.shape).astype(np.float32)
        g = (g + np.roll(g, 1, 1) + np.roll(g, 1, 2) + np.roll(g, (1, 1), (1, 2))) / 2 if rng.random() < .6 else g
        y += g * rng.uniform(3, 11)     # 0.7 to 2.7 codes of 8 bits
    return np.clip(np.round(o), 0, 1023).astype(np.uint16), how


def encoder(rng, pq):
    ten = "yuv420p10le"
    if pq:
        c = rng.choice(["x265"] * 4 + ["nvhevc"] * 2 + ["av1", "nvav1"])
        deep = True
    else:
        c = rng.choice(["x265"] * 4 + ["nvhevc"] * 2 + ["x264"] * 3 + ["nvh264"] * 2 + ["av1", "nvav1", "vp9", "mpeg2", "mpeg4"])
        deep = c in ("x265", "nvhevc", "nvav1") and rng.random() < .3
    fmt = ten if deep else "yuv420p"
    tag = HDR10 if pq else []
    crf = lambda lo, hi: "%.1f" % rng.uniform(lo, hi)
    whole = lambda lo, hi: str(int(rng.integers(lo, hi)))
    if c == "x265":
        args = ["-c:v", "libx265", "-pix_fmt", fmt, "-preset", str(rng.choice(["fast", "medium", "slow"], p=[.45, .4, .15])), "-crf", crf(19, 36), *QUIET]
    elif c == "nvhevc":
        args = ["-c:v", "hevc_nvenc", "-pix_fmt", "p010le" if deep else fmt, "-preset", str(rng.choice(["p2", "p4", "p6"])), "-rc", "constqp", "-qp", whole(23, 41), "-bf", whole(0, 4)]
    elif c == "x264":
        args = ["-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", str(rng.choice(["veryfast", "medium"])), "-crf", crf(19, 38)]
    elif c == "nvh264":
        args = ["-c:v", "h264_nvenc", "-pix_fmt", "yuv420p", "-preset", str(rng.choice(["p2", "p4", "p6"])), "-rc", "constqp", "-qp", whole(22, 40), "-bf", whole(0, 3)]
    elif c == "av1":
        args = ["-c:v", "libsvtav1", "-pix_fmt", ten, "-preset", "9", "-crf", whole(28, 60)]
    elif c == "nvav1":
        args = ["-c:v", "av1_nvenc", "-pix_fmt", "p010le" if deep else "yuv420p", "-preset", "p4", "-rc", "constqp", "-qp", whole(70, 200)]
    elif c == "vp9":
        args = ["-c:v", "libvpx-vp9", "-pix_fmt", "yuv420p", "-crf", whole(28, 56), "-b:v", "0", "-cpu-used", "5", "-deadline", "realtime"]
    elif c == "mpeg2":
        args = ["-c:v", "mpeg2video", "-pix_fmt", "yuv420p", "-qscale:v", whole(2, 14), "-g", "12", "-bf", "2"]
    else:
        args = ["-c:v", "mpeg4", "-pix_fmt", "yuv420p", "-qscale:v", whole(2, 14), "-g", "240", "-bf", "1"]
    return ("q_" if pq else "") + c, args + tag


JUDGES = {
    False: [("x265_24", ["-c:v", "libx265", "-pix_fmt", "yuv420p", "-crf", "24", *QUIET]), ("x265_30", ["-c:v", "libx265", "-pix_fmt", "yuv420p", "-crf", "30", *QUIET]),
            ("nvhevc_32", ["-c:v", "hevc_nvenc", "-pix_fmt", "yuv420p", "-preset", "p4", "-rc", "constqp", "-qp", "32"]),
            ("x264_28", ["-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf", "28"]), ("av1_48", ["-c:v", "libsvtav1", "-pix_fmt", "yuv420p10le", "-preset", "9", "-crf", "48"])],
    True: [("q_x265_24", ["-c:v", "libx265", "-pix_fmt", "yuv420p10le", "-crf", "24", *QUIET, *HDR10]), ("q_x265_30", ["-c:v", "libx265", "-pix_fmt", "yuv420p10le", "-crf", "30", *QUIET, *HDR10]),
           ("q_nvhevc_32", ["-c:v", "hevc_nvenc", "-pix_fmt", "p010le", "-preset", "p4", "-rc", "constqp", "-qp", "32", *HDR10]),
           ("q_av1_48", ["-c:v", "libsvtav1", "-pix_fmt", "yuv420p10le", "-preset", "9", "-crf", "48", *HDR10])],
}


def windows(y, w, h, rng):
    """One window anywhere and the flattest that is lit, on the lines of 64 a codec's largest blocks stand on."""
    xs, ys = (w - W) // 64 + 1, (h - H) // 64 + 1
    any_ = (int(rng.integers(0, xs)) * 64, int(rng.integers(0, ys)) * 64)
    s = y[:h // 8 * 8, :w // 8 * 8].reshape(h // 8, 8, w // 8, 8).mean((1, 3)).astype(np.float32)
    act = np.minimum(np.abs(np.diff(s, axis=1, append=s[:, -1:])) + np.abs(np.diff(s, axis=0, append=s[-1:])), 24) + 30 * (s < 90)
    best, cost = any_, 1e9
    for j in range(ys):
        for i in range(xs):
            v = act[j * 8:j * 8 + H // 8, i * 8:i * 8 + W // 8].mean() + rng.uniform(0, 1.5)
            if v < cost:
                best, cost = (i * 64, j * 64), v
    return [any_, best]


def cut(p, w, h, x, y):
    c = p[w * h:].reshape(2, h // 2, w // 2)[:, y // 2:(y + H) // 2, x // 2:(x + W) // 2]
    return p[:w * h].reshape(h, w)[y:y + H, x:x + W].tobytes() + c.tobytes()


def segment(job):
    number, (name, src, pq, size, first, *_), at, folder, judged = job
    path = os.path.join(folder, ("judge_%03d.bin" if judged else "open_%03d.bin") % number)
    if os.path.exists(path):
        return 0
    rng = np.random.default_rng(40000 + number)
    w, h = size
    try:
        keep_pq = pq and (judged or rng.random() < .5)
        t = read(src, at, pq, size, first, not keep_pq)
        if len(t) < N:
            print("segment", number, name, "short:", len(t), flush=True)
            return 0
        how = ""
        if not judged:
            t, how = change(t, w, h, rng)
        rows = []
        for plan in (JUDGES[keep_pq] if judged else [None] * 8):
            what, args = plan or encoder(rng, keep_pq)
            d = t
            if not judged and not keep_pq and rng.random() < .25:      # broadcast first
                d = through_ten(d, w, h, clips.broadcast(np.random.default_rng(rng.integers(1 << 30)))[1] or ["-c:v", "h264_nvenc", "-pix_fmt", "yuv420p", "-qp", "26"])
            d = through_ten(d, w, h, args)
            for k in KEEP:
                if k >= len(d):
                    continue
                e = (t[k][:w * h].astype(np.float32) - d[k][:w * h]) / 4
                rmse = float(np.sqrt(np.mean(e * e)))
                places = windows(t[k][:w * h].reshape(h, w), w, h, np.random.default_rng(number * 100 + k) if judged else rng)
                for x, y in places[1:] if judged else places:
                    rows.append((what if judged else what + how).encode()[:15].ljust(16, b"\0") + np.float32(rmse).tobytes() + cut(t[k], w, h, x, y) + cut(d[k], w, h, x, y))
        with open(path + ".part", "wb") as f:
            np.array([0x324B4244, W, H, len(rows)], np.int32).tofile(f)
            f.writelines(rows)
        os.replace(path + ".part", path)
        return len(rows)
    except RuntimeError as e:
        print("segment", number, name, str(e)[-260:].replace("\n", " "), flush=True)
        return 0


def main(folder, share, judged):
    os.makedirs(folder, exist_ok=True)
    rng = np.random.default_rng(12)
    jobs = []
    for s, source in enumerate(SOURCES):
        name, _, _, _, _, lo, hi, count, held = source
        if judged:
            jobs += [(100 + 10 * s + i, source, t, folder, True) for i, t in enumerate(held)]
            continue
        away = np.array(clips.HELD if name == "film" else held or (-1e9,), float)
        near = 45 if name == "film" else 6
        times = [t for t in np.sort(rng.uniform(lo, hi, 4 * count)) if np.min(np.abs(away - t)) > near]
        times = [times[int(k)] for k in np.linspace(0, len(times) - 1, max(1, round(count * share)))]
        jobs += [(1000 * (s + 1) + i, source, float(t), folder, False) for i, t in enumerate(times)]
    if not judged:
        n = 9000
        for name in sorted(os.listdir(OTHERS)):
            if name[:3] in ("01_", "02_", "04_", "05_"):     # HDR masters; 05 at its own size
                size = {"01_": (1920, 800), "02_": (1920, 800), "04_": (1920, 1080), "05_": (1920, 800)}[name[:3]]
                for k in range(3):
                    jobs.append((n, ("hdr", os.path.join(OTHERS, name), True, size, None), 3.0 + 9.0 * k, folder, False))
                    n += 1
    order = np.random.default_rng(5).permutation(len(jobs))      # a run cut short has some of everything
    with ThreadPoolExecutor(5) as ex:
        done = 0
        for i, rows in enumerate(ex.map(segment, [jobs[k] for k in order])):
            done += rows
            if i % 10 == 9:
                print(i + 1, "of", len(jobs), "segments,", done, "windows", flush=True)
    print(len(jobs), "segments,", done, "windows")


if __name__ == "__main__":
    if len(sys.argv) < 3 or sys.argv[1] not in ("learn", "judge"):
        raise SystemExit(__doc__)
    main(sys.argv[2], float(sys.argv[3]) if len(sys.argv) > 3 else 1.0, sys.argv[1] == "judge")
