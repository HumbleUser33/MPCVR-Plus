// How much grain each place of the picture is given (ps_grain.hlsl), a texel for 8 x 8 pixels of
// the film's luma.
//
// A codec short of bits wipes the fine texture off a wall or a cheek and leaves flat patches in its
// place. The deblocking takes the patches down and what remains is smoother than any film: what
// little is left of a step shows better on it, not worse. RTX Video Super Resolution goes the other
// way. Measured on a television film, it takes a tenth of the patches out and draws a fine texture
// over them, twice the film's own, which is what hides them; on a plain grey it draws nothing.
//
// So the grain goes where the cleaning found something to repair, and brings the fine texture there
// up to a level, whatever is left of the film's own counted in it. Nothing on an undamaged picture, which
// the cleaning gives back as it came, and nothing on leaves or on an edge, which have more already.
//
// PASS 0  over each tile, the squares of the change the eye takes for a patch, the cleaned luma less
//         the decoded one smoothed over 5 x 5, and of the cleaned luma's fine texture, what it has
//         more than its mean of 3 x 3; in codes of 8 bits.
// PASS 1  both over 3 x 3 tiles, and the grain they call for: its rms, in the same codes.

#ifndef PASS
#define PASS 0
#endif

cbuffer GrainDose : register(b0)
{
	uint2 planeSize;     // the luma, in its own pixels
	uint2 tiles;
	float level;         // the fine texture a repaired place is brought to, rms in codes of 8 bits
	float own;           // the share of the film's own that is still as fine once enlarged
	float2 pad;
};

#if PASS == 0

Texture2D<float> Decoded : register(t0);
Texture2D<float> Cleaned : register(t1);
RWTexture2D<float2> Sums : register(u0);

#define SIDE 12          // the tile and 2 round it
groupshared float2 g[SIDE * SIDE];   // the change, the cleaned luma
groupshared float2 squares[SIDE * SIDE];

[numthreads(SIDE, SIDE, 1)]
void main(uint3 id : SV_GroupThreadID, uint3 tile : SV_GroupID, uint at : SV_GroupIndex)
{
	const int2 p = clamp((int2)(tile.xy * 8 + id.xy) - 2, 0, (int2)planeSize - 1);
	const float cleaned = Cleaned.Load(int3(p, 0)) * 255.0;
	g[at] = float2(cleaned - Decoded.Load(int3(p, 0)) * 255.0, cleaned);
	GroupMemoryBarrierWithGroupSync();

	float2 v = 0;
	if (all(id.xy >= 2) && all(id.xy < SIDE - 2)) {
		float change = 0, mean = 0;
		[unroll] for (int j = -2; j <= 2; j++) {
			[unroll] for (int i = -2; i <= 2; i++) {
				const float2 q = g[(int)at + j * SIDE + i];
				change += q.x;
				mean += (abs(i) <= 1 && abs(j) <= 1) ? q.y : 0.0;
			}
		}
		v = float2(change / 25.0, g[at].y - mean / 9.0);
	}
	squares[at] = v * v;
	GroupMemoryBarrierWithGroupSync();

	if (at == 0) {
		float2 sum = 0;
		[loop] for (uint k = 0; k < SIDE * SIDE; k++) {
			sum += squares[k];
		}
		Sums[tile.xy] = sum / 64.0;
	}
}

#else

Texture2D<float2> Sums : register(t0);
RWTexture2D<float> Dose : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= tiles)) {
		return;
	}
	float2 mean = 0;
	[unroll] for (int j = -1; j <= 1; j++) {
		[unroll] for (int i = -1; i <= 1; i++) {
			mean += Sums.Load(int3(clamp((int2)id.xy + int2(i, j), 0, (int2)tiles - 1), 0));
		}
	}
	mean /= 9.0;
	// Between an undamaged picture, which the network moves by hundredths of a code here, and the middle
	// of a repaired wall, 0.3 on the film this was set on.
	const float repaired = smoothstep(0.08, 0.28, sqrt(mean.x));
	Dose[id.xy] = sqrt(max(level * level * repaired - own * own * mean.y, 0.0));
}

#endif
