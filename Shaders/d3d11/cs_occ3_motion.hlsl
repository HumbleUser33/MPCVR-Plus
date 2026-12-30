/*
 * (C) 2026 see Authors.txt
 *
 * This file is part of MPC-BE.
 *
 * MPC-BE is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * MPC-BE is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

// The motion OccFGv3 stands on: one for each block of 16 pixels of the picture to be made (1080p pixels: the
// two pictures come at half that size, 960 x 540, whatever the screen's).
//
// NVIDIA Optical Flow looks for a block where it was, and before a facade of windows that are all alike it
// takes the wrong storey, over patches of a hundred pixels and more, both ways round, and as sure of
// itself as elsewhere. The right motion is the one the rest of the building has. So at each block the
// motions found up to 128 pixels away are tried as well as its own, each first moved to where the two
// pictures agree best near it -- taken from that far it is a pixel or two off, by the perspective, and
// would lose to the wrong storey for that -- and the blocks then settle with their neighbours on motions
// that go together.
//
//   Blocks    a motion for a block of 32: of all Optical Flow has there, both ways round and from the pictures
//             reduced four times as well, the one nearest the others
//   Try       a block's motion and those round it, each moved a little, and how far the pictures are under it
//   Settle    a word from each block to its four neighbours on what each of their motions would cost it
//   Take      the motion that costs least, all said
//
// Try, Settle (six times) and Take run on blocks of 32, then on blocks of 16.

#include "occ3_common.hlsli"

Texture2D<float> tA : register(t0);         // the pictures' luma, half size: the one before, this one
Texture2D<float> tC : register(t1);
Texture2D<float2> tFa : register(t2);       // Optical Flow's, a vector for 8 x 8 pixels: before -> now, now -> before, in pixels
Texture2D<float2> tFc : register(t3);
Texture2D<float2> tQa : register(t4);       // from the pictures reduced, one for 16 x 16
Texture2D<float2> tQc : register(t5);
Texture2D<float2> tBlocks : register(t6);   // Try: the motions of the blocks of 32
StructuredBuffer<float3> bTried : register(t0);  // Settle, Take: COUNT a block, the motion and its cost
StructuredBuffer<float4> bSaid : register(t1);   // what the neighbour right, left, below and above says of each

RWTexture2D<float2> uBlocks : register(u0);
RWStructuredBuffer<float3> uTried : register(u0);
RWStructuredBuffer<float4> uSaid : register(u0);

static const float kNone = 1e3;             // a motion already tried

float2 Vec(Texture2D<float2> f, float2 p, float cell)   // a field at a pixel
{
	uint w, h;
	f.GetDimensions(w, h);
	return f.SampleLevel(sLin, (p + 0.5) / cell / float2(w, h), 0);
}

float2 At(Texture2D<float2> f, int2 p)      // and at a cell, those past its edge being the edge's
{
	int2 n;
	f.GetDimensions(n.x, n.y);
	return f[clamp(p, 0, n - 1)];
}

#ifdef SMALL            // blocks of 16
#define COUNT 10
static const float kCell = 16;
static const float kTie = 0.026;
static const int2 kRound[COUNT] = { int2(0, 0), int2(1, 0), int2(0, 1), int2(-1, 0), int2(0, -1), int2(2, 0), int2(0, 2), int2(-2, 0), int2(0, -2), int2(0, 0) };
#define STEPS 2
static const float kStep[STEPS] = { 1.0, 0.5 };
#define POINTS 16
static const float2 kPoint[POINTS] = { float2(-2.696, -4.732), float2(-8.089, 7.805), float2(8.518, -1.659), float2(3.126, 10.878), float2(-2.267, 1.414), float2(-7.660, -8.049),
	float2(8.948, 4.487), float2(3.555, -4.976), float2(-1.838, 7.560), float2(-7.231, -1.903), float2(9.377, 10.633), float2(3.984, 1.170), float2(-1.409, -8.294), float2(-6.801, 4.243),
	float2(9.806, -5.221), float2(4.413, 7.316) };
#else                   // of 32
#define COUNT 14
static const float kCell = 32;
static const float kTie = 0.034;
static const int2 kRound[COUNT] = { int2(0, 0), int2(1, 0), int2(0, 1), int2(-1, 0), int2(0, -1), int2(4, 0), int2(0, 4), int2(-4, 0), int2(0, -4), int2(2, 2), int2(-2, 2), int2(2, -2), int2(-2, -2), int2(0, 0) };
#define STEPS 3
static const float kStep[STEPS] = { 3.0, 1.5, 0.75 };
#define POINTS 16
static const float2 kPoint[POINTS] = { float2(-8.824, -15.486), float2(-26.473, 25.543), float2(27.878, -5.429), float2(10.229, 35.600), float2(-7.420, 4.628), float2(-25.068, -26.343), float2(29.283, 14.685), float2(11.634, -16.286), float2(-6.015, 24.742), float2(-23.664, -6.229), float2(30.688, 34.799), float2(13.039, 3.828), float2(-4.610, -27.144), float2(-22.259, 13.885), float2(32.092, -17.087), float2(14.443, 23.942) };
#endif

[numthreads(4, 4, 1)] void Blocks(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= blocks)) return;
	const float2 at = float2(id.xy) * 32.0;
	float2 v[48];
	uint n = 0;
	[loop] for (; n < 16; n++) {
		const float2 p = at + float2(n & 3, n >> 2) * 8.0 + 3.5;
		v[n] = Vec(tFa, p - t * At(tFa, int2(uint2(p) / 8u)), 8.0);
		v[n + 16] = -Vec(tFc, p - (1.0 - t) * At(tFc, int2(uint2(p) / 8u)), 8.0);
	}
	[loop] for (uint q = 0; q < 4; q++) {
		const float2 p = at + float2(q & 1, q >> 1) * 16.0 + 7.5;
		v[32 + q] = v[40 + q] = Vec(tQa, p - t * At(tQa, int2(uint2(p) / 16u)), 16.0);
		v[36 + q] = v[44 + q] = -Vec(tQc, p - (1.0 - t) * At(tQc, int2(uint2(p) / 16u)), 16.0);
	}
	float least = 1e9;
	float2 best = 0;
	[loop] for (uint a = 0; a < 40; a++) {
		float s = 0;
		[loop] for (uint b = 0; b < 48; b++) s += min(dot(abs(v[a] - v[b]), 1.0), 24.0);
		if (s < least) { least = s; best = v[a]; }
	}
	uBlocks[id.xy] = best;
}

static const int2 kWay[4] = { int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1) };

// How far the two pictures are from each other under a motion, on points strewn round a block's centre. Where
// most of them fall outside a picture nothing is known, and it costs what a poor match does.
static const float kPast = 4.0;    // a point this little past an edge still counts, as the edge itself
float Cost(float2 c, float2 u)
{
	float s = 0, n = 0;
	[loop] for (uint i = 0; i < POINTS; i++) {
		const float2 p = c + kPoint[i], a = p - t * u, b = p + (1.0 - t) * u;
		if (all(min(min(p, a), b) >= -kPast) && all(max(max(p, a), b) < size + kPast)) {
			s += min(abs(tA.SampleLevel(sLin, (a + 0.5) / size, 0) - tC.SampleLevel(sLin, (b + 0.5) / size, 0)), 0.25);
			n += 1.0;
		}
	}
	return n * 6.0 > float(POINTS) ? s / n : 0.12;
}

// The k-th motion to try at a block.
float2 Found(int2 block, uint k)      // the last is none at all: a title, a channel's mark
{
	if (k == COUNT - 1) return 0;
	uint2 have;
	tBlocks.GetDimensions(have.x, have.y);
#ifdef SMALL
	const int2 from = clamp(block + kRound[k], 0, int2(blocks) - 1) >> 1;
#else
	const int2 from = block + kRound[k];
#endif
	return tBlocks[clamp(from, 0, int2(have) - 1)];
}

// A motion a thread, the blocks of a group trying the same one of theirs: most have been tried already,
// whole groups at a time, and are over at once.
[numthreads(8, 4, 1)] void Try(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= blocks)) return;
	const float2 c = (float2(id.xy) + 0.5) * kCell - 0.5;
	float2 u = Found(int2(id.xy), id.z);
	bool again = false;
	[loop] for (uint b = 0; b < id.z; b++) again = again || all(abs(Found(int2(id.xy), b) - u) < 0.25);
	float e = kNone;
	[branch] if (!again) {
		e = Cost(c, u);
		[loop] for (uint s = 0; s < STEPS; s++) {
			const float2 from = u;
			[loop] for (uint o = 0; o < 4; o++) {
				const float2 v = from + float2(kWay[o]) * kStep[s];
				const float x = Cost(c, v);
				if (x < e) { e = x; u = v; }
			}
		}
	}
	uTried[(id.y * blocks.x + id.x) * COUNT + id.z] = float3(u, e);
}

static const uint kBack[4] = { 1, 0, 3, 2 };
static const float4 kSide[4] = { float4(1, 0, 0, 0), float4(0, 1, 0, 0), float4(0, 0, 1, 0), float4(0, 0, 0, 1) };

[numthreads(4, 4, 1)] void Settle(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= blocks)) return;
	const uint at = (id.y * blocks.x + id.x) * COUNT;
	float4 said[COUNT];
	uint k;
	[loop] for (k = 0; k < COUNT; k++) said[k] = 0;
	[loop] for (uint d = 0; d < 4; d++) {
		const int2 n = int2(id.xy) + kWay[d];
		[branch] if (all(n >= 0) && all(n < int2(blocks))) {
			const uint nat = (n.y * blocks.x + n.x) * COUNT;
			float3 there[COUNT];
			[loop] for (uint j = 0; j < COUNT; j++) {
				there[j] = bTried[nat + j];
				if (!first) {
					const float4 h = bSaid[nat + j];
					there[j].z += dot(h, 1.0 - kSide[kBack[d]]);
				}
			}
			float least = 1e9, m[COUNT];
			[loop] for (k = 0; k < COUNT; k++) {
				const float3 own = bTried[at + k];
				m[k] = 1e9;
				[branch] if (own.z < kNone) {
					[loop] for (uint j = 0; j < COUNT; j++) m[k] = min(m[k], there[j].z + kTie * min(dot(abs(own.xy - there[j].xy), 1.0) / 8.0, 1.0));
					least = min(least, m[k]);
				}
			}
			[loop] for (k = 0; k < COUNT; k++) said[k] += min(m[k] - least, 1.0) * kSide[d];
		}
	}
	[loop] for (k = 0; k < COUNT; k++) uSaid[at + k] = said[k];
}

[numthreads(8, 8, 1)] void Take(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= blocks)) return;
	const uint at = (id.y * blocks.x + id.x) * COUNT;
	float least = 1e9;
	float2 best = 0;
	[loop] for (uint k = 0; k < COUNT; k++) {
		const float3 x = bTried[at + k];
		const float e = x.z + dot(bSaid[at + k], 1.0);
		if (e < least) { least = e; best = x.xy; }
	}
	uBlocks[id.xy] = best;
}
