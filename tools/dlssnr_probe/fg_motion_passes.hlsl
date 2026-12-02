// The passes --tfgmotion (fgmotion_suite.inl) tries on the motion a frame generator is
// given, compiled by the harness when it runs. Each is kept only if the suite shows it is
// worth its cost; Refine and Fill are the filter's own now (Shaders/d3d11/cs_motion_edge.hlsl,
// Edge Aegis), included below, so that the R/F rows measure what the filter runs.
//
// Combine: the frame generation branch's CMotionCombine (cs_motion_combine.hlsl there,
//   bec75c49), as it was: for every pixel Optical Flow's vector, EchoStorm's or none,
//   whichever makes its 3x3 surroundings match the picture before best, Optical Flow's
//   kept unless another matches better by a bias.
// Luma, Refine, Fill: Veyra's FlowRefine and FlowFill, the filter's Edge Aegis: its file says
//   what they do.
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
Texture2D<float> tLumaCur : register(t5);   // Luma's of the picture now
Texture2D<float> tLumaPrev : register(t6);  // and of the picture before
RWTexture2D<float2> uVec : register(u0);
RWTexture2D<float4> uRefined : register(u1);
RWTexture2D<unorm float4> uColor : register(u2);
RWTexture2D<float> uLuma : register(u3);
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

#define MOTION_EDGE_DECLARED
#include "../../Shaders/d3d11/cs_motion_edge.hlsl"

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
