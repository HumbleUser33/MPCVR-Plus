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
#include <DirectXPackedVector.h>
#include <algorithm>
#include <cstring>
#include "Helper.h"
#include "resource.h"
#include "Deblock.h"

namespace {

constexpr UINT kTile = 16;
constexpr UINT kStateBytes = 32;        // a plane (cs_deblock_grid.hlsl, STATE_BYTES)
constexpr UINT kSumsBytes = 64;
constexpr UINT kPlanes = 3;
constexpr int  kFeatures = 24;          // cs_deblock_net.hlsl, FEATURES
constexpr int  kNetInputs = 8;          // and the outputs of its last layer

HRESULT LoadShader(ID3D11Device* pDevice, const UINT id, ID3D11ComputeShader** ppShader)
{
	LPVOID data = nullptr;
	DWORD size = 0;
	HRESULT hr = GetDataFromResource(data, size, id);
	if (SUCCEEDED(hr)) {
		hr = pDevice->CreateComputeShader(data, size, nullptr, ppShader);
	}
	return hr;
}

HRESULT CreateConstants(ID3D11Device* pDevice, const UINT bytes, ID3D11Buffer** ppBuffer)
{
	const D3D11_BUFFER_DESC desc = { bytes, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE };
	return pDevice->CreateBuffer(&desc, nullptr, ppBuffer);
}

// A buffer of words the shaders read and write by address.
HRESULT CreateRaw(ID3D11Device* pDevice, const UINT bytes, ID3D11Buffer** ppBuffer,
	ID3D11UnorderedAccessView** ppUav, ID3D11ShaderResourceView** ppSrv)
{
	D3D11_BUFFER_DESC desc = { bytes, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE };
	desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
	HRESULT hr = pDevice->CreateBuffer(&desc, nullptr, ppBuffer);
	if (SUCCEEDED(hr)) {
		D3D11_UNORDERED_ACCESS_VIEW_DESC uav = { DXGI_FORMAT_R32_TYPELESS, D3D11_UAV_DIMENSION_BUFFER };
		uav.Buffer.NumElements = bytes / 4;
		uav.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
		hr = pDevice->CreateUnorderedAccessView(*ppBuffer, &uav, ppUav);
	}
	if (SUCCEEDED(hr)) {
		D3D11_SHADER_RESOURCE_VIEW_DESC srv = { DXGI_FORMAT_R32_TYPELESS, D3D11_SRV_DIMENSION_BUFFEREX };
		srv.BufferEx.NumElements = bytes / 4;
		srv.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
		hr = pDevice->CreateShaderResourceView(*ppBuffer, &srv, ppSrv);
	}
	return hr;
}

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

// Sets, dispatches, and lets go of what it set: what one pass writes, the next one reads.
void Dispatch(ID3D11DeviceContext* pContext, ID3D11ComputeShader* pShader,
	std::initializer_list<ID3D11ShaderResourceView*> srvs, std::initializer_list<ID3D11UnorderedAccessView*> uavs,
	const UINT x, const UINT y)
{
	ID3D11ShaderResourceView* noSrv[8] = {};
	ID3D11UnorderedAccessView* noUav[8] = {};
	pContext->CSSetShader(pShader, nullptr, 0);
	pContext->CSSetShaderResources(0, (UINT)srvs.size(), srvs.begin());
	pContext->CSSetUnorderedAccessViews(0, (UINT)uavs.size(), uavs.begin(), nullptr);
	pContext->Dispatch(x, y, 1);
	pContext->CSSetShaderResources(0, (UINT)srvs.size(), noSrv);
	pContext->CSSetUnorderedAccessViews(0, (UINT)uavs.size(), noUav, nullptr);
}

} // namespace

// ------------------------------------------------------------------------------ the grid --

HRESULT CGridDeblock::Create(ID3D11Device* pDevice)
{
	if (IsReady()) {
		return S_OK;
	}
	if (!pDevice) {
		return E_POINTER;
	}
	static_assert(sizeof(Constants) == 48, "the shader's cbuffer is 48 bytes");
	HRESULT hr = LoadShader(pDevice, IDF_CS_11_GRID_MEASURE1, &m_pCSMeasure[0]);
	if (SUCCEEDED(hr)) hr = LoadShader(pDevice, IDF_CS_11_GRID_MEASURE2, &m_pCSMeasure[1]);
	if (SUCCEEDED(hr)) hr = LoadShader(pDevice, IDF_CS_11_GRID_DECIDE, &m_pCSDecide);
	if (SUCCEEDED(hr)) hr = LoadShader(pDevice, IDF_CS_11_GRID_FILTER1, &m_pCSFilter[0]);
	if (SUCCEEDED(hr)) hr = LoadShader(pDevice, IDF_CS_11_GRID_FILTER2, &m_pCSFilter[1]);
	if (SUCCEEDED(hr)) hr = CreateConstants(pDevice, sizeof(Constants), &m_pConstants);
	if (SUCCEEDED(hr)) hr = CreateRaw(pDevice, kSumsBytes * kPlanes, &m_pSums, &m_pSumsUav, &m_pSumsSrv);
	if (SUCCEEDED(hr)) hr = CreateRaw(pDevice, kStateBytes * kPlanes, &m_pState, &m_pStateUav, &m_pStateSrv);
	for (auto& pReadback : m_pReadback) {
		if (SUCCEEDED(hr)) {
			const D3D11_BUFFER_DESC desc = { kStateBytes * kPlanes, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
			hr = pDevice->CreateBuffer(&desc, nullptr, &pReadback);
		}
	}
	if (FAILED(hr)) {
		DLog(L"CGridDeblock::Create() failed with error {}", HR2Str(hr));
		Release();
	}
	return hr;
}

void CGridDeblock::Release()
{
	for (int i = 0; i < 2; i++) {
		m_pCSMeasure[i].Release();
		m_pCSFilter[i].Release();
	}
	m_pCSDecide.Release();
	m_pConstants.Release();
	m_pSumsUav.Release();
	m_pSumsSrv.Release();
	m_pSums.Release();
	m_pStateUav.Release();
	m_pStateSrv.Release();
	m_pState.Release();
	for (auto& pReadback : m_pReadback) {
		pReadback.Release();
	}
	m_written = m_read = 0;
	m_bForget = true;
}

bool CGridDeblock::Set(ID3D11DeviceContext* pContext, const Constants& c)
{
	if (!Upload(pContext, m_pConstants, c)) {
		return false;
	}
	pContext->CSSetConstantBuffers(0, 1, &m_pConstants.p);
	return true;
}

void CGridDeblock::Measure(ID3D11DeviceContext* pContext, const Clean::PlaneViews* planes, int count,
	float strength, bool bNewPicture, bool bRead)
{
	if (!IsReady()) {
		return;
	}
	const UINT zero[4] = {};
	pContext->ClearUnorderedAccessViewUint(m_pSumsUav, zero);
	if (m_bForget) {
		pContext->ClearUnorderedAccessViewUint(m_pStateUav, zero);
		m_bForget = false;
	}
	count = std::min(count, (int)kPlanes);
	Constants c = {};
	c.planes = (UINT)count;
	c.newPicture = bNewPicture ? 1 : 0;
	c.strength = strength;
	for (int i = 0; i < count; i++) {
		const Clean::PlaneViews& p = planes[i];
		// The tiles inside the border; one in two each way on a picture so large that a quarter
		// of it says as much.
		const UINT x = p.width / kTile, y = p.height / kTile;
		c.stride = (UINT64)p.width * p.height > 2560ull * 1440 ? 2 : 1;
		const UINT nx = x > 2 ? (x - 2 + c.stride - 1) / c.stride : 0, ny = y > 2 ? (y - 2 + c.stride - 1) / c.stride : 0;
		c.tileCount[i] = nx * ny;
		c.planeSize[0] = p.width;
		c.planeSize[1] = p.height;
		c.plane = (UINT)i;
		if (nx && ny && Set(pContext, c)) {
			Dispatch(pContext, m_pCSMeasure[p.channels - 1], { p.pSrc }, { m_pSumsUav.p }, nx, ny);
		}
	}
	if (Set(pContext, c)) {
		Dispatch(pContext, m_pCSDecide, { m_pSumsSrv.p }, { m_pStateUav.p }, 1, 1);
	}
	if (bRead && m_written - m_read < kSlots) {
		pContext->CopyResource(m_pReadback[m_written % kSlots], m_pState);
		m_written++;
	}
}

void CGridDeblock::Filter(ID3D11DeviceContext* pContext, const Clean::PlaneViews* planes, int count, float quantStep)
{
	Constants c = {};
	c.quantStep = quantStep;
	for (int i = 0; i < std::min(count, (int)kPlanes) && IsReady(); i++) {
		const Clean::PlaneViews& p = planes[i];
		c.planeSize[0] = p.width;
		c.planeSize[1] = p.height;
		c.plane = (UINT)i;
		if (Set(pContext, c)) {
			// One tile more each way: they sit on the grid, which need not start at the corner.
			Dispatch(pContext, m_pCSFilter[p.channels - 1], { p.pSrc, m_pStateSrv.p }, { p.pDst },
				(p.width + kTile - 1) / kTile + 1, (p.height + kTile - 1) / kTile + 1);
		}
	}
}

bool CGridDeblock::Read(ID3D11DeviceContext* pContext, Clean::GridReading& reading)
{
	bool bNew = false;
	while (m_read != m_written) {
		D3D11_MAPPED_SUBRESOURCE mr = {};
		ID3D11Buffer* pReadback = m_pReadback[m_read % kSlots];
		if (pContext->Map(pReadback, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mr) != S_OK) {
			break;
		}
		const float* f = (const float*)mr.pData;
		const UINT* u = (const UINT*)mr.pData;
		reading = { f[0], f[4], f[5], u[2], u[3] };
		pContext->Unmap(pReadback, 0);
		m_read++;
		bNew = true;
	}
	return bNew;
}

// --------------------------------------------------------------------------- the network --

// The weights: "DBNH", the features, the middle layers, the dilations (a decimal digit a layer),
// then each layer's weights and biases in half floats; or the trainer's own file, "DBN2", in
// floats. The rows are the shader's as they stand.
HRESULT CNetDeblock::Create(ID3D11Device* pDevice, const void* pNet, size_t size)
{
	if (IsReady()) {
		return S_OK;
	}
	if (!pDevice) {
		return E_POINTER;
	}
	HRESULT hr = S_OK;
	if (!pNet) {
		LPVOID data = nullptr;
		DWORD bytes = 0;
		hr = GetDataFromResource(data, bytes, IDR_DEBLOCK_NET);
		if (FAILED(hr)) {
			return hr;
		}
		pNet = data;
		size = bytes;
	}
	int32_t head[4] = {};
	if (size < sizeof(head)) {
		return E_INVALIDARG;
	}
	memcpy(head, pNet, sizeof(head));
	const bool bHalf = head[0] == 0x484E4244, bFloat = head[0] == 0x324E4244;
	if ((!bHalf && !bFloat) || head[1] != kFeatures || head[2] < 1 || head[2] > 6) {
		return E_INVALIDARG;
	}
	const int count = head[2] + 2;
	const BYTE* at = (const BYTE*)pNet + sizeof(head);
	const BYTE* const end = (const BYTE*)pNet + size;
	std::vector<Layer> layers(count);
	int dilations = head[3];
	for (int i = count - 1; i >= 0; i--, dilations /= 10) {
		layers[i].dilation = std::max(1, dilations % 10);
		if (layers[i].dilation > 3) {
			return E_INVALIDARG; // more than cs_deblock_net.hlsl reads round a group (APRON)
		}
	}
	for (int i = 0; i < count && SUCCEEDED(hr); i++) {
		const size_t in = i ? kFeatures : kNetInputs, out = i + 1 < count ? kFeatures : kNetInputs;
		std::vector<float> values(9 * in * out + out);
		const size_t bytes = values.size() * (bHalf ? 2 : 4);
		if ((size_t)(end - at) < bytes) {
			return E_INVALIDARG;
		}
		if (bHalf) {
			DirectX::PackedVector::XMConvertHalfToFloatStream(values.data(), sizeof(float),
				(const DirectX::PackedVector::HALF*)at, sizeof(DirectX::PackedVector::HALF), values.size());
		} else {
			memcpy(values.data(), at, bytes);
		}
		at += bytes;
		const D3D11_BUFFER_DESC desc = { (UINT)(values.size() * sizeof(float)), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER };
		const D3D11_SUBRESOURCE_DATA data = { values.data() };
		hr = pDevice->CreateBuffer(&desc, &data, &layers[i].pWeights);
	}
	if (SUCCEEDED(hr)) hr = LoadShader(pDevice, IDF_CS_11_NET_FIRST2, &m_pCSFirst[0]);
	if (SUCCEEDED(hr)) hr = LoadShader(pDevice, IDF_CS_11_NET_FIRST3, &m_pCSFirst[1]);
	if (SUCCEEDED(hr)) hr = LoadShader(pDevice, IDF_CS_11_NET_MIDDLE, &m_pCSMiddle);
	if (SUCCEEDED(hr)) hr = LoadShader(pDevice, IDF_CS_11_NET_LAST2, &m_pCSLast[0]);
	if (SUCCEEDED(hr)) hr = LoadShader(pDevice, IDF_CS_11_NET_LAST3, &m_pCSLast[1]);
	if (SUCCEEDED(hr)) hr = CreateConstants(pDevice, 32, &m_pConstants);
	if (SUCCEEDED(hr)) {
		D3D11_SAMPLER_DESC desc = {};
		desc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
		desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		desc.MaxLOD = D3D11_FLOAT32_MAX;
		hr = pDevice->CreateSamplerState(&desc, &m_pSampler);
	}
	if (FAILED(hr)) {
		DLog(L"CNetDeblock::Create() failed with error {}", HR2Str(hr));
		Release();
		return hr;
	}
	m_pDevice = pDevice;
	m_layers = std::move(layers);
	return S_OK;
}

void CNetDeblock::Release()
{
	for (int i = 0; i < 2; i++) {
		m_pCSFirst[i].Release();
		m_pCSLast[i].Release();
	}
	m_pCSMiddle.Release();
	m_pConstants.Release();
	m_pSampler.Release();
	m_layers.clear();
	for (auto& f : m_features) {
		f = {};
	}
	m_width = m_height = 0;
	m_pDevice.Release();
}

HRESULT CNetDeblock::CreateFeatures(UINT width, UINT height)
{
	if (m_features[0].pTexture && m_width == width && m_height == height) {
		return S_OK;
	}
	HRESULT hr = S_OK;
	for (auto& f : m_features) {
		f = {};
		D3D11_TEXTURE2D_DESC desc = { width, height, 1, kFeatures / 4, DXGI_FORMAT_R16G16B16A16_FLOAT, { 1, 0 },
			D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS };
		if (SUCCEEDED(hr)) hr = m_pDevice->CreateTexture2D(&desc, nullptr, &f.pTexture);
		if (SUCCEEDED(hr)) hr = m_pDevice->CreateShaderResourceView(f.pTexture, nullptr, &f.pSrv);
		if (SUCCEEDED(hr)) hr = m_pDevice->CreateUnorderedAccessView(f.pTexture, nullptr, &f.pUav);
	}
	if (FAILED(hr)) {
		for (auto& f : m_features) {
			f = {};
		}
	}
	m_width = width;
	m_height = height;
	return hr;
}

bool CNetDeblock::Takes(const Clean::PlaneViews* planes, int count)
{
	if ((count != 2 && count != 3) || planes[0].width % 2 || planes[0].height % 2) {
		return false;
	}
	for (int i = 1; i < count; i++) {
		if (planes[i].width * 2 != planes[0].width || planes[i].height * 2 != planes[0].height
				|| planes[i].channels != (count == 2 ? 2 : 1)) {
			return false;
		}
	}
	return true;
}

bool CNetDeblock::Run(ID3D11DeviceContext* pContext, const Clean::PlaneViews* planes, int count,
	ID3D11ShaderResourceView* pGridState, float strength, float quantStep)
{
	if (!IsReady() || !Takes(planes, count) || FAILED(CreateFeatures(planes[1].width, planes[1].height))) {
		return false;
	}
	const UINT x = (m_width + 7) / 8, y = (m_height + 7) / 8;
	const UINT middleX = (m_width + 15) / 16, middleY = (m_height + 15) / 16;
	const int three = count == 3 ? 1 : 0;
	struct { int cells[2]; int dilation; UINT addFirst; float strength; float quantStep; UINT pad[2]; } c = {};
	static_assert(sizeof(c) == 32, "the shader's cbuffer is 32 bytes");
	c.cells[0] = (int)m_width;
	c.cells[1] = (int)m_height;
	c.strength = strength;
	c.quantStep = quantStep;

	pContext->CSSetSamplers(0, 1, &m_pSampler.p);
	const int last = (int)m_layers.size() - 1;
	const Features* pIn = nullptr;
	for (int i = 0; i <= last; i++) {
		c.dilation = m_layers[i].dilation;
		c.addFirst = i == last - 1 ? 1 : 0;
		if (!Upload(pContext, m_pConstants, c)) {
			return false;
		}
		ID3D11Buffer* buffers[2] = { m_layers[i].pWeights, m_pConstants };
		pContext->CSSetConstantBuffers(0, 2, buffers);
		if (i == 0) {
			Dispatch(pContext, m_pCSFirst[three], { pGridState, planes[0].pSrc, planes[1].pSrc, three ? planes[2].pSrc : nullptr },
				{ m_features[0].pUav.p }, x, y);
			pIn = &m_features[0];
		} else if (i < last) {
			const Features* pOut = &m_features[1 + (i & 1)];
			Dispatch(pContext, m_pCSMiddle, { pIn->pSrv.p, m_features[0].pSrv.p }, { pOut->pUav.p }, middleX, middleY);
			pIn = pOut;
		} else {
			Dispatch(pContext, m_pCSLast[three], { pIn->pSrv.p, planes[0].pSrc, planes[1].pSrc, three ? planes[2].pSrc : nullptr },
				{ planes[0].pDst, planes[1].pDst, three ? planes[2].pDst : nullptr }, x, y);
		}
	}
	return true;
}
