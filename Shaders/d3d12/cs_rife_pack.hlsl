// RIFE's input (Source/FrameGen/rife/RifeGenerator.cpp): the two pictures, the instant and the
// grid its warps sample with, as eleven planes of the network's size (Wp x Hp), one after the
// other -- vs-mlrt's layout, which the bench fills on the CPU (tools/dlssnr_probe/fggen_suite.inl,
// CFgRife):
//   0-2  the picture before, R G B     3-5  the picture after
//   6    t                             7-8  x and y from -1 to 1 across the network's size
//   9-10 the step from one pixel to the next of each, 2 / (Wp - 1) and 2 / (Hp - 1)
// The pictures at Wn x Hn: their own size, or half of it, where each pixel of the network is the
// four it covers, averaged by the sampler, or a quarter, where it is the sixteen; carried to the network's size by their last row and
// column. R10G10B10A2's values are taken as they are coded (PQ), as the bench gives them.
//
// A thread writes two pixels side by side: in half floats they make one 32-bit word. What is
// written is the caller's: the pictures, t, the grid, or any of them (Parts).

Texture2D<float4> Before : register(t0);
Texture2D<float4> After  : register(t1);
SamplerState Linear : register(s0);   // bilinear, clamped
RWByteAddressBuffer Tensor : register(u0);

cbuffer Constants : register(b0)
{
	uint W, H;      // the pictures
	uint Wn, Hn;    // the pictures at the network: W x H, or half of it
	uint Wp, Hp;    // the network's, even
	float T;
	uint Half;      // the tensor in half floats; else in single ones
	uint Parts;     // 1 the pictures, 2 t, 4 the grid
	uint3 Pad;
};

void Put(uint plane, uint x, uint y, float a, float b)
{
	const uint i = (plane * Hp + y) * Wp + x;   // x even
	if (Half) {
		Tensor.Store(2 * i, f32tof16(a) | (f32tof16(b) << 16));
	} else {
		Tensor.Store2(4 * i, uint2(asuint(a), asuint(b)));
	}
}

float3 Pixel(Texture2D<float4> picture, uint2 p)
{
	float3 c = picture.Load(int3(p, 0)).rgb;
	[branch] if (Wn != W || Hn != H) {
		const float2 at = (p + 0.5) / float2(Wn, Hn), one = 1.0 / float2(W, H);
		[branch] if (W > 3 * Wn) {
			c = 0.25 * (picture.SampleLevel(Linear, at + float2(-one.x, -one.y), 0).rgb + picture.SampleLevel(Linear, at + float2(one.x, -one.y), 0).rgb
				+ picture.SampleLevel(Linear, at + float2(-one.x, one.y), 0).rgb + picture.SampleLevel(Linear, at + one, 0).rgb);
		} else {
			c = picture.SampleLevel(Linear, at, 0).rgb;
		}
	}
	return saturate(c);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	const uint x = 2 * id.x, y = id.y;
	if (x >= Wp || y >= Hp) {
		return;
	}
	if (Parts & 1) {
		const uint sy = min(y, Hn - 1);
		const uint2 p0 = uint2(min(x, Wn - 1), sy), p1 = uint2(min(x + 1, Wn - 1), sy);
		const float3 b0 = Pixel(Before, p0), b1 = Pixel(Before, p1);
		const float3 a0 = Pixel(After, p0), a1 = Pixel(After, p1);
		[unroll] for (uint c = 0; c < 3; c++) {
			Put(c, x, y, b0[c], b1[c]);
			Put(3 + c, x, y, a0[c], a1[c]);
		}
	}
	if (Parts & 2) {
		Put(6, x, y, T, T);
	}
	if (Parts & 4) {
		const float gy = 2.0 * y / (Hp - 1) - 1.0;
		Put(7, x, y, 2.0 * x / (Wp - 1) - 1.0, 2.0 * (x + 1) / (Wp - 1) - 1.0);
		Put(8, x, y, gy, gy);
		Put(9, x, y, 2.0 / (Wp - 1), 2.0 / (Wp - 1));
		Put(10, x, y, 2.0 / (Hp - 1), 2.0 / (Hp - 1));
	}
}
