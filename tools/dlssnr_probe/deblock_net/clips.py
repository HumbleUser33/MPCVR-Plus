"""Real clips through real encoders, for the deblocking network: what it learns on, and what judges it.

    python clips.py learn <folder> [film segments] [--grain]
    python clips.py judge <file.bin>

A segment is 24 pictures of a film reduced to half its size, which takes its own encoder's marks
out: that is the truth. It goes through the encoders with real groups of pictures -- the B and P
ones, whose blocks are not all on the 8 x 8 grid any more -- and three pictures of each are kept
beside the truth's.

learn   ten encodings a segment, drawn at random: MPEG-2, MPEG-4, DivX 3, WMV 2, FLV, H.264, HEVC,
        AV1 and VP9, at quantizers from transparent to ruined; one in five resized after decoding,
        truth and picture alike, as a rip of a rip is. seg_NNN.bin: int32 width, height, pictures;
        then for each the truth and the decoded picture, planar 4:2:0, 8 bits. --grain: film
        segments only, with grain laid on them first, which is not damage and has to stay.
judge   fifteen encodings of fourteen moments, none within 45 s of what learn takes and four of
        them from films it never opens; a 640 x 384 window, the truth itself among them. The same
        format with a name of 16 bytes before each: train.exe eval reads it, and
        dlssnr_harness --tclean --files.

Films: upscale_refs\\film.mkv and the short ones of ..\\..\\TestBattery (CLAUDE.md says what is not in
the repository). FFmpeg on the path, and numpy.
"""
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
FILM = os.path.join(HERE, "..", "upscale_refs", "film.mkv")
OTHERS = os.path.join(HERE, "..", "..", "TestBattery")
HELD = (300, 1250, 1745, 2600, 3500, 4400, 5300, 6300, 7200, 7800)     # judge's moments of the film
HELD_OTHERS = (("01_", 6), ("02_", 12), ("03_", 8), ("04_", 15))       # and of the others
NEVER = ("01_", "02_", "03_", "04_", "07_", "13_", "25_")              # learn does not open these
N, KEEP, PER = 24, (5, 12, 20), 10
SDR = "zscale=t=linear:npl=203,tonemap=hable:desat=0,zscale=p=709:t=709:m=709:r=tv,"

JUDGES = {
    "mpeg2_q3": ["-c:v", "mpeg2video", "-qscale:v", "3", "-g", "12", "-bf", "2"],
    "mpeg2_q6": ["-c:v", "mpeg2video", "-qscale:v", "6", "-g", "12", "-bf", "2"],
    "mpeg2_q12": ["-c:v", "mpeg2video", "-qscale:v", "12", "-g", "12", "-bf", "2"],
    "xvid_q3": ["-c:v", "mpeg4", "-qscale:v", "3", "-g", "240", "-bf", "1"],
    "xvid_q6": ["-c:v", "mpeg4", "-qscale:v", "6", "-g", "240", "-bf", "1"],
    "xvid_q12": ["-c:v", "mpeg4", "-qscale:v", "12", "-g", "240", "-bf", "1"],
    "x264_20": ["-c:v", "libx264", "-crf", "20"],
    "x264_27": ["-c:v", "libx264", "-crf", "27"],
    "x264_34": ["-c:v", "libx264", "-crf", "34"],
    "x264_41": ["-c:v", "libx264", "-crf", "41"],
    "x265_22": ["-c:v", "libx265", "-crf", "22", "-x265-params", "log-level=error:pools=2"],
    "x265_29": ["-c:v", "libx265", "-crf", "29", "-x265-params", "log-level=error:pools=2"],
    "x265_36": ["-c:v", "libx265", "-crf", "36", "-x265-params", "log-level=error:pools=2"],
    "av1_40": ["-c:v", "libsvtav1", "-preset", "8", "-crf", "40"],
    "av1_55": ["-c:v", "libsvtav1", "-preset", "8", "-crf", "55"],
}


def run(args, data=None):
    r = subprocess.run(args, input=data, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=dict(os.environ, SVT_LOG="1"))
    if r.returncode:
        raise RuntimeError(" ".join(args) + "\n" + r.stderr.decode("utf-8", "replace")[-800:])
    return r.stdout


def probe(f):
    s = run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
             "stream=width,height,color_transfer:format=duration", "-of", "default=nw=1", f]).decode()
    d = dict(q.split("=", 1) for q in s.split() if "=" in q)
    return int(d["width"]), int(d["height"]), d.get("color_transfer", ""), float(d.get("duration", 0) or 0)


def truth(src, at, w, h, before="", after=""):
    raw = run(["ffmpeg", "-v", "error", "-ss", "%.3f" % at, "-i", src, "-frames:v", str(N), "-an", "-sn", "-vf",
               before + "scale=%d:%d:flags=area,format=yuv420p" % (w, h) + ("," + after if after else ""), "-f", "rawvideo", "-"])
    size = w * h * 3 // 2
    return np.frombuffer(raw, np.uint8).reshape(-1, size) if len(raw) >= N * size else None


def through(pictures, w, h, encoder, folder):
    fd, tmp = tempfile.mkstemp(suffix=".mkv", dir=folder)
    os.close(fd)
    try:
        run(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "%dx%d" % (w, h), "-r", "24",
             "-i", "-", *encoder, "-threads", "2", tmp], pictures.tobytes())
        return np.frombuffer(run(["ffmpeg", "-v", "error", "-i", tmp, "-f", "rawvideo", "-pix_fmt", "yuv420p", "-"]),
                             np.uint8).reshape(-1, w * h * 3 // 2)
    finally:
        os.remove(tmp)


def encoding(rng):
    c = rng.choice(["mpeg2", "mpeg4", "divx3", "wmv", "flv", "x264", "x264", "x265", "x265", "av1", "vp9"])
    g = str(int(rng.choice([12, 48, 250])))
    old = str(int(round(np.exp(rng.uniform(np.log(2), np.log(18))))))
    crf = lambda lo, hi: "%.1f" % rng.uniform(lo, hi)
    if c == "mpeg2":
        return ["-c:v", "mpeg2video", "-qscale:v", old, "-g", "12", "-bf", str(int(rng.integers(0, 3)))]
    if c == "mpeg4":
        return ["-c:v", "mpeg4", "-qscale:v", old, "-g", g, "-bf", str(int(rng.integers(0, 2)))]
    if c in ("divx3", "wmv", "flv"):
        return ["-c:v", {"divx3": "msmpeg4", "wmv": "wmv2", "flv": "flv"}[c], "-qscale:v", old, "-g", g]
    if c == "x264":
        return ["-c:v", "libx264", "-preset", str(rng.choice(["veryfast", "medium"])), "-crf", crf(17, 42), "-g", g]
    if c == "x265":
        return ["-c:v", "libx265", "-preset", "fast", "-crf", crf(18, 40), "-x265-params", "log-level=error:pools=2"]
    if c == "av1":
        return ["-c:v", "libsvtav1", "-preset", "9", "-crf", str(int(rng.integers(25, 62)))]
    return ["-c:v", "libvpx-vp9", "-crf", str(int(rng.integers(25, 60))), "-b:v", "0", "-cpu-used", "5", "-deadline", "realtime"]


def segment(job):
    i, src, at, w, h, before, after, folder = job
    path = os.path.join(folder, "seg_%03d.bin" % i)
    if os.path.exists(path):
        return True
    rng = np.random.default_rng(1000 + i)
    try:
        t = truth(src, at, w, h, before, after)
        if t is None:
            return False
        by_size = {}
        for _ in range(PER):
            dec = through(t, w, h, encoding(rng), folder)
            keep = [k for k in KEEP if k < len(dec)]
            a, b, W, H = t[keep], dec[keep], w, h
            if rng.random() < 0.2:
                f = rng.uniform(1.05, 1.5)
                W, H = int(w * f / 2) * 2, int(h * f / 2) * 2
                vf = "scale=%d:%d:flags=%s" % (W, H, rng.choice(["bicubic", "lanczos", "bilinear"]))
                a, b = (np.frombuffer(run(["ffmpeg", "-v", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "%dx%d" % (w, h),
                                           "-i", "-", "-vf", vf, "-f", "rawvideo", "-pix_fmt", "yuv420p", "-"], v.tobytes()),
                                      np.uint8).reshape(len(keep), -1) for v in (a, b))
            by_size.setdefault((W, H), []).extend(zip(a, b))
        for k, ((W, H), pairs) in enumerate(by_size.items()):
            with open(path if k == 0 else path[:-4] + "_%d.bin" % k, "wb") as f:
                np.array([W, H, len(pairs)], np.int32).tofile(f)
                for a, b in pairs:
                    f.write(a.tobytes())
                    f.write(b.tobytes())
        return True
    except RuntimeError as e:          # one source an encoder refuses does not stop the rest
        print("segment", i, str(e)[-300:].replace("\n", " "), flush=True)
        return False


def learn(folder, count, grain):
    os.makedirs(folder, exist_ok=True)
    rng = np.random.default_rng(77 if grain else 5)
    jobs = [(FILM, float(t), 960, 400, "", "") for t in np.sort(rng.uniform(60, 8200, count))
            if np.min(np.abs(np.array(HELD, float) - t)) > 45]
    if grain:
        # In codes of 8 bits; half a pixel of blur on some, since grain is seldom white.
        jobs = [(*j[:5], "noise=c0s=%d:c0f=t:c1s=%d:c1f=t:c2s=%d:c2f=t%s" % (a, a // 2, a // 2, ",gblur=sigma=0.5" if a % 2 else ""))
                for j, a in zip(jobs, rng.integers(3, 14, len(jobs)))]
    for name in [] if grain else sorted(os.listdir(OTHERS)):
        if name.startswith(NEVER) or name.endswith(".db"):
            continue
        f = os.path.join(OTHERS, name)
        try:
            w, h, trc, dur = probe(f)
        except (RuntimeError, KeyError, ValueError):
            continue
        s = 2 if w >= 1000 else 1.5    # small ones less, or nothing is left of the picture
        W = min(int(w / s / 2) * 2, 1280)
        H = int(h * W / w / 2) * 2
        jobs += [(f, max(1.0, dur * (0.15 + 0.3 * k)), W, H, SDR if "2084" in trc else "", "") for k in range(3)]
    with ThreadPoolExecutor(6) as ex:
        done = sum(ex.map(segment, [(i + (500 if grain else 0), *j, folder) for i, j in enumerate(jobs)]))
    print(done, "of", len(jobs), "segments")


def judge(path):
    jobs = [(FILM, t, 960, 400, "") for t in HELD]
    for start, t in HELD_OTHERS:
        name = next(n for n in os.listdir(OTHERS) if n.startswith(start))
        jobs.append((os.path.join(OTHERS, name), t, 1920, 800, "crop=3840:1600," + SDR))
    folder = os.path.dirname(os.path.abspath(path))

    def one(job):
        src, at, w, h, before = job
        t = truth(src, at, w, h, before)
        out = {"truth": t, **{n: through(t, w, h, e, folder) for n, e in JUDGES.items()}}
        y0, x0 = (h - 384) // 32 * 16, (w - 640) // 32 * 16      # on the codec's grid, the chroma's too

        def cut(p):
            c = p[w * h:].reshape(2, h // 2, w // 2)[:, y0 // 2:y0 // 2 + 192, x0 // 2:x0 // 2 + 320]
            return p[:w * h].reshape(h, w)[y0:y0 + 384, x0:x0 + 640].tobytes() + c.tobytes()

        return b"".join(n.encode().ljust(16, b"\0") + cut(t[k]) + cut(d[min(k, len(d) - 1)])
                        for n, d in out.items() for k in (6, 21))

    with ThreadPoolExecutor(5) as ex, open(path, "wb") as f:
        for block in ex.map(one, jobs):
            np.array([640, 384, 2 * (1 + len(JUDGES))], np.int32).tofile(f)
            f.write(block)
    print(len(jobs), "moments,", 1 + len(JUDGES), "pictures each, twice")


if __name__ == "__main__":
    if len(sys.argv) < 3 or sys.argv[1] not in ("learn", "judge"):
        raise SystemExit(__doc__)
    if sys.argv[1] == "judge":
        judge(sys.argv[2])
    else:
        rest = [a for a in sys.argv[3:] if not a.startswith("-")]
        learn(sys.argv[2], int(rest[0]) if rest else 90, "--grain" in sys.argv)
