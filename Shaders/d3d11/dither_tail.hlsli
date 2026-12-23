// The dither at the end of a step that draws straight into the swap chain, for the steps that can be
// the last one (ps_jinc2.hlsl, ps_hdr_curve.hlsl): ps_final_pass.hlsl's sum, without writing the
// picture as half floats for that pass to read back. QUANTIZATION is the swap chain's largest code,
// 255 or 1023; not defined, the step ends as it always did.

#ifdef QUANTIZATION
Texture2D texDither : register(t1);

cbuffer DitherTail : register(b1)
{
	// Where the pattern starts, in cells of it (CDX11VideoProcessor::NextDitherOffset).
	float2 ditherCell;
	float2 ditherPadding;
};

// pos: SV_Position. The cell is the one ps_final_pass.hlsl reads for the same pixel of the target.
float4 Dithered(const float4 color, const float4 pos)
{
	const uint2 cell = ((uint2)pos.xy + (uint2)ditherCell) & 31;
	return floor(color * QUANTIZATION + texDither.Load(int3(cell, 0))) / QUANTIZATION;
}
#else
#define Dithered(color, pos) (color)
#endif
