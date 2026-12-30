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

// What OccFGv3's passes share (cs_occ3_motion.hlsl, cs_occ3_net.hlsl): COccSynth3::Constants, and the sampler.

cbuffer C : register(b0)
{
	int2 cells;         // of 8 pixels, a whole number of blocks of 32
	float2 size;        // the pictures' in pixels of a 1080p one: twice the half-size ones'
	float t;
	float shown;        // pixels of the picture shown for one of these
	uint2 made;         // and that picture's size
	int2 last;          // the half-size ones' last pixel
	uint2 blocks;       // the contest's grid, this pass's
	uint first;         // Settle: nothing has been said yet; Fields: only one way round was given
	uint down;          // pixels of the picture shown for one of a half-size one
	float grain;
	uint seed;
};

SamplerState sLin : register(s0);
