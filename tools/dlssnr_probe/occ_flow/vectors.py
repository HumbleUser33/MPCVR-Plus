"""NVIDIA Optical Flow's vectors for pairs of pictures, by dlssnr_harness --fgdump: what the filter gives OccFGv3."""
import os
import subprocess
import tempfile
import uuid

import numpy as np

HARNESS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "dlssnr_harness.exe")


def measure(pictures, w, h):
    """pictures: 8 bits of luma, two by two, the one before then the one now, as the engine is given them.
    -> now -> before and before -> now, n,h/4,w/4,2 in pixels of theirs; and what the engine says each cost"""
    path = os.path.join(tempfile.gettempdir(), "occ_flow_" + uuid.uuid4().hex)
    pictures.tofile(path + ".r8")
    try:
        run = subprocess.run([HARNESS, "--nonr", "--fgdump", path + ".r8", path + ".flow", "--fgdumpsize", "%dx%d" % (w, h),
                              "--fgdumpgrid", "4", "--fgdumpperf", "1"], cwd=os.path.dirname(HARNESS), stdin=subprocess.DEVNULL,
                             capture_output=True, text=True, errors="replace")
        if not os.path.exists(path + ".flow") or not os.path.getsize(path + ".flow"):
            raise RuntimeError(run.stdout[-800:])
        d = np.fromfile(path + ".flow", np.uint8)
    finally:
        for end in (".r8", ".flow"):
            if os.path.exists(path + end):
                os.remove(path + end)
    gw, gh = (w + 3) // 4, (h + 3) // 4
    n = gw * gh
    d = d.reshape(-1, n * 10)

    def field(a):
        return a.copy().view(np.int16).reshape(-1, gh, gw, 2).astype(np.float32) / 32

    return field(d[:, :4 * n]), field(d[:, 4 * n:8 * n]), d[:, 8 * n:9 * n].reshape(-1, gh, gw), d[:, 9 * n:].reshape(-1, gh, gw)


def reduced(luma, k):
    """8 bits of luma k times smaller, of a multiple of k each way"""
    h, w = luma.shape[-2:]
    y = luma.astype(np.float32).reshape(*luma.shape[:-2], h // k, k, w // k, k).mean((-3, -1))
    return np.floor(y + 0.5).astype(np.uint8)
