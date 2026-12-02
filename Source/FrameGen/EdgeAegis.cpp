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

constexpr UINT kGroup = 16;   // both passes' threads a group, each way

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
			std::pair{ IDF_CS_11_EDGE_FILL, &m_pFill } }) {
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
	if (FAILED(hr)) {
		Release();
		m_status = std::format(L"Edge Aegis's shaders could not be made, 0x{:08X}", (unsigned)hr);
		return false;
	}
	m_status.clear();
	return true;
}

void CEdgeAegis::Release()
{
	m_lumaCur.Release();
	m_lumaPrev.Release();
	m_refined.Release();
	m_out.Release();
	m_width = m_height = 0;
	m_pLuma.Release();
	m_pRefine.Release();
	m_pFill.Release();
	m_pConstants.Release();
}

bool CEdgeAegis::Ensure(ID3D11Device* pDevice, UINT width, UINT height)
{
	if (width == m_width && height == m_height && m_out.pTex) {
		return true;
	}
	m_lumaCur.Release();
	m_lumaPrev.Release();
	m_refined.Release();
	m_out.Release();
	m_width = m_height = 0;
	if (!width || !height || FAILED(m_lumaCur.Create(pDevice, width, height, DXGI_FORMAT_R32_FLOAT))
			|| FAILED(m_lumaPrev.Create(pDevice, width, height, DXGI_FORMAT_R32_FLOAT))
			|| FAILED(m_refined.Create(pDevice, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT))
			|| FAILED(m_out.Create(pDevice, width, height, DXGI_FORMAT_R16G16_FLOAT))) {
		m_lumaCur.Release();
		m_lumaPrev.Release();
		m_refined.Release();
		m_out.Release();
		return false;
	}
	m_width = width;
	m_height = height;
	return true;
}

void CEdgeAegis::Run(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pCur, ID3D11ShaderResourceView* pPrev,
	ID3D11ShaderResourceView* pForward, ID3D11ShaderResourceView* pBackward, const UINT encoding, const float whiteNits)
{
	if (!IsReady() || !m_out.pTex) {
		return;
	}
	EdgeConstants c = {};
	c.size[0] = m_width;
	c.size[1] = m_height;
	c.encoding = encoding;
	c.white = whiteNits;
	c.bias = 0.004f;
	c.mode = pBackward ? 1 : 0;
	pContext->UpdateSubresource(m_pConstants, 0, nullptr, &c, 0, 0);

	// A compute pass sets no render target: one left bound from a draw would take away the view
	// of a picture it reads.
	pContext->OMSetRenderTargets(0, nullptr, nullptr);
	pContext->CSSetConstantBuffers(0, 1, &m_pConstants.p);
	const UINT groupsX = (m_width + kGroup - 1) / kGroup, groupsY = (m_height + kGroup - 1) / kGroup;
	ID3D11ShaderResourceView* const none[7] = {};
	ID3D11UnorderedAccessView* const noUavs[4] = {};

	// Each picture's luma once.
	pContext->CSSetShader(m_pLuma, nullptr, 0);
	for (const auto& [pPicture, pLuma] : { std::pair{ pCur, m_lumaCur.pUav.p }, std::pair{ pPrev, m_lumaPrev.pUav.p } }) {
		ID3D11UnorderedAccessView* const out[4] = { nullptr, nullptr, nullptr, pLuma };
		pContext->CSSetShaderResources(0, 1, &pPicture);
		pContext->CSSetUnorderedAccessViews(0, 4, out, nullptr);
		pContext->Dispatch(groupsX, groupsY, 1);
		pContext->CSSetUnorderedAccessViews(0, 4, noUavs, nullptr);
	}

	ID3D11ShaderResourceView* const refineIn[7] = { pCur, pPrev, pForward, pBackward, nullptr, m_lumaCur.pSrv, m_lumaPrev.pSrv };
	ID3D11UnorderedAccessView* const refineOut[2] = { nullptr, m_refined.pUav };
	pContext->CSSetShader(m_pRefine, nullptr, 0);
	pContext->CSSetShaderResources(0, 7, refineIn);
	pContext->CSSetUnorderedAccessViews(0, 2, refineOut, nullptr);
	pContext->Dispatch(groupsX, groupsY, 1);
	pContext->CSSetUnorderedAccessViews(0, 2, noUavs, nullptr);
	pContext->CSSetShaderResources(0, 7, none);

	ID3D11ShaderResourceView* const fillIn[5] = { pCur, nullptr, nullptr, nullptr, m_refined.pSrv };
	ID3D11UnorderedAccessView* const fillOut[2] = { m_out.pUav, nullptr };
	pContext->CSSetShader(m_pFill, nullptr, 0);
	pContext->CSSetShaderResources(0, 5, fillIn);
	pContext->CSSetUnorderedAccessViews(0, 2, fillOut, nullptr);
	pContext->Dispatch(groupsX, groupsY, 1);
	pContext->CSSetUnorderedAccessViews(0, 2, noUavs, nullptr);
	pContext->CSSetShaderResources(0, 5, none);
	pContext->CSSetShader(nullptr, nullptr, 0);
}
