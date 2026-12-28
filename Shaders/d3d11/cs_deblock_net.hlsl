// Deblocking by a small network of our own, trained on films put through the codecs that damage
// them (tools/dlssnr_probe/deblock_net): HEVC, H.264, AV1 and VP9 at a television's or a small
// file's rate, once or one after the other, MPEG-2, MPEG-4 and its cousins.
//
// Such a codec works on blocks of 32 and 64 pixels, whose own filter has hidden the seams: what is
// left is a door or a cheek made of flat patches a code or two apart. A network that sees 18 pixels
// round it cannot tell one from the picture. So it works on two floors: cells of two pixels by two
// and their Cb and Cr, luma and chroma repairing each other, and a floor of 2 x 2 cells where most of
// its layers are, and from where a pixel sees 40 on every side. And a band is as wide as the sky lets
// it be: a third floor, of 4 x 4 cells, whose three layers see 130 pixels for a tenth of the time.
//
//   MEANS   the mean of 4 x 4 cells, and HALVE that of 8 x 8, which a cell is compared with; HALVE
//           again to 64 x 64, for the third floor.
//   FIRST   the cells read from the planes and shown as differences, and the first convolution.
//   DOWN    2 x 2 cells into one of the lower floor.
//   MIDDLE  a convolution there, its taps `dilation` apart; the last has the floor's first features
//           added before it is rectified.
//   DEEP    2 x 2 cells of the lower floor into one of the third, with how far its mean is from those
//           of 16 x 16 and 64 x 64 cells round it, in codes. MIDDLE is its other layers too.
//   RISE    MIDDLE with the third floor enlarged and added to what it reads.
//   UP      back to the upper floor's count of features.
//   JOIN    the lower floor enlarged and added to the first layer's, and a convolution.
//   LAST    the last one: the change it asks for, and for the lines below, each cell as it was read and as
//           it would leave.
//   LINES, BENDS  the folds and the creases the network took for a step between two patches, found
//           again by what no patch has: they run on. Below.
//   STORE   the planes written: what was read plus the change, and the lines given back.
//
// A block one code off is nothing beside the picture's own range, so the network is shown differences,
// in codes and squeezed past 8 of them: each pixel from its cell's mean, that mean and the colours from
// the means round them. Two of its inputs say where the codec's 8 x 8 grid runs, as cs_deblock_grid.hlsl
// measured it on this very picture: nothing where it saw none, which is how it was trained.
//
// The weights are written in the shaders, a layer a shader (LAYER; deblock_net_weights.hlsli, which
// to_resource.py makes): float4 rows of the four outputs of a group, by tap, by input. Read from a
// buffer of constants, as they were, they are 36 KB a middle layer for a card to fetch again for every few
// cells, and that was half of the network's time: an RTX 4060 multiplies as fast as it can with them in the
// code, 8.5 ms for the 17.1 of a 2160p picture, to the same bits. A shader without LAYER still reads them from
// a buffer, for the bench, which tries other networks. The biases come with each picture's constants: they are
// what the level moves, from a film hardly damaged to a ruined one, as the network was taught.
//
// The lines given back. A fold in a car's bumper is a shadow two codes deep and six pixels high: beside a
// codec's patches the network cannot tell it from their edges, sees no further than 40 pixels to find out,
// and answers half of it. But a patch ends after 16 to 64 pixels, and its edge is a step, higher on one side
// only; a crease is lower than what lies on both its sides, and is so all along. So for eight directions, the
// mean of the picture over twelve cells each way (LINES), and how much lower, or higher, it is there than on
// both sides (BENDS), of the two halves the lesser: that is the line as it was read. What the network left of
// it is measured the same way, and the difference is given back, where it is over 0.3 code. On the manual's
// car scene the crease goes from 57 % of itself to 84, RTX Video Super Resolution leaving 90, and the patches
// from 0.94 to 0.97 where the film has 1.56. The lines are looked for on one cell in two each way, which a
// line does not notice and which is a quarter of the work; above 2560 x 1440 pixels, where they are twice as
// wide, on cells halved first (HALVE).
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
#define PASS_DEEP 8
#define PASS_RISE 9
#define PASS_STORE 10
#define PASS_LINES 11
#define PASS_BENDS 12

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
#elif PASS == PASS_MIDDLE || PASS == PASS_RISE
#define IN_GROUPS LOWER
#define OUT_GROUPS LOWER
#define TAPS 9
#elif PASS == PASS_DEEP
#define IN_GROUPS (4 * LOWER + 2)
#define OUT_GROUPS LOWER
#define TAPS 1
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

#ifdef LAYER
#include "deblock_net_weights.hlsli"
#else
cbuffer LayerWeights : register(b0)
{
	float4 weights[TAPS * IN_GROUPS * 4 * OUT_GROUPS];
};
#endif

cbuffer NetConstants : register(b1)
{
	int2  cells;        // the picture's, a cell for two pixels each way
	int2  lower;        // the lower floor's, or the third's for its own layers
	int2  means4;       // the means' sizes; HALVE's, what it reads and what it writes
	int2  means8;
	int   dilation;
	uint  addFirst;     // MIDDLE: the floor's first features are added; BENDS: the first direction
	float quantStep;
	float coarse;       // the lines' floor: how many cells one of its own is, each way, 2 or 4
	int2  third;        // the third floor's, which is the means of 4 x 4 cells'
	int2  bent;         // the lines' floor
	float4 biases[8];
};

static const float kOut = 2.0 / 255.0;        // a unit of the network's answer, 2 codes of 8 bits

SamplerState nearest : register(s0);
SamplerState linear_ : register(s1);

#if PASS == PASS_MEANS || PASS == PASS_FIRST || PASS == PASS_LAST || PASS == PASS_STORE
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

#elif PASS == PASS_LINES

// The mean of a line's two halves through each cell, of what was read and of what would leave: luma, Cb and Cr
// of each, twelve values in three textures. biases[0].xy: the direction.
Texture2D<float4> texRead : register(t0);
Texture2D<float4> texMade : register(t1);
RWTexture2D<unorm float4> dstA : register(u0);
RWTexture2D<unorm float4> dstB : register(u1);
RWTexture2D<unorm float4> dstC : register(u2);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (any(int2(id.xy) >= bent)) {
		return;
	}
	const float2 texel = 1.0 / float2(cells), at = (float2(id.xy) + 0.5) * coarse * texel, way = biases[0].xy * 0.5 * coarse * texel;
	float3 read[2] = { float3(0, 0, 0), float3(0, 0, 0) }, made[2] = { float3(0, 0, 0), float3(0, 0, 0) };
	[unroll] for (int h = 0; h < 2; h++) {
		[unroll] for (int s = 1; s < 12; s += 2) {
			const float2 p = at + way * (h ? -s : s);
			read[h] += texRead.SampleLevel(linear_, p, 0).xyz;
			made[h] += texMade.SampleLevel(linear_, p, 0).xyz;
		}
	}
	dstA[id.xy] = float4(read[0], read[1].x) / 6.0;
	dstB[id.xy] = float4(read[1].yz, made[0].xy) / 6.0;
	dstC[id.xy] = float4(made[0].z, made[1]) / 6.0;
}

#elif PASS == PASS_BENDS

// How far a line is under what lies five cells off on both its sides, or over it, kept from one direction to
// the next where it is the deepest; and beside it what is to be given back, in codes.
Texture2D<float4> texA : register(t0);
Texture2D<float4> texB : register(t1);
Texture2D<float4> texC : register(t2);
Texture2DArray<float4> texKept : register(t3);
RWTexture2DArray<float4> dst : register(u0);

static const float GIVEN = 1.25;        // a line's depth is read a fifth short, on a point in four

struct Halves { float3 read[2], made[2]; };

Halves At(float2 p)
{
	const float4 a = texA.SampleLevel(linear_, p, 0), b = texB.SampleLevel(linear_, p, 0), c = texC.SampleLevel(linear_, p, 0);
	Halves v;
	v.read[0] = a.xyz * 255.0;
	v.read[1] = float3(a.w, b.xy) * 255.0;
	v.made[0] = float3(b.zw, c.x) * 255.0;
	v.made[1] = c.yzw * 255.0;
	return v;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (any(int2(id.xy) >= bent)) {
		return;
	}
	const float2 texel = 1.0 / float2(bent), at = (float2(id.xy) + 0.5) * texel, across = float2(-biases[0].y, biases[0].x) * 2.5 * texel;
	const Halves own = At(at), up = At(at + across), down = At(at - across);
	float3 deepest = 0, back = 0;
	if (!addFirst) {
		deepest = texKept.Load(int4(id.xy, 0, 0)).xyz;
		back = texKept.Load(int4(id.xy, 1, 0)).xyz;
	}
	[unroll] for (int k = 0; k < 2; k++) {
		const float s = k ? -1.0 : 1.0;             // a valley, a ridge
		float3 read = 1e3, made = 1e3;
		[unroll] for (int h = 0; h < 2; h++) {
			read = min(read, min(s * up.read[h], s * down.read[h]) - s * own.read[h]);
			made = min(made, min(s * up.made[h], s * down.made[h]) - s * own.made[h]);
		}
		const float3 lost = clamp(read - max(made, 0.0), 0.0, 3.0);
		const float3 now = -s * GIVEN * lost * saturate((lost - 0.3) / 0.3);
		back = read > deepest ? now : back;
		deepest = max(deepest, read);
	}
	dst[uint3(id.xy, 0)] = float4(deepest, 0);
	dst[uint3(id.xy, 1)] = float4(back, 0);
}

#elif PASS == PASS_STORE

Texture2DArray<float4> change : register(t0);   // LAST's
Texture2DArray<float4> lines : register(t4);    // BENDS', or nothing
RWTexture2D<float> dstY : register(u0);
#if PLANES == 2
RWTexture2D<float2> dstUV : register(u1);
#else
RWTexture2D<float> dstU : register(u1);
RWTexture2D<float> dstV : register(u2);
#endif
#define VEC float
#include "clean_store.hlsli"

float3 Back(float2 cell)
{
	return bent.x ? lines.SampleLevel(linear_, float3(cell / coarse / float2(bent), 1), 0).xyz / 255.0 : 0.0;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	const int2 cell = int2(id.xy);
	if (any(cell >= cells)) {
		return;
	}
	const float4 y = Luma(cell) + kOut * change.Load(int4(cell, 0, 0));
	const float2 c = Chroma(cell) + kOut * change.Load(int4(cell, 1, 0)).xy + Back(float2(cell) + 0.5).yz;
	const uint2 p = id.xy * 2;
	[unroll] for (uint k = 0; k < 4; k++) {
		const uint2 at = uint2(k & 1, k >> 1);
		dstY[p + at] = Store(y[k] + Back(float2(cell) + 0.25 + 0.5 * float2(at)).x, p + at);
	}
#if PLANES == 2
	dstUV[id.xy] = float2(Store(c.x, id.xy), Store(c.y, id.xy));
#else
	dstU[id.xy] = Store(c.x, id.xy);
	dstV[id.xy] = Store(c.y, id.xy);
#endif
}

#else

// ------------------------------------------------------------------- the layers --

float4 Squeeze(float4 v)
{
	return v / (1.0 + abs(v) * 0.125) * 0.5;
}

#if PASS == PASS_FIRST

ByteAddressBuffer gridState : register(t0);
Texture2D<float4> mean4 : register(t4);
Texture2D<float4> mean8 : register(t5);
RWTexture2DArray<float4> dst : register(u0);

#define GROUP 16
#define APRON 1
#define HAS_CACHE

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

#elif PASS == PASS_DEEP

Texture2DArray<float4> src : register(t0);
Texture2D<float4> mean4 : register(t1);         // a cell of the third floor's own
Texture2D<float4> mean16 : register(t2);
Texture2D<float4> mean64 : register(t3);
RWTexture2DArray<float4> dst : register(u0);
#define GROUP 8

#elif PASS == PASS_MIDDLE || PASS == PASS_RISE

Texture2DArray<float4> src : register(t0);
Texture2DArray<float4> first : register(t1);    // RISE: the third floor's last layer
RWTexture2DArray<float4> dst : register(u0);
// The less a group reads round its cells, the more groups a card holds at once. LAYER comes with its DILATION
// and has the apron it needs, or for a wide one takes one cell in two each way (STRIDE): its taps are then half as
// far among its own.
#ifndef LAYER
#define GROUP 12
#define APRON 4         // the widest dilation (CNetDeblock::Create refuses a wider one)
#else
#define GROUP 16
#if DILATION > 2
#define STRIDE 2
#define APRON (DILATION / 2)
#else
#define APRON DILATION
#endif
#endif
#define HAS_CACHE

void Cell(int2 c, out float4 x[IN_GROUPS])
{
	[unroll] for (uint g = 0; g < IN_GROUPS; g++) {
		x[g] = src.Load(int4(c, g, 0));
#if PASS == PASS_RISE
		x[g] += first.SampleLevel(linear_, float3((float2(c) + 0.5) / 2.0 / float2(third), g), 0);
#endif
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
RWTexture2DArray<float4> dst : register(u0);
RWTexture2D<unorm float4> dstRead : register(u1);       // the cells as they came, and as they would leave
RWTexture2D<unorm float4> dstMade : register(u2);
#define GROUP 16
#define APRON 1
#define HAS_CACHE

void Cell(int2 c, out float4 x[IN_GROUPS])
{
	[unroll] for (uint g = 0; g < IN_GROUPS; g++) {
		x[g] = src.Load(int4(c, g, 0));
	}
}

#endif

#if PASS == PASS_MIDDLE || PASS == PASS_RISE || PASS == PASS_DOWN
#define FLOOR lower
#elif PASS == PASS_DEEP
#define FLOOR third
#else
#define FLOOR cells
#endif
#if PASS == PASS_UP
#undef FLOOR
#define FLOOR lower
#endif

#ifndef STRIDE
#define STRIDE 1
#endif
#ifdef DILATION
#define TAP (DILATION / STRIDE)
#else
#define TAP dilation
#endif

// The cell at a place of a group's, or round it. With a stride, STRIDE x STRIDE groups share a square.
int2 CellOf(uint2 group, int2 place)
{
#if STRIDE == 1
	return int2(group * GROUP) + place;
#else
	return int2(group / STRIDE * (GROUP * STRIDE) + group % STRIDE) + place * STRIDE;
#endif
}

#ifdef HAS_CACHE
// The group's cells and those its taps reach, read once: nine taps of six textures a cell
// otherwise, which was a third of the network's time. Halves, as the textures hold them.
#define SIDE (GROUP + 2 * APRON)
#define COUNT (SIDE * SIDE)
groupshared uint2 cache[COUNT][IN_GROUPS];

void Fill(uint2 group, uint index)
{
	[unroll] for (uint n = 0; n < (COUNT + GROUP * GROUP - 1) / (GROUP * GROUP); n++) {
		const uint i = index + n * GROUP * GROUP;
		if (i < COUNT) {
			float4 x[IN_GROUPS];
			Cell(clamp(CellOf(group, int2(i % SIDE, i / SIDE) - APRON), 0, FLOOR - 1), x);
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
void main(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint index : SV_GroupIndex)
{
#ifdef HAS_CACHE
	Fill(group.xy, index);
#endif
	const int2 cell = CellOf(group.xy, int2(local.xy));
	if (any(cell >= FLOOR)) {
		return;
	}
#if PASS == PASS_DEEP
	const float3 own = mean4.Load(int3(cell, 0)).xyz;
	const int2 count16 = (third + 3) >> 2;
	const float2 size16 = count16, size64 = (count16 + 3) >> 2;
	const float4 far[2] = {
		float4(Squeeze(float4(own - mean16.SampleLevel(linear_, (float2(cell) + 0.5) / 4.0 / size16, 0).xyz, 0)).xyz, 0),
		float4(Squeeze(float4(own - mean64.SampleLevel(linear_, (float2(cell) + 0.5) / 16.0 / size64, 0).xyz, 0)).xyz, 0) };
#endif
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
#elif PASS == PASS_DEEP
			// as DOWN, on the floor below, then the means
			const uint s = min(g / LOWER, 3);
			const float4 x = g < 4 * LOWER ? src.Load(int4(min(2 * cell + int2(s & 1, s >> 1), lower - 1), g % LOWER, 0)) : g == 4 * LOWER ? far[0] : far[1];
#elif PASS == PASS_UP
			const float4 x = src.Load(int4(cell, g, 0));
#elif PASS == PASS_MIDDLE || PASS == PASS_RISE
			const float4 x = Cached(int2(local.xy) + APRON + int2(t % 3 - 1, t / 3 - 1) * TAP, g);
#else
			const float4 x = Cached(int2(local.xy) + APRON + int2(t % 3 - 1, t / 3 - 1), g);
#endif
			[unroll] for (o = 0; o < OUT_GROUPS; o++) {
				const uint w = ((t * IN_GROUPS + g) * 4) * OUT_GROUPS + o;
				// one after the other: as a sum of four products added to it, five operations and not four
				sum[o] = mad(x.x, weights[w], sum[o]);
#if PASS == PASS_FIRST
				if (g == 3) {
					continue;       // the last group holds one input
				}
#endif
				sum[o] = mad(x.y, weights[w + OUT_GROUPS], sum[o]);
				sum[o] = mad(x.z, weights[w + 2 * OUT_GROUPS], sum[o]);
				sum[o] = mad(x.w, weights[w + 3 * OUT_GROUPS], sum[o]);
			}
		}
	}

#if PASS == PASS_LAST
	const float3 read = float3(dot(Luma(cell), 0.25), Chroma(cell));
	dst[uint3(cell, 0)] = sum[0];
	dst[uint3(cell, 1)] = sum[1];
	dstRead[cell] = float4(read, 0);
	dstMade[cell] = float4(saturate(read + kOut * float3(dot(sum[0], 0.25), sum[1].xy)), 0);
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
		dst[uint3(cell, o)] = sum[o];
	}
#endif
}

#endif
