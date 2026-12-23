// Jinc2m, ps_resize_onepass_jinc2.hlsl's: the same 16 texels, the same weights and the same
// anti-ringing. The weight of a texel at a distance d, sin(0.416 pi d) sin(0.985 pi d) / d^2, is
// a smooth function of d^2, which no texel of the 4x4 has above 8: here a polynomial of degree 9
// in d^2 / 4 - 1, off by 7.5e-6 of the centre's weight at most (0.005 of an 8-bit level in the
// picture), where the formula took a square root and two sines a texel. It is of the weight over
// the centre's, which the sum of the weights divides out.
Texture2D tex : register(t0);
SamplerState samp : register(s0);

cbuffer PS_CONSTANTS : register(b0)
{
    float2 wh;
    float2 dxdy;
    float2 scale;
};

#include "dither_tail.hlsli"

struct PS_INPUT
{
    float4 Pos : SV_POSITION;
    float2 Tex : TEXCOORD;
};

#define JINC2_AR_STRENGTH 0.8

// d2: the squared distances of a row's four texels.
float4 Weights(const float4 d2)
{
    const float4 x = d2 * 0.25 - 1.0;
    float4 w = -0.0176413814;
    w = w * x + 0.0728897975;
    w = w * x - 0.193969272;
    w = w * x + 0.413418966;
    w = w * x - 0.572260529;
    w = w * x + 0.341390108;
    w = w * x + 0.173396993;
    w = w * x - 0.329853129;
    w = w * x + 0.105403954;
    w = w * x - 0.00292321069;
    return w;
}

float4 main(PS_INPUT input) : SV_Target
{
    const float2 pc = input.Tex * wh;
    const float2 tc = floor(pc - 0.5) + 0.5;
    const float2 f = pc - tc;
    const float4 x2 = (f.x - float4(-1, 0, 1, 2)) * (f.x - float4(-1, 0, 1, 2));
    const float4 y2 = (f.y - float4(-1, 0, 1, 2)) * (f.y - float4(-1, 0, 1, 2));

    // Every texel read from the middle of its own, so that no rounding can take its neighbour.
    const float2 at = tc * dxdy;
    float3 color = 0;
    float total = 0;
    float3 lo = 1e9, hi = -1e9;
    [unroll] for (int j = 0; j < 4; j++) {
        const float4 w = Weights(x2 + y2[j]);
        total += dot(w, 1.0);
        [unroll] for (int i = 0; i < 4; i++) {
            const float3 c = tex.Sample(samp, at, int2(i - 1, j - 1)).rgb;
            color += w[i] * c;
            if ((i == 1 || i == 2) && (j == 1 || j == 2)) {
                lo = min(lo, c);
                hi = max(hi, c);
            }
        }
    }
    color /= total;
    color = lerp(color, clamp(color, lo, hi), JINC2_AR_STRENGTH);
    return Dithered(float4(color, 1), input.Pos);
}
