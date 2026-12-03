// The global motion of cs_dlss_global_motion.hlsl, refined on the flow frames themselves.
//
// The median of Optical Flow's trusted blocks is right to the engine's 1/32 of a flow
// pixel on a picture that holds still, but on a film that weaves -- the whole picture
// moving by 0.2 to 1 source pixel from one frame to the next, as film A of the manual's
// "A film that weaves" does -- it came
// out short of the film's own motion, and fell under the 0.4-pixel dead zone PASS 4 then
// had on 77 % of the frames (tools/dlssnr_probe --tsrclip). DLSS Super Resolution
// resampled its history to the wrong place, and a wall that only weaves shimmered more
// than the source itself.
//
// So the two flow frames are registered directly: Gauss-Newton steps on the brightness
// difference, from the median. What moves on its own must take no part, and Optical Flow's
// own vectors do not tell it well enough: actors walking a pixel or two a frame lie within
// a flow pixel of the weave, and taking them in left the estimate 0.34 source pixel from
// the best registration of the source frames on that film. Their residual tells it: 16 x 16
// groups whose mean squared difference, at the current estimate, passes `robust` times the
// median group's are left out, and the same estimate comes within 0.02 pixel
// (tools/dlssnr_probe/clip_motion.py --compare). Each step is two passes:
//   PASS 1  per 16 x 16 group: the sums of g g^T and g e, g the previous frame's
//           gradient where the content came from, e the difference to it, and of e^2
//   PASS 2  one group: the median of the groups' mean e^2, among those with texture
//           (a letterbox bar has none and would drag it down), those groups under
//           `robust` times it added up, the 2 x 2 system solved (4 x 4 with model), and the
//           step taken into the global motion, at most `maxStep`; no step where too few
//           pixels or no texture to tell a motion by
//
//   PASS 3  with blur > 0, before the steps: each frame blurred, a Gaussian of that many flow
//           pixels, one direction a dispatch
//
// Convention as the engine's: current -> previous, flow pixels; the content at x in the
// current frame was at x + g in the previous one.
//
// A translation is no camera's whole motion. On a zoom of a quarter of a percent a frame the
// picture's edges move two source pixels while its centre stands still, and a translation is
// right nowhere but at the centre: 1.2 pixels off on average, every block drawn to it the
// wrong way, 11 dB of the DLAA's cleaning gone (--tdlaa). With model > 0 the estimate is a
// similarity instead, the translation g at the frame's centre and about it a zoom a and a
// rotation b, in flow pixels at half the frame's height:
//   g(x) = g + a d + b (-d.y, d.x),   d = (x - centre) / (height / 2)
// The global motion texture is 2 x 1 for it, [1] holding a and b, and every reader that wants
// the motion at a place (MotionAt) takes both; [1] is zero while the model is off, which
// leaves the translation exactly as it was. The zoom and rotation found on one picture are
// where the next picture's steps start from: a zoom changes slowly, and from there two steps
// finish the job where they would only begin it from nothing.
//
// The previous frame is read between its pixels, and no interpolation moves what lies near
// the frame's own limit of detail by the fraction asked for: bilinear and Catmull-Rom alike
// put it nearer a pixel than it is, and the estimate that matches it best lies that much
// nearer a half pixel than the truth. On a camera moving 0.37 source pixel a frame the
// estimate came out 0.03 pixel long on every picture, and DLSS, whose history follows the
// vectors from picture to picture, piles that up: 9 dB of its DLAA's cleaning lost on a slow
// pan (--tdlaa). The flow frame has much of its energy there, grain and fine detail, and a
// box that halves the picture lets the rest fold back into it. Blurred first, both frames
// keep only what an interpolation moves where it should.

#ifndef PASS
#define PASS 1
#endif

#if PASS != 3
cbuffer CS_DLSS_GLOBAL_REFINE : register(b0)
{
	float  grid;       // flow pixels per vector block
	float  near;       // how far, flow pixels, a block's own vector may lie from the estimate and still take part
	float  minCount;   // fewer pixels than this, and no step
	float  maxStep;    // the largest step, flow pixels
	float  robust;     // groups whose mean e^2 passes this times the median group's are left out; 0: none are
	float  model;      // 0: a translation; 1: a translation, a zoom and a rotation
	float2 reserved;
};

// The global motion at a place in the flow frame (pixels, centres at +0.5) of the given size.
float2 MotionAt(float4 translation, float4 zoom, float2 pos, float2 size)
{
	const float2 d = (pos - 0.5 * size) / (0.5 * size.y);
	return translation.xy + zoom.x * d + zoom.y * float2(-d.y, d.x);
}
#endif

#if PASS == 1

Texture2D<float>    frameNow     : register(t0);   // the flow frame the engine just ran on
Texture2D<float>    frameLast    : register(t1);   // and the one before it
Texture2D<float4>   globalMotion : register(t2);   // 2x1: the estimate, flow pixels; [1] its zoom and rotation
Texture2D<int2>     flow         : register(t3);   // R16G16_SINT, 1/32 flow pixel, current -> previous
RWTexture2D<float4> partialA     : register(u0);   // per group: sum gx gx, gx gy, gy gy, count
RWTexture2D<float4> partialB     : register(u1);   // per group: sum gx e, gy e, e e; with model, z e
RWTexture2D<float4> partialC     : register(u2);   // with model, per group: sum gx z, gy z, z z, r e
RWTexture2D<float4> partialD     : register(u3);   // and gx r, gy r, z r, r r
// where z and r are the gradient's share along the zoom and the rotation at the pixel:
// z = g . d, r = g . (-d.y, d.x), the columns the similarity adds to the system.

groupshared float4 sumA[256];
groupshared float4 sumB[256];
groupshared float4 sumC[256];
groupshared float4 sumD[256];

float Last(float2 q, int2 last)
{
	// Bilinear at a position in pixels, centres at +0.5, from Loads.
	const float2 f = q - 0.5;
	const int2 i0 = (int2)floor(f);
	const float2 t = f - (float2)i0;
	const float a = frameLast.Load(int3(clamp(i0, int2(0, 0), last), 0));
	const float b = frameLast.Load(int3(clamp(i0 + int2(1, 0), int2(0, 0), last), 0));
	const float c = frameLast.Load(int3(clamp(i0 + int2(0, 1), int2(0, 0), last), 0));
	const float d = frameLast.Load(int3(clamp(i0 + int2(1, 1), int2(0, 0), last), 0));
	return lerp(lerp(a, b, t.x), lerp(c, d, t.x), t.y);
}

[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint tid : SV_GroupIndex)
{
	uint w, h;
	frameNow.GetDimensions(w, h);
	const int2 last = int2(w, h) - 1;
	const float2 size = float2(w, h);
	const float4 translation = globalMotion.Load(int3(0, 0, 0));
	const float4 zoom = globalMotion.Load(int3(1, 0, 0));

	float4 a = 0, b = 0, c = 0, d = 0;
	const int2 p = int2(id.xy);
	if (all(p >= 2) && all(p <= last - 2)) {
		uint fw, fh;
		flow.GetDimensions(fw, fh);
		const uint2 block = min((uint2)p / (uint)grid, uint2(fw, fh) - 1);
		const float2 own = (float2)flow.Load(int3(block, 0)) / 32.0;
		const float2 pos = (float2)p + 0.5;
		const float2 g = MotionAt(translation, zoom, pos, size);
		const float2 q = pos + g;
		if (length(own - g) <= near && all(q >= 2.0) && all(q <= (float2)last - 1.0)) {
			const float2 grad = float2(Last(q + float2(1, 0), last) - Last(q - float2(1, 0), last),
			                           Last(q + float2(0, 1), last) - Last(q - float2(0, 1), last)) * 0.5;
			const float e = frameNow.Load(int3(p, 0)) - Last(q, last);
			a = float4(grad.x * grad.x, grad.x * grad.y, grad.y * grad.y, 1.0);
			b = float4(grad * e, e * e, 0.0);
			if (model > 0.5) {
				const float2 r = (pos - 0.5 * size) / (0.5 * size.y);
				const float z = dot(grad, r), t = dot(grad, float2(-r.y, r.x));
				b.w = z * e;
				c = float4(grad * z, z * z, t * e);
				d = float4(grad * t, z * t, t * t);
			}
		}
	}
	sumA[tid] = a;
	sumB[tid] = b;
	if (model > 0.5) {
		sumC[tid] = c;
		sumD[tid] = d;
	}
	GroupMemoryBarrierWithGroupSync();
	for (uint s = 128; s > 0; s >>= 1) {
		if (tid < s) {
			sumA[tid] += sumA[tid + s];
			sumB[tid] += sumB[tid + s];
			if (model > 0.5) {
				sumC[tid] += sumC[tid + s];
				sumD[tid] += sumD[tid + s];
			}
		}
		GroupMemoryBarrierWithGroupSync();
	}
	if (tid == 0) {
		partialA[group.xy] = sumA[0];
		partialB[group.xy] = sumB[0];
		if (model > 0.5) {
			partialC[group.xy] = sumC[0];
			partialD[group.xy] = sumD[0];
		}
	}
}

#elif PASS == 2

Texture2D<float4>   partialA     : register(t0);
Texture2D<float4>   partialB     : register(t1);
Texture2D<float4>   partialC     : register(t2);   // with model
Texture2D<float4>   partialD     : register(t3);
RWTexture2D<float4> globalMotion : register(u0);   // 2x1, the estimate: refined in place

#define THREADS    1024
#define BINS       256
#define BIN_OCTAVE 6.4      // bins per octave of mean e^2, from 2^-40 to 1
#define MIN_GROUP  64.0     // pixels a group needs to count
#define MIN_TEX    1e-6     // mean squared gradient a group needs to count in the median

groupshared uint   hist[BINS];
groupshared uint   counted;
groupshared float  limit;
groupshared float4 sums[THREADS];

// The sum of every thread's value, for all of them; called by every thread alike.
float4 Total(float4 value, uint tid)
{
	sums[tid] = value;
	GroupMemoryBarrierWithGroupSync();
	for (uint s = THREADS / 2; s > 0; s >>= 1) {
		if (tid < s) {
			sums[tid] += sums[tid + s];
		}
		GroupMemoryBarrierWithGroupSync();
	}
	const float4 total = sums[0];
	GroupMemoryBarrierWithGroupSync();
	return total;
}

// The 4 x 4 system of the similarity solved, Gaussian elimination: the matrix is the sum of
// the gradients' outer products, symmetric and positive. False where a pivot is too small to
// trust, the zoom and rotation then undetermined.
bool Solve4(float4 r0, float4 r1, float4 r2, float4 r3, float4 rhs, float tiny, out float4 x)
{
	float m[4][4] = { { r0.x, r0.y, r0.z, r0.w }, { r1.x, r1.y, r1.z, r1.w },
	                  { r2.x, r2.y, r2.z, r2.w }, { r3.x, r3.y, r3.z, r3.w } };
	float v[4] = { rhs.x, rhs.y, rhs.z, rhs.w };
	bool ok = true;
	[unroll] for (int k = 0; k < 4; k++) {
		ok = ok && m[k][k] > tiny;
		const float pivot = max(m[k][k], tiny);
		[unroll] for (int i = k + 1; i < 4; i++) {
			const float f = m[i][k] / pivot;
			[unroll] for (int j = k; j < 4; j++) {
				m[i][j] -= f * m[k][j];
			}
			v[i] -= f * v[k];
		}
	}
	float s[4] = { 0, 0, 0, 0 };
	[unroll] for (int k2 = 3; k2 >= 0; k2--) {
		float t = v[k2];
		[unroll] for (int j = k2 + 1; j < 4; j++) {
			t -= m[k2][j] * s[j];
		}
		s[k2] = t / max(m[k2][k2], tiny);
	}
	x = float4(s[0], s[1], s[2], s[3]);
	return ok;
}

int Bin(float r)
{
	return clamp((int)((log2(max(r, 1e-12)) + 40.0) * BIN_OCTAVE), 0, BINS - 1);
}

bool Counts(float4 A)
{
	return A.w >= MIN_GROUP && (A.x + A.z) > MIN_TEX * A.w;
}

[numthreads(THREADS, 1, 1)]
void main(uint tid : SV_GroupIndex)
{
	uint w, h;
	partialA.GetDimensions(w, h);

	// The median group, by a histogram of its mean e^2 in fractions of an octave.
	if (tid < BINS) {
		hist[tid] = 0;
	}
	if (tid == 0) {
		counted = 0;
		limit = 3.402823e38;
	}
	GroupMemoryBarrierWithGroupSync();
	if (robust > 0.0) {
		for (uint i = tid; i < w * h; i += THREADS) {
			const int3 at = int3(i % w, i / w, 0);
			const float4 A = partialA.Load(at);
			if (Counts(A)) {
				InterlockedAdd(hist[Bin(partialB.Load(at).z / A.w)], 1);
				InterlockedAdd(counted, 1);
			}
		}
		GroupMemoryBarrierWithGroupSync();
		if (tid == 0 && counted > 0) {
			const uint rank = (counted + 1) / 2;
			uint below = 0;
			int k = 0;
			while (k < BINS - 1 && below + hist[k] < rank) {
				below += hist[k];
				k++;
			}
			// The bin's middle, back to mean e^2.
			limit = robust * exp2(((float)k + 0.5) / BIN_OCTAVE - 40.0);
		}
		GroupMemoryBarrierWithGroupSync();
	}

	float4 a = 0, b = 0, c = 0, d = 0;
	for (uint i = tid; i < w * h; i += THREADS) {
		const int3 at = int3(i % w, i / w, 0);
		const float4 A = partialA.Load(at);
		const float4 B = partialB.Load(at);
		if (A.w > 0.0 && B.z < limit * A.w) {
			a += A;
			b += B;
			if (model > 0.5) {
				c += partialC.Load(at);
				d += partialD.Load(at);
			}
		}
	}
	const float4 A = Total(a, tid);
	const float4 B = Total(b, tid);
	float4 C = 0, D = 0;
	if (model > 0.5) {
		C = Total(c, tid);
		D = Total(d, tid);
	}
	if (tid == 0) {
		const float det = A.x * A.z - A.y * A.y;
		// Texture enough both ways: the smaller eigenvalue of the gradients' matrix,
		// per pixel, above what 8-bit noise alone gives.
		const float tr = A.x + A.z;
		const float minEigen = 0.5 * (tr - sqrt(max(tr * tr - 4.0 * det, 0.0)));
		float4 estimate = globalMotion[uint2(0, 0)];
		float4 zoom = globalMotion[uint2(1, 0)];
		if (A.w >= minCount && minEigen > 1e-6 * A.w) {
			float2 step = float2(A.z * B.x - A.y * B.y, A.x * B.y - A.y * B.x) / det;
			if (model > 0.5) {
				// The same floor on the zoom's and rotation's own texture, as a prior that
				// holds them where they are when the picture cannot tell them.
				float4 x;
				const float prior = 1e-6 * A.w;
				if (Solve4(float4(A.x, A.y, C.x, D.x), float4(A.y, A.z, C.y, D.y),
				           float4(C.x, C.y, C.z + prior, D.z), float4(D.x, D.y, D.z, D.w + prior),
				           float4(B.x, B.y, B.w, C.w), 1e-9 * A.w, x)) {
					step = x.xy;
					float2 turn = x.zw;
					const float turnLen = length(turn);
					if (turnLen > maxStep) {
						turn *= maxStep / turnLen;
					}
					zoom.xy += turn;
				}
			}
			const float len = length(step);
			if (len > maxStep) {
				step *= maxStep / len;
			}
			estimate.xy += step;
		}
		globalMotion[uint2(0, 0)] = estimate;
		if (model > 0.5) {
			globalMotion[uint2(1, 0)] = zoom;
		}
	}
}

#else

Texture2D<float>   source : register(t0);   // a flow frame, or its first direction blurred
RWTexture2D<float> target : register(u0);

cbuffer CS_DLSS_GLOBAL_BLUR : register(b0)
{
	float2 direction;   // (1, 0) or (0, 1)
	float  sigma;       // flow pixels
	float  reserved;
};

[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint w, h;
	source.GetDimensions(w, h);
	if (id.x >= w || id.y >= h) {
		return;
	}
	const int2 last = int2(w, h) - 1;
	const int r = clamp((int)ceil(3.0 * sigma), 1, 12);
	float sum = 0.0, weights = 0.0;
	for (int i = -r; i <= r; i++) {
		const float k = exp(-0.5 * (i * i) / (sigma * sigma));
		sum += k * source.Load(int3(clamp((int2)id.xy + i * (int2)direction, int2(0, 0), last), 0));
		weights += k;
	}
	target[id.xy] = sum / weights;
}

#endif
