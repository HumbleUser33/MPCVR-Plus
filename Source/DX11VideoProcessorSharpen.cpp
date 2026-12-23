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

// The sharpening of the picture as it is shown, and the place the moving dither starts from: the
// methods' levels, their passes, and the step itself (Shaders/d3d11/ps_sharpen.hlsl). All of it is
// this fork's, and kept out of DX11VideoProcessor.cpp so that a merge of upstream's file meets as
// little of ours as possible (MERGING-UPSTREAM.md).

#include "stdafx.h"
#include "Helper.h"
#include "resource.h"
#include "VideoRenderer.h"
#include "DX11VideoProcessor.h"

// The dither's matrix, so many pixels a side: DX11VideoProcessor.cpp and DX9VideoProcessor.cpp
// each have it, upstream's.
const UINT dither_size = 32;

// What level 1 to 5 is worth to each method. The three are not on the same scale,
// and none of them is on the scale the bench measured them on: a picture the
// bench had blurred by halving it and enlarging it again is far softer than
// anything this renderer produces, and adaptive-sharpen -- which holds back where
// the edges are already steep -- then does almost nothing. So the levels are
// calibrated here instead, on a 1080p film enlarged to 3200x1334 through the
// filter itself, as the gain in mean gradient each strength really buys: Adaptive-Sharpen's
// +4, +8, +13, +20 and +28 per cent in 1.6. Level 3 is the +13 the bench's own quality
// measurements settle on (tools/dlssnr_probe --tsharpen). The other two are set on it: each
// of their levels gives, on the same chain, the gain Adaptive-Sharpen's gives, read off the
// curves through the filter (playback_test --sharpencal) under Catmull-Rom, Jinc2 and
// FSRCNNX 16 AR and averaged. CAS follows Adaptive-Sharpen closely, the three agreeing to 0.05
// of a strength; Unsharp + Clamp answers the enlarger's own sharpness more, to 0.23. Until
// 2.8 its row was 0.45 to 1.49, which gave about two thirds of Adaptive-Sharpen's gain.
static const float s_SharpenStrength[SHARPEN_COUNT][SHARPEN_LEVEL_MAX] = {
	{ 0.00f, 0.00f, 0.00f, 0.00f, 0.00f },   // SHARPEN_Disabled
	{ 0.22f, 0.33f, 0.46f, 0.68f, 0.99f },   // SHARPEN_Adaptive
	{ 0.64f, 0.90f, 1.18f, 1.60f, 2.13f },   // SHARPEN_UnsharpClamp
	{ 0.30f, 0.43f, 0.57f, 0.78f, 1.05f },   // SHARPEN_CAS
};

// Each method's pass, and the same ending on the dither in 8 and in 10 bits.
static const UINT s_SharpenPass[SHARPEN_COUNT][3] = {
	{ 0, 0, 0 },   // SHARPEN_Disabled
	{ IDF_PS_11_SHARPEN_ADAPTIVE, IDF_PS_11_SHARPEN_ADAPTIVE_DITHER, IDF_PS_11_SHARPEN_ADAPTIVE_DITHER10 },
	{ IDF_PS_11_SHARPEN_UNSHARP, IDF_PS_11_SHARPEN_UNSHARP_DITHER, IDF_PS_11_SHARPEN_UNSHARP_DITHER10 },
	{ IDF_PS_11_SHARPEN_CAS, IDF_PS_11_SHARPEN_CAS_DITHER, IDF_PS_11_SHARPEN_CAS_DITHER10 },
};

// How far the unsharp mask may be pulled back into the range its neighbours
// cover: libplacebo's own figure, the one the prescalers' anti-ringing uses.
static const float s_SharpenClamp = 0.8f;

// The sharpening pass, loaded to match the setting. Answers whether the number of
// post-scale steps changed, because the textures they run in are made for that
// number and the last step is the one that reaches the screen.
bool CDX11VideoProcessor::UpdateSharpenShader()
{
	const bool bWanted = (m_iSharpen != SHARPEN_Disabled) && m_pDevice;
	const bool bChanged = (bWanted != (m_pPSSharpen != nullptr));
	// Whether the dither is a step of its own changes the count as well.
	const bool bTookDither = SharpenTakesDither();

	m_pPSSharpen.Release();
	if (!bWanted) {
		m_pSharpenConstants.Release();
		UpdateSharpenDitherShader();
		return bChanged || bTookDither != SharpenTakesDither();
	}

	const UINT resid = s_SharpenPass[std::clamp(m_iSharpen, 0, SHARPEN_COUNT - 1)][0];
	if (FAILED(CreatePShaderFromResource(&m_pPSSharpen, resid))) {
		DLog(L"CDX11VideoProcessor::UpdateSharpenShader() : the sharpening shader would not load");
		m_pSharpenConstants.Release();
		UpdateSharpenDitherShader();
		return bChanged || bTookDither != SharpenTakesDither();
	}

	if (!m_pSharpenConstants) {
		const D3D11_BUFFER_DESC desc = {
			.ByteWidth = sizeof(FLOAT) * 16,   // the dither's scale after the method's own
			.Usage = D3D11_USAGE_DYNAMIC,
			.BindFlags = D3D11_BIND_CONSTANT_BUFFER,
			.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE,
		};
		EXECUTE_ASSERT(S_OK == m_pDevice->CreateBuffer(&desc, nullptr, &m_pSharpenConstants));
	}
	UpdateSharpenDitherShader();
	return bChanged || bTookDither != SharpenTakesDither();
}

// The sharpening pass that ends on the dither, for the method and the swap chain at
// hand, while there is a dither to take: the picture is no longer written as half
// floats by the one and read back by the other. Adaptive-Sharpen 4 and the dither to a
// 10-bit swap chain at 4K, on an RTX 4060: 1.116 and 0.148 ms in two passes, 1.118 in
// one (RenderDoc). Without the half floats between them, 13.5 % of the 10-bit values
// come out a level apart, none by more.
void CDX11VideoProcessor::UpdateSharpenDitherShader()
{
	m_pPSSharpenDither.Release();
	for (auto& pTail : m_pPSDitherTail) {
		pTail.Release(); // the swap chain's depth may have changed
	}
	if (!m_pPSSharpen || !m_bFinalPass) {
		return;
	}
	const bool b10 = (m_SwapChainFmt == DXGI_FORMAT_R10G10B10A2_UNORM);
	const UINT resid = s_SharpenPass[std::clamp(m_iSharpen, 0, SHARPEN_COUNT - 1)][b10 ? 2 : 1];
	if (FAILED(CreatePShaderFromResource(&m_pPSSharpenDither, resid))) {
		DLog(L"CDX11VideoProcessor::UpdateSharpenDitherShader() : no sharpening with the dither, the dither stays a step");
		m_pPSSharpenDither.Release();
	}
}

// Whether Jinc2m draws the picture into the swap chain itself, dithered: it enlarges the picture in
// its one pass and the dither is the only step after it. The filter had written 66 MB of half floats
// at 2160p for that step to read back. As with the sharpening, some values come out a level apart.
// The pattern is bound here, so that a pass that cannot be made leaves the dither its own step.
bool CDX11VideoProcessor::JincTakesDither(const CRect& srcRect, const CRect& dstRect, int rotation, UINT numSteps)
{
	if (numSteps != 1 || !DitherIsAStep() || m_iUpscalingInUse != UPSCALE_Jinc2) {
		return false;
	}
	const bool bTurned = rotation == 90 || rotation == 270;
	const int w = bTurned ? srcRect.Height() : srcRect.Width(), h = bTurned ? srcRect.Width() : srcRect.Height();
	if (w > dstRect.Width() || h > dstRect.Height() || (w == dstRect.Width() && h == dstRect.Height())) {
		return false;
	}
	return DitherTailShader(TAIL_Jinc2) && SetDitherTail(true);
}

ID3D11PixelShader* CDX11VideoProcessor::DitherTailShader(DitherTail tail)
{
	static constexpr UINT s_resIDs[TAIL_COUNT][2] = {
		{ IDF_PS_11_INTERP_JINC2_DITHER, IDF_PS_11_INTERP_JINC2_DITHER10 },
		{ IDF_PS_11_HDR_CURVE_DITHER,    IDF_PS_11_HDR_CURVE_DITHER10 },
	};
	if (!m_pPSDitherTail[tail]) {
		CreatePShaderFromResource(&m_pPSDitherTail[tail], s_resIDs[tail][m_SwapChainFmt == DXGI_FORMAT_R10G10B10A2_UNORM]);
	}
	return m_pPSDitherTail[tail];
}

// What dither_tail.hlsli reads, bound before the step and let go of after it. The block is
// FinalPass's, which does not run on a picture dithered here.
bool CDX11VideoProcessor::SetDitherTail(bool bSet)
{
	ID3D11ShaderResourceView* pView = nullptr;
	ID3D11Buffer* pCell = nullptr;
	if (bSet) {
		FLOAT constants[4] = {};
		NextDitherOffset(constants[0], constants[1]);
		constants[0] *= dither_size; // in cells
		constants[1] *= dither_size;
		D3D11_MAPPED_SUBRESOURCE mr = {};
		if (FAILED(m_pDeviceContext->Map(m_pFinalPassConstantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mr))) {
			return false;
		}
		memcpy(mr.pData, constants, sizeof(constants));
		m_pDeviceContext->Unmap(m_pFinalPassConstantBuffer, 0);
		pView = m_TexDither.pShaderResource;
		pCell = m_pFinalPassConstantBuffer;
		m_bDitherUsed = true;
	}
	m_pDeviceContext->PSSetShaderResources(1, 1, &pView);
	m_pDeviceContext->PSSetConstantBuffers(1, 1, &pCell);
	return true;
}

// The dither's pattern moved by whole cells, 11 across and 19 down more each picture, so
// that every pixel meets another threshold of the matrix from one picture to the next.
// A still gradient is then seen as the average of several, which is nearer the value
// the picture had than any one of them: over eight pictures, 0.40 of a step off with
// the pattern held still and 0.16 with it moving (dlssnr_harness --tdither, which runs
// this same sequence through the shipped shader). Asked by the step that dithers each time
// a picture is finished, and moved on with each new picture of the film (m_rtStart), not
// with each drawing of one: a paused picture drawn again, or rendered for a snapshot, keeps
// its pattern, and the screen stays as it was (playback_test --aftergrab).
void CDX11VideoProcessor::NextDitherOffset(float& x, float& y)
{
	if (!m_bDitherMoving) {
		x = y = 0.0f;
		return;
	}
	if (m_rtStart != m_rtDitherPicture) {
		if (m_bDitherPictureKnown) {
			m_nDitherPicture++;
		}
		m_rtDitherPicture = m_rtStart;
		m_bDitherPictureKnown = true;
	}
	x = (float)((m_nDitherPicture * 11) % dither_size) / dither_size;
	y = (float)((m_nDitherPicture * 19) % dither_size) / dither_size;
}

// The sharpening of the picture `input` holds at rRead, into pRT at rect.
HRESULT CDX11VideoProcessor::SharpenPass(Tex2D_t& input, ID3D11Texture2D* pRT, const CRect& rRead, const CRect& rect)
{
	// The picture is the size it will be shown at and already carries the
	// values the display is given: that is where a sharpener belongs, and
	// it is also the only place a film already at the screen's resolution
	// can be reached at all. The block is the resize shaders' own, so the
	// neighbouring texels can be worked out from the texel size -- the
	// sampler on this path is a point one and samples nothing by itself.
	const int method = std::clamp(m_iSharpen, 0, SHARPEN_COUNT - 1);
	const int level = std::clamp(m_iSharpenLevel, SHARPEN_LEVEL_MIN, SHARPEN_LEVEL_MAX);
	// Taking the dither on, it reads the dither where FinalPass would: the scale
	// FinalPass is given, for the picture it reads, at the same coordinates.
	const bool bDither = SharpenTakesDither();
	const float w = (float)input.desc.Width, h = (float)input.desc.Height;
	FLOAT constants[16] = {
		w, h, 1.0f / w, 1.0f / h,
		1.0f, 1.0f,
		m_fSharpenTestStrength > 0 ? m_fSharpenTestStrength : s_SharpenStrength[method][level - 1], s_SharpenClamp,
		(rRead.left + 0.5f) / w, (rRead.top + 0.5f) / h, (rRead.right - 0.5f) / w, (rRead.bottom - 0.5f) / h,
		w / dither_size, h / dither_size, 0, 0
	};
	if (bDither) {
		NextDitherOffset(constants[14], constants[15]);
	}
	D3D11_MAPPED_SUBRESOURCE mr = {};
	if (SUCCEEDED(m_pDeviceContext->Map(m_pSharpenConstants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mr))) {
		memcpy(mr.pData, constants, sizeof(constants));
		m_pDeviceContext->Unmap(m_pSharpenConstants, 0);
	}

	HRESULT hr = S_OK;
	if (bDither) {
		m_pDeviceContext->PSSetShaderResources(1, 1, &m_TexDither.pShaderResource.p);
		m_pDeviceContext->PSSetSamplers(1, 1, &m_pSamplerDither.p);
		hr = TextureCopyRect(input, pRT, rRead, rect, m_pPSSharpenDither, m_pSharpenConstants, 0, false);
		ID3D11ShaderResourceView* views[1] = {};
		m_pDeviceContext->PSSetShaderResources(1, 1, views);
		m_bDitherUsed = true;
	} else {
		hr = TextureCopyRect(input, pRT, rRead, rect, m_pPSSharpen, m_pSharpenConstants, 0, false);
	}
	return hr;
}

void CDX11VideoProcessor::ReadSharpenTestStrength()
{
	// MPCVR_SHARPEN_STRENGTH=x in the environment replaces the level's strength, read with
	// every change of the settings: playback_test --sharpencal reads each method's curve
	// through the filter with it, to calibrate the levels.
	wchar_t testStrength[32] = {};
	const DWORD nTest = GetEnvironmentVariableW(L"MPCVR_SHARPEN_STRENGTH", testStrength, (DWORD)std::size(testStrength));
	m_fSharpenTestStrength = (nTest && nTest < std::size(testStrength)) ? std::max(0.0f, (float)_wtof(testStrength)) : 0.0f;
}
