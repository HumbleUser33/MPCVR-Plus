// A consumer's view of the motion stage's vectors (Source/Motion/MotionStage.h), where its
// picture is the stage's turned, flipped or cut by a window: each of its pixels takes the
// vectors at its place in the stage's picture, a bilinear of the four around it, turned into
// its own pixels. The stage's vectors are RG16F, its pixels, current -> previous, and so are
// these; with a second target, the trust in them goes the same way.
//
// Every fetch is a Load, or a bilinear built from Loads: the renderer's linear sampler only
// filters when magnifying.

struct PS_INPUT
{
	float4 Pos : SV_POSITION;
	float2 Tex : TEXCOORD;
};

Texture2D<float2> field      : register(t0);   // the stage's vectors at its own size
Texture2D<float>  confidence : register(t1);   // and the trust in them; unbound, 0

cbuffer PS_MOTION_VIEW : register(b0)
{
	float4 rowX;       // the stage's x = rowX.x x + rowX.y y + rowX.z, (x, y) this pixel's centre
	float4 rowY;       // its y likewise; w: 1 when the trust is written too
	float4 toHere;     // a vector of the stage's, (sx, sy), is (toHere.x sx + toHere.y sy, toHere.z sx + toHere.w sy) here
	float2 stageSize;
	float2 reserved;
};

struct PS_OUTPUT
{
	float2 motion     : SV_Target0;
	float  confidence : SV_Target1;
};

PS_OUTPUT main(PS_INPUT input)
{
	const float2 p = input.Pos.xy;
	const float2 s = float2(dot(rowX.xy, p) + rowX.z, dot(rowY.xy, p) + rowY.z);
	const int2 last = int2(stageSize) - 1;
	const float2 f = s - 0.5;
	const int2 i0 = int2(floor(f));
	const float2 w = f - floor(f);
	const int2 a = clamp(i0, int2(0, 0), last);
	const int2 b = clamp(i0 + 1, int2(0, 0), last);

	const float2 v00 = field.Load(int3(a.x, a.y, 0));
	const float2 v10 = field.Load(int3(b.x, a.y, 0));
	const float2 v01 = field.Load(int3(a.x, b.y, 0));
	const float2 v11 = field.Load(int3(b.x, b.y, 0));
	const float2 v = lerp(lerp(v00, v10, w.x), lerp(v01, v11, w.x), w.y);

	PS_OUTPUT o;
	o.motion = float2(dot(toHere.xy, v), dot(toHere.zw, v));
	o.confidence = 0;
	if (rowY.w > 0.5) {
		const float c00 = confidence.Load(int3(a.x, a.y, 0));
		const float c10 = confidence.Load(int3(b.x, a.y, 0));
		const float c01 = confidence.Load(int3(a.x, b.y, 0));
		const float c11 = confidence.Load(int3(b.x, b.y, 0));
		o.confidence = lerp(lerp(c00, c10, w.x), lerp(c01, c11, w.x), w.y);
	}
	return o;
}
