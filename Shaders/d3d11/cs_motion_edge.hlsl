// Edge Aegis: Veyra's FlowRefine and FlowFill (github.com/Likely7/Veyra-NRVideo,
// shaders/FlowRefine.hlsl and FlowFill.hlsl, GPL-3.0 as this project). The vectors a picture made
// between two stands on, refined along the edges by matching the pictures again, checked against
// the vectors of the other direction, and filled from their neighbours where they still do not
// hold. Veyra runs it on NVIDIA Optical Flow's vectors, a 4x4 block each; here the field is a
// vector a pixel, read at the centre of each 4x4 block for the candidates, so that any source can
// be given it (Source/FrameGen/EdgeAegis.cpp, and the harness's --tfgmotion, which includes this
// file for its own rows):
// - Luma: a picture's luma, once, for Refine to read. Computed by Refine for each of the 90
//   samples a pixel compares, each of an HDR picture's turned to its SDR view, Refine and Fill
//   took 6.0 ms at 1080p on an RTX 4060 where an SDR picture's took 1.4; 1.5 for both now;
// - Refine: of the vectors of the block and its 8 neighbours, the one under which the 3x3 luma
//   around the pixel matches the picture before best (the block's own wins a tie by 0.004); and
//   with the backward field (mode 1), how far the point it lands on flows back from the pixel;
// - Fill: a pixel that still matches badly (cost over 0.06) or does not flow back (over 2
//   pixels) takes the vector of the nearest confident pixel of most alike colour, on a star of 8
//   directions out to 64 pixels;
// - Merge, before them where it is asked for: two fields made one, a pixel at a time (below).
//
// Vectors are in pixels, from a pixel of the picture now to where it was in the one before.

#ifndef MOTION_EDGE_DECLARED
#include "echo_hdr.hlsli"

Texture2D<float4> tCur : register(t0);      // the picture now
Texture2D<float4> tPrev : register(t1);     // the picture before
Texture2D<float2> tA : register(t2);        // the forward field (now -> before)
Texture2D<float2> tB : register(t3);        // the backward field (before -> now)
Texture2D<float4> tRefined : register(t4);  // Refine's output
Texture2D<float> tLumaCur : register(t5);   // Luma's of the picture now
Texture2D<float> tLumaPrev : register(t6);  // and of the picture before
RWTexture2D<float2> uVec : register(u0);
RWTexture2D<float4> uRefined : register(u1);
RWTexture2D<float> uLuma : register(u3);
SamplerState sLinear : register(s0);

// The harness's passes share these constants and include this file: bias is theirs.
cbuffer C : register(b0)
{
	uint2 size;       // the pictures' and the fields' size: what a pass writes
	uint2 srcSize;    // Down, VecDown and Up: the size of what they read
	uint encoding;    // 0 SDR, 2 PQ (echo_hdr.hlsli)
	float white;      // nits of the SDR white an HDR picture is compared under
	float bias;
	uint mode;        // 1: the backward field is given, and checked against
};
#endif

float EdgeLuma(float3 c) { return dot(ToSdr(c, encoding, white), float3(0.2126, 0.7152, 0.0722)); }

static const int kEdgeGrid = 4;

// The vector of the 4x4 block holding pixel q: the field at the block's centre.
float2 EdgeBlockVector(Texture2D<float2> field, int2 block, int2 last)
{
	return field.Load(int3(clamp(block * kEdgeGrid + kEdgeGrid / 2, int2(0, 0), last), 0));
}

[numthreads(16, 16, 1)]
void Luma(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= size.x || id.y >= size.y) return;
	uLuma[id.xy] = EdgeLuma(tCur.Load(int3(id.xy, 0)).rgb);
}

[numthreads(16, 16, 1)]
void Refine(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= size.x || id.y >= size.y) return;
	const int2 p = int2(id.xy), last = int2(size) - 1;
	float current[9];
	[unroll] for (int j = 0; j < 9; ++j) current[j] = tLumaCur.Load(int3(clamp(p + int2(j % 3 - 1, j / 3 - 1), int2(0, 0), last), 0));
	const int2 block = int2(id.xy / uint(kEdgeGrid));   // p's block: p is never negative
	float bestCost = 1e9;
	float2 best = 0;
	[unroll] for (int k = 0; k < 9; ++k) {
		const float2 v = EdgeBlockVector(tA, block + int2(k % 3 - 1, k / 3 - 1), last);
		const int2 q = p + int2(round(v));
		float cost = 0;
		[unroll] for (int j2 = 0; j2 < 9; ++j2) cost += abs(current[j2] - tLumaPrev.Load(int3(clamp(q + int2(j2 % 3 - 1, j2 / 3 - 1), int2(0, 0), last), 0)));
		cost /= 9;
		if (k != 4) cost += 0.004;
		if (cost < bestCost) { bestCost = cost; best = v; }
	}
	float disagreement = 0;
	if (mode & 1) {
		const int2 back = int2(floor((float2(p) + 0.5 + best) / kEdgeGrid));
		disagreement = length(best + EdgeBlockVector(tB, back, last));
	}
	uRefined[id.xy] = float4(best, bestCost, disagreement);
}

static const int2 kEdgeDirections[8] = { int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1), int2(1, 1), int2(-1, 1), int2(1, -1), int2(-1, -1) };
static const int kEdgeRadii[9] = { 2, 4, 8, 12, 16, 24, 32, 48, 64 };
static const float kEdgeThreshold = 0.06, kEdgeDistanceWeight = 0.002, kEdgeConsistency = 2.0, kEdgeSource = 0.5;

bool EdgeConfident(float4 r) { return r.z <= kEdgeThreshold && ((mode & 1) == 0 || r.w <= kEdgeSource); }
bool EdgeToFill(float4 r) { return r.z > kEdgeThreshold || ((mode & 1) != 0 && r.w > kEdgeConsistency); }

[numthreads(16, 16, 1)]
void Fill(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= size.x || id.y >= size.y) return;
	const int2 p = int2(id.xy);
	const float4 own = tRefined.Load(int3(p, 0));
	if (!EdgeToFill(own)) { uVec[id.xy] = own.xy; return; }
	const float3 colour = tCur.Load(int3(p, 0)).rgb;
	float bestScore = 1e9;
	float2 v = own.xy;
	[loop] for (int r = 0; r < 9; ++r) {
		[unroll] for (int d = 0; d < 8; ++d) {
			const int2 q = p + kEdgeDirections[d] * kEdgeRadii[r];
			if (any(q < 0) || q.x >= int(size.x) || q.y >= int(size.y)) continue;
			const float4 candidate = tRefined.Load(int3(q, 0));
			if (!EdgeConfident(candidate)) continue;
			const float3 delta = tCur.Load(int3(q, 0)).rgb - colour;
			const float score = dot(abs(delta), float3(1, 1, 1)) + kEdgeDistanceWeight * kEdgeRadii[r];
			if (score < bestScore) { bestScore = score; v = candidate.xy; }
		}
	}
	uVec[id.xy] = v;
}

// Merge (CEdgeAegis::RunMerged): a field taken from two, a pixel at a time, before Refine and Fill.
// Of the first field's vector, none, and the second's, the one under which the 3x3 luma around the
// pixel matches the picture before best, the first kept unless another matches better by bias:
// the harness's Combine (tools/dlssnr_probe/fg_motion_passes.hlsl), the frame generation branch's
// CMotionCombine, as --tfgmotion --fgcamera measured it. Given the camera model's cleaned field
// first and Optical Flow's raw one, the camera for the background and the raw measure where
// something moves on its own.
float EdgeLuma601(float3 c) { return dot(ToSdr(c, encoding, white), float3(0.299, 0.587, 0.114)); }

[numthreads(16, 16, 1)]
void Merge(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= size.x || id.y >= size.y) return;
	const int2 p = int2(id.xy), last = int2(size) - 1;
	const float2 inv = 1.0 / float2(size);
	float c[9];
	[unroll] for (int k = 0; k < 9; ++k) c[k] = EdgeLuma601(tCur.Load(int3(clamp(p + int2(k % 3 - 1, k / 3 - 1), int2(0, 0), last), 0)).rgb);

	float2 cand[3];
	cand[0] = tA.Load(int3(p, 0));
	cand[1] = float2(0, 0);
	cand[2] = tB.Load(int3(p, 0));
	float2 best = cand[0];
	float bestCost = 1e30;
	[unroll] for (int n = 0; n < 3; ++n) {
		if (n > 0 && all(abs(cand[n] - cand[0]) < 0.05)) continue;   // the same as the first field's
		float s = n == 0 ? 0.0 : bias;
		[unroll] for (int k2 = 0; k2 < 9; ++k2) {
			const float2 at = (float2(p + int2(k2 % 3 - 1, k2 / 3 - 1)) + 0.5 + cand[n]) * inv;
			s += abs(c[k2] - EdgeLuma601(tPrev.SampleLevel(sLinear, at, 0).rgb)) * (1.0 / 9.0);
		}
		if (s < bestCost) { bestCost = s; best = cand[n]; }
	}
	uVec[id.xy] = best;
}

// At half resolution (CEdgeAegis, bHalf): Refine and Fill on the pictures and the fields brought to
// half their size each way, a quarter of the work, and the vectors taken back to the picture's
// size. Declared outside the block above: the harness declares its own and has nothing there.
RWTexture2D<float4> uHalf : register(u4);

// The picture at half its size, each pixel the mean of the 2x2 under it, and its luma.
[numthreads(16, 16, 1)]
void Down(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= size.x || id.y >= size.y) return;
	const int2 q = int2(id.xy) * 2, last = int2(srcSize) - 1;
	const float4 c = 0.25 * (tCur.Load(int3(min(q, last), 0)) + tCur.Load(int3(min(q + int2(1, 0), last), 0))
		+ tCur.Load(int3(min(q + int2(0, 1), last), 0)) + tCur.Load(int3(min(q + int2(1, 1), last), 0)));
	uHalf[id.xy] = c;
	uLuma[id.xy] = EdgeLuma(c.rgb);
}

// A field at half its size: the mean of the 2x2 vectors under it, in half-size pixels.
[numthreads(16, 16, 1)]
void VecDown(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= size.x || id.y >= size.y) return;
	const int2 q = int2(id.xy) * 2, last = int2(srcSize) - 1;
	const float2 v = tA.Load(int3(min(q, last), 0)) + tA.Load(int3(min(q + int2(1, 0), last), 0))
		+ tA.Load(int3(min(q + int2(0, 1), last), 0)) + tA.Load(int3(min(q + int2(1, 1), last), 0));
	uVec[id.xy] = v * 0.125;
}

// And back: the half-size field sampled between its pixels, in the picture's pixels.
[numthreads(16, 16, 1)]
void Up(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= size.x || id.y >= size.y) return;
	const float2 at = (float2(id.xy) + 0.5) / float2(size);
	uVec[id.xy] = tA.SampleLevel(sLinear, at, 0) * (float2(size) / float2(srcSize));
}
