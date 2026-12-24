"""The trainer's network as the filter embeds it: the same rows in half floats.

    python to_resource.py <trained.net> [..\\..\\..\\Source\\res\\deblock_net.bin]
"""
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, "..", "..", "..", "Source", "res", "deblock_net.bin")
raw = open(sys.argv[1], "rb").read()
third = raw[:4] == b"DBN4"      # with a third floor, its layers' dilations after the others'
at = 20 if third else 16
head = np.frombuffer(raw[:at], np.int32).copy()
if head[0] != 0x334E4244 and not third:
    raise SystemExit("not a network of train.cpp's nor of train_gpu.py's")
values = np.frombuffer(raw[at:], np.float32)
half = values.astype(np.float16)
if not np.isfinite(half).all():
    raise SystemExit("a weight half floats cannot hold")
head[0] = 0x584E4244 if third else 0x574E4244
with open(out, "wb") as f:
    f.write(head.tobytes())
    f.write(half.tobytes())
print("%d and %d features, dilations %d: %d weights, %d bytes, off by %.1e at most"
      % (head[1], head[2], head[3], len(values), at + half.nbytes, np.max(np.abs(half - values))))
