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

#include "stdafx.h"
#include "Helper.h"
#include "DX11Helper.h"
#include "IVideoRenderer.h"
#include "D3D11VP.h"
#include "VPChromaPlace.h"

namespace VPChroma {

static_assert(sizeof(Constants) == 64, "the shader's cbuffer is 64 bytes");

Place Sited(const DXVA2_ExtendedFormat exFmt)
{
	switch (exFmt.VideoChromaSubsampling) {
	case DXVA2_VideoChromaSubsampling_Cosited: return { 0.5f, 0.5f };
	case DXVA2_VideoChromaSubsampling_MPEG1:   return { 1.0f, 1.0f };
	default:                                   return { 0.5f, 1.0f };
	}
}

// Four taps for a value a quarter, a half or three quarters of the way from the second to the third. They
// are not an interpolator's: the processor then spreads each sample as a tent two samples wide, which
// softens it, and these were fitted on film frames so that the two together come nearest to the colour
// the frame had, their own middle held to the place exactly. An interpolator's before the same tent
// (Lanczos3) stays a decibel under. What they overshoot is held back to the samples round the place, by
// the shader. On a film frame halved, the processor's colour goes from 46.8 dB to 52.4, and from 46.0 to
// 50.1 in ten bits (playback_test --chroma, --chroma10).
static const float kTaps[4][4] = {
	{  0.0f,    1.0f,    0.0f,    0.0f    },
	{ -0.2930f, 1.2445f, 0.1400f, -0.0915f },
	{ -0.1905f, 0.6905f, 0.6905f, -0.1905f },
	{ -0.0915f, 0.1400f, 1.2445f, -0.2930f },
};

Constants ConstantsFor(const Shift shift, const UINT width, const UINT height, const float step)
{
	Constants c = {};
	const int quarters[2] = { shift.x, shift.y };
	for (int axis = 0; axis < 2; axis++) {
		const int whole = (quarters[axis] + 64) / 4 - 16;   // rounded down, below zero too
		const int part = quarters[axis] - 4 * whole;
		memcpy(axis ? c.down : c.across, kTaps[part], sizeof(kTaps[part]));
		c.first[axis] = whole;
		c.pair[axis] = part ? 1 : 0;
	}
	c.last[0] = (int)width - 1;
	c.last[1] = (int)height - 1;
	c.step = step;
	return c;
}

} // namespace VPChroma

using namespace VPChroma;

namespace {

constexpr UINT kSide = 128;     // the picture asked about, luma pixels each way
constexpr UINT kEvery = 32;     // a raised sample in every so many
constexpr int  kRound = 8;      // the luma pixels looked at each way round it

// Grey, Cr raised on nine samples far from one another and from the edges.
HRESULT Picture(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, const DXGI_FORMAT fmt, ID3D11Texture2D** ppTexture)
{
	D3D11_TEXTURE2D_DESC desc = CreateTex2DDesc(fmt, kSide, kSide, Tex2D_StagingRead);
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	HRESULT hr = pDevice->CreateTexture2D(&desc, nullptr, ppTexture);
	D3D11_MAPPED_SUBRESOURCE mr = {};
	if (SUCCEEDED(hr)) {
		hr = pContext->Map(*ppTexture, 0, D3D11_MAP_WRITE, 0, &mr);
	}
	if (FAILED(hr)) {
		return hr;
	}
	const auto fill = [&](auto* base, const int scale) {
		using T = std::remove_pointer_t<decltype(base)>;
		const UINT pitch = mr.RowPitch / sizeof(T);
		for (UINT y = 0; y < kSide; y++) {
			std::fill_n(base + (size_t)y * pitch, kSide, (T)(110 * scale));
		}
		for (UINT y = 0; y < kSide / 2; y++) {
			T* row = base + (size_t)(kSide + y) * pitch;
			for (UINT x = 0; x < kSide / 2; x++) {
				const bool bRaised = x % (kEvery / 2) == 0 && y % (kEvery / 2) == 0 && x && y;
				row[2 * x] = (T)(128 * scale);
				row[2 * x + 1] = (T)((bRaised ? 176 : 128) * scale);
			}
		}
	};
	if (fmt == DXGI_FORMAT_NV12) {
		fill((BYTE*)mr.pData, 1);
	} else {
		fill((UINT16*)mr.pData, 256);
	}
	pContext->Unmap(*ppTexture, 0);
	return S_OK;
}

// The red each pixel came out with, and from it the middle of the nine patches: a sample's own place.
bool Middle(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, ID3D11Texture2D* pOutput, Place& place)
{
	D3D11_TEXTURE2D_DESC desc = {};
	pOutput->GetDesc(&desc);
	const bool b10 = desc.Format == DXGI_FORMAT_R10G10B10A2_UNORM;
	desc = CreateTex2DDesc(desc.Format, kSide, kSide, Tex2D_StagingRead);
	CComPtr<ID3D11Texture2D> pRead;
	if (FAILED(pDevice->CreateTexture2D(&desc, nullptr, &pRead))) {
		return false;
	}
	pContext->CopyResource(pRead, pOutput);
	D3D11_MAPPED_SUBRESOURCE mr = {};
	if (FAILED(pContext->Map(pRead, 0, D3D11_MAP_READ, 0, &mr))) {
		return false;
	}
	const auto red = [&](const UINT x, const UINT y) {
		const UINT v = ((const UINT*)((const BYTE*)mr.pData + (size_t)y * mr.RowPitch))[x];
		return (double)(b10 ? v & 1023 : ((v >> 16) & 255) * 4);
	};
	const double grey = red(kEvery / 2, kEvery / 2);
	double sum = 0, sumX = 0, sumY = 0;
	for (UINT cy = kEvery; cy < kSide; cy += kEvery) {
		for (UINT cx = kEvery; cx < kSide; cx += kEvery) {
			for (int y = -kRound; y < kRound; y++) {
				for (int x = -kRound; x < kRound; x++) {
					const double more = red(cx + x, cy + y) - grey;
					sum += more;
					sumX += more * (x + 0.5);
					sumY += more * (y + 0.5);
				}
			}
		}
	}
	pContext->Unmap(pRead, 0);
	// 48 codes of Cr are some 340 of the ten bits' red, over four pixels, nine times: 12 000. Far from that,
	// what was read is not the picture that was given.
	if (sum < 3000) {
		return false;
	}
	place = { (float)(sumX / sum), (float)(sumY / sum) };
	return true;
}

} // namespace

bool CVPChromaPlace::Find(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, const UINT vendor, const DXGI_FORMAT fmt,
	const DXVA2_ExtendedFormat exFmt, const int deinterlacing, const bool bHdrPassthrough, Place& place)
{
	if (!pDevice || !pContext || (fmt != DXGI_FORMAT_NV12 && fmt != DXGI_FORMAT_P010 && fmt != DXGI_FORMAT_P016)) {
		return false;
	}
	for (const Known& k : m_Known) {
		if (k.fmt == fmt && k.exFmt == exFmt.value && k.deinterlacing == deinterlacing && k.bHdrPassthrough == bHdrPassthrough) {
			place = k.place;
			return k.bFound;
		}
	}
	Known k = { fmt, exFmt.value, deinterlacing, bHdrPassthrough, false, {} };

	// The filter's own processor, so that the colour space is chosen as the film's is.
	CD3D11VP vp;
	DXGI_FORMAT outFmt = DXGI_FORMAT_R10G10B10A2_UNORM;
	CComPtr<ID3D11Texture2D> pPicture, pOutput;
	HRESULT hr = vp.InitVideoDevice(pDevice, pContext, vendor);
	if (SUCCEEDED(hr)) hr = vp.InitVideoProcessor(fmt, kSide, kSide, exFmt, deinterlacing, bHdrPassthrough, outFmt);
	if (SUCCEEDED(hr)) hr = vp.InitInputTextures(pDevice);
	if (SUCCEEDED(hr)) hr = Picture(pDevice, pContext, fmt, &pPicture);
	if (SUCCEEDED(hr)) {
		D3D11_TEXTURE2D_DESC desc = CreateTex2DDesc(outFmt, kSide, kSide, Tex2D_DefaultRTarget);
		hr = pDevice->CreateTexture2D(&desc, nullptr, &pOutput);
	}
	if (SUCCEEDED(hr)) {
		const RECT rect = { 0, 0, (LONG)kSide, (LONG)kSide };
		vp.SetRectangles(&rect, &rect);
		// Three times the same, for a processor that looks at the pictures round this one.
		for (int i = 0; i < 3 && SUCCEEDED(hr); i++) {
			pContext->CopyResource(vp.GetNextInputTexture(D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE), pPicture);
			hr = vp.Process(pOutput, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE, false);
		}
	}
	k.bFound = SUCCEEDED(hr) && Middle(pDevice, pContext, pOutput, k.place);
	DLog(L"CVPChromaPlace::Find() : {}, {}: {}", DXGIFormatToString(fmt), bHdrPassthrough ? L"PQ" : L"SDR",
		k.bFound ? std::format(L"a chroma sample at {:.2f}, {:.2f}", k.place.x, k.place.y) : L"not read, " + HR2Str(hr));
	m_Known.push_back(k);
	place = k.place;
	return k.bFound;
}

Shift CVPChromaPlace::Back(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, const UINT vendor, const DXGI_FORMAT fmt,
	const DXVA2_ExtendedFormat exFmt, const int deinterlacing, const bool bHdrPassthrough)
{
	Place at;
	if (!Find(pDevice, pContext, vendor, fmt, exFmt, deinterlacing, bHdrPassthrough, at)) {
		return {};
	}
	// A luma pixel is half a chroma sample: twice the error is what it is in quarters of one.
	const Place own = Sited(exFmt);
	const float x = 2 * (at.x - own.x), y = 2 * (at.y - own.y);
	const Shift shift = { (int)std::lround(x), (int)std::lround(y) };
	if (std::abs(x - shift.x) > 0.1f || std::abs(y - shift.y) > 0.1f || std::abs(shift.x) > 3 || std::abs(shift.y) > 3) {
		return {};
	}
	return shift;
}
