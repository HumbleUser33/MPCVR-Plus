// RIFE's output (Source/FrameGen/rife/RifeGenerator.cpp), made into the picture: the network gives
// the flow and the mask its own end would make the picture with (rife_convert.py --flow), five
// planes of its size (Wp x Hp, the pictures at Wn x Hn in it):
//   0-1  the flow to the picture before, x and y, in the network's pixels
//   2-3  the flow to the picture after
//   4    the mask, before its sigmoid: the share of the picture before
// and the picture made, W x H, is made from them as that end makes it -- each picture warped by
// its flow, bilinear and clamped at the edges (GridSample, align_corners, border), the two blended
// by the mask -- but at the pictures' own size and in 32-bit floats. Where the network worked at
// half the size, the flow and the mask are carried to it bilinearly, as RIFE's scale 0.5 carries
// them, the flow multiplied by the ratio. The pictures' values as they are coded (PQ for
// R10G10B10A2), as the network was given them; written into RGBA8 or R10G10B10A2 as EchoFG's are.

Texture2D<float4> Before : register(t0);
Texture2D<float4> After  : register(t1);
SamplerState Linear : register(s0);   // bilinear, clamped
// Read through a UAV: the buffer stays in the state DirectML is given it in.
RWByteAddressBuffer Tensor : register(u1);
#ifdef MOTION
RWTexture2D<float4> Made : register(u0);
#else
RWTexture2D<unorm float4> Made : register(u0);
#endif

cbuffer Constants : register(b0)
{
	uint W, H;      // the pictures
	uint Wn, Hn;    // the pictures at the network
	uint Wp, Hp;    // the network's
	uint Half;      // the tensor in half floats; else in single ones
	uint Pad;
};

float Get(uint plane, uint2 p)
{
	const uint i = (plane * Hp + p.y) * Wp + p.x;
	if (Half) {
		const uint word = Tensor.Load(4 * (i >> 1));
		return f16tof32((i & 1) ? word >> 16 : word);
	}
	return asfloat(Tensor.Load(4 * i));
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
#ifdef MOTION
	// The network's own words, for another to weigh: at its size, the two flows in the pictures'
	// pixels, and below them the share of the picture before.
	if (id.x < Wn && id.y < 2 * Hn) {
		const uint2 p = uint2(id.x, id.y % Hn);
		const float2 up = float2(W, H) / float2(Wn, Hn);
		Made[id.xy] = id.y < Hn ? float4(Get(0, p), Get(1, p), Get(2, p), Get(3, p)) * up.xyxy : Get(4, p);
	}
	return;
#endif
	if (id.x >= W || id.y >= H) {
		return;
	}
	// Where this pixel is on the network's pictures, and its four pixels there: the one itself
	// at the same size.
	const float2 size = float2(W, H), net = float2(Wn, Hn);
	const float2 at = clamp((id.xy + 0.5) * net / size - 0.5, 0.0, net - 1.0);
	const uint2 p0 = (uint2)at, p1 = min(p0 + 1, uint2(Wn - 1, Hn - 1));
	const float2 f = at - p0;
	float v[5];
	[unroll] for (uint c = 0; c < 5; c++) {
		const float top = lerp(Get(c, p0), Get(c, uint2(p1.x, p0.y)), f.x);
		const float bottom = lerp(Get(c, uint2(p0.x, p1.y)), Get(c, p1), f.x);
		v[c] = lerp(top, bottom, f.y);
	}
	const float4 flow = float4(v[0], v[1], v[2], v[3]) * (size / net).xyxy;
	const float2 centre = id.xy + 0.5;
	const float3 before = Before.SampleLevel(Linear, (centre + flow.xy) / size, 0).rgb;
	const float3 after = After.SampleLevel(Linear, (centre + flow.zw) / size, 0).rgb;
	const float share = 1.0 / (1.0 + exp(-v[4]));
	Made[id.xy] = float4(saturate(before * share + after * (1.0 - share)), 1.0);
}
