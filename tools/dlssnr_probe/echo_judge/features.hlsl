// What cs_echo_judge.hlsl's network is told of each motion at a list of points, for judge.cpp to learn from:
// run by the bench (--tfggen --fgfeatures) in the place of the Judge pass, with all that pass has bound.
#include "../../../Shaders/d3d11/cs_echo_judge.hlsl"

StructuredBuffer<uint> bPoints : register(t11);
#define TOLD (FACTS + 8)
RWStructuredBuffer<float> bTold : register(u13);     // 9 motions a point, 33 values each: the network's 25, the two samples, whether there is a motion, its share's logarithm

[numthreads(64, 1, 1)] void Features(uint3 id : SV_DispatchThreadID)
{
	const uint at = bPoints[id.x];
	const float2 q = float2(at % fsize.x, at / fsize.x);
	float4 list[kCands];
	float2 still;
	const int n = Gather(q, list, still);
	float3 seen[kCands], least = 1e9;
	[unroll] for (int e = 0; e < kCands; e++) seen[e] = 0;
	[loop] for (int i = 0; i < n; i++) {
		seen[i] = Seen(q, list[i].xy);
		least = min(least, seen[i]);
	}
	[loop] for (int z = 0; z < kCands; z++) {
		uint o = (id.x * kCands + z) * TOLD;
		if (z >= n) {
			[loop] for (int e = 0; e < TOLD; e++) bTold[o + e] = 0;
			continue;
		}
		const float2 u = list[z].xy;
		const Facts f = Told(q, list[z], seen[z], least);
		const float3 A = tA.SampleLevel(sLin, Uv(q + t * u), 0).rgb, C = tC.SampleLevel(sLin, Uv(q - (1.0 - t) * u), 0).rgb;
#ifdef LEARNED
		const float v[TOLD] = { f.a1.x, f.a1.y, f.a1.z, f.a1.w, f.a2.x, f.a2.y, f.a2.z, f.a3.x, f.a3.y, f.c1.x, f.c1.y, f.c1.z, f.c1.w, f.c2.x, f.c2.y, f.c2.z, f.c3.x, f.c3.y,
#else
		const float v[TOLD] = { f.a1.x, f.a1.y, f.a1.z, f.a1.w, f.a2.x, f.a2.y, f.a2.z, f.c1.x, f.c1.y, f.c1.z, f.c1.w, f.c2.x, f.c2.y, f.c2.z,
#endif
			f.b1.x, f.b1.y, f.b1.z, f.b1.w, f.b2.x, f.b2.y, f.b2.z, f.b2.w, f.b3.x, f.b3.y, f.b3.z, A.x, A.y, A.z, C.x, C.y, C.z, 1.0, log(list[z].z) };
		[loop] for (int k = 0; k < TOLD; k++) bTold[o + k] = v[k];
	}
}
