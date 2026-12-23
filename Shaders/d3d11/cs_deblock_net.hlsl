// Deblocking by a small network of our own, trained on films put through the codecs that damage
// them (tools/dlssnr_probe/deblock_net): HEVC, H.264, AV1 and VP9 at a television's or a small
// file's rate, once or one after the other, MPEG-2, MPEG-4 and its cousins.
//
// Such a codec works on blocks of 32 and 64 pixels, whose own filter has hidden the seams: what is
// left is a door or a cheek made of flat patches a code or two apart. A network that sees 18 pixels
// round it cannot tell one from the picture. So it works on two floors: cells of two pixels by two
// and their Cb and Cr, luma and chroma repairing each other, and a floor of 2 x 2 cells where most of
// its layers are, and from where a pixel sees 40 on every side.
//
//   MEANS   the mean of 4 x 4 cells, and HALVE that of 8 x 8, which a cell is compared with.
//   FIRST   the cells read from the planes and shown as differences, and the first convolution.
//   DOWN    2 x 2 cells into one of the lower floor.
//   MIDDLE  a convolution there, its taps `dilation` apart; the last has the floor's first features
//           added before it is rectified.
//   UP      back to the upper floor's count of features.
//   JOIN    the lower floor enlarged and added to the first layer's, and a convolution.
//   LAST    the last one, and the planes written: what was read plus the change.
//
// A block one code off is nothing beside the picture's own range, so the network is shown differences,
// in codes and squeezed past 8 of them: each pixel from its cell's mean, that mean and the colours from
// the means round them. Two of its inputs say where the codec's 8 x 8 grid runs, as cs_deblock_grid.hlsl
// measured it on this very picture: nothing where it saw none, which is how it was trained.
//
// The weights are constants, a layer a buffer: float4 rows of the four outputs of a group, by tap, by
// input. The biases come with each picture's constants: they are what the level moves, from a film
// hardly damaged to a ruined one, as the network was taught.
//
// PLANES 2: Cb and Cr interleaved; 3: a plane each.

#define PASS_MEANS 0
#define PASS_HALVE 1
#define PASS_FIRST 2
#define PASS_DOWN 3
#define PASS_MIDDLE 4
#define PASS_UP 5
#define PASS_JOIN 6
#define PASS_LAST 7

#ifndef PASS
#define PASS PASS_MIDDLE
#endif
#ifndef PLANES
#define PLANES 2
#endif

#define UPPER 6             // features of each floor, in fours
#define LOWER 8
#define SHOWN 4             // what a cell is shown by, in fours

#if PASS == PASS_FIRST
#define IN_GROUPS SHOWN
#define OUT_GROUPS UPPER
#define TAPS 9
#elif PASS == PASS_DOWN
#define IN_GROUPS (4 * UPPER)
#define OUT_GROUPS LOWER
#define TAPS 1
#elif PASS == PASS_MIDDLE
#define IN_GROUPS LOWER
#define OUT_GROUPS LOWER
#define TAPS 9
#elif PASS == PASS_UP
#define IN_GROUPS LOWER
#define OUT_GROUPS UPPER
#define TAPS 1
#elif PASS == PASS_JOIN
#define IN_GROUPS UPPER
#define OUT_GROUPS UPPER
#define TAPS 9
#else
#define IN_GROUPS UPPER
#define OUT_GROUPS 2
#define TAPS 9
#endif

cbuffer LayerWeights : register(b0)
{
	float4 weights[TAPS * IN_GROUPS * 4 * OUT_GROUPS];
};

cbuffer NetConstants : register(b1)
{
	int2  cells;        // the picture's, a cell for two pixels each way
	int2  lower;        // the lower floor's
	int2  means4;       // the means' sizes
	int2  means8;
	int   dilation;
	uint  addFirst;     // MIDDLE: the floor's first features are added
	float quantStep;
	uint  pad;
	float4 biases[8];
};

static const float kOut = 2.0 / 255.0;        // a unit of the network's answer, 2 codes of 8 bits

SamplerState nearest : register(s0);
SamplerState linear_ : register(s1);

#if PASS == PASS_MEANS || PASS == PASS_FIRST || PASS == PASS_LAST
Texture2D<float> texY : register(t1);
#if PLANES == 2
Texture2D<float2> texUV : register(t2);
#else
Texture2D<float> texU : register(t2);
Texture2D<float> texV : register(t3);
#endif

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

#if PASS == PASS_MEANS

RWTexture2D<float4> dst : register(u0);

// In codes. Two halvings at once, each taking its last row or column twice where there is no other.
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (any(int2(id.xy) >= means4)) {
		return;
	}
	float3 sum = 0;
	[unroll] for (int j = 0; j < 4; j++) {
		[unroll] for (int i = 0; i < 4; i++) {
			const int2 half_ = min(2 * int2(id.xy) + int2(i >> 1, j >> 1), lower - 1);
			const int2 c = min(2 * half_ + int2(i & 1, j & 1), cells - 1);
			sum += float3(dot(Luma(c), 0.25), Chroma(c));
		}
	}
	dst[id.xy] = float4(sum * (255.0 / 16.0), 0.0);
}

#elif PASS == PASS_HALVE

Texture2D<float4> src : register(t0);
RWTexture2D<float4> dst : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (any(int2(id.xy) >= means8)) {
		return;
	}
	const int2 a = 2 * int2(id.xy), b = min(a + 1, means4 - 1);
	dst[id.xy] = 0.25 * (src.Load(int3(a, 0)) + src.Load(int3(b.x, a.y, 0)) + src.Load(int3(a.x, b.y, 0)) + src.Load(int3(b, 0)));
}

#else

// ------------------------------------------------------------------- the layers --

#if PASS == PASS_FIRST

ByteAddressBuffer gridState : register(t0);
Texture2D<float4> mean4 : register(t4);
Texture2D<float4> mean8 : register(t5);
RWTexture2DArray<float4> dst : register(u0);

#define GROUP 8
#define APRON 1
#define HAS_CACHE

float4 Squeeze(float4 v)
{
	return v / (1.0 + abs(v) * 0.125) * 0.5;
}

// A cell's word on the grid: + on the right of a line, - on its left; whole on a line of the
// chroma's blocks, half on one of the luma's alone.
float2 GridAt(int2 c, int2 phase)
{
	const int2 p = (c - phase) & 7;
	return p == 0 ? 1.0 : p == 4 ? 0.5 : p == 7 ? -1.0 : p == 3 ? -0.5 : 0.0;
}

void Cell(int2 c, out float4 x[IN_GROUPS])
{
	// The chroma's lines are the cells' own; an odd luma phase falls inside a cell and says nothing.
	const uint2 lumaPhase = gridState.Load2(8), chromaPhase = gridState.Load2(32 + 8);
	const float gate = all((lumaPhase & 1) == 0) ? asfloat(gridState.Load(16)) : 0.0;
	const int2 phase = int2(all(((chromaPhase * 2) & 7) == lumaPhase) ? chromaPhase : lumaPhase / 2);

	const float4 y = Luma(c) * 255.0;
	const float3 own = float3(dot(y, 0.25), Chroma(c) * 255.0);
	const float3 near_ = mean4.SampleLevel(linear_, (float2(c) + 0.5) / 4.0 / float2(means4), 0).xyz;
	const float3 far_ = mean8.SampleLevel(linear_, (float2(c) + 0.5) / 8.0 / float2(means8), 0).xyz;
	x[0] = Squeeze(y - own.x);
	x[1] = float4(Squeeze(float4(own - far_, 0)).xyz, (own.x - 128.0) / 64.0);
	x[2] = float4(Squeeze(float4(own - near_, 0)).xyz, gate * GridAt(c, phase).x);
	x[3] = float4(gate * GridAt(c, phase).y, 0, 0, 0);
}

#elif PASS == PASS_DOWN

Texture2DArray<float4> src : register(t0);
RWTexture2DArray<float4> dst : register(u0);
#define GROUP 8

#elif PASS == PASS_MIDDLE

Texture2DArray<float4> src : register(t0);
Texture2DArray<float4> first : register(t1);
RWTexture2DArray<float4> dst : register(u0);
#define GROUP 12
#define APRON 4         // the widest dilation (CNetDeblock::Create refuses a wider one)
#define HAS_CACHE

void Cell(int2 c, out float4 x[IN_GROUPS])
{
	[unroll] for (uint g = 0; g < IN_GROUPS; g++) {
		x[g] = src.Load(int4(c, g, 0));
	}
}

#elif PASS == PASS_UP

Texture2DArray<float4> src : register(t0);
RWTexture2DArray<float4> dst : register(u0);
#define GROUP 8

#elif PASS == PASS_JOIN

Texture2DArray<float4> src : register(t0);      // the lower floor's
Texture2DArray<float4> first : register(t1);
RWTexture2DArray<float4> dst : register(u0);
#define GROUP 16
#define APRON 1
#define HAS_CACHE

void Cell(int2 c, out float4 x[IN_GROUPS])
{
	[unroll] for (uint g = 0; g < IN_GROUPS; g++) {
		x[g] = first.Load(int4(c, g, 0)) + src.SampleLevel(linear_, float3((float2(c) + 0.5) / 2.0 / float2(lower), g), 0);
	}
}

#else

Texture2DArray<float4> src : register(t0);
RWTexture2D<float> dstY : register(u0);
#if PLANES == 2
RWTexture2D<float2> dstUV : register(u1);
#else
RWTexture2D<float> dstU : register(u1);
RWTexture2D<float> dstV : register(u2);
#endif
#define VEC float
#include "clean_store.hlsli"
#define GROUP 8
#define APRON 1
#define HAS_CACHE

void Cell(int2 c, out float4 x[IN_GROUPS])
{
	[unroll] for (uint g = 0; g < IN_GROUPS; g++) {
		x[g] = src.Load(int4(c, g, 0));
	}
}

#endif

#if PASS == PASS_MIDDLE || PASS == PASS_DOWN
#define FLOOR lower
#else
#define FLOOR cells
#endif
#if PASS == PASS_UP
#undef FLOOR
#define FLOOR lower
#endif

#ifdef HAS_CACHE
// The group's cells and those its taps reach, read once: nine taps of six textures a cell
// otherwise, which was a third of the network's time. Halves, as the textures hold them.
#define SIDE (GROUP + 2 * APRON)
#define COUNT (SIDE * SIDE)
groupshared uint2 cache[COUNT][IN_GROUPS];

void Fill(int2 group, uint index)
{
	[unroll] for (uint n = 0; n < (COUNT + GROUP * GROUP - 1) / (GROUP * GROUP); n++) {
		const uint i = index + n * GROUP * GROUP;
		if (i < COUNT) {
			float4 x[IN_GROUPS];
			Cell(clamp(group * GROUP - APRON + int2(i % SIDE, i / SIDE), 0, FLOOR - 1), x);
			[unroll] for (uint g = 0; g < IN_GROUPS; g++) {
				cache[i][g] = f32tof16(x[g].xy) | (f32tof16(x[g].zw) << 16);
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
#endif

[numthreads(GROUP, GROUP, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint index : SV_GroupIndex)
{
#ifdef HAS_CACHE
	Fill(int2(group.xy), index);
#endif
	const int2 cell = int2(id.xy);
	if (any(cell >= FLOOR)) {
		return;
	}
	float4 sum[OUT_GROUPS];
	uint o;
	[unroll] for (o = 0; o < OUT_GROUPS; o++) {
		sum[o] = biases[o];
	}
	[unroll] for (int t = 0; t < TAPS; t++) {
		[unroll] for (uint g = 0; g < IN_GROUPS; g++) {
#if PASS == PASS_DOWN
			// the four cells below this one, in reading order, each with its features
			const uint s = g / UPPER;
			const float4 x = src.Load(int4(min(2 * cell + int2(s & 1, s >> 1), cells - 1), g % UPPER, 0));
#elif PASS == PASS_UP
			const float4 x = src.Load(int4(cell, g, 0));
#elif PASS == PASS_MIDDLE
			const float4 x = Cached(int2(local.xy) + APRON + int2(t % 3 - 1, t / 3 - 1) * dilation, g);
#else
			const float4 x = Cached(int2(local.xy) + APRON + int2(t % 3 - 1, t / 3 - 1), g);
#endif
			[unroll] for (o = 0; o < OUT_GROUPS; o++) {
				const uint w = ((t * IN_GROUPS + g) * 4) * OUT_GROUPS + o;
				sum[o] += x.x * weights[w] + x.y * weights[w + OUT_GROUPS]
					+ x.z * weights[w + 2 * OUT_GROUPS] + x.w * weights[w + 3 * OUT_GROUPS];
			}
		}
	}

#if PASS == PASS_LAST
	const float4 y = Luma(cell) + kOut * sum[0];
	const float2 c = Chroma(cell) + kOut * sum[1].xy;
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
#if PASS == PASS_MIDDLE
		if (addFirst) {
			sum[o] += first.Load(int4(cell, o, 0));
		}
#endif
#if PASS != PASS_UP
		sum[o] = max(sum[o], 0.0);
#endif
		dst[uint3(id.xy, o)] = sum[o];
	}
#endif
}

#endif
