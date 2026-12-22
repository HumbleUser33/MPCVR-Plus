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
#include <format>
#include "../resource.h"
#include "../Helper.h"
#include "EdgeAegis.h"

namespace {

// cs_motion_edge.hlsl's constants, laid out as the harness's passes have them.
struct EdgeConstants {
	UINT size[2];
	UINT srcSize[2];
	UINT encoding;
	float white;
	float bias;
	UINT mode;
};
static_assert(sizeof(EdgeConstants) == 32);

constexpr UINT kGroup = 16;   // every pass's threads a group, each way
constexpr UINT kLuma601 = 2;  // Luma's mode for Merge: BT.601's weights

} // namespace

HRESULT CEdgeAegis::Tex::Create(ID3D11Device* pDevice, UINT width, UINT height, DXGI_FORMAT format)
{
	Release();
	D3D11_TEXTURE2D_DESC desc = {};
	desc.Width = width;
	desc.Height = height;
	desc.MipLevels = 1;
	desc.ArraySize = 1;
	desc.Format = format;
	desc.SampleDesc.Count = 1;
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
	HRESULT hr = pDevice->CreateTexture2D(&desc, nullptr, &pTex);
	if (SUCCEEDED(hr)) {
		hr = pDevice->CreateShaderResourceView(pTex, nullptr, &pSrv);
	}
	if (SUCCEEDED(hr)) {
		hr = pDevice->CreateUnorderedAccessView(pTex, nullptr, &pUav);
	}
	if (FAILED(hr)) {
		Release();
	}
	return hr;
}

bool CEdgeAegis::Init(ID3D11Device* pDevice)
{
	if (IsReady()) {
		return true;
	}
	HRESULT hr = S_OK;
	for (const auto& [id, ppShader] : { std::pair{ IDF_CS_11_EDGE_LUMA, &m_pLuma }, std::pair{ IDF_CS_11_EDGE_REFINE, &m_pRefine },
			std::pair{ IDF_CS_11_EDGE_FILL, &m_pFill }, std::pair{ IDF_CS_11_EDGE_DOWN, &m_pDown },
			std::pair{ IDF_CS_11_EDGE_VECDOWN, &m_pVecDown }, std::pair{ IDF_CS_11_EDGE_UP, &m_pUp },
			std::pair{ IDF_CS_11_EDGE_MERGE, &m_pMerge } }) {
		LPVOID data = nullptr;
		DWORD size = 0;
		if (SUCCEEDED(hr)) {
			hr = GetDataFromResource(data, size, id);
		}
		if (SUCCEEDED(hr)) {
			hr = pDevice->CreateComputeShader(data, size, nullptr, &*ppShader);
		}
	}
	if (SUCCEEDED(hr)) {
		D3D11_BUFFER_DESC desc = {};
		desc.ByteWidth = sizeof(EdgeConstants);
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		hr = pDevice->CreateBuffer(&desc, nullptr, &m_pConstants);
	}
	if (SUCCEEDED(hr)) {
		D3D11_SAMPLER_DESC desc = {};
		desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		desc.MaxLOD = D3D11_FLOAT32_MAX;
		hr = pDevice->CreateSamplerState(&desc, &m_pLinear);
	}
	if (FAILED(hr)) {
		Release();
		m_status = std::format(L"Edge Aegis's shaders could not be made, 0x{:08X}", (unsigned)hr);
		return false;
	}
	m_pDevice = pDevice;
	m_status.clear();
	return true;
}

void CEdgeAegis::Release()
{
	ReleaseTextures();
	m_pMerge.Release();
	m_pLuma.Release();
	m_pRefine.Release();
	m_pFill.Release();
	m_pDown.Release();
	m_pVecDown.Release();
	m_pUp.Release();
	m_pConstants.Release();
	m_pLinear.Release();
	m_pDevice.Release();
}

void CEdgeAegis::ReleaseTextures()
{
	for (Tex* t : { &m_lumaCur, &m_lumaPrev, &m_refined, &m_out, &m_merged, &m_mergeLumaCur, &m_mergeLumaPrev, &m_halfPicture,
			&m_halfLumaCur, &m_halfLumaPrev, &m_halfForward, &m_halfBackward, &m_halfRefined, &m_halfOut }) {
		t->Release();
	}
	m_width = m_height = m_halfW = m_halfH = 0;
}

bool CEdgeAegis::Ensure(ID3D11Device* pDevice, UINT width, UINT height)
{
	if (width == m_width && height == m_height && m_out.pTex) {
		return true;
	}
	ReleaseTextures();
	// The output at the pictures' size whichever way it is made; the rest at that size or at half
	// of it, as it is asked for (EnsureHalf).
	if (!width || !height || FAILED(m_out.Create(pDevice, width, height, DXGI_FORMAT_R16G16_FLOAT))) {
		m_out.Release();
		return false;
	}
	m_width = width;
	m_height = height;
	return true;
}

bool CEdgeAegis::EnsureHalf(const UINT width, const UINT height)
{
	if (width == m_halfW && height == m_halfH && m_halfOut.pTex) {
		return true;
	}
	m_halfW = m_halfH = 0;
	const bool ok = SUCCEEDED(m_halfPicture.Create(m_pDevice, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT))
		&& SUCCEEDED(m_halfLumaCur.Create(m_pDevice, width, height, DXGI_FORMAT_R32_FLOAT))
		&& SUCCEEDED(m_halfLumaPrev.Create(m_pDevice, width, height, DXGI_FORMAT_R32_FLOAT))
		&& SUCCEEDED(m_halfForward.Create(m_pDevice, width, height, DXGI_FORMAT_R16G16_FLOAT))
		&& SUCCEEDED(m_halfBackward.Create(m_pDevice, width, height, DXGI_FORMAT_R16G16_FLOAT))
		&& SUCCEEDED(m_halfRefined.Create(m_pDevice, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT))
		&& SUCCEEDED(m_halfOut.Create(m_pDevice, width, height, DXGI_FORMAT_R16G16_FLOAT));
	if (ok) {
		m_halfW = width;
		m_halfH = height;
	}
	return ok;
}

void CEdgeAegis::Dispatch(ID3D11DeviceContext* pContext, ID3D11ComputeShader* pShader, std::initializer_list<ID3D11ShaderResourceView*> srvs,
	const UINT slot, ID3D11UnorderedAccessView* pOut, ID3D11UnorderedAccessView* pOut2, const UINT w, const UINT h,
	const UINT srcW, const UINT srcH, const UINT encoding, const float whiteNits, const UINT mode)
{
	EdgeConstants c = {};
	c.size[0] = w;
	c.size[1] = h;
	c.srcSize[0] = srcW;
	c.srcSize[1] = srcH;
	c.encoding = encoding;
	c.white = whiteNits;
	c.bias = 0.004f;
	c.mode = mode;
	pContext->UpdateSubresource(m_pConstants, 0, nullptr, &c, 0, 0);
	ID3D11ShaderResourceView* views[7] = {};
	size_t i = 0;
	for (ID3D11ShaderResourceView* v : srvs) {
		views[i++] = v;
	}
	// u0 the vectors, u1 Refine's, u3 a luma, u4 the half-size picture: Down writes the last two.
	ID3D11UnorderedAccessView* uavs[5] = {};
	uavs[slot] = pOut;
	if (pOut2) {
		uavs[4] = pOut2;
	}
	pContext->CSSetShader(pShader, nullptr, 0);
	pContext->CSSetShaderResources(0, 7, views);
	pContext->CSSetUnorderedAccessViews(0, 5, uavs, nullptr);
	pContext->Dispatch((w + kGroup - 1) / kGroup, (h + kGroup - 1) / kGroup, 1);
	ID3D11ShaderResourceView* const noViews[7] = {};
	ID3D11UnorderedAccessView* const noUavs[5] = {};
	pContext->CSSetUnorderedAccessViews(0, 5, noUavs, nullptr);
	pContext->CSSetShaderResources(0, 7, noViews);
}

// Refine and Fill at w x h: pCur the picture now (Fill's colours), the two fields, the two lumas.
void CEdgeAegis::Passes(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pCur, ID3D11ShaderResourceView* pForward,
	ID3D11ShaderResourceView* pBackward, ID3D11ShaderResourceView* pLumaCur, ID3D11ShaderResourceView* pLumaPrev,
	Tex& refined, Tex& out, const UINT w, const UINT h, const UINT encoding, const float whiteNits)
{
	const UINT mode = pBackward ? 1 : 0;
	Dispatch(pContext, m_pRefine, { nullptr, nullptr, pForward, pBackward, nullptr, pLumaCur, pLumaPrev }, 1, refined.pUav, nullptr,
		w, h, 0, 0, encoding, whiteNits, mode);
	Dispatch(pContext, m_pFill, { pCur, nullptr, nullptr, nullptr, refined.pSrv }, 0, out.pUav, nullptr, w, h, 0, 0, encoding, whiteNits, mode);
}

void CEdgeAegis::Run(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pCur, ID3D11ShaderResourceView* pPrev,
	ID3D11ShaderResourceView* pForward, ID3D11ShaderResourceView* pBackward, const UINT encoding, const float whiteNits,
	const bool bHalf)
{
	if (!IsReady() || !m_out.pTex) {
		return;
	}
	// A compute pass sets no render target: one left bound from a draw would take away the view
	// of a picture it reads.
	pContext->OMSetRenderTargets(0, nullptr, nullptr);
	pContext->CSSetConstantBuffers(0, 1, &m_pConstants.p);
	pContext->CSSetSamplers(0, 1, &m_pLinear.p);

	const UINT hw = (m_width + 1) / 2, hh = (m_height + 1) / 2;
	if (bHalf && EnsureHalf(hw, hh)) {
		// The picture before first, its colours not kept: the half-size picture is the one now's.
		Dispatch(pContext, m_pDown, { pPrev }, 3, m_halfLumaPrev.pUav, m_halfPicture.pUav, hw, hh, m_width, m_height, encoding, whiteNits, 0);
		Dispatch(pContext, m_pDown, { pCur }, 3, m_halfLumaCur.pUav, m_halfPicture.pUav, hw, hh, m_width, m_height, encoding, whiteNits, 0);
		Dispatch(pContext, m_pVecDown, { nullptr, nullptr, pForward }, 0, m_halfForward.pUav, nullptr, hw, hh, m_width, m_height, encoding, whiteNits, 0);
		if (pBackward) {
			Dispatch(pContext, m_pVecDown, { nullptr, nullptr, pBackward }, 0, m_halfBackward.pUav, nullptr, hw, hh, m_width, m_height, encoding, whiteNits, 0);
		}
		Passes(pContext, m_halfPicture.pSrv, m_halfForward.pSrv, pBackward ? m_halfBackward.pSrv.p : nullptr,
			m_halfLumaCur.pSrv, m_halfLumaPrev.pSrv, m_halfRefined, m_halfOut, hw, hh, encoding, whiteNits);
		Dispatch(pContext, m_pUp, { nullptr, nullptr, m_halfOut.pSrv }, 0, m_out.pUav, nullptr, m_width, m_height, hw, hh, encoding, whiteNits, 0);
	} else {
		if ((!m_lumaCur.pTex || !m_refined.pTex)
				&& (FAILED(m_lumaCur.Create(m_pDevice, m_width, m_height, DXGI_FORMAT_R32_FLOAT))
					|| FAILED(m_lumaPrev.Create(m_pDevice, m_width, m_height, DXGI_FORMAT_R32_FLOAT))
					|| FAILED(m_refined.Create(m_pDevice, m_width, m_height, DXGI_FORMAT_R16G16B16A16_FLOAT)))) {
			return;
		}
		// Each picture's luma once.
		Dispatch(pContext, m_pLuma, { pCur }, 3, m_lumaCur.pUav, nullptr, m_width, m_height, 0, 0, encoding, whiteNits, 0);
		Dispatch(pContext, m_pLuma, { pPrev }, 3, m_lumaPrev.pUav, nullptr, m_width, m_height, 0, 0, encoding, whiteNits, 0);
		Passes(pContext, pCur, pForward, pBackward, m_lumaCur.pSrv, m_lumaPrev.pSrv, m_refined, m_out, m_width, m_height, encoding, whiteNits);
	}
	pContext->CSSetShader(nullptr, nullptr, 0);
}

void CEdgeAegis::RunMerged(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pCur, ID3D11ShaderResourceView* pPrev,
	ID3D11ShaderResourceView* pFirst, ID3D11ShaderResourceView* pSecond, ID3D11ShaderResourceView* pBackward,
	const UINT encoding, const float whiteNits, const bool bHalf)
{
	if (!IsReady() || !m_out.pTex) {
		return;
	}
	if (!m_merged.pTex
			&& (FAILED(m_mergeLumaCur.Create(m_pDevice, m_width, m_height, DXGI_FORMAT_R16_FLOAT))
				|| FAILED(m_mergeLumaPrev.Create(m_pDevice, m_width, m_height, DXGI_FORMAT_R16_FLOAT))
				|| FAILED(m_merged.Create(m_pDevice, m_width, m_height, DXGI_FORMAT_R16G16_FLOAT)))) {
		return;
	}
	pContext->OMSetRenderTargets(0, nullptr, nullptr);
	pContext->CSSetConstantBuffers(0, 1, &m_pConstants.p);
	pContext->CSSetSamplers(0, 1, &m_pLinear.p);
	// Each picture's luma once, by the weights Merge compares with: on an HDR picture each of the
	// 36 samples a pixel took would be turned to its SDR view.
	Dispatch(pContext, m_pLuma, { pCur }, 3, m_mergeLumaCur.pUav, nullptr, m_width, m_height, 0, 0, encoding, whiteNits, kLuma601);
	Dispatch(pContext, m_pLuma, { pPrev }, 3, m_mergeLumaPrev.pUav, nullptr, m_width, m_height, 0, 0, encoding, whiteNits, kLuma601);
	Dispatch(pContext, m_pMerge, { nullptr, nullptr, pFirst, pSecond, nullptr, m_mergeLumaCur.pSrv, m_mergeLumaPrev.pSrv }, 0,
		m_merged.pUav, nullptr, m_width, m_height, 0, 0, encoding, whiteNits, 0);
	Run(pContext, pCur, pPrev, m_merged.pSrv, pBackward, encoding, whiteNits, bHalf);
}
