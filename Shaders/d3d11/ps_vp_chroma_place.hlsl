// A plane of a 4:2:0 picture as the video processor is given it (Source/VPChromaPlace.h): each sample taken
// a quarter or two of a sample from its own place, since the processor will show it as far on the other
// side. With no shift, the plane as it is.
//
// The four taps go under zero, to undo beforehand the tent the processor spreads each sample into. What
// they overshoot is held to the samples the place lies between, so no colour is given that the film has
// not got there: a shape gets sharper, never a halo.

Texture2D<float2> tex : register(t0);

cbuffer PS_CONSTANTS : register(b0)
{
	float4 across;
	float4 down;
	int2 first;       // from the sample written to the second of the four taps
	int2 last;        // of the plane
	int2 pair;        // 1 where the place lies between two samples, 0 on one
	float quantStep;  // what the processor's plane keeps, 0 for all sixteen bits
	float pad;
};

#define VEC float2
#include "clean_store.hlsli"

struct PS_INPUT
{
	float4 Pos : SV_POSITION;
	float2 Tex : TEXCOORD;
};

float4 main(PS_INPUT input) : SV_Target
{
	const int2 p = int2(input.Pos.xy);
	const int2 q = p + first;
	float2 sum = 0, low = 1, high = 0;
	[unroll] for (int y = 0; y < 4; y++) {
		float2 row = 0;
		[unroll] for (int x = 0; x < 4; x++) {
			const float2 s = tex.Load(int3(clamp(q + int2(x - 1, y - 1), int2(0, 0), last), 0));
			row += across[x] * s;
			if (x >= 1 && x <= 1 + pair.x && y >= 1 && y <= 1 + pair.y) {
				low = min(low, s);
				high = max(high, s);
			}
		}
		sum += down[y] * row;
	}
	return float4(Store(clamp(sum, low, high), uint2(p)), 0, 1);
}
