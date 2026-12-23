"""The trainer's network as the filter embeds it: the same rows in half floats.

    python to_resource.py <trained.net> [..\\..\\..\\Source\\res\\deblock_net.bin]
"""
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, "..", "..", "..", "Source", "res", "deblock_net.bin")
raw = open(sys.argv[1], "rb").read()
head = np.frombuffer(raw[:16], np.int32).copy()
if head[0] != 0x324E4244:
    raise SystemExit("not a network of train.cpp's")
values = np.frombuffer(raw[16:], np.float32)
half = values.astype(np.float16)
if not np.isfinite(half).all():
    raise SystemExit("a weight half floats cannot hold")
head[0] = 0x484E4244
with open(out, "wb") as f:
    f.write(head.tobytes())
    f.write(half.tobytes())
print("%d features, %d middle layers, dilations %d: %d weights, %d bytes, off by %.1e at most"
      % (head[1], head[2], head[3], len(values), 16 + half.nbytes, np.max(np.abs(half - values))))
