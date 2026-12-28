"""The trainer's network as the filter embeds it: the same rows in half floats, and the shaders' copy of the weights.

    python to_resource.py <trained.net> [..\\..\\..\\Source\\res\\deblock_net.bin]

The filter's shaders have the weights written in them (cs_deblock_net.hlsl says why): Shaders\\d3d11\\deblock_net_weights.hlsli,
made here of the halves, to the bit. Of the .bin it reads the biases alone; the bench runs both ways of it and wants the
same bits (dlssnr_harness --tclean). Given the .bin itself as the trained network, only the shaders' copy is made anew.
"""
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..", "..")
out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "Source", "res", "deblock_net.bin")
raw = open(sys.argv[1], "rb").read()
if raw[:4] == b"DBNW":
    head = np.frombuffer(raw[:16], np.int32)
    half = np.frombuffer(raw[16:], np.float16)
else:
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
    if third:
        raise SystemExit("a network of three floors: the filter has no shaders for the third with their weights in them")

upper, lower, shown, dilations = int(head[1]), int(head[2]), 16, str(head[3])
if dilations != "12421":
    raise SystemExit("other dilations than compile_shaders.cmd's and build.cmd's lines for the middle layers")
layers = [(9, shown, upper), (1, 4 * upper, lower)] + [(9, lower, lower)] * len(dilations) + [(1, lower, upper), (9, upper, upper), (9, upper, 8)]
at = 0
with open(os.path.join(ROOT, "Shaders", "d3d11", "deblock_net_weights.hlsli"), "w", newline="\n") as f:
    f.write("// The deblocking network's weights, a layer at a time: made from Source/res/deblock_net.bin by\n"
            "// tools/dlssnr_probe/deblock_net/to_resource.py. Not to be edited by hand.\n")
    for i, (taps, into, outof) in enumerate(layers):
        rows = half[at:at + taps * into * outof].astype(np.float32).reshape(-1, 4)
        at += rows.size + 2 * outof
        f.write("#if LAYER == %d\nstatic const float4 weights[%d] = {\n" % (i, len(rows)))
        for r in rows:                          # as few digits as give the same float back
            f.write("{" + ",".join(np.format_float_positional(v, trim="-") if abs(v) >= 1e-4 or v == 0 else np.format_float_scientific(v, trim="-") for v in r) + "},\n")
        f.write("};\n#endif\n")
if at != half.size:
    raise SystemExit("weights left over")
