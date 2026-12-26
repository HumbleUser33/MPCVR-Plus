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

#include <d3d11.h>
#include <vector>

// Where the driver's video processor puts the chroma of a 4:2:0 picture, and what brings it back.
//
// NVIDIA's does not put it where the picture's siting says, nor where the colour space the filter gives
// the processor says: a chroma sample said to be sited left (MPEG-2) comes out half a luma pixel too far
// right and a whole one too high; one said to be sited top-left, half a pixel right and half a pixel down
// (vp444_probe --place, RTX 4060, driver 621.40). The light stays in place, so it shows where the colour
// alone draws a shape: a red neon sign moves by two pixels of a 4K screen between a picture the processor
// converts and one the shaders do. Super Resolution, which takes 4:2:0 alone, carries it along.
//
// So the plane is handed over moved the other way. How far the processor is out is not written here but
// asked of it, once for each kind of picture: a driver that is put right is then left alone.

namespace VPChroma {

// The middle of a chroma sample in luma pixels, from the left and the top edge of the two by two it stands
// for: 0.5 and 1 sited left, 0.5 and 0.5 top-left, 1 and 1 in the middle.
struct Place {
	float x = 0, y = 0;
};
Place Sited(DXVA2_ExtendedFormat exFmt);

// How far from its own place each sample is taken, in quarters of a chroma sample, across and down.
struct Shift {
	int x = 0, y = 0;
	bool On() const { return x || y; }
};

// The shader's constants (ps_vp_chroma_place.hlsl).
struct Constants {
	float across[4], down[4];
	int first[2], last[2];
	int pair[2];
	float step, pad;
};

// The plane of width x height samples read with this shift, dithered to step (0: as it is).
Constants ConstantsFor(Shift shift, UINT width, UINT height, float step);

} // namespace VPChroma

// The answers of one device's driver.
class CVPChromaPlace
{
public:
	// Where the processor set up for this puts a sample; false when it could not be read. One picture of
	// 128 x 128 through a processor of its own the first time, a few milliseconds, then remembered.
	// deinterlacing: as the film's processor is made (DEINT_*), for progressive pictures all the same.
	bool Find(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, UINT vendor, DXGI_FORMAT fmt,
		DXVA2_ExtendedFormat exFmt, int deinterlacing, bool bHdrPassthrough, VPChroma::Place& place);

	// What puts the chroma of such a picture back: nothing for a processor that is right, for one that
	// could not be asked, and for one out by something else than halves of a pixel, which is not what
	// this knows how to undo.
	VPChroma::Shift Back(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, UINT vendor, DXGI_FORMAT fmt,
		DXVA2_ExtendedFormat exFmt, int deinterlacing, bool bHdrPassthrough);

	void Release() { m_Known.clear(); }

private:
	struct Known {
		DXGI_FORMAT fmt;
		UINT exFmt;
		int deinterlacing;
		bool bHdrPassthrough;
		bool bFound;
		VPChroma::Place place;
	};
	std::vector<Known> m_Known;
};
