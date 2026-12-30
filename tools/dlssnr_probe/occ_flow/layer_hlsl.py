"""A trained convolution as a compute shader with its weights written in it: to_hlsl.py's.

Written as literals, and every product on a line of its own, a layer runs four to five times faster on an RTX 4060 than the same
with its weights in a buffer or an array it loops over. Values go in and out of arrays of textures, four to a layer; a group of
8 x 8 threads reads what it needs of the input once, as 16-bit floats."""
import numpy as np


def lit(v):
    return "%.6g" % float(v)


def conv(name, weights, bias, sources, stride=1, dil=1, slope=None, add=None, upadd=None, group=8, pre="", fill=None):
    """weights out,in,k,k. sources: how many layers of four values each input array has, in order. slope: the leaky ReLU's; add: an array
    added to what comes out; upadd: one half the size, enlarged and added to what goes in. fill, pre: HLSL of its own for the input's
    values at a place (float4 x[IG] from int2 p), and its declarations. -> the shader, and its products a place"""
    o, i, k, _ = weights.shape
    og, ig, r = (o + 3) // 4, (i + 3) // 4, dil * (k // 2)
    w = np.zeros((og * 4, ig * 4, k, k), np.float32)
    w[:o, :i] = weights
    b = np.zeros(og * 4, np.float32)
    b[:o] = bias
    text = ["// Generated: %s\n" % name, pre]
    if fill is None:
        fill, n, slot = "", 0, len(sources)
        for j, layers in enumerate(sources):
            text.append("Texture2DArray<float4> s%d : register(t%d);" % (j, j))
            fill += "\t[unroll] for (uint g%d = 0; g%d < %d; g%d++) x[%d + g%d] = s%d.Load(int4(p, g%d, 0));\n" % (j, j, layers, j, n, j, j, j)
            n += layers
        assert n == ig, (name, n, ig)
        if upadd:
            text.append("Texture2DArray<float4> up : register(t%d);\nSamplerState sLin : register(s0);" % slot)
            slot += 1
            fill += "\t[unroll] for (uint u = 0; u < %d; u++) x[u] += up.SampleLevel(sLin, float3((float2(p) + 0.5) / float2(size), u), 0);\n" % ig
        if add:
            text.append("Texture2DArray<float4> first : register(t%d);" % slot)
        size = "uint2 size; { uint n; s0.GetDimensions(size.x, size.y, n); }"
    else:
        size = "uint2 size; Size(size);"
    text.append("RWTexture2DArray<float4> dst : register(u0);\n#define IG %d\n#define OG %d\n#define GROUP %d\n#define STRIDE %d\n#define R %d\n"
                "#define SIDE ((GROUP - 1) * STRIDE + 1 + 2 * R)" % (ig, og, group, stride, r))
    text.append("static const float4 B[OG] = { %s };" % ", ".join("float4(%s)" % ", ".join(lit(v) for v in b[g * 4:g * 4 + 4]) for g in range(og)))
    text.append("void Cell(int2 p, uint2 size, out float4 x[IG])\n{\n%s}" % fill)
    sums = ", ".join("s%d = B[%d]" % (g, g) for g in range(og))
    if k > 1:
        text.append("""groupshared uint2 cache[SIDE * SIDE][IG];
[numthreads(GROUP, GROUP, 1)] void main(uint3 id : SV_DispatchThreadID, uint3 gr : SV_GroupID, uint3 lo : SV_GroupThreadID, uint gi : SV_GroupIndex)
{
	%s
	[loop] for (uint i = gi; i < SIDE * SIDE; i += GROUP * GROUP) {
		float4 x[IG];
		Cell(clamp(int2(gr.xy * GROUP * STRIDE) + int2(i %% SIDE, i / SIDE) - R, 0, int2(size) - 1), size, x);
		[unroll] for (uint g = 0; g < IG; g++) cache[i][g] = f32tof16(x[g].xy) | (f32tof16(x[g].zw) << 16);
	}
	GroupMemoryBarrierWithGroupSync();
	float4 %s;""" % (size, sums))
    else:
        text.append("""[numthreads(GROUP, GROUP, 1)] void main(uint3 id : SV_DispatchThreadID)
{
	%s
	if (any(id.xy >= size)) return;
	float4 xs[IG];
	Cell(int2(id.xy), size, xs);
	float4 %s;""" % (size, sums))
    for t in range(k * k):
        for g in range(ig):
            products = []
            for q in range(og):
                for c in range(4):
                    v = w[q * 4:q * 4 + 4, g * 4 + c, t // k, t % k]
                    if np.any(v):
                        products.append("s%d = mad(x.%s, float4(%s), s%d);" % (q, "xyzw"[c], ", ".join(lit(z) for z in v), q))
            if products:
                read = ("const uint2 v = cache[(lo.y * STRIDE + %d * R) * SIDE + lo.x * STRIDE + %d * R][%d]; "
                        "const float4 x = float4(f16tof32(v), f16tof32(v >> 16));" % (t // 3, t % 3, g)) if k > 1 else "const float4 x = xs[%d];" % g
                text.append("	{ " + read + "\n\t" + "\n\t".join(products) + " }")
    act = "float4 y = sum[o];"
    if slope is not None:
        act += " y = max(y, %s * y);" % lit(slope)
    if add:
        act += " y += first.Load(int4(id.xy, o, 0));"
    text.append("\tconst float4 sum[OG] = { %s };\n\t[unroll] for (uint o = 0; o < OG; o++) { %s dst[uint3(id.xy, o)] = y; }\n}"
                % (", ".join("s%d" % g for g in range(og)), act))
    return "\n".join(text) + "\n", o * i * k * k
