// SPDX-License-Identifier: GPL-3.0-or-later
//
// OccFG: a frame generator of its own beside EchoFG, measured against it. It runs EchoFG's
// analysis as it is -- EchoStorm's passes, out of cs_echo_synth.hlsl (MIT), included here
// unchanged for its buffers and helpers, and loaded from EchoFG's own compiled shaders -- and
// draws the picture with this pass in place of EchoFG's Synth (Source/FrameGen/occ/OccSynth11.cpp).
//
// Where a subject uncovers or covers the background, one of the two samples a picture between
// is blended from is of something the other frame does not show, and the blend leaves a ghost
// along the subject's edge. The rule here takes such a point from one frame only: what is
// uncovered from the frame now, what is covered from the frame before. For each vector it
// weighs a cost seen from both frames (the two samples' disagreement, and how far each
// frame's own motion at its sample is from the vector) against a cost seen from one (a fixed
// price, and how far the motion of the frame that agrees better is), and takes the cheaper;
// the frame taken is the one whose motion agrees. A sample that falls outside its frame, where
// a pan brings new picture in, is taken from the other frame. The rule is the Enhanced FG's
// (IanRog29/ConsoleEnhancer, GPL-3.0, its selection pass), written anew for EchoFG's analysis:
// its candidates are the vectors EchoFG chose for the cells around, and its disagreement
// EchoFG's own.
//
// With no flag set the pass is EchoFG's Synth, statement for statement: OccFG starts from
// EchoFG's picture, and the harness checks it (--tfggen, the OccFG row with flags 0).

#include "cs_echo_synth.hlsl"

Texture2D<float2> tW : register(t3);   // with kOccBackward: the motion the other way round, a(x) ~ c(x + w)
Texture2D<float2> tN : register(t4);   // with kOccNext: the frame now's motion to the picture after the pair, c(x) ~ next(x + n)
Texture2D<float2> tP : register(t5);   // with kOccPrev: the frame before's motion since the picture before it, a(x) ~ prev(x + p)
Texture2D<float2> tNb : register(t6);  // with kOccNext and kOccSideCheck: the picture after's own, next(x) ~ c(x + m)
Texture2D<float2> tPb : register(t7);  // with kOccPrev and kOccSideCheck: the picture before's own, prev(x) ~ a(x + r)
cbuffer O : register(b1) { uint flags; float tau; float kappa; float ramp; float cap; };

static const uint kOccOutside = 1u;    // a sample outside its frame: the other frame's
static const uint kOccSide = 2u;       // the rule: a point seen from one frame only where that costs less
static const uint kOccBackward = 4u;   // the frame before's motion from tW, else from the splats onto its cells
static const uint kOccWide = 8u;       // the disagreement over five samples, 1.5 px apart, instead of one
static const uint kOccMore = 16u;      // more candidates: none, each field's own vector here and at the best's samples
static const uint kOccFlip = 32u;      // (a check of the rule, not a rule) the other frame than the one the rule takes
static const uint kOccNext = 64u;      // what the frame now shows and the frame before does not: its motion from the picture after
static const uint kOccPrev = 128u;     // what the frame before shows and the frame now does not: its motion from the picture before
static const uint kOccSideCheck = 256u; // and only where the picture either side shows the point too, by its own field
static const float kOccCap = 16.0;     // a field's disagreement counts up to 16 pixels

bool OccOutside(float2 s) { return any(s < -0.5) || any(s > float2(fsize) - 0.5); }
int2 OccPx(float2 s) { return clamp(int2(round(s)), int2(0, 0), int2(fsize) - 1); }

// A point the subject uncovers is in the frame now and not in the frame before: the pair has no
// motion for it, and the field there is whatever its neighbours lent it -- most often the subject's
// own, which takes the background from the wrong place. The picture after the pair shows the point
// again, and its motion to it, the other way round, is the point's own (as long as it goes on as it
// went). The same for what the subject covers, with the picture before the pair. Such a point is
// one its own field does not bring back from the other frame; with no field the other way round to
// say so, every point is.
bool OccOwnC(int2 c) {
    const float2 v = tV[c];
    return (flags & kOccBackward) != 0u && length(v + tW[OccPx(float2(c) + v)]) < 2.0;
}
bool OccOwnA(int2 c) {
    const float2 w = tW[c];
    return (flags & kOccBackward) != 0u && length(w + tV[OccPx(float2(c) + w)]) < 2.0;
}
// The picture after's motion for a point of the frame now is the point's own only where the picture
// after shows it -- not where something comes in front of it then, nor where it leaves the frame:
// its own field brings the point back (with kOccSideCheck; without, it is taken as it is). The same
// for the picture before.
bool OccOwnN(int2 c) {
    const float2 n = tN[c];
    const float2 e = float2(c) + n;
    return (flags & kOccSideCheck) == 0u || (!OccOutside(e) && length(n + tNb[OccPx(e)]) < 2.0);
}
bool OccOwnP(int2 c) {
    const float2 r = tP[c];
    const float2 e = float2(c) + r;
    return (flags & kOccSideCheck) == 0u || (!OccOutside(e) && length(r + tPb[OccPx(e)]) < 2.0);
}

float OccDisagree(float2 qa, float2 qc) {
    float d = Lev(SmpA(qa) - SmpC(qc));
    if ((flags & kOccWide) != 0u) {
        d += Lev(SmpA(qa + float2(1.5, 0)) - SmpC(qc + float2(1.5, 0))) + Lev(SmpA(qa - float2(1.5, 0)) - SmpC(qc - float2(1.5, 0)))
           + Lev(SmpA(qa + float2(0, 1.5)) - SmpC(qc + float2(0, 1.5))) + Lev(SmpA(qa - float2(0, 1.5)) - SmpC(qc - float2(0, 1.5)));
        d *= 0.2;
    }
    return d;
}

// How far the frame now's own motion at its sample is from u, which it should be.
float OccConfirmC(float2 qc, float2 u) {
    const int2 c = OccPx(qc);
    const bool next = (flags & kOccNext) != 0u && !OccOwnC(c) && OccOwnN(c);
    return min(length((next ? -tN[c] : tV[c]) - u), kOccCap);
}

// How far the frame before's is: its own motion the other way round (which should be -u) or, with
// none given, what the splats onto its cells say: bV2 is a vector of the frame now that landed on
// the cell, and a cell none reached is a part of the frame before the frame now no longer shows,
// covered -- which only that frame can give.
float OccConfirmA(float2 qa, float2 u, out bool covered) {
    covered = false;
    float e = 0.0;
    if ((flags & kOccPrev) != 0u && !OccOwnA(OccPx(qa)) && OccOwnP(OccPx(qa))) {
        e = min(length(tP[OccPx(qa)] - u), kOccCap);
    } else if ((flags & kOccBackward) != 0u) {
        e = min(length(tW[OccPx(qa)] + u), kOccCap);
    } else {
        const int2 c = clamp(int2(round((qa - 0.5 * float(int(scale) - 1)) / float(scale))), int2(0, 0), int2(size) - 1);
        const uint i = Idx(c);
        covered = bK2[i] == kEmpty;
        e = covered ? 0.0 : min(length(u - Unpack(bV2[i])), kOccCap);
    }
    return e;
}

// The two costs of one vector: seen from both frames (s2, its disagreement d2, the doubt the cell
// had) and from one (s1, which frame: 1 the frame now, 0 the frame before). A doubt below zero is
// a candidate no cell chose: its own disagreement stands for it.
void OccTry(float2 q, float2 u, float doubt, inout float s2, inout float2 u2, inout float d2, inout float doubt2,
    inout float s1, inout float2 u1, inout float side1) {
    const float2 qa = q + t * u, qc = q - (1.0 - t) * u;
    const bool chk = (flags & kOccOutside) != 0u;
    const bool outA = chk && OccOutside(qa), outC = chk && OccOutside(qc);
    bool covered;
    const float ec = OccConfirmC(qc, u), ea = OccConfirmA(qa, u, covered);
    if (!outA && !outC) {
        const float d = OccDisagree(qa, qc);
        // (a covered sample has nothing to agree with in the frame now: the most a field counts)
        const float s = d + kappa * 0.25 * ((covered ? kOccCap : ea) + ec);
        if (s < s2) {
            s2 = s;
            u2 = u;
            d2 = d;
            doubt2 = doubt < 0.0 ? d : doubt;
        }
    }
    const float sa = outA ? 1e30 : tau + kappa * ea, sc = outC ? 1e30 : tau + kappa * ec;
    if (min(sa, sc) < s1) {
        s1 = min(sa, sc);
        u1 = u;
        side1 = sc <= sa ? 1.0 : 0.0;
    }
}

float3 OccFrameA(float2 s) { return tA.SampleLevel(sLin, (s + 0.5) / float2(fsize), 0).rgb; }
float3 OccFrameC(float2 s) { return tC.SampleLevel(sLin, (s + 0.5) / float2(fsize), 0).rgb; }

[numthreads(8, 8, 1)] void OccSynth(uint3 id : SV_DispatchThreadID) {
    if (id.x >= fsize.x || id.y >= fsize.y) return;
    const int2 p = int2(id.xy);
    const float2 q = float2(p);
    const int2 a0 = int2(floor((q - 0.5 * float(int(scale) - 1)) / float(scale)));
    const int n = scale == 1u ? 1 : 2;

    if ((flags & kOccSide) == 0u) {
        // EchoFG's Synth, as cs_echo_synth.hlsl has it (it says why each step is there).
        float2 F = float2(0, 0); float best = 1e30, doubt = 0;
        [loop] for (int j = 0; j < n; ++j) [loop] for (int x = 0; x < n; ++x) {
            const int2 a = clamp(a0 + int2(x, j), int2(0, 0), int2(size) - 1);
            const float2 u = Unpack(bV1[Idx(a)]);
            const float e = Lev(SmpA(q + t * u) - SmpC(q - (1.0 - t) * u));
            if (e < best) { best = e; F = u; doubt = asfloat(bK1[Idx(a)]); }
        }
        F *= smoothstep(0.5, 2.0, length(F));
        const float3 moved = (1.0 - t) * tA.SampleLevel(sLin, (q + t * F + 0.5) / float2(fsize), 0).rgb + t * tC.SampleLevel(sLin, (q - (1.0 - t) * F + 0.5) / float2(fsize), 0).rgb;
        float w = saturate((doubt - 30.0) / 90.0) * 0.8 * soft;
        const float3 mixed = (1.0 - t) * tA.SampleLevel(sLin, (q + 0.5) / float2(fsize), 0).rgb + t * tC.SampleLevel(sLin, (q + 0.5) / float2(fsize), 0).rgb;
        if (marks > 0.5 && HeldAt(p)) w = 1.0;
        float3 res = lerp(moved, mixed, w);
        float repl = 0.0;
        {
            const float dAC = Lev(SmpA(q) - SmpC(q));
            const float still = saturate(2.0 - length(F));
            repl = saturate((best - 150.0) / 100.0) * saturate((dAC - 250.0) / 200.0) * still;
            if (repl > 0.0) {
                const float3 nearest = t < 0.5 ? tA.SampleLevel(sLin, (q + 0.5) / float2(fsize), 0).rgb : tC.SampleLevel(sLin, (q + 0.5) / float2(fsize), 0).rgb;
                res = lerp(res, nearest, repl);
            }
        }
        float keep = (1.0 - repl) * (1.0 - smoothstep(1.0, 3.0, length(F)));
        if ((flags & kOccOutside) != 0u) {
            // one of the two samples outside its frame: the frame that has the point, whole
            const bool outA = OccOutside(q + t * F), outC = OccOutside(q - (1.0 - t) * F);
            if (outA != outC) {
                res = outA ? OccFrameC(q - (1.0 - t) * F) : OccFrameA(q + t * F);
                keep = 0.0;
            }
        }
        uOut[p] = float4(AddGrain(res, p, keep), 1.0);
        return;
    }

    // The rule: of the cells' vectors (and, with kOccMore, a few more), the cheapest seen from both
    // frames and the cheapest seen from one.
    float s2 = 1e30, d2 = 0, doubt2 = 0, s1 = 1e30, side1 = 1.0;
    float2 u2 = float2(0, 0), u1 = float2(0, 0);
    [loop] for (int j = 0; j < n; ++j) [loop] for (int x = 0; x < n; ++x) {
        const int2 a = clamp(a0 + int2(x, j), int2(0, 0), int2(size) - 1);
        OccTry(q, Unpack(bV1[Idx(a)]), asfloat(bK1[Idx(a)]), s2, u2, d2, doubt2, s1, u1, side1);
    }
    // the motion the pictures either side of the pair give the point, here and where the best so far
    // takes its sample from that frame: what the cells around do not have where the subject lent its own
    if ((flags & kOccNext) != 0u) {
        OccTry(q, -tN[OccPx(q)], -1.0, s2, u2, d2, doubt2, s1, u1, side1);
        const float2 b = s2 <= s1 ? u2 : u1;
        OccTry(q, -tN[OccPx(q - (1.0 - t) * b)], -1.0, s2, u2, d2, doubt2, s1, u1, side1);
    }
    if ((flags & kOccPrev) != 0u) {
        OccTry(q, tP[OccPx(q)], -1.0, s2, u2, d2, doubt2, s1, u1, side1);
        const float2 b = s2 <= s1 ? u2 : u1;
        OccTry(q, tP[OccPx(q + t * b)], -1.0, s2, u2, d2, doubt2, s1, u1, side1);
    }
    if ((flags & kOccMore) != 0u) {
        OccTry(q, float2(0, 0), -1.0, s2, u2, d2, doubt2, s1, u1, side1);
        OccTry(q, tV[OccPx(q)], -1.0, s2, u2, d2, doubt2, s1, u1, side1);
        if ((flags & kOccBackward) != 0u) {
            OccTry(q, -tW[OccPx(q)], -1.0, s2, u2, d2, doubt2, s1, u1, side1);
        }
        // each frame's own vector where the best so far takes its samples
        const float2 b = s2 <= s1 ? u2 : u1;
        OccTry(q, tV[OccPx(q - (1.0 - t) * b)], -1.0, s2, u2, d2, doubt2, s1, u1, side1);
        if ((flags & kOccBackward) != 0u) {
            OccTry(q, -tW[OccPx(q + t * b)], -1.0, s2, u2, d2, doubt2, s1, u1, side1);
        }
    }
    if (s2 >= 1e29) {
        // no vector had both its samples inside: the plain mix, if one side cannot be had either
        u2 = float2(0, 0);
        d2 = Lev(SmpA(q) - SmpC(q));
        doubt2 = d2;
    }
    // how much of the point is seen from one frame: by the margin between the two costs, over `ramp`
    // and no more than `cap` of it where both frames have the point: a frame taken whole is right only
    // where the rule picks the right one three times in four, a lean toward it as soon as it does better
    // than chance
    float one = 0.0;
    if (s1 < 1e29) {
        one = s2 >= 1e29 ? 1.0 : min(ramp > 0.0 ? saturate(0.5 + (s2 - s1) / ramp) : (s1 < s2 ? 1.0 : 0.0), cap);
    }
    if ((flags & kOccFlip) != 0u) {
        side1 = 1.0 - side1;
    }

    // seen from both, as EchoFG draws it: its dead zone, its lean toward the plain mix where the cell's
    // motion is doubtful, its replacement
    float2 F = u2 * smoothstep(0.5, 2.0, length(u2));
    const float3 moved = (1.0 - t) * OccFrameA(q + t * F) + t * OccFrameC(q - (1.0 - t) * F);
    float w = saturate((doubt2 - 30.0) / 90.0) * 0.8 * soft;
    const float3 mixed = (1.0 - t) * OccFrameA(q) + t * OccFrameC(q);
    if (marks > 0.5 && HeldAt(p)) w = 1.0;
    float3 res = lerp(moved, mixed, w);
    // seen from one: that frame along its vector, with no lean toward the mix (the mix is the ghost)
    if (one > 0.0) {
        const float2 G = u1 * smoothstep(0.5, 2.0, length(u1));
        const float3 single = side1 > 0.5 ? OccFrameC(q - (1.0 - t) * G) : OccFrameA(q + t * G);
        res = lerp(res, single, one);
    }
    float repl = 0.0;
    {
        const float dAC = Lev(SmpA(q) - SmpC(q));
        const float still = saturate(2.0 - length(F));
        repl = saturate((d2 - 150.0) / 100.0) * saturate((dAC - 250.0) / 200.0) * still * (1.0 - one);
        if (repl > 0.0) {
            res = lerp(res, t < 0.5 ? OccFrameA(q) : OccFrameC(q), repl);
        }
    }
    // the grain the blend took away: none where one frame gives the point, its own grain intact
    uOut[p] = float4(AddGrain(res, p, (1.0 - repl) * (1.0 - smoothstep(1.0, 3.0, length(F))) * (1.0 - one)), 1.0);
}
