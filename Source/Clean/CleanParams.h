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

#pragma once

#include <cstdint>

// Artifact removal on the decoded planes: what the five levels of each filter mean,
// and the constant block the two compute shaders read (Shaders/d3d11/cs_deblock.hlsl,
// cs_deband.hlsl). The renderer and the measurement tools both take them from here,
// so the tools measure the tables that ship.
//
// Both filters work on one plane at a time, at its own size, on the values the codec
// coded: luma, or the two chroma components of an interleaved plane together.
// Thresholds are given in 8-bit code levels of the plane's full range and the shaders
// divide them by 255, so a level means the same on a 10-bit source as on an 8-bit one.

namespace Clean {

// The constant buffer of both shaders, register b0. 48 bytes.
struct Constants {
	uint32_t width, height;   // the plane, in its own pixels
	uint32_t seed;            // deband: the picture's, so that a redraw keeps its grain
	uint32_t iterations;      // deband
	float threshold;          // deblock: the quantizer it undoes (ffmpeg's qp); deband: in 1/1000 of the range
	float radius;             // deband: in the plane's own pixels
	float grain;              // deband: in 1/1000 of the range
	float quantStep;          // 0: written at full precision; else the step the result is dithered to
	float neutral[2];         // deband: where no grain is added, per component (black for Y, mid for Cb/Cr)
	uint32_t mode;            // deblock: 0 hard, 1 soft, 2 medium thresholding
	uint32_t pad;
};
static_assert(sizeof(Constants) == 48, "the shaders' cbuffer is 48 bytes");

enum DeblockMode : uint32_t { DeblockHard = 0, DeblockSoft = 1, DeblockMedium = 2 };

struct DeblockLevel {
	float qp;                 // the quantizer it assumes the codec used
	uint32_t mode;
};

struct DebandLevel {
	uint32_t iterations;
	float threshold;          // 1/1000 of the range, as libplacebo
	float radius;             // pixels of the plane
	float grain;              // 1/1000 of the range
};

constexpr int kLevels = 5;
inline int LevelIndex(int level) { return (level < 1 ? 1 : level > kLevels ? kLevels : level) - 1; }

// The two deblockings offered, by the setting's value (0 is off), and the variant of
// cs_deblock.hlsl each one is: its MODE (0 SPP, 1 PP7) and, for SPP, its SHIFTS.
// PP7 is the light one: on 1080p 4:2:0 on an RTX 4060 it costs 0.28 ms, and keeps about
// two thirds of the gain of SPP over 8 grids, which costs 0.88 (MPEG-2 intra at q8:
// 44.45 dB untouched, 45.56 PP7, 46.02 SPP-8) and takes the blocks out almost to the
// last (1.09 times the steps elsewhere across the grid, against 1.28). SPP over 8 grids
// comes within 0.04 to 0.06 dB of 64 grids' result for an eighth of their 6.5 ms
// (--tclean --study, --cost).
// The other two begin by looking for the codec's grid in the picture (Clean/Deblock.h).
enum DeblockMethod : int { DeblockOff = 0, DeblockPP7 = 1, DeblockSPP = 2, DeblockGrid = 3, DeblockNet = 4 };
struct DeblockShader {
	int mode;
	int shifts;
};
constexpr DeblockShader kDeblockShader[3] = { { 1, 8 }, { 1, 8 }, { 0, 8 } };

// Level k is the quantizer that does best on the k-th rung of a ladder of damage, every
// 8 x 8 block of each plane coded as an MPEG-2 intra block at quantiser_scale_code 2,
// 4, 8, 12 and 16 (--tclean --ladder, 16 pictures).
// PP7: the medium thresholds, FFmpeg's default for pp7: soft ones reach one to two tenths
// of a decibel more at their best and leave more of the blocks there (q8: 1.33 times the
// steps elsewhere across the grid, against 1.28; q16: 1.56 against 1.40), and at equal
// blocking the two are within 0.1 dB.
constexpr DeblockLevel kDeblockPP7[kLevels] = {
	{ 1.5f, DeblockMedium },
	{ 2.5f, DeblockMedium },
	{ 4.0f, DeblockMedium },
	{ 6.0f, DeblockMedium },
	{ 8.0f, DeblockMedium },
};
// SPP over 8 grids: the medium thresholds too, best of the three on every rung, by 0.03
// to 0.06 dB over the hard ones and 0.08 to 0.17 over the soft ones.
constexpr DeblockLevel kDeblockSPP[kLevels] = {
	{ 1.5f, DeblockMedium },
	{ 2.0f, DeblockMedium },
	{ 3.0f, DeblockMedium },
	{ 5.0f, DeblockMedium },
	{ 6.0f, DeblockMedium },
};

inline const DeblockLevel& DeblockLevelFor(int method, int level)
{
	const int k = LevelIndex(level);
	return method == DeblockSPP ? kDeblockSPP[k] : kDeblockPP7[k];
}

// The filter on the codec's grid: how many times the excess of the grid's steps a pixel may
// move. The network: how damaged it is told the film is, from hardly to ruined.
constexpr float kDeblockGrid[kLevels] = { 1.0f, 1.5f, 2.2f, 3.0f, 5.0f };
constexpr float kDeblockNet[kLevels]  = { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f };

// The grain (Clean/Grain.h): the fine texture a repaired place is brought to, what a pixel has more
// than its mean of 3 x 3, rms in codes of 8 bits. RTX Video Super Resolution leaves 0.53 to 0.60 on
// the flat places of a television film whose own is 0.26 to 0.33, at 1080p as at 4K: level 3.
constexpr float kGrain[kLevels] = { 0.30f, 0.45f, 0.60f, 0.80f, 1.00f };
// And what a channel of the picture is given for a code of it in luma: white noise keeps 0.943 of its
// rms through that mean, three channels that share 0.65 of its power 0.92 of it in luma, and a code
// of luma is 219 / 255 of a channel's.
constexpr float kGrainStrength = 1.34f;

// Five points along the banding the smoothing leaves against the detail it takes, on 88
// pictures through x264, x265 and SVT-AV1 (clean_refs.py; CAMBI, libvmaf's banding
// score, 10.0 and 11.5 untouched at 10 bits): 0.56, 0.33, 0.10, 0.05 and 0.02. Levels 1
// to 3 cost nothing measurable, 4 and 5 up to 0.3 dB. No grain: the smoothing alone takes
// out 93 to 99.8 % of the banding, and grain, which takes CAMBI to nothing, costs detail
// and makes still areas move from one picture to the next by half as much again
// (--tclean --study, section 5).
constexpr DebandLevel kDeband[kLevels] = {
	{ 1, 2.0f, 16.0f, 0.0f },
	{ 1, 4.0f, 16.0f, 0.0f },
	{ 2, 4.0f, 16.0f, 0.0f },
	{ 2, 6.0f, 20.0f, 0.0f },
	{ 3, 8.0f, 24.0f, 0.0f },
};

// The constants for one plane. method is DeblockPP7 or DeblockSPP, level 1..kLevels.
inline Constants DeblockConstants(int method, int level, uint32_t width, uint32_t height, float quantStep)
{
	const DeblockLevel& l = DeblockLevelFor(method, level);
	Constants c = {};
	c.width = width;
	c.height = height;
	c.threshold = l.qp;
	c.mode = l.mode;
	c.quantStep = quantStep;
	return c;
}

// neutral is where the grain fades out in the plane's normalized range: luma's black
// (16/255 limited, 0 full), or the chroma's middle code (128/255, 512/1023). libplacebo
// keeps its grain off true black the same way.
inline Constants DebandConstants(int level, uint32_t width, uint32_t height, float neutral,
	uint32_t seed, float quantStep)
{
	const DebandLevel& l = kDeband[LevelIndex(level)];
	Constants c = {};
	c.width = width;
	c.height = height;
	c.seed = seed;
	c.iterations = l.iterations;
	c.threshold = l.threshold;
	c.radius = l.radius;
	c.grain = l.grain;
	c.quantStep = quantStep;
	c.neutral[0] = c.neutral[1] = neutral;
	return c;
}

} // namespace Clean
