// The passes --tfgmotion (fgmotion_suite.inl) tries on the motion a frame generator is
// given, compiled by the harness when it runs: none of them is in the filter yet. Each is
// kept only if the suite shows it is worth its cost.
//
// Combine: the frame generation branch's CMotionCombine (cs_motion_combine.hlsl there,
//   bec75c49), as it was: for every pixel Optical Flow's vector, EchoStorm's or none,
//   whichever makes its 3x3 surroundings match the picture before best, Optical Flow's
//   kept unless another matches better by a bias.
// Refine, Fill: Veyra's FlowRefine and FlowFill (github.com/Likely7/Veyra-NRVideo,
//   shaders/FlowRefine.hlsl and FlowFill.hlsl, GPL-3.0 as this project), there run on
//   NVIDIA Optical Flow's vectors a 4x4 block. Here the field is any source's, a vector a
//   pixel, read at the centre of each 4x4 block for the candidates, so that every source
//   can be given the same passes:
//   - Refine: of the vectors of the block and its 8 neighbours, the one under which the
//     3x3 luma around the pixel matches the picture before best (the block's own wins a
//     tie by 0.004); and with the backward field, how far the point it lands on flows back
//     from the pixel;
//   - Fill: a pixel that still matches badly (cost over 0.06) or does not flow back (over
//     2 pixels) takes the vector of the nearest confident pixel of most alike colour, on a
//     star of 8 directions out to 64 pixels.
// Upscale: a field at another size, sampled bilinear and its vectors scaled with it.
// Warp: the picture before moved by the vectors onto the picture now (mode 0), or the two
//   met half way (mode 1), a measure of the vectors no generator stands between.
//
// Vectors are in pixels, from a pixel of the picture now to where it was in the one before.

#include "../../Shaders/d3d11/echo_hdr.hlsli"

Texture2D<float4> tCur : register(t0);      // the picture now
Texture2D<float4> tPrev : register(t1);     // the picture before
Texture2D<float2> tA : register(t2);        // a field: Optical Flow's, the forward one, or the one to scale
Texture2D<float2> tB : register(t3);        // EchoStorm's, or the backward field (before -> now)
Texture2D<float4> tRefined : register(t4);  // Refine's output
RWTexture2D<float2> uVec : register(u0);
RWTexture2D<float4> uRefined : register(u1);
RWTexture2D<unorm float4> uColor : register(u2);
SamplerState sLinear : register(s0);

cbuffer C : register(b0)
{
	uint2 size;       // the output's size, and the pictures'
	uint2 srcSize;    // Upscale: the field's own size
	uint encoding;    // 0 SDR, 2 PQ (echo_hdr.hlsli)
	float white;      // nits of the SDR white an HDR picture is compared under
	float bias;       // Combine: how much better another vector must match
	uint mode;        // Refine: 1 with a backward field; Fill: 1 its check is used; Warp: 0 onto now, 1 half way
};

float Luma601(float3 c) { return dot(ToSdr(c, encoding, white), float3(0.299, 0.587, 0.114)); }
float Luma709(float3 c) { return dot(ToSdr(c, encoding, white), float3(0.2126, 0.7152, 0.0722)); }

[numthreads(8, 8, 1)]
void Combine(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= size.x || id.y >= size.y) return;
	const int2 p = int2(id.xy), last = int2(size) - 1;
	const float2 inv = 1.0 / float2(size);
	float c[9];
	[unroll] for (int k = 0; k < 9; ++k) c[k] = Luma601(tCur.Load(int3(clamp(p + int2(k % 3 - 1, k / 3 - 1), int2(0, 0), last), 0)).rgb);

	float2 cand[3];
	cand[0] = tA.Load(int3(p, 0));
	cand[1] = float2(0, 0);
	cand[2] = tB.Load(int3(p, 0));
	float2 best = cand[0];
	float bestCost = 1e30;
	[unroll] for (int n = 0; n < 3; ++n) {
		if (n > 0 && all(abs(cand[n] - cand[0]) < 0.05)) continue;   // the same as Optical Flow's
		float s = n == 0 ? 0.0 : bias;
		[unroll] for (int k2 = 0; k2 < 9; ++k2) {
			const float2 at = (float2(p + int2(k2 % 3 - 1, k2 / 3 - 1)) + 0.5 + cand[n]) * inv;
			s += abs(c[k2] - Luma601(tPrev.SampleLevel(sLinear, at, 0).rgb)) * (1.0 / 9.0);
		}
		if (s < bestCost) { bestCost = s; best = cand[n]; }
	}
	uVec[id.xy] = best;
}

static const int kGrid = 4;

// The vector of the 4x4 block holding pixel q: the field at the block's centre.
float2 BlockVector(Texture2D<float2> field, int2 block, int2 last)
{
	return field.Load(int3(clamp(block * kGrid + kGrid / 2, int2(0, 0), last), 0));
}

[numthreads(16, 16, 1)]
void Refine(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= size.x || id.y >= size.y) return;
	const int2 p = int2(id.xy), last = int2(size) - 1;
	float current[9];
	[unroll] for (int j = 0; j < 9; ++j) current[j] = Luma709(tCur.Load(int3(clamp(p + int2(j % 3 - 1, j / 3 - 1), int2(0, 0), last), 0)).rgb);
	const int2 block = p / kGrid;
	float bestCost = 1e9;
	float2 best = 0;
	[unroll] for (int k = 0; k < 9; ++k) {
		const float2 v = BlockVector(tA, block + int2(k % 3 - 1, k / 3 - 1), last);
		const int2 q = p + int2(round(v));
		float cost = 0;
		[unroll] for (int j2 = 0; j2 < 9; ++j2) cost += abs(current[j2] - Luma709(tPrev.Load(int3(clamp(q + int2(j2 % 3 - 1, j2 / 3 - 1), int2(0, 0), last), 0)).rgb));
		cost /= 9;
		if (k != 4) cost += 0.004;
		if (cost < bestCost) { bestCost = cost; best = v; }
	}
	float disagreement = 0;
	if (mode & 1) {
		const int2 back = int2(floor((float2(p) + 0.5 + best) / kGrid));
		disagreement = length(best + BlockVector(tB, back, last));
	}
	uRefined[id.xy] = float4(best, bestCost, disagreement);
}

static const int2 kDirections[8] = { int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1), int2(1, 1), int2(-1, 1), int2(1, -1), int2(-1, -1) };
static const int kRadii[9] = { 2, 4, 8, 12, 16, 24, 32, 48, 64 };
static const float kThreshold = 0.06, kDistanceWeight = 0.002, kConsistency = 2.0, kSource = 0.5;

bool Confident(float4 r) { return r.z <= kThreshold && ((mode & 1) == 0 || r.w <= kSource); }
bool ToFill(float4 r) { return r.z > kThreshold || ((mode & 1) != 0 && r.w > kConsistency); }

[numthreads(16, 16, 1)]
void Fill(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= size.x || id.y >= size.y) return;
	const int2 p = int2(id.xy);
	const float4 own = tRefined.Load(int3(p, 0));
	if (!ToFill(own)) { uVec[id.xy] = own.xy; return; }
	const float3 colour = tCur.Load(int3(p, 0)).rgb;
	float bestScore = 1e9;
	float2 v = own.xy;
	[loop] for (int r = 0; r < 9; ++r) {
		[unroll] for (int d = 0; d < 8; ++d) {
			const int2 q = p + kDirections[d] * kRadii[r];
			if (any(q < 0) || q.x >= int(size.x) || q.y >= int(size.y)) continue;
			const float4 candidate = tRefined.Load(int3(q, 0));
			if (!Confident(candidate)) continue;
			const float3 delta = tCur.Load(int3(q, 0)).rgb - colour;
			const float score = dot(abs(delta), float3(1, 1, 1)) + kDistanceWeight * kRadii[r];
			if (score < bestScore) { bestScore = score; v = candidate.xy; }
		}
	}
	uVec[id.xy] = v;
}

[numthreads(8, 8, 1)]
void Upscale(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= size.x || id.y >= size.y) return;
	const float2 at = (float2(id.xy) + 0.5) / float2(size);
	uVec[id.xy] = tA.SampleLevel(sLinear, at, 0) * (float2(size) / float2(srcSize));
}

[numthreads(8, 8, 1)]
void Warp(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= size.x || id.y >= size.y) return;
	const float2 inv = 1.0 / float2(size), p = float2(id.xy) + 0.5;
	const float2 v = tA.Load(int3(id.xy, 0));
	float4 c;
	if (mode == 0) {
		c = tPrev.SampleLevel(sLinear, (p + v) * inv, 0);
	} else {
		c = 0.5 * tPrev.SampleLevel(sLinear, (p + 0.5 * v) * inv, 0) + 0.5 * tCur.SampleLevel(sLinear, (p - 0.5 * v) * inv, 0);
	}
	uColor[id.xy] = float4(c.rgb, 1);
}
