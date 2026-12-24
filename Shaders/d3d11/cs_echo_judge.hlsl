/*
 * (C) 2026 see Authors.txt
 *
 * This file is part of MPC-BE.
 *
 * MPC-BE is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * MPC-BE is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

// What OccFGv2 does beyond EchoStorm's synthesis, which EchoFG is (cs_echo_synth.hlsl, whose passes run between
// these): the vectors put right on the pair before anything stands on them, and each point of the
// picture made given to the frame that shows it.
//
// A motion estimate is wrong where it matters most: behind a subject, where one frame shows what
// the other hides, round a hand too fast for it, on a channel's logo that stays while the picture
// moves. EchoStorm blends the two frames there along whatever vector agrees best, and a ghost, a
// torn edge or a smeared logo is what comes out.
//
//   Half     the two pictures at half size, which the vectors are compared on
//   Field    the vectors a cell each, and the other way round
//   Refine   a cell takes a neighbour's vector, near or far, where the pictures agree better on it:
//            a right one spreads over the thing it belongs to
//   Median   and the odd one out goes
//   FromA    the picture before's own vectors, in place of the other's turned round
//   Own      for each point of both pictures, the motion it has itself and how well that finds it again
//   Keep     both of a cell's hypotheses, one of which EchoStorm drops
//   Judge    the picture. Up to nine motions could bring something to a point, most often one: where
//            they are one and the pictures agree on it, it is drawn. Elsewhere each is weighed, and
//            each frame for each, by a small network (echo_judge_net.hlsli) that is told how well the
//            two sides agree, near and round it, whether each point moves that way itself, or another
//   Weigh, Draw   the same on a picture more than 2560 wide: judged a point in four, the two best kept
//   Grain    GrainStat for cells of 8, whose points are not on one lattice
//
// The network learned on film with the picture truly between at hand (tools/dlssnr_probe/echo_judge).

#include "cs_echo_synth.hlsl"
#ifdef LEARNED
#include "echo_judge_learned.hlsli"
Texture2D<float4> tLearned : register(t12);   // RIFE's two flows, and under them the share of the picture before
#else
#include "echo_judge_net.hlsli"
#endif

Texture2D<float4> tHalfX : register(t3);    // the half-size pictures: X, whose field is refined, and Y; for Judge the one before, and this one
Texture2D<float4> tHalfY : register(t4);
Texture2D<float2> tFieldX : register(t5);   // X's field, in cells, and Y's
Texture2D<float2> tFieldY : register(t6);
Texture2D<float4> tOwnA : register(t5);     // Own's, for the picture before and this one
Texture2D<float4> tOwnC : register(t6);
Texture2D<float2> tFieldA : register(t8);   // the picture before's field, for FromA
Texture2D<float4> tMoves : register(t3);    // Weigh's, for Draw: two motions, and each frame's weight for each
Texture2D<float4> tParts : register(t4);
RWStructuredBuffer<uint> bKept : register(u11);
RWTexture2D<float4> uHalf : register(u13);
RWTexture2D<float2> uField : register(u13);
RWTexture2D<float4> uOwn : register(u13);
RWTexture2D<float4> uMoves : register(u0);
RWTexture2D<unorm float4> uParts : register(u1);

// The distances below are of a 1080p picture, whose cells are 4 pixels; twice as much above 2560.
static const float kSize = float(scale) * 0.25;
static const uint kDown = scale / 2;        // pixels of the picture for one of the half-size ones

float2 Uv(float2 p) { return (p + 0.5) / float2(fsize); }
float Lg(float v) { return log2(1.0 + v); }

[numthreads(8, 8, 1)] void Half(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy * kDown >= fsize)) return;
	const float2 c = float2(id.xy * kDown) + 0.5 * float(kDown - 1);
	float4 v = tA.SampleLevel(sLin, Uv(c), 0);
	if (kDown > 2) {
		v = 0.25 * (tA.SampleLevel(sLin, Uv(c + float2(-1, -1)), 0) + tA.SampleLevel(sLin, Uv(c + float2(1, -1)), 0)
			+ tA.SampleLevel(sLin, Uv(c + float2(-1, 1)), 0) + tA.SampleLevel(sLin, Uv(c + float2(1, 1)), 0));
	}
	uHalf[id.xy] = v;
}

// mode 0: the vectors given; 1: turned round, a first word on the other way for Refine to put right
[numthreads(8, 8, 1)] void Field(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= size)) return;
	uField[id.xy] = VecAt(int2(id.xy)) / (mode == 1 ? -float(scale) : float(scale));
}

static const int2 kTap[13] = { int2(0, 0), int2(-1, -1), int2(1, -1), int2(-1, 1), int2(1, 1), int2(-2, 0), int2(2, 0),
	int2(0, -2), int2(0, 2), int2(-2, -2), int2(2, -2), int2(-2, 2), int2(2, 2) };

// How far the two pictures are from each other round a point under a vector, and a little for a
// vector unlike its neighbours'. Outside the picture there is nothing to agree or disagree with.
float Cost(float3 x[13], float2 c, float2 u, float2 round_)
{
	float s = 0;
	[unroll] for (int i = 0; i < 13; i++) {
		const float2 at = c + u + float2(kTap[i]) * 4.0 * kSize;
		const bool gone = any(at < -1.0) || any(at > float2(fsize));
		s += gone ? 40.0 : min(Lev(x[i] - tHalfY.SampleLevel(sLin, Uv(at), 0).rgb), 400.0);
	}
	return s / 13.0 + min(length(u - round_) / kSize, 16.0);
}

// mode 0: what the other picture's field says of this cell; 1: the vectors of four cells `phase`
// cells away, straight and across in turn
[numthreads(8, 8, 1)] void Refine(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= size)) return;
	const int2 p = int2(id.xy), hi = int2(size) - 1;
	const float2 c = Cen(p);
	const float px = float(scale);
	float3 x[13];
	[unroll] for (int i = 0; i < 13; i++) x[i] = tHalfX.SampleLevel(sLin, Uv(c + float2(kTap[i]) * 4.0 * kSize), 0).rgb;
	const float2 round_ = 0.25 * px * (tFieldX[clamp(p + int2(-1, 0), 0, hi)] + tFieldX[clamp(p + int2(1, 0), 0, hi)]
		+ tFieldX[clamp(p + int2(0, -1), 0, hi)] + tFieldX[clamp(p + int2(0, 1), 0, hi)]);
	const float2 own = tFieldX[p] * px;
	float2 cand[4];
	if (mode == 0) {
		cand[0] = -px * tFieldY[clamp(int2((c + own) / px), 0, hi)];
		cand[1] = -px * tFieldY[p];
		cand[2] = -px * tFieldY[clamp(int2((c + cand[1]) / px), 0, hi)];
		cand[3] = float2(0, 0);
	} else {
		const int s = int(phase);
		const bool across = (firstbithigh(phase) & 1) != 0;
		[unroll] for (int k = 0; k < 4; k++) {
			const int2 way = across ? int2((k & 1) ? s : -s, (k & 2) ? s : -s) : (k < 2 ? int2(k ? s : -s, 0) : int2(0, k == 3 ? s : -s));
			cand[k] = px * tFieldX[clamp(p + way, 0, hi)];
		}
	}
	// another's vector has to be better by enough: on a flat thing they all agree
	float2 best = own;
	float e = Cost(x, c, own, round_) * 0.7 - 3.0;
	[unroll] for (int q = 0; q < 4; q++) {
		const float2 d = cand[q] - best, d0 = cand[q] - own;
		[branch] if (dot(d, d) > 0.02 && dot(d0, d0) > 0.02) {
			const float v = Cost(x, c, cand[q], round_);
			if (v < e) { e = v; best = cand[q]; }
		}
	}
	uField[p] = best / px;
}

// the vector of the 3x3 nearest to all the others
[numthreads(8, 8, 1)] void Median(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= size)) return;
	const int2 p = int2(id.xy), hi = int2(size) - 1;
	float2 v[9];
	[unroll] for (int k = 0; k < 9; k++) v[k] = tFieldX[clamp(p + int2(k % 3 - 1, k / 3 - 1), 0, hi)];
	float e = 1e9;
	float2 best = v[4];
	[unroll] for (int a = 0; a < 9; a++) {
		float s = a == 4 ? -0.0025 : 0.0;
		[unroll] for (int b = 0; b < 9; b++) s += length(v[a] - v[b]);
		if (s < e) { e = s; best = v[a]; }
	}
	uField[p] = best;
}

[numthreads(8, 8, 1)] void FromA(uint3 id : SV_DispatchThreadID)
{
	OOB
	const float2 v = -float(scale) * tFieldA[p], c = Cen(p);
	bK2[i] = 0;
	bV2[i] = Pack(v);
	bEa0[i] = asuint(Lev(SmpA(c) - SmpC(c - v)));
}

static const float2 kNear[5] = { float2(0, 0), float2(-1.5, -0.5), float2(0.5, -1.5), float2(1.5, 0.5), float2(-0.5, 1.5) };
static const float2 kFar[8] = { float2(-6, -6), float2(6, -6), float2(-6, 6), float2(6, 6), float2(-10, 0), float2(10, 0), float2(0, -10), float2(0, 10) };

// t9 the picture whose points are asked, t10 the other, t5 the first's field: of the four cells round
// a point and no motion at all, the one that finds it again best, and how well
[numthreads(8, 8, 1)] void Own(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy * kDown >= fsize)) return;
	const float2 q = float2(id.xy * kDown) + 0.5 * float(kDown - 1);
	const int2 hi = int2(size) - 1, a0 = int2(floor((q - 0.5 * float(scale - 1)) / float(scale)));
	float3 x[5];
	[unroll] for (int k = 0; k < 5; k++) x[k] = SmpA(q + kNear[k] * kSize);
	float2 best = 0, tried[5];
	float e = 1e9;
	[unroll] for (int c = 0; c < 5; c++) {
		const float2 u = c < 4 ? float(scale) * tFieldX[clamp(a0 + int2(c & 1, c >> 1), 0, hi)] : float2(0, 0);
		tried[c] = u;
		bool again = false;
		[unroll] for (int b = 0; b < c; b++) again = again || all(abs(tried[b] - u) < 0.05);
		[branch] if (!again) {
			float s = 0;
			[unroll] for (int j = 0; j < 5; j++) s += Lev(x[j] - SmpC(q + u + kNear[j] * kSize));
			s *= 0.2;
			if (c == 4) s = s * 1.1 + 3.0;
			if (s < e) { e = s; best = u; }
		}
	}
	uOwn[id.xy] = float4(best, e, 0);
}

// before Hyp1 and Hyp2 write over one of them
[numthreads(8, 8, 1)] void Keep(uint3 id : SV_DispatchThreadID)
{
	OOB
	const bool h1 = bK1[i] != kEmpty, h3 = bK3[i] != kEmpty;
	bKept[i] = h1 ? bV1[i] : h3 ? Pack(-Unpack(bV3[i])) : 0u;
	if (!h3) bV3[i] = h1 ? Pack(-Unpack(bV1[i])) : 0u;
}

// ---- the judge
#ifdef LEARNED
static const int kCands = 11;    // and the motion RIFE sees from each frame's side
#else
static const int kCands = 9;     // the four cells round a point, two hypotheses each, and no motion
#endif
#ifdef LEARNED
// RIFE's at a point of the picture made: the motion the frame before would have, this one's, and which of
// the two it would take the point from, over nought the one before.
void Learned(float2 q, out float2 ua, out float2 uc, out float side)
{
	uint w, h;
	tLearned.GetDimensions(w, h);
	float2 at = (q + 0.5) / float2(fsize);
	at.y = clamp(at.y * 0.5, 0.5 / h, 0.5 - 0.5 / h);
	const float4 flow = tLearned.SampleLevel(sLin, at, 0);
	ua = flow.xy / t;
	uc = -flow.zw / (1.0 - t);
	side = clamp(tLearned.SampleLevel(sLin, at + float2(0, 0.5), 0).x, -8.0, 8.0) * 0.25;
}
#endif
bool In(float2 p) { return all(p >= -0.5) && all(p <= float2(fsize) - 0.5); }
float4 OwnAt(Texture2D<float4> o, float2 a) { return o[clamp(int2(round(a)), 0, int2(fsize) - 1) / int(kDown)]; }
float Spread(Texture2D<float4> o, float2 a, float2 v)
{
	float s = 0;
	[unroll] for (int j = 0; j < 4; j++) s += min(length(OwnAt(o, a + kFar[j] * kSize).xy - v) / kSize, 32.0);
	return s * 0.25;
}
// the score of a motion as one frame's point sees it (own), then the share that frame is given
#ifdef LEARNED
#define FACTS 29
float2 Net(float4 own0, float3 own1, float2 own2, float4 other0, float3 other1, float2 other2, float4 both0, float4 both1, float3 both2)
{
	const float x[FACTS] = { own0.x, own0.y, own0.z, own0.w, own1.x, own1.y, own1.z, own2.x, own2.y,
		other0.x, other0.y, other0.z, other0.w, other1.x, other1.y, other1.z, other2.x, other2.y,
#else
#define FACTS 25
float2 Net(float4 own0, float3 own1, float4 other0, float3 other1, float4 both0, float4 both1, float3 both2)
{
	const float x[FACTS] = { own0.x, own0.y, own0.z, own0.w, own1.x, own1.y, own1.z, other0.x, other0.y, other0.z, other0.w, other1.x, other1.y, other1.z,
#endif
		both0.x, both0.y, both0.z, both0.w, both1.x, both1.y, both1.z, both1.w, both2.x, both2.y, both2.z };
	float2 r = kNet[4 * FACTS + 12].xy;
	[unroll] for (int h = 0; h < 4; h++) {
		float4 v = kNet[4 * FACTS + h];
		[unroll] for (int i = 0; i < FACTS; i++) v += x[i] * kNet[i * 4 + h];
		v = max(v, 0.0);
		r += float2(dot(v, kNet[4 * FACTS + 4 + h]), dot(v, kNet[4 * FACTS + 8 + h]));
	}
	return r;
}

// The motions that could bring something to a point, the ones told by several cells once, of their
// shares together: how many (a motion, its share, and which cell's it was, each). Or none where there is
// but one and the pictures agree on it: `still` then.
int Gather(float2 q, out float4 list[kCands], out float2 still)
{
	float4 found[kCands];
	[unroll] for (int z = 0; z < kCands; z++) found[z] = 0;
	int n = 0;
	const int2 hi = int2(size) - 1;
	const float2 g = (q - 0.5 * float(scale - 1)) / float(scale), f = g - floor(g);
	const int2 a0 = int2(floor(g));
	float2 cand[kCands];
	float share[kCands], doubt = 0;
	[unroll] for (int x = 0; x < 4; x++) {
		const uint a = Idx(clamp(a0 + int2(x & 1, x >> 1), int2(0, 0), hi));
		const float2 F = Unpack(bV1[a]), one = Unpack(bKept[a]), two = -Unpack(bV3[a]);
		cand[x] = F;
		cand[4 + x] = all(abs(one - F) < 0.25) ? two : one;
		share[x] = share[4 + x] = ((x & 1) ? f.x : 1.0 - f.x) * ((x >> 1) ? f.y : 1.0 - f.y) + 0.002;
		doubt = max(doubt, asfloat(bK1[a]));
	}
	cand[8] = float2(0, 0);
	share[8] = 0.25;
#ifdef LEARNED
	float side;
	Learned(q, cand[9], cand[10], side);
	share[9] = share[10] = 0.25;
#endif

	float2 lo = cand[0], up = cand[0], mean = 0;
	[unroll] for (int k = 0; k < 8; k++) {
		lo = min(lo, cand[k]);
		up = max(up, cand[k]);
		if (k < 4) mean += cand[k] * share[k];
	}
	mean /= share[0] + share[1] + share[2] + share[3];
#ifdef LEARNED
	// RIFE of another mind, by more than what its half size leaves uncertain
	if (any(abs(cand[9] - mean) > 4.0 * kSize) || any(abs(cand[10] - mean) > 4.0 * kSize)) doubt = 100.0;
#endif
	// a vector of a fraction of a pixel is the estimate's noise on a picture that stands still, and
	// moving by it would only blur
	still = mean * smoothstep(0.2, 0.6, length(mean) / kSize);
	[branch] if (!(all(up - lo < kSize) && doubt < 30.0 && In(q + t * still) && In(q - (1.0 - t) * still))) {
		bool live[kCands];
		[unroll] for (int l = 0; l < kCands; l++) {
			live[l] = true;
			[unroll] for (int b = 0; b < l; b++) if (live[l] && live[b] && all(abs(cand[b] - cand[l]) < 0.25)) { live[l] = false; share[b] += share[l]; }
		}
		[unroll] for (int c = 0; c < kCands; c++) if (live[c]) { found[n] = float4(cand[c], share[c], c); n++; }
	}
	list = found;
	return n;
}

// What the motions are compared by: how far the two pictures are from each other under one, near the
// point and round it, and how strange it is to the points' own.
float3 Seen(float2 q, float2 u)
{
	const float2 a = q + t * u, c = q - (1.0 - t) * u;
	float near_ = 0, far_ = 0;
	[unroll] for (int j = 0; j < 5; j++) near_ += 0.2 * Lev(SmpA(a + kNear[j] * kSize) - SmpC(c + kNear[j] * kSize));
	[unroll] for (int w = 0; w < 8; w++) {
		far_ += 0.125 * min(Lev(tHalfX.SampleLevel(sLin, Uv(a + kFar[w] * kSize), 0).rgb - tHalfY.SampleLevel(sLin, Uv(c + kFar[w] * kSize), 0).rgb), 200.0);
	}
	return float3(0.5 * Lg(near_), 0.5 * Lg(far_), Lg(length(OwnAt(tOwnA, a).xy + u) / kSize) + Lg(length(OwnAt(tOwnC, c).xy - u) / kSize));
}

// What the network is told of a motion: of the point it takes in each frame, and of the two together.
struct Facts { float4 a1, c1; float3 a2, c2; float4 b1, b2; float3 b3;
#ifdef LEARNED
	float2 a3, c3;
#endif
};
Facts Told(float2 q, float4 motion, float3 seen, float3 least)
{
	const float2 u = motion.xy, a = q + t * u, c = q - (1.0 - t) * u;
	const float3 A = SmpA(a), C = SmpC(c);
	float ta = 0, tc = 0;
	[unroll] for (int j = 1; j < 5; j++) {
		ta += 0.25 * Lev(SmpA(a + kNear[j] * kSize) - A);
		tc += 0.25 * Lev(SmpC(c + kNear[j] * kSize) - C);
	}
	const float4 oa = OwnAt(tOwnA, a), oc = OwnAt(tOwnC, c);
	const float da = Lg(length(oa.xy + u) / kSize), dc = Lg(length(oc.xy - u) / kSize), ra = 0.5 * Lg(oa.z), rc = 0.5 * Lg(oc.z);
	Facts f;
	f.a1 = float4(da, ra, In(a), 0.5 * Lg(ta));
	f.c1 = float4(dc, rc, In(c), 0.5 * Lg(tc));
	f.a2 = float3(0.5 * Lg(length(oa.xy) / kSize), 0.5 * da * ra, 0.5 * Lg(Spread(tOwnA, a, oa.xy)));
	f.c2 = float3(0.5 * Lg(length(oc.xy) / kSize), 0.5 * dc * rc, 0.5 * Lg(Spread(tOwnC, c, oc.xy)));
	f.b1 = float4(seen.x, 0.5 * Lg(Lev(A - C)), 0.5 * Lg(length(u) / kSize), motion.w < 4);
	f.b2 = float4(motion.w == 8, seen.x - least.x, 0.5 * (seen.z - least.z), least.x);
	f.b3 = float3(seen.y, seen.y - least.y, motion.z);
#ifdef LEARNED
	float2 ua, uc;
	float side;
	Learned(q, ua, uc, side);
	f.a3 = float2(Lg(length(u - ua) / kSize), side);
	f.c3 = float2(Lg(length(u - uc) / kSize), -side);
#endif
	return f;
}

struct Verdict { float2 u[2]; float4 part; float3 colour; };   // the two best motions; each frame's part for each (before, now, before, now); the picture of all of them

Verdict Weighed(float2 q)
{
	Verdict v = (Verdict)0;
	float4 list[kCands];
	float2 still;
	const int n = Gather(q, list, still);
	[branch] if (!n) {
		v.u[0] = v.u[1] = still;
		v.part = float4(1.0 - t, t, 0, 0);
		v.colour = lerp(tA.SampleLevel(sLin, Uv(q + t * still), 0).rgb, tC.SampleLevel(sLin, Uv(q - (1.0 - t) * still), 0).rgb, t);
	} else {
		float3 seen[kCands], least = 1e9;
		[unroll] for (int e = 0; e < kCands; e++) seen[e] = 0;
		[loop] for (int i = 0; i < n; i++) {
			seen[i] = Seen(q, list[i].xy);
			least = min(least, seen[i]);
		}
		float3 sum = 0;
		float W = 0;
		float2 top = -1.0;
		[loop] for (int z = 0; z < n; z++) {
			const float2 u = list[z].xy;
			const Facts f = Told(q, list[z], seen[z], least);
#ifdef LEARNED
			const float2 na = Net(f.a1, f.a2, f.a3, f.c1, f.c2, f.c3, f.b1, f.b2, f.b3), nc = Net(f.c1, f.c2, f.c3, f.a1, f.a2, f.a3, f.b1, f.b2, f.b3);
#else
			const float2 na = Net(f.a1, f.a2, f.c1, f.c2, f.b1, f.b2, f.b3), nc = Net(f.c1, f.c2, f.a1, f.a2, f.b1, f.b2, f.b3);
#endif
			const float2 part = exp(clamp(na.x + nc.x, -30.0, 30.0)) * list[z].z
				* float2((1.0 - t) * (f.a1.z / (1.0 + exp(-na.y)) + 1e-4), t * (f.c1.z / (1.0 + exp(-nc.y)) + 1e-4));
			sum += part.x * tA.SampleLevel(sLin, Uv(q + t * u), 0).rgb + part.y * tC.SampleLevel(sLin, Uv(q - (1.0 - t) * u), 0).rgb;
			const float both = part.x + part.y;
			W += both;
			if (both > top.x) { v.u[1] = v.u[0]; v.part.zw = v.part.xy; top.y = top.x; v.u[0] = u; v.part.xy = part; top.x = both; }
			else if (both > top.y) { v.u[1] = u; v.part.zw = part; top.y = both; }
		}
		v.colour = sum / W;
		v.part /= max(top.x + max(top.y, 0.0), 1e-30);
	}
	return v;
}

// The grain a blend takes away, given back as AddGrain does, by what the two frames' parts really are.
float3 Grained(float3 c, int2 p, float2 u, float4 part)
{
	if (grain <= 0.0 || encoding != 0u) return c;
	const float keep = 1.0 - smoothstep(1.0, 3.0, length(u) / kSize);
	const float v = asfloat(bG[Idx(clamp(p / int(scale), int2(0, 0), int2(size) - 1))]);
	const float2 whole = part.xy + part.zw;
	const float sd = min(sqrt(max(v, 0.0) * saturate(1.0 - dot(whole, whole)) * grain * keep / 1.25), 8.0);
	return c + GrainRnd(uint2(p)) * sd * 1.7320508 / 255.0;
}

[numthreads(8, 8, 1)] void Judge(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= fsize)) return;
	const Verdict v = Weighed(float2(id.xy));
	uOut[id.xy] = float4(Grained(v.colour, int2(id.xy), v.u[0], v.part), 1.0);
}

[numthreads(8, 8, 1)] void Weigh(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy * 2 >= fsize)) return;
	const Verdict v = Weighed(float2(id.xy * 2) + 0.5);
	uMoves[id.xy] = float4(v.u[0], v.u[1]);
	uParts[id.xy] = v.part;
}

[numthreads(8, 8, 1)] void Draw(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= fsize)) return;
	const float2 q = float2(id.xy);
	const float4 move = tMoves[id.xy / 2], part = tParts[id.xy / 2];
	float3 sum = part.x * tA.SampleLevel(sLin, Uv(q + t * move.xy), 0).rgb + part.y * tC.SampleLevel(sLin, Uv(q - (1.0 - t) * move.xy), 0).rgb;
	[branch] if (part.z + part.w > 0.0) {
		sum += part.z * tA.SampleLevel(sLin, Uv(q + t * move.zw), 0).rgb + part.w * tC.SampleLevel(sLin, Uv(q - (1.0 - t) * move.zw), 0).rgb;
	}
	uOut[id.xy] = float4(Grained(sum / dot(part, 1.0), int2(id.xy), move.xy, part), 1.0);
}

[numthreads(8, 8, 1)] void Grain(uint3 id : SV_DispatchThreadID)
{
	OOB
	const float2 c = floor(Cen(p));
	float lowest = 1e30;
	[unroll] for (int g = 0; g < 4; ++g) {
		float s = 0;
		[unroll] for (int k = 0; k < 4; ++k) {
			const float2 q = c + float2((g & 1) * 8 + (k & 1) * 4, (g >> 1) * 8 + (k >> 1) * 4) - 6.0;
			const float d = HpAt(tAv, q) - HpAt(tCv, q);
			s += 0.5 * d * d;
		}
		lowest = min(lowest, 0.25 * s);
	}
	bG[i] = asuint(lowest);
}
