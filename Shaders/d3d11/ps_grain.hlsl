// The grain, on the picture at the size it is shown at and as the last thing done to it: nothing
// enlarges it nor sharpens it. How much each place gets is cs_grain_dose.hlsl's.
//
// It is what RTX Video Super Resolution's looks like, measured: white, a pixel of the screen each,
// mostly the same in the three channels and partly each its own, and new with every picture of the
// film. The same picture drawn again gets the same one (seed), so a pause does not shimmer.
//
// Its size is said in codes of an 8-bit SDR picture. On a picture that leaves in PQ it is laid on
// what those codes would be, a gamma of 2.2 with white at 203 nits, and comes to the same to the eye.
//
// QUANTIZATION is the swap chain's largest code: the pass ends on the dither as ps_final_pass.hlsl
// does, or rounds where there is none, which the grain dithers itself.

#include "../convert/st2084.hlsl"

Texture2D tex : register(t0);
Texture2D texDither : register(t1);
Texture2D<float> texDose : register(t2);
SamplerState samp : register(s0);
SamplerState sampDose : register(s2);   // bilinear, clamped

cbuffer GrainConstants : register(b0)
{
	float4 toDoseX;      // a pixel of the target to the dose's texture: x y 1 0
	float4 toDoseY;
	float2 ditherCell;
	uint   seed;
	float  strength;     // a code of the dose in codes of a channel; 0: no grain on this picture
	float  dither;       // 1: the matrix; 0: rounded
	float  pq;           // 1: the picture is in PQ
	float2 pad;
};

struct PS_INPUT
{
	float4 Pos : SV_POSITION;
	float2 Tex : TEXCOORD;
};

// pcg3d (http://jcgt.org/published/0009/03/02/), as cs_deband.hlsl's.
uint3 Next(uint3 s)
{
	s = 1664525u * s + 1013904223u;
	s.x += s.y * s.z;
	s.y += s.z * s.x;
	s.z += s.x * s.y;
	s ^= s >> 16u;
	s.x += s.y * s.z;
	s.y += s.z * s.x;
	s.z += s.x * s.y;
	return s;
}

float4 main(PS_INPUT input) : SV_Target
{
	float4 color = tex.Sample(samp, input.Tex);

	const float2 at = float2(dot(toDoseX.xyz, float3(input.Pos.xy, 1.0)), dot(toDoseY.xyz, float3(input.Pos.xy, 1.0)));
	const float sigma = strength * texDose.SampleLevel(sampDose, at, 0);
	[branch] if (sigma > 0.0) {
		// Each number a sum of two, a triangle: its rms is 1 / sqrt(6) of its reach.
		const uint3 a = Next(uint3(input.Pos.xy, seed));
		const uint3 b = Next(a);
		const float3 lo = float3((a & 0xFFFFu) + (a >> 16u)) / 65535.0 - 1.0;
		const float3 hi = float3((b & 0xFFFFu) + (b >> 16u)) / 65535.0 - 1.0;
		// 0.65 of its power common to the three channels.
		const float3 grain = sqrt(6.0) * sigma / 255.0 * (0.806 * hi.x + 0.592 * lo);
		if (pq > 0.0) {
			const float3 nits = ST2084ToLinear(float4(saturate(color.rgb), 0.0), 10000.0).rgb;
			const float3 code = pow(nits / 203.0, 1.0 / 2.2);
			color.rgb = LinearToST2084(float4(203.0 * pow(max(code + grain, 0.0), 2.2), 0.0), 10000.0).rgb;
		} else {
			color.rgb += grain;
		}
	}

	const uint2 cell = ((uint2)input.Pos.xy + (uint2)ditherCell) & 31;
	const float threshold = dither > 0.0 ? texDither.Load(int3(cell, 0)).x : 0.5;
	return floor(saturate(color) * QUANTIZATION + threshold) / QUANTIZATION;
}
