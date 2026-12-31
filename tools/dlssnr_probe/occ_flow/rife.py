"""RIFE's motion for pairs of pictures, by dlssnr_harness --fgrifedump: what the filter gives OccFGv3 + RIFE.

It wants RIFE's runtime beside the harness and its model in models/rife, as the harness's own rows do."""
import os
import subprocess
import tempfile
import uuid

import numpy as np

from vectors import HARNESS


def measure(pictures, jobs):
    """pictures: n,h,w,3 of 8 bits, red first; jobs: (the picture before, the one after, t) each.
    -> for each, at half the pictures' size, where a point of the picture made comes from in the one before and in the one after,
    x and y each, in pixels of theirs, and what RIFE says of which of the two shows it: over nought the one before. k,5,h/2,w/2, half floats"""
    n, h, w, _ = pictures.shape
    path = os.path.join(tempfile.gettempdir(), "occ_rife_" + uuid.uuid4().hex)
    bgra = np.full((h, w, 4), 255, np.uint8)
    with open(path + ".jobs", "wb") as f:
        np.array([n, len(jobs)], np.int32).tofile(f)
        for p in pictures:
            bgra[..., :3] = p[..., ::-1]
            bgra.tofile(f)
        np.array([tuple(j) for j in jobs], np.dtype([("before", "<i4"), ("after", "<i4"), ("t", "<f4")])).tofile(f)
    try:
        run = subprocess.run([HARNESS, "--fgrifedump", path + ".jobs", path + ".motion", "--fgdumpsize", "%dx%d" % (w, h), "--nonr"],
                             cwd=os.path.dirname(HARNESS), stdin=subprocess.DEVNULL, capture_output=True, text=True, errors="replace")
        if run.returncode or not os.path.exists(path + ".motion"):
            raise RuntimeError(run.stdout[-800:])
        d = np.fromfile(path + ".motion", np.float16)
    finally:
        for end in (".jobs", ".motion"):
            if os.path.exists(path + end):
                os.remove(path + end)
    d = d.reshape(len(jobs), -1, w // 2, 4)
    rows = d.shape[1] // 2
    return np.concatenate([d[:, :rows], d[:, rows:, :, :1]], -1).transpose(0, 3, 1, 2)
