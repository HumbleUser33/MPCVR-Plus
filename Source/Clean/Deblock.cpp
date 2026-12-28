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
#include <cmath>
#include <cstring>
#include "Helper.h"
#include "resource.h"
#include "Deblock.h"

namespace {

constexpr UINT kTile = 16;
constexpr UINT kStateBytes = 32;        // a plane (cs_deblock_grid.hlsl, STATE_BYTES)
constexpr UINT kSumsBytes = 64;
constexpr UINT kPlanes = 3;
constexpr int  kUpper = 24;             // cs_deblock_net.hlsl: UPPER, in fours
constexpr int  kLower = 32;             // LOWER
constexpr int  kShown = 16;             // SHOWN
constexpr int  kAnswers = 8;            // what its last layer gives, six of them used
constexpr int  kWays = 8;               // the directions a line is looked for in
constexpr UINT64 kFineLines = 1280 * 720;   // cells past which they are halved for it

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

// cs_deblock_net.hlsl's b1.
struct NetConstants {
	int cells[2], lower[2], means4[2], means8[2];
	int dilation;
	UINT addFirst;
	float quantStep;
	float coarse;
	int third[2], bent[2];
	float biases[32];
};
static_assert(sizeof(NetConstants) == 192, "the shader's cbuffer is 192 bytes");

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

// The weights: "DBNW", the features of each floor, the middle layers' dilations (a decimal digit
// a layer), then each layer's weights, its biases and what the level adds to them, in half floats;
// or the trainer's own file, "DBN3", in floats. The rows are the shader's as they stand. With a third
// floor, "DBNX" and "DBN4": the dilations of its layers after the others', and those layers last.
// The filter's own, pNet null, has its weights in its shaders as well (deblock_net_weights.hlsli), and
// takes the biases alone from here.
HRESULT CNetDeblock::Create(ID3D11Device* pDevice, const void* pNet, size_t size)
{
	if (IsReady()) {
		return S_OK;
	}
	if (!pDevice) {
		return E_POINTER;
	}
	HRESULT hr = S_OK;
	const bool bOwn = !pNet;
	if (bOwn) {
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
	const bool bThird = head[0] == 0x584E4244 || head[0] == 0x344E4244;
	const bool bHalf = head[0] == 0x574E4244 || head[0] == 0x584E4244, bFloat = head[0] == 0x334E4244 || head[0] == 0x344E4244;
	int32_t low = 0;
	if (bThird && size >= sizeof(head) + sizeof(low)) {
		memcpy(&low, (const BYTE*)pNet + sizeof(head), sizeof(low));
	}
	if ((!bHalf && !bFloat) || (bThird && low < 1) || head[1] != kUpper || head[2] != kLower || head[3] < 1) {
		return E_INVALIDARG;
	}
	std::vector<int> dilations, thirds;
	for (auto [p, digits] : { std::pair{ &dilations, (int)head[3] }, std::pair{ &thirds, (int)low } }) {
		for (int d = digits; d; d /= 10) {
			p->insert(p->begin(), d % 10);
			if (d % 10 < 1 || d % 10 > 4) {
				return E_INVALIDARG; // more than cs_deblock_net.hlsl reads round a group (APRON)
			}
		}
	}
	if (bThird && dilations.size() < 4) {
		return E_INVALIDARG;     // the third floor hangs between the second middle layer and the third
	}
	// A layer's size, and its shaders with the cells a side of their groups: those that read any weights,
	// and those that hold the filter's own.
	struct Shape { int taps, in, out, dilation; UINT id, id3, group; };
	std::vector<Shape> shapes = { { 9, kShown, kUpper, 1, IDF_CS_11_NET_ANY_FIRST2, IDF_CS_11_NET_ANY_FIRST3, 16 },
		{ 1, 4 * kUpper, kLower, 1, IDF_CS_11_NET_ANY_DOWN, 0, 8 } };
	for (const int d : dilations) {
		const bool bRise = bThird && shapes.size() == 4;       // the third middle layer takes the third floor in
		shapes.push_back({ 9, kLower, kLower, d, (UINT)(bRise ? IDF_CS_11_NET_ANY_RISE : IDF_CS_11_NET_ANY_MIDDLE), 0, 12 });
	}
	shapes.insert(shapes.end(), { { 1, kLower, kUpper, 1, IDF_CS_11_NET_ANY_UP, 0, 8 }, { 9, kUpper, kUpper, 1, IDF_CS_11_NET_ANY_JOIN, 0, 16 },
		{ 9, kUpper, kAnswers, 1, IDF_CS_11_NET_ANY_LAST2, IDF_CS_11_NET_ANY_LAST3, 16 } });
	if (bThird) {
		shapes.push_back({ 1, 4 * kLower + 8, kLower, 1, IDF_CS_11_NET_ANY_DEEP, 0, 8 });
		for (const int d : thirds) {
			shapes.push_back({ 9, kLower, kLower, d, IDF_CS_11_NET_ANY_MIDDLE, 0, 12 });
		}
	}
	if (bOwn) {
		static const struct { UINT id, id3, group; } own[] = {
			{ IDF_CS_11_NET_FIRST2, IDF_CS_11_NET_FIRST3, 16 }, { IDF_CS_11_NET_DOWN, 0, 8 },
			{ IDF_CS_11_NET_MIDDLE1, 0, 16 }, { IDF_CS_11_NET_MIDDLE2, 0, 16 }, { IDF_CS_11_NET_MIDDLE3, 0, 16 },
			{ IDF_CS_11_NET_MIDDLE4, 0, 16 }, { IDF_CS_11_NET_MIDDLE5, 0, 16 },
			{ IDF_CS_11_NET_UP, 0, 8 }, { IDF_CS_11_NET_JOIN, 0, 16 }, { IDF_CS_11_NET_LAST2, IDF_CS_11_NET_LAST3, 16 },
		};
		if (bThird || head[3] != 12421) {
			return E_INVALIDARG;    // the shaders are compiled for these layers and these dilations (compile_shaders.cmd)
		}
		for (size_t i = 0; i < shapes.size(); i++) {
			shapes[i].id = own[i].id;
			shapes[i].id3 = own[i].id3;
			shapes[i].group = own[i].group;
		}
	}

	const BYTE* at = (const BYTE*)pNet + sizeof(head) + (bThird ? sizeof(low) : 0);
	const BYTE* const end = (const BYTE*)pNet + size;
	std::vector<Layer> layers(shapes.size());
	for (size_t i = 0; i < shapes.size() && SUCCEEDED(hr); i++) {
		const Shape& q = shapes[i];
		const size_t weights = (size_t)q.taps * q.in * q.out;
		std::vector<float> values(weights + 2 * q.out);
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
		layers[i].dilation = q.dilation;
		layers[i].group = q.group;
		layers[i].stride = bOwn && q.dilation > 2 ? 2 : 1;      // cs_deblock_net.hlsl, STRIDE
		layers[i].biases.assign(values.begin() + weights, values.end());
		hr = LoadShader(pDevice, q.id, &layers[i].pCS[0]);
		if (SUCCEEDED(hr) && q.id3) hr = LoadShader(pDevice, q.id3, &layers[i].pCS[1]);
		if (SUCCEEDED(hr) && !bOwn) {
			const D3D11_BUFFER_DESC desc = { (UINT)(weights * sizeof(float)), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER };
			const D3D11_SUBRESOURCE_DATA data = { values.data() };
			hr = pDevice->CreateBuffer(&desc, &data, &layers[i].pWeights);
		}
	}
	static const struct { int pass, planes; UINT id; } shaders[] = {
		{ Means, 0, IDF_CS_11_NET_MEANS2 }, { Means, 1, IDF_CS_11_NET_MEANS3 }, { Halve, 0, IDF_CS_11_NET_HALVE },
		{ Lines, 0, IDF_CS_11_NET_LINES }, { Bends, 0, IDF_CS_11_NET_BENDS },
		{ Store, 0, IDF_CS_11_NET_STORE2 }, { Store, 1, IDF_CS_11_NET_STORE3 },
	};
	for (const auto& q : shaders) {
		if (SUCCEEDED(hr)) hr = LoadShader(pDevice, q.id, &m_pCS[q.pass][q.planes]);
	}
	if (SUCCEEDED(hr)) hr = CreateConstants(pDevice, sizeof(NetConstants), &m_pConstants);
	for (const bool bLinear : { false, true }) {
		D3D11_SAMPLER_DESC desc = {};
		desc.Filter = bLinear ? D3D11_FILTER_MIN_MAG_MIP_LINEAR : D3D11_FILTER_MIN_MAG_MIP_POINT;
		desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		desc.MaxLOD = D3D11_FLOAT32_MAX;
		if (SUCCEEDED(hr)) hr = pDevice->CreateSamplerState(&desc, bLinear ? &m_pLinear : &m_pNearest);
	}
	if (FAILED(hr)) {
		DLog(L"CNetDeblock::Create() failed with error {}", HR2Str(hr));
		Release();
		return hr;
	}
	m_pDevice = pDevice;
	m_layers = std::move(layers);
	m_middles = dilations.size();
	m_thirds = thirds.size();
	return S_OK;
}

void CNetDeblock::Release()
{
	for (auto& pass : m_pCS) {
		pass[0].Release();
		pass[1].Release();
	}
	m_pConstants.Release();
	m_pNearest.Release();
	m_pLinear.Release();
	m_layers.clear();
	for (Features* f : { &m_means[0], &m_means[1], &m_means[2], &m_means[3], &m_means[4], &m_third[0], &m_third[1], &m_third[2], &m_upper[0], &m_upper[1], &m_lower[0], &m_lower[1], &m_lower[2], &m_up,
			&m_cells[0], &m_cells[1], &m_halves[0], &m_halves[1], &m_lines[0], &m_lines[1], &m_lines[2], &m_bends[0], &m_bends[1] }) {
		*f = {};
	}
	m_width = m_height = 0;
	m_pDevice.Release();
}

HRESULT CNetDeblock::CreateFeatures(UINT width, UINT height)
{
	if (m_up.pTexture && m_width == width && m_height == height) {
		return S_OK;
	}
	const UINT lowerW = (width + 1) / 2, lowerH = (height + 1) / 2, w4 = (lowerW + 1) / 2, h4 = (lowerH + 1) / 2;
	const auto less = [](const UINT v, const int times) { return (v + (1u << times) - 1) >> times; };
	const UINT third = m_thirds ? kLower / 4 : 0;
	const bool bFine = (UINT64)width * height <= kFineLines;
	const UINT bentW = bFine ? lowerW : w4, bentH = bFine ? lowerH : h4;
	// The cells and the lines' means in whole steps of 1/257 of a code: halves would hold a bright picture's to an eighth.
	const DXGI_FORMAT unorm = DXGI_FORMAT_R16G16B16A16_UNORM;
	const struct { Features* f; UINT w, h, slices; DXGI_FORMAT format = DXGI_FORMAT_R16G16B16A16_FLOAT; } wanted[] = {
		{ &m_cells[0], width, height, 0, unorm }, { &m_cells[1], width, height, 0, unorm },
		{ &m_halves[0], bFine ? 0 : lowerW, lowerH, 0, unorm }, { &m_halves[1], bFine ? 0 : lowerW, lowerH, 0, unorm },
		{ &m_lines[0], bentW, bentH, 0, unorm }, { &m_lines[1], bentW, bentH, 0, unorm }, { &m_lines[2], bentW, bentH, 0, unorm },
		{ &m_bends[0], bentW, bentH, 2 }, { &m_bends[1], bentW, bentH, 2 },
		{ &m_means[2], third ? less(w4, 2) : 0, less(h4, 2), 0 }, { &m_means[3], third ? less(w4, 3) : 0, less(h4, 3), 0 }, { &m_means[4], third ? less(w4, 4) : 0, less(h4, 4), 0 },
		{ &m_third[0], third ? w4 : 0, h4, third }, { &m_third[1], third ? w4 : 0, h4, third }, { &m_third[2], third ? w4 : 0, h4, third },
		{ &m_means[0], w4, h4, 0 }, { &m_means[1], (w4 + 1) / 2, (h4 + 1) / 2, 0 },
		{ &m_upper[0], width, height, kUpper / 4 }, { &m_upper[1], width, height, kUpper / 4 },
		{ &m_lower[0], lowerW, lowerH, kLower / 4 }, { &m_lower[1], lowerW, lowerH, kLower / 4 }, { &m_lower[2], lowerW, lowerH, kLower / 4 },
		{ &m_up, lowerW, lowerH, kUpper / 4 },
	};
	HRESULT hr = S_OK;
	for (const auto& q : wanted) {
		*q.f = {};
		if (!q.w) {
			continue;   // a network of two floors
		}
		D3D11_TEXTURE2D_DESC desc = { q.w, q.h, 1, std::max(q.slices, 1u), q.format, { 1, 0 },
			D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS };
		if (SUCCEEDED(hr)) hr = m_pDevice->CreateTexture2D(&desc, nullptr, &q.f->pTexture);
		if (SUCCEEDED(hr)) hr = m_pDevice->CreateShaderResourceView(q.f->pTexture, nullptr, &q.f->pSrv);
		if (SUCCEEDED(hr)) hr = m_pDevice->CreateUnorderedAccessView(q.f->pTexture, nullptr, &q.f->pUav);
	}
	if (FAILED(hr)) {
		for (const auto& q : wanted) {
			*q.f = {};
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
	ID3D11ShaderResourceView* pGridState, float level, float quantStep)
{
	if (!IsReady() || !Takes(planes, count) || FAILED(CreateFeatures(planes[1].width, planes[1].height))) {
		return false;
	}
	const int three = count == 3 ? 1 : 0;
	NetConstants c = {};
	c.cells[0] = (int)m_width;
	c.cells[1] = (int)m_height;
	for (int i = 0; i < 2; i++) {
		c.lower[i] = (c.cells[i] + 1) / 2;
		c.means4[i] = (c.lower[i] + 1) / 2;
		c.means8[i] = (c.means4[i] + 1) / 2;
		c.third[i] = c.means4[i];
	}
	c.quantStep = quantStep;

	ID3D11SamplerState* samplers[2] = { m_pNearest, m_pLinear };
	pContext->CSSetSamplers(0, 2, samplers);
	ID3D11ShaderResourceView* const y = planes[0].pSrc, * const u = planes[1].pSrc, * const v = three ? planes[2].pSrc : nullptr;
	auto dispatch = [&](const CComPtr<ID3D11ComputeShader> (&pCS)[2], ID3D11Buffer* pWeights, std::initializer_list<ID3D11ShaderResourceView*> srvs,
			std::initializer_list<ID3D11UnorderedAccessView*> uavs, const int size[2], const UINT group, const UINT stride) {
		if (!Upload(pContext, m_pConstants, c)) {
			return false;
		}
		ID3D11Buffer* buffers[2] = { pWeights, m_pConstants };
		pContext->CSSetConstantBuffers(0, 2, buffers);
		// Whole squares, of stride x stride groups.
		const UINT square = group * stride;
		Dispatch(pContext, pCS[three] ? pCS[three] : pCS[0], srvs, uavs,
			(size[0] + square - 1) / square * stride, (size[1] + square - 1) / square * stride);
		return true;
	};
	auto run = [&](int pass, std::initializer_list<ID3D11ShaderResourceView*> srvs, std::initializer_list<ID3D11UnorderedAccessView*> uavs, const int size[2]) {
		return dispatch(m_pCS[pass], nullptr, srvs, uavs, size, 8, 1);
	};
	auto layer = [&](size_t i, std::initializer_list<ID3D11ShaderResourceView*> srvs, std::initializer_list<ID3D11UnorderedAccessView*> uavs, const int size[2]) {
		const Layer& l = m_layers[i];
		const size_t out = l.biases.size() / 2;
		for (size_t k = 0; k < out; k++) {
			c.biases[k] = l.biases[k] + level * l.biases[out + k];
		}
		c.dilation = l.dilation;
		return dispatch(l.pCS, l.pWeights, srvs, uavs, size, l.group, l.stride);
	};

	const size_t middles = m_middles;
	bool bOk = run(Means, { nullptr, y, u, v }, { m_means[0].pUav.p }, c.means4)
		&& run(Halve, { m_means[0].pSrv.p }, { m_means[1].pUav.p }, c.means8)
		&& layer(0, { pGridState, y, u, v, m_means[0].pSrv.p, m_means[1].pSrv.p }, { m_upper[0].pUav.p }, c.cells)      // First
		&& layer(1, { m_upper[0].pSrv.p }, { m_lower[0].pUav.p }, c.lower);                                             // Down
	// The means of 16, 32 and 64 cells, for the third floor: each half of the one before.
	const NetConstants floors = c;
	for (int k = 2; k < 5 && m_thirds; k++) {
		for (int i = 0; i < 2; i++) {
			c.means4[i] = c.means8[i];
			c.means8[i] = (c.means4[i] + 1) / 2;
		}
		bOk = bOk && run(Halve, { m_means[k - 1].pSrv.p }, { m_means[k].pUav.p }, c.means8);
	}
	c = floors;
	const Features* pThird = nullptr;
	const Features* pIn = &m_lower[0];
	for (size_t i = 0; i < middles && bOk; i++) {
		if (m_thirds && i == 2) {
			// The third floor, from the second layer, added to what the third one reads.
			const size_t deep = 5 + middles;
			bOk = layer(deep, { pIn->pSrv.p, m_means[0].pSrv.p, m_means[2].pSrv.p, m_means[4].pSrv.p }, { m_third[0].pUav.p }, c.third);
			pThird = &m_third[0];
			memcpy(c.lower, c.third, sizeof(c.lower));
			for (size_t k = 0; k < m_thirds && bOk; k++) {
				const Features* pNext = &m_third[1 + (k & 1)];
				c.addFirst = k + 1 == m_thirds ? 1 : 0;
				bOk = layer(deep + 1 + k, { pThird->pSrv.p, m_third[0].pSrv.p }, { pNext->pUav.p }, c.lower);
				pThird = pNext;
			}
			memcpy(c.lower, floors.lower, sizeof(c.lower));
		}
		const Features* pOut = &m_lower[1 + (i & 1)];
		c.addFirst = i + 1 == middles ? 1 : 0;
		// (a last layer that is the third as well would want both: Create refuses fewer than four with a third floor)
		bOk = bOk && layer(2 + i, { pIn->pSrv.p, pThird && i == 2 ? pThird->pSrv.p : m_lower[0].pSrv.p }, { pOut->pUav.p }, c.lower);
		pIn = pOut;
	}
	// The last layer's answer goes where the first one's was, read for the last time by Join.
	const Features& answer = m_upper[0];
	bOk = bOk && layer(2 + middles, { pIn->pSrv.p }, { m_up.pUav.p }, c.lower)                                    // Up
		&& layer(3 + middles, { m_up.pSrv.p, m_upper[0].pSrv.p }, { m_upper[1].pUav.p }, c.cells)                       // Join
		&& layer(4 + middles, { m_upper[1].pSrv.p, y, u, v }, { answer.pUav.p, m_cells[0].pUav.p, m_cells[1].pUav.p }, c.cells);   // Last
	const Features* pBends = nullptr;
	if (m_bLines) {
		const bool bFine = (UINT64)m_width * m_height <= kFineLines;
		const Features* pCells = m_cells;
		if (!bFine) {
			for (int i = 0; i < 2; i++) {
				c.means4[i] = c.cells[i];
				c.means8[i] = c.lower[i];
			}
			for (int i = 0; i < 2 && bOk; i++) {
				bOk = run(Halve, { m_cells[i].pSrv.p }, { m_halves[i].pUav.p }, c.means8);
			}
			pCells = m_halves;
			memcpy(c.cells, floors.lower, sizeof(c.cells));
		}
		c.coarse = 2.0f;
		for (int i = 0; i < 2; i++) {
			c.bent[i] = (c.cells[i] + 1) / 2;
		}
		for (int i = 0; i < kWays && bOk; i++) {
			const float angle = 3.14159265f * i / kWays;
			const Features* pNext = &m_bends[i & 1];
			c.biases[0] = std::cos(angle);
			c.biases[1] = std::sin(angle);
			c.addFirst = i == 0 ? 1 : 0;
			bOk = run(Lines, { pCells[0].pSrv.p, pCells[1].pSrv.p }, { m_lines[0].pUav.p, m_lines[1].pUav.p, m_lines[2].pUav.p }, c.bent)
				&& run(Bends, { m_lines[0].pSrv.p, m_lines[1].pSrv.p, m_lines[2].pSrv.p, pBends ? pBends->pSrv.p : nullptr }, { pNext->pUav.p }, c.bent);
			pBends = pNext;
		}
		memcpy(c.cells, floors.cells, sizeof(c.cells));
		c.coarse = bFine ? 2.0f : 4.0f;
	}
	return bOk && run(Store, { answer.pSrv.p, y, u, v, pBends ? pBends->pSrv.p : nullptr },
		{ planes[0].pDst, planes[1].pDst, three ? planes[2].pDst : nullptr }, c.cells);
}

bool DeblockByNet(ID3D11DeviceContext* pContext, CGridDeblock& grid, CNetDeblock& net, const Clean::PlaneViews* planes,
	const Clean::PlaneViews* between, const int count, const float level, const float quantStep)
{
	if (!net.IsReady() || !CNetDeblock::Takes(planes, count)) {
		return false;
	}
	Clean::PlaneViews first[3], second[3];
	for (int i = 0; i < count; i++) {
		first[i] = second[i] = planes[i];
		first[i].pDst = between[i].pDst;
		second[i].pSrc = between[i].pSrc;
	}
	grid.Filter(pContext, first, count, 0.0f);
	return net.Run(pContext, second, count, grid.State(), level, quantStep);
}
