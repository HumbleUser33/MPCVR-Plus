// Deblocking on the codec's own grid, and only as far as the picture itself shows one.
//
// PP7 and SPP (cs_deblock.hlsl) take whatever lies under a threshold for damage, everywhere:
// film grain and fine texture lie there too, and a picture nobody damaged comes out of their
// weakest level without a third of its finest detail. What a block codec does to a picture is
// narrower: its steps are taller on the lines of an 8 x 8 grid than beside them. So that is
// measured first, on every picture, and everything follows from it:
//
//   PASS 0  the measure: the mean step on each of the eight phases a grid can have, both ways.
//   PASS 1  the decision, one thread for all the planes: whether there is a grid, where, and how
//           far its steps stand above the others. It stays on the GPU, so the strength is this
//           picture's own, with nothing waited for.
//   PASS 2  the filter: HEVC's normal deblocking filter (a post filter here), two pixels each
//           side of a line of the grid, moved by no more than the picture's own excess, and by
//           nothing where the steps beside the line are as tall. No grid: every sample is
//           written as it was read, to the bit.
//
// H.264, HEVC and AV1 filter their own blocks: their pictures show no grid here and are left
// as they are. The planes are taken one at a time, at their own size, luma first: a chroma
// plane follows the luma's word on whether there is a grid at all.
//
// CHANNELS 1: one plane; 2: Cb and Cr of an interleaved one. Work is in 8-bit code levels
// (x 255), whatever the depth.

#ifndef PASS
#define PASS 2
#endif
#ifndef CHANNELS
#define CHANNELS 1
#endif

#if CHANNELS == 2
#define VEC float2
#else
#define VEC float
#endif

cbuffer GridConstants : register(b0)
{
	uint2 planeSize;
	uint  stride;       // PASS 0: one tile in stride each way
	uint  plane;        // 0 luma
	uint3 tileCount;    // PASS 1: the tiles measured, a plane
	uint  planes;
	uint  newPicture;   // PASS 1: 0 for the same picture again, which teaches nothing about the phase
	float strength;     // PASS 1: how many times the excess a pixel may move
	float quantStep;    // PASS 2: 0 as it is, else dithered to that step
	uint  pad;
};

// A plane's state, 32 bytes: the limit in codes (0: untouched), the activity it stands for, the
// phase each way, how sure the grid is (0 to 1), its ratio, and the phase that asks to be taken.
#define STATE_BYTES 32
#define TILE 16

#if PASS == 0

// -------------------------------------------------------------------- the measure --

Texture2D<VEC> src : register(t0);
RWByteAddressBuffer sums : register(u0);          // a plane: 8 means across and 8 down, in 1/256 of a code

#define SPAN (TILE + 4)
groupshared VEC w[SPAN * SPAN];
groupshared uint2 steps[TILE * TILE];

// HEVC's offset across the line before `at`: a ramp gives none. Capped at six codes, so that the
// film's own contours do not vote.
uint Step(uint at, uint d)
{
	const VEC v = min(abs(9 * (w[at] - w[at - d]) - 3 * (w[at + d] - w[at - 2 * d])) * (255.0 / 16.0), 6.0);
	return (uint)(dot(v, 256.0 / CHANNELS) + 0.5);
}

[numthreads(TILE, TILE, 1)]
void main(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID, uint gi : SV_GroupIndex)
{
	// Whole tiles, the border left out: each holds every phase as many times.
	const int2 origin = int2((gid.xy * stride + 1) * TILE);
	for (uint i = gi; i < SPAN * SPAN; i += TILE * TILE) {
		w[i] = src.Load(int3(origin + int2(i % SPAN, i / SPAN) - 2, 0));
	}
	GroupMemoryBarrierWithGroupSync();
	const uint at = (tid.y + 2) * SPAN + tid.x + 2;
	steps[gi] = uint2(Step(at, 1), Step(at, SPAN));
	GroupMemoryBarrierWithGroupSync();
	if (gi < 16) {
		const uint phase = gi & 7;
		uint sum = 0;
		[loop] for (uint k = 0; k < TILE * 2; k++) {
			const uint along = k >> 1, across = phase + 8 * (k & 1);
			sum += gi < 8 ? steps[along * TILE + across].x : steps[across * TILE + along].y;
		}
		sums.InterlockedAdd(plane * 64 + gi * 4, sum);
	}
}

#elif PASS == 1

// ------------------------------------------------------------------- the decision --

ByteAddressBuffer sums : register(t0);
RWByteAddressBuffer state : register(u0);

[numthreads(1, 1, 1)]
void main()
{
	float2 gate = 0;
	[loop] for (uint p = 0; p < planes; p++) {
		const uint at = p * STATE_BYTES;
		uint2 phase = state.Load2(at + 8);
		uint2 asked = state.Load2(at + 24);       // the phase that asks, and for how many pictures

		// Means of the steps, a phase; the two each side of a line carry some of it (the codec's
		// own filter, a resize): left out of what the line is compared with.
		float m[2][8];
		uint2 tallest = 0;
		[unroll] for (uint a = 0; a < 2; a++) {
			[unroll] for (uint k = 0; k < 8; k++) {
				m[a][k] = (float)sums.Load(p * 64 + (a * 8 + k) * 4) / (256.0 * 32.0 * max(tileCount[p], 1u));
			}
			[unroll] for (uint q = 1; q < 8; q++) {
				if (m[a][q] > m[a][tallest[a]]) {
					tallest[a] = q;
				}
			}
		}
		float ratioHere = 1, ratioTallest = 1, excess = 0;
		[unroll] for (uint b = 0; b < 2; b++) {
			float here = 0, there = 0;
			[unroll] for (uint n = 2; n < 7; n++) {
				here += m[b][(phase[b] + n) & 7] * 0.2;
				there += m[b][(tallest[b] + n) & 7] * 0.2;
			}
			ratioHere *= m[b][phase[b]] / max(here, 0.02);
			ratioTallest *= m[b][tallest[b]] / max(there, 0.02);
			excess += 0.5 * max(m[b][phase[b]] - here, 0.0);
		}

		// The grid starts at the picture's corner unless the film was cropped. Another phase is
		// taken once several pictures in a row have asked for the same, and many once this one has
		// been seen: a picture alone can hold straight lines eight pixels apart.
		const uint wanted = tallest.x | (tallest.y << 4);
		const uint kSeen = 0x100;                  // kept with the phase that asks: this one has been seen
		uint seen = asked.x & kSeen;
		if (newPicture) {
			if (ratioHere > 1.3 && all(tallest == phase)) {
				seen = kSeen;
				asked.y = 0;
			} else if (ratioTallest > 1.3 && any(tallest != phase)) {
				asked.y = (wanted == (asked.x & 0xff)) ? asked.y + 1 : 1;
				if (asked.y >= (seen ? 24u : 4u)) {
					phase = tallest;
					seen = kSeen;
					asked.y = 0;
				}
			}
			asked.x = wanted | seen;
		}

		// The filter, between 1.16 and 1.36 the two ways together: undamaged pictures stay under
		// 1.06, a film's own frame reduced to half its size keeps 1.15 of its codec's grid, MPEG-2
		// and MPEG-4 films over 1.47 (tools/dlssnr_probe).
		// The network is told of it from 1.10 on, as it was while it learnt.
		gate = p == 0 ? float2(saturate((ratioHere - 1.10) / 0.20), saturate((ratioHere - 1.16) / 0.20)) : gate;
		float limit = min(strength * excess, 8.0) * gate.y;
		limit = limit < 0.05 ? 0.0 : limit;
		state.Store2(at, asuint(float2(limit, 16.0 * limit + 4.0)));
		state.Store2(at + 8, phase);
		state.Store2(at + 16, asuint(float2(gate.x, ratioHere)));
		state.Store2(at + 24, asked);
	}
}

#else

// --------------------------------------------------------------------- the filter --

Texture2D<VEC> src : register(t0);
ByteAddressBuffer state : register(t1);
RWTexture2D<VEC> dst : register(u0);

#include "clean_store.hlsli"

#define SPAN 28                                    // the tile and 6 round it
#define ROWS 24                                    // -4 .. 19: what the lines down the picture leave to those across
groupshared VEC w[SPAN * SPAN];
groupshared VEC v[ROWS * TILE];
struct Stat { VEC on, off, act; };
groupshared Stat st[120];                          // 0..71: line e, row r; 72..119: line e, column c

uint At(int x, int y) { return (uint)((y + 6) * SPAN + x + 6); }
VEC D(uint at, uint d) { return (9 * (w[at] - w[at - d]) - 3 * (w[at + d] - w[at - 2 * d])) / 16.0; }

// A row across a line: the step on it, the steps beside it, and how restless the two sides are.
Stat Measure(uint at, uint d)
{
	Stat s;
	s.on = abs(D(at, d));
	s.off = (abs(D(at - 4 * d, d)) + abs(D(at - 3 * d, d)) + abs(D(at + 3 * d, d)) + abs(D(at + 4 * d, d))) / 4;
	s.act = abs(w[at - 3 * d] - 2 * w[at - 2 * d] + w[at - d]) + abs(w[at + 2 * d] - 2 * w[at + d] + w[at]);
	return s;
}

// How far the pixels of four rows may move: nothing where the steps beside the line are as tall.
VEC Limit(uint first, float tc, float beta)
{
	const VEC on = (st[first].on + st[first + 1].on + st[first + 2].on + st[first + 3].on) / 4;
	const VEC off = (st[first].off + st[first + 1].off + st[first + 2].off + st[first + 3].off) / 4;
	const VEC act = (st[first].act + st[first + 1].act + st[first + 2].act + st[first + 3].act) / 4;
	return tc * saturate(2 - act / beta) * saturate(1.5 * (on - off) / tc);
}

// One row across a line, p3 p2 p1 p0 | q0 q1 q2 q3, in place.
void Row(inout VEC s[8], VEC t, float tc)
{
	const VEC d = (9 * (s[4] - s[3]) - 3 * (s[5] - s[2])) / 16.0;
	t *= saturate(2 - abs(d) / (5 * tc));          // a step far above the picture's own is the film's
	const VEC o = clamp(d, -t, t), h = t / 2;
	const VEC p1 = clamp(((s[1] + s[3]) / 2 - s[2] + o) / 2, -h, h);
	const VEC q1 = clamp(((s[6] + s[4]) / 2 - s[5] - o) / 2, -h, h);
	s[2] += p1;
	s[3] += o;
	s[4] -= o;
	s[5] += q1;
}

[numthreads(TILE, TILE, 1)]
void main(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID, uint gi : SV_GroupIndex)
{
	const float2 tb = asfloat(state.Load2(plane * STATE_BYTES));
	const int2 phase = int2(state.Load2(plane * STATE_BYTES + 8));
	const int2 origin = int2(gid.xy) * TILE + phase - TILE * int2(phase > 0);   // the tile sits on the grid
	const int2 p = origin + int2(tid.xy);
	const bool inside = all(p >= 0) && all(p < int2(planeSize));
	if (tb.x <= 0) {
		if (inside) {
			dst[p] = src.Load(int3(p, 0));
		}
		return;
	}
	for (uint i = gi; i < SPAN * SPAN; i += TILE * TILE) {
		const int2 q = origin + int2(i % SPAN, i / SPAN) - 6;
		w[i] = src.Load(int3(clamp(q, 0, int2(planeSize) - 1), 0)) * 255.0;
	}
	GroupMemoryBarrierWithGroupSync();

	if (gi < 72) {
		st[gi] = Measure(At(8 * (gi / ROWS), (int)(gi % ROWS) - 4), 1);
	} else if (gi < 120) {
		const uint k = gi - 72;
		st[gi] = Measure(At(k % TILE, 8 * (k / TILE)), SPAN);
	}
	GroupMemoryBarrierWithGroupSync();

	// The lines down the picture, into v.
	if (gi < 72) {
		const int e = 8 * (int)(gi / ROWS), r = gi % ROWS;
		VEC s[8];
		[unroll] for (int n = 0; n < 8; n++) {
			s[n] = w[At(e - 4 + n, r - 4)];
		}
		const int ex = origin.x + e;
		if (ex > 4 && ex + 4 < (int)planeSize.x) {
			Row(s, Limit(gi & ~3u, tb.x, tb.y), tb.x);
		}
		[unroll] for (int m = 0; m < 8; m++) {
			const int x = e - 4 + m;
			if (x >= 0 && x < TILE) {
				v[r * TILE + x] = s[m];
			}
		}
	}
	GroupMemoryBarrierWithGroupSync();

	// The lines across it, on what those left: this pixel is within four rows of one.
	const uint e = (tid.y + 4) / 8;
	VEC s[8];
	[unroll] for (uint n = 0; n < 8; n++) {
		s[n] = v[(8 * e + n) * TILE + tid.x];
	}
	const int ey = origin.y + 8 * (int)e;
	if (ey > 4 && ey + 4 < (int)planeSize.y) {
		Row(s, Limit(72 + e * TILE + (tid.x & ~3u), tb.x, tb.y), tb.x);
	}
	if (inside) {
		dst[p] = Store(s[tid.y + 4 - 8 * e] / 255.0, uint2(p));
	}
}

#endif
