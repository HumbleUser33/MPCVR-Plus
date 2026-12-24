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
#include <algorithm>
#include <cstring>
#include "Helper.h"
#include "resource.h"
#include "CleanParams.h"
#include "Grain.h"

namespace {

constexpr UINT kTile = 8;   // cs_grain_dose.hlsl

struct DoseConstants {
	UINT planeSize[2], tiles[2];
	float level, own, pad[2];
};
static_assert(sizeof(DoseConstants) == 32, "the shader's cbuffer is 32 bytes");

struct GrainConstants {
	float toDoseX[4], toDoseY[4];
	float ditherCell[2];
	UINT seed;
	float strength;
	float dither, pq, pad[2];
};
static_assert(sizeof(GrainConstants) == 64, "the shader's cbuffer is 64 bytes");

template <typename T>
bool Upload(ID3D11DeviceContext* pContext, ID3D11Buffer* pBuffer, const T& data)
{
	D3D11_MAPPED_SUBRESOURCE mr = {};
	if (FAILED(pContext->Map(pBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mr))) {
		return false;
	}
	memcpy(mr.pData, &data, sizeof(data));
	pContext->Unmap(pBuffer, 0);
	return true;
}

} // namespace

HRESULT CCleanGrain::Create(ID3D11Device* pDevice)
{
	if (IsReady()) {
		return S_OK;
	}
	if (!pDevice) {
		return E_POINTER;
	}
	HRESULT hr = S_OK;
	const auto load = [&](const UINT id, auto make) {
		LPVOID data = nullptr;
		DWORD size = 0;
		if (SUCCEEDED(hr)) hr = GetDataFromResource(data, size, id);
		if (SUCCEEDED(hr)) hr = make(data, size);
	};
	for (int i = 0; i < 2; i++) {
		load(i ? IDF_CS_11_GRAIN_DOSE : IDF_CS_11_GRAIN_SUMS, [&](const void* data, SIZE_T size) { return pDevice->CreateComputeShader(data, size, nullptr, &m_pCS[i]); });
		load(i ? IDF_PS_11_GRAIN_10 : IDF_PS_11_GRAIN, [&](const void* data, SIZE_T size) { return pDevice->CreatePixelShader(data, size, nullptr, &m_pPS[i]); });
	}
	D3D11_SAMPLER_DESC sampler = {};
	sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	sampler.MaxLOD = D3D11_FLOAT32_MAX;
	if (SUCCEEDED(hr)) hr = pDevice->CreateSamplerState(&sampler, &m_pLinear);
	D3D11_BUFFER_DESC desc = { sizeof(DoseConstants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE };
	if (SUCCEEDED(hr)) hr = pDevice->CreateBuffer(&desc, nullptr, &m_pDoseConstants);
	desc.ByteWidth = sizeof(GrainConstants);
	if (SUCCEEDED(hr)) hr = pDevice->CreateBuffer(&desc, nullptr, &m_pConstants);
	if (FAILED(hr)) {
		DLog(L"CCleanGrain::Create() failed with error {}", HR2Str(hr));
		Release();
		return hr;
	}
	m_pDevice = pDevice;
	return S_OK;
}

void CCleanGrain::Release()
{
	for (int i = 0; i < 2; i++) {
		m_pCS[i].Release();
		m_pPS[i].Release();
	}
	m_pLinear.Release();
	m_pDoseConstants.Release();
	m_pConstants.Release();
	CreateDose(0, 0);
	m_pDevice.Release();
}

// The two small textures, for a film of this size; let go of for none.
HRESULT CCleanGrain::CreateDose(const UINT width, const UINT height)
{
	if (m_pDose && m_width == width && m_height == height) {
		return S_OK;
	}
	m_bDose = false;
	m_width = width;
	m_height = height;
	m_pSumsSrv.Release();
	m_pSumsUav.Release();
	m_pSums.Release();
	m_pDoseSrv.Release();
	m_pDoseUav.Release();
	m_pDose.Release();
	if (!width || !height) {
		return S_OK;
	}
	const auto make = [&](const DXGI_FORMAT format, CComPtr<ID3D11Texture2D>& pTex, CComPtr<ID3D11ShaderResourceView>& pSrv, CComPtr<ID3D11UnorderedAccessView>& pUav) {
		const D3D11_TEXTURE2D_DESC desc = { (width + kTile - 1) / kTile, (height + kTile - 1) / kTile, 1, 1, format, { 1, 0 },
			D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS };
		HRESULT hr = m_pDevice->CreateTexture2D(&desc, nullptr, &pTex);
		if (SUCCEEDED(hr)) hr = m_pDevice->CreateShaderResourceView(pTex, nullptr, &pSrv);
		if (SUCCEEDED(hr)) hr = m_pDevice->CreateUnorderedAccessView(pTex, nullptr, &pUav);
		return hr;
	};
	HRESULT hr = make(DXGI_FORMAT_R32G32_FLOAT, m_pSums, m_pSumsSrv, m_pSumsUav);
	if (SUCCEEDED(hr)) hr = make(DXGI_FORMAT_R16_FLOAT, m_pDose, m_pDoseSrv, m_pDoseUav);
	if (FAILED(hr)) {
		m_pDose.Release();
	}
	return hr;
}

bool CCleanGrain::Measure(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pDecoded, ID3D11ShaderResourceView* pCleaned,
	const UINT width, const UINT height, const float level, const float scale)
{
	m_bDose = false;
	if (!IsReady() || !pDecoded || !pCleaned || !width || !height || FAILED(CreateDose(width, height))) {
		return false;
	}
	DoseConstants c = {};
	c.planeSize[0] = width;
	c.planeSize[1] = height;
	c.tiles[0] = (width + kTile - 1) / kTile;
	c.tiles[1] = (height + kTile - 1) / kTile;
	c.level = level;
	// Enlarged, the film's own texture is as many times coarser, and the grain is not: at twice the
	// size the processor leaves 0.16 of the 0.33 a film had pixel to pixel.
	c.own = 1.0f / std::max(scale, 1.0f);
	if (!Upload(pContext, m_pDoseConstants, c)) {
		return false;
	}
	pContext->CSSetConstantBuffers(0, 1, &m_pDoseConstants.p);
	const auto pass = [&](ID3D11ComputeShader* pCS, std::initializer_list<ID3D11ShaderResourceView*> srvs, ID3D11UnorderedAccessView* pUav, const UINT x, const UINT y) {
		ID3D11ShaderResourceView* noSrv[2] = {};
		ID3D11UnorderedAccessView* noUav = nullptr;
		pContext->CSSetShader(pCS, nullptr, 0);
		pContext->CSSetShaderResources(0, (UINT)srvs.size(), srvs.begin());
		pContext->CSSetUnorderedAccessViews(0, 1, &pUav, nullptr);
		pContext->Dispatch(x, y, 1);
		pContext->CSSetShaderResources(0, (UINT)srvs.size(), noSrv);
		pContext->CSSetUnorderedAccessViews(0, 1, &noUav, nullptr);
	};
	pass(m_pCS[0], { pDecoded, pCleaned }, m_pSumsUav, c.tiles[0], c.tiles[1]);
	pass(m_pCS[1], { m_pSumsSrv.p }, m_pDoseUav, (c.tiles[0] + 7) / 8, (c.tiles[1] + 7) / 8);
	pContext->CSSetShader(nullptr, nullptr, 0);
	m_bDose = true;
	return true;
}

ID3D11PixelShader* CCleanGrain::Begin(ID3D11DeviceContext* pContext, const Draw& draw, ID3D11Buffer** ppConstants)
{
	*ppConstants = nullptr;
	if (!IsReady()) {
		return nullptr;
	}
	GrainConstants c = {};
	const double dstW = (double)draw.dst.right - draw.dst.left, dstH = (double)draw.dst.bottom - draw.dst.top;
	if (m_bDose && dstW > 0 && dstH > 0) {
		// A pixel of the target, back through the turn and the flip FillVertices gives the drawing, as
		// CMotionStage::Place has it, to the film's pixel and to the tile's place in the dose.
		const auto toDose = [&](const double X, const double Y, double& x, double& y) {
			const double a = (X - draw.dst.left) / dstW, b = (Y - draw.dst.top) / dstH;
			double u = a, v = b;
			switch (draw.rotation) {
			case 90:  u = b;       v = 1.0 - a; break;
			case 180: u = 1.0 - a; v = 1.0 - b; break;
			case 270: u = 1.0 - b; v = a;       break;
			}
			if (draw.bFlip) {
				u = 1.0 - u;
			}
			x = (draw.src.left + u * ((double)draw.src.right - draw.src.left)) / (((m_width + kTile - 1) / kTile) * (double)kTile);
			y = (draw.src.top + v * ((double)draw.src.bottom - draw.src.top)) / (((m_height + kTile - 1) / kTile) * (double)kTile);
		};
		double x0, y0, x1, y1, x2, y2;
		toDose(0, 0, x0, y0);
		toDose(1, 0, x1, y1);
		toDose(0, 1, x2, y2);
		c.toDoseX[0] = (float)(x1 - x0);
		c.toDoseX[1] = (float)(x2 - x0);
		c.toDoseX[2] = (float)x0;
		c.toDoseY[0] = (float)(y1 - y0);
		c.toDoseY[1] = (float)(y2 - y0);
		c.toDoseY[2] = (float)y0;
		c.strength = Clean::kGrainStrength;
	}
	c.ditherCell[0] = draw.cellX;
	c.ditherCell[1] = draw.cellY;
	c.seed = draw.seed;
	c.dither = draw.pDither ? 1.0f : 0.0f;
	c.pq = draw.bPQ ? 1.0f : 0.0f;
	if (!Upload(pContext, m_pConstants, c)) {
		return nullptr;
	}
	ID3D11ShaderResourceView* views[2] = { draw.pDither, m_bDose ? m_pDoseSrv.p : nullptr };
	pContext->PSSetShaderResources(1, 2, views);
	pContext->PSSetSamplers(2, 1, &m_pLinear.p);
	*ppConstants = m_pConstants;
	return m_pPS[draw.b10 ? 1 : 0];
}

void CCleanGrain::End(ID3D11DeviceContext* pContext)
{
	ID3D11ShaderResourceView* views[2] = {};
	pContext->PSSetShaderResources(1, 2, views);
}
