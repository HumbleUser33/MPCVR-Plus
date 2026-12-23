"""Two folders playback_test --parity filled, picture by picture.

    python parity_compare.py <one build's> <the other's> [the list playback_test printed]

What differs is listed with its PSNR and the largest difference: nothing else is.
"""
import glob
import os
import re
import sys

import numpy as np


def read(path):
    raw = np.fromfile(path, np.uint8)
    if len(raw) < 8:
        return None
    w, h = np.frombuffer(raw[:8].tobytes(), np.int32)
    a = raw[8:8 + w * h * 4]
    return a.reshape(h, w, 4)[..., :3].astype(np.int16) if w and h and len(a) == w * h * 4 else None


names = {}
if len(sys.argv) > 3:
    for line in open(sys.argv[3], encoding="utf-8", errors="replace"):
        m = re.match(r"\s*(\d+)  (.{55}) ", line)
        if m:
            names[int(m[1])] = m[2].strip()
same = near = 0
for f in sorted(glob.glob(os.path.join(sys.argv[1], "*.bgra"))):
    base = os.path.basename(f)
    other = os.path.join(sys.argv[2], base)
    a, b = read(f), read(other) if os.path.exists(other) else None
    what = "%-60s %s" % (names.get(int(base[:3]), base[:3]), base[4:9])
    if a is None and b is None:
        print(what, "no picture in either")
    elif a is None or b is None:
        print(what, "NO PICTURE in", sys.argv[1 if a is None else 2])
    elif a.shape != b.shape:
        print(what, "ANOTHER SIZE", a.shape, b.shape)
    else:
        d = np.abs(a - b)
        if not d.any():
            same += 1
        elif d.max() <= 1:
            near += 1
        else:
            print(what, "%6.2f dB, by %d at most, %.2f %% of the values by more than 2, black %s" % (
                10 * np.log10(65025.0 / np.mean(d.astype(float) ** 2)), d.max(), 100.0 * np.mean(d > 2), "YES" if b.max() < 8 <= a.max() else "no"))
print("%d the same to the byte, %d within one level" % (same, near))
