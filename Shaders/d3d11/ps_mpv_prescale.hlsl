// The passes around the mpv prescalers (Shaders/mpv), which enlarge one plane:
// the renderer hands them that plane and puts the colour back itself.
//
//   PASS 1  luma of the picture, for the luma prescalers, as grey: FSRCNNX, RAVU-zoom
//           and ArtCNN read red, and Anime4K, written for mpv's RGB picture, reads
//           all three and leaves a grey picture grey
//   PASS 2  colour: the picture, enlarged across by Catmull-Rom (t0), enlarged down
//           as ps_interpolation_spline4.hlsl does it, and its luma replaced by the
//           prescaler's (t1), which is at that size already. The difference goes to
//           R, G and B alike, which moves luma and leaves B - Y and R - Y as they
//           were, whatever weights the luma has.
//   PASS 3  one channel of a chroma plane (the constant picks it) into red, for
//           a prescaler on Cb and on Cr
//   PASS 4  pass 2 with anti-ringing: before the luma goes in, it is held to the
//           range the source plane (t2) really covers around that point, which is
//           what libplacebo does inside its own kernels. A network invents an edge
//           steeper than the one it was given; this takes back the overshoot.
//   PASS 5  anti-ringing alone, on a plane a prescaler enlarged (t0) against the
//           plane it was given (t1): for chroma, which has no colour to put back.
//
// They all draw through the renderer's quad and read with its point sampler,
// output and input sizes matching texel for texel, except where a pass reads the
// smaller plane it started from. Passes 2, 4 and 5 are shader model 5, as the
// prescalers are.

#ifndef PASS
#define PASS 1
#endif

Texture2D tex0 : register(t0);
Texture2D tex1 : register(t1);
Texture2D tex2 : register(t2);
SamplerState samp : register(s0);

cbuffer PS_MPV_PRESCALE : register(b0)
{
	float4 param; // pass 3: 1 for the channel to take, 0 for the others
	              // pass 5: where the prescaler read the plane, its shift
	              // passes 2 and 4: the size of t0, and of its texels
};

// How far a value may be pulled back towards what the source really holds:
// libplacebo settles on 0.8, and the doom9 chroma test shows what it buys.
#define ANTIRING_STRENGTH 0.8

// The range the four source texels around this point cover. tex is the plane the
// prescaler was given, pos the point in it, in normalized coordinates.
void SourceRange(Texture2D tex, float2 pos, out float lo, out float hi)
{
	float2 size;
	tex.GetDimensions(size.x, size.y);
	const float4 g = tex.GatherRed(samp, (floor(pos * size - 0.5) + 1.0) / size); // at the corner the four share
	lo = min(min(g.x, g.y), min(g.z, g.w));
	hi = max(max(g.x, g.y), max(g.z, g.w));
}

// BT.709 weights, those of the video the networks were trained on.
static const float3 kLuma = float3(0.2126, 0.7152, 0.0722);

struct PS_INPUT
{
	float4 Pos : SV_POSITION;
	float2 Tex : TEXCOORD;
};

#if PASS == 2 || PASS == 4
// t0 enlarged down to the output's lines: Catmull-Rom, across already done.
float4 Color(float2 at)
{
	float pos = at.y * param.y - 0.5;
	const float t = frac(pos);
	pos -= t;
	const float t2 = t * t, t3 = t * t2;
	float4 w = float4(-0.5, 0.0, 0.5, 0.0) * t + float4(1.0, -2.5, 2.0, -0.5) * t2 + float4(-0.5, 1.5, -1.5, 0.5) * t3;
	w.y += 1.0;
	return w.x * tex0.Sample(samp, float2(at.x, (pos - 0.5) * param.w))
		+ w.y * tex0.Sample(samp, float2(at.x, (pos + 0.5) * param.w))
		+ w.z * tex0.Sample(samp, float2(at.x, (pos + 1.5) * param.w))
		+ w.w * tex0.Sample(samp, float2(at.x, (pos + 2.5) * param.w));
}
#endif

float4 main(PS_INPUT input) : SV_Target
{
#if PASS == 1
	float3 rgb = tex0.Sample(samp, input.Tex).rgb;
	float y = dot(rgb, kLuma);
	return float4(y, y, y, 1);
#elif PASS == 2
	float4 color = Color(input.Tex);
	float y = tex1.Sample(samp, input.Tex).r;
	color.rgb += y - dot(color.rgb, kLuma);
	return color;
#elif PASS == 3
	return float4(dot(tex0.Sample(samp, input.Tex), param), 0, 0, 1);
#elif PASS == 4
	float4 color = Color(input.Tex);
	float y = tex1.Sample(samp, input.Tex).r;
	float lo, hi;
	SourceRange(tex2, input.Tex, lo, hi);
	y += ANTIRING_STRENGTH * (clamp(y, lo, hi) - y);
	color.rgb += y - dot(color.rgb, kLuma);
	return color;
#else
	float value = tex0.Sample(samp, input.Tex).r;
	float lo, hi;
	SourceRange(tex1, input.Tex + param.xy, lo, hi);
	value += ANTIRING_STRENGTH * (clamp(value, lo, hi) - value);
	return float4(value, 0, 0, 1);
#endif
}
