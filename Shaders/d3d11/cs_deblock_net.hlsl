// Deblocking by a small network of our own, trained on films put through the codecs that damage
// them (tools/dlssnr_probe/deblock_net): MPEG-2, MPEG-4 and its cousins, H.264, HEVC, AV1, VP9.
//
// It works on cells of two pixels by two and their Cb and Cr, six values in and six changes out,
// so luma and chroma repair each other and every layer runs on a quarter of the pixels:
//
//   PASS 0  the cells read from the planes, and the first convolution.
//   PASS 1  a middle convolution, its taps `dilation` cells apart; the last of them has the first
//           layer's output added before it is rectified.
//   PASS 2  the last convolution, and the planes written: what was read plus the change.
//
// Two of its eight inputs say where the codec's grid runs, as cs_deblock_grid.hlsl measured it on
// this very picture: nothing where it saw none, which is how it was trained.
//
// The weights are constants, a layer a buffer: float4 rows of the four outputs of a group, by
// tap, by input. One shader then serves whatever it is trained to next.
//
// PLANES 2: Cb and Cr interleaved; 3: a plane each. FEATURES: a multiple of four.

#ifndef PASS
#define PASS 1
#endif
#ifndef PLANES
#define PLANES 2
#endif
#ifndef FEATURES
#define FEATURES 24
#endif

#define GROUPS (FEATURES / 4)
#if PASS == 1
#define GROUP 16
#else
#define GROUP 8
#endif
#if PASS == 0
#define IN_GROUPS 2
#define OUT_GROUPS GROUPS
#elif PASS == 1
#define IN_GROUPS GROUPS
#define OUT_GROUPS GROUPS
#else
#define IN_GROUPS GROUPS
#define OUT_GROUPS 2
#endif

cbuffer LayerWeights : register(b0)
{
	float4 weights[9 * IN_GROUPS * 4 * OUT_GROUPS];
	float4 biases[OUT_GROUPS];
};

cbuffer NetConstants : register(b1)
{
	int2  cells;        // the picture's, a cell for two pixels each way
	int   dilation;
	uint  addFirst;     // PASS 1: the first layer's output is added
	float strength;
	float quantStep;
	uint2 pad;
};

static const float kScale = 255.0 / 64.0;     // the network's unit is 64 codes of 8 bits, from 128
static const float kOut = 4.0 / 255.0;        // and a unit of its answer, 4 codes

#if PASS != 1
Texture2D<float> texY : register(t1);
#if PLANES == 2
Texture2D<float2> texUV : register(t2);
#else
Texture2D<float> texU : register(t2);
Texture2D<float> texV : register(t3);
#endif
SamplerState nearest : register(s0);

// The four pixels of a cell in reading order.
float4 Luma(int2 c)
{
	return texY.GatherRed(nearest, float2(2 * c + 1) / float2(2 * cells)).wzxy;
}

float2 Chroma(int2 c)
{
#if PLANES == 2
	return texUV.Load(int3(c, 0));
#else
	return float2(texU.Load(int3(c, 0)), texV.Load(int3(c, 0)));
#endif
}
#endif

#if PASS == 0

ByteAddressBuffer gridState : register(t0);
RWTexture2DArray<float4> dst : register(u0);

// A cell's word on the grid: + on the right of a line, - on its left; whole on a line of the
// chroma's blocks, half on one of the luma's alone.
float2 GridAt(int2 c, int2 phase)
{
	const int2 p = (c - phase) & 7;
	return p == 0 ? 1.0 : p == 4 ? 0.5 : p == 7 ? -1.0 : p == 3 ? -0.5 : 0.0;
}

void Input(int2 c, float gate, int2 phase, out float4 x[IN_GROUPS])
{
	x[0] = Luma(c) * kScale - 2.0;
	x[1] = float4(Chroma(c) * kScale - 2.0, gate * GridAt(c, phase));
}

#else

Texture2DArray<float4> src : register(t0);
#if PASS == 1
Texture2DArray<float4> first : register(t1);
RWTexture2DArray<float4> dst : register(u0);

// The group's cells and those its taps reach, read once: nine taps of six textures a cell
// otherwise, which was a third of the network's time. Halves, as the textures hold them.
#define APRON 3     // the widest dilation (CNetDeblock::Create refuses a wider one)
#define SIDE (GROUP + 2 * APRON)
#define COUNT (SIDE * SIDE)
groupshared uint2 cache[COUNT][IN_GROUPS];

void Fill(int2 group, uint index)
{
	[unroll] for (uint n = 0; n < (COUNT + GROUP * GROUP - 1) / (GROUP * GROUP); n++) {
		const uint i = index + n * GROUP * GROUP;
		if (i < COUNT) {
			const int2 c = clamp(group * GROUP - APRON + int2(i % SIDE, i / SIDE), 0, cells - 1);
			[unroll] for (uint g = 0; g < IN_GROUPS; g++) {
				const float4 v = src.Load(int4(c, g, 0));
				cache[i][g] = f32tof16(v.xy) | (f32tof16(v.zw) << 16);
			}
		}
	}
	GroupMemoryBarrierWithGroupSync();
}

float4 Cached(int2 at, uint g)
{
	const uint2 v = cache[at.y * SIDE + at.x][g];
	return float4(f16tof32(v), f16tof32(v >> 16));
}
#else
RWTexture2D<float> dstY : register(u0);
#if PLANES == 2
RWTexture2D<float2> dstUV : register(u1);
#else
RWTexture2D<float> dstU : register(u1);
RWTexture2D<float> dstV : register(u2);
#endif
#define VEC float
#include "clean_store.hlsli"
#endif

#endif

[numthreads(GROUP, GROUP, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint index : SV_GroupIndex)
{
#if PASS == 1
	Fill(int2(group.xy), index);
#endif
	const int2 cell = int2(id.xy);
	if (any(cell >= cells)) {
		return;
	}
#if PASS == 0
	// The chroma's lines are the cells' own; an odd luma phase falls inside a cell and says nothing.
	const float gate = asfloat(gridState.Load(16));
	const uint2 lumaPhase = gridState.Load2(8);
	const uint2 chromaPhase = gridState.Load2(32 + 8);
	const bool known = all((lumaPhase & 1) == 0);
	const int2 phase = int2(all(((chromaPhase * 2) & 7) == lumaPhase) ? chromaPhase : lumaPhase / 2);
#endif

	float4 sum[OUT_GROUPS];
	uint o;
	[unroll] for (o = 0; o < OUT_GROUPS; o++) {
		sum[o] = biases[o];
	}
	[unroll] for (int t = 0; t < 9; t++) {
		const int2 tap = int2(t % 3 - 1, t / 3 - 1) * dilation;
		float4 x[IN_GROUPS];
#if PASS == 0
		Input(clamp(cell + tap, 0, cells - 1), known ? gate : 0.0, phase, x);
#else
		[unroll] for (uint g0 = 0; g0 < IN_GROUPS; g0++) {
#if PASS == 1
			x[g0] = Cached(int2(local.xy) + APRON + tap, g0);
#else
			x[g0] = src.Load(int4(clamp(cell + tap, 0, cells - 1), g0, 0));
#endif
		}
#endif
		[unroll] for (uint g = 0; g < IN_GROUPS; g++) {
			[unroll] for (o = 0; o < OUT_GROUPS; o++) {
				const uint w = ((t * IN_GROUPS + g) * 4) * OUT_GROUPS + o;
				sum[o] += x[g].x * weights[w] + x[g].y * weights[w + OUT_GROUPS]
					+ x[g].z * weights[w + 2 * OUT_GROUPS] + x[g].w * weights[w + 3 * OUT_GROUPS];
			}
		}
	}

#if PASS == 2
	const float4 y = Luma(cell) + strength * kOut * sum[0];
	const float2 c = Chroma(cell) + strength * kOut * sum[1].xy;
	const uint2 p = id.xy * 2;
	dstY[p] = Store(y.x, p);
	dstY[p + uint2(1, 0)] = Store(y.y, p + uint2(1, 0));
	dstY[p + uint2(0, 1)] = Store(y.z, p + uint2(0, 1));
	dstY[p + uint2(1, 1)] = Store(y.w, p + uint2(1, 1));
#if PLANES == 2
	dstUV[id.xy] = float2(Store(c.x, id.xy), Store(c.y, id.xy));
#else
	dstU[id.xy] = Store(c.x, id.xy);
	dstV[id.xy] = Store(c.y, id.xy);
#endif
#else
	[unroll] for (o = 0; o < OUT_GROUPS; o++) {
#if PASS == 1
		if (addFirst) {
			sum[o] += first.Load(int4(cell, o, 0));
		}
#endif
		dst[uint3(id.xy, o)] = max(sum[o], 0.0);
	}
#endif
}
