// SPDX-License-Identifier: MIT
// From Echo-Storm/ls-addon-manager, revision 8d3eac351d42480326290b0f8965127a630b44f2
// (engine/own_synth.cpp), Copyright (c) 2026 Echo-Storm and andreiday; the licence is
// EchoStorm-LICENSE.txt beside this file.

#include "stdafx.h"
#include <algorithm>
#include <format>
#include "../../resource.h"
#include "../../Helper.h"
#include "EchoSynth11.h"

namespace {

// The shaders' constants (cs_echo_synth.hlsl), EchoStorm's own; the buffer is 64 bytes,
// the 60 of these and padding.
struct Constants {
	uint32_t w, h, fw, fh, mode, phase;
	float t, k;
	uint32_t encoding;
	float white;
	uint32_t scale;
	float soft;
	uint32_t cellVectors;
	float grain;
	uint32_t seed;
};
static_assert(sizeof(Constants) == 60);

} // namespace

void (*CEchoSynth11::s_passHook)(ID3D11DeviceContext*, int, bool) = nullptr;

bool CEchoViews::Init(ID3D11Device* pDevice)
{
	if (m_pCS) {
		return true;
	}
	LPVOID data = nullptr;
	DWORD size = 0;
	HRESULT hr = GetDataFromResource(data, size, IDF_CS_11_ECHO_SYNTH_MAKEVIEW);
	if (SUCCEEDED(hr)) {
		hr = pDevice->CreateComputeShader(data, size, nullptr, &m_pCS);
	}
	if (SUCCEEDED(hr)) {
		const D3D11_BUFFER_DESC desc = { 64, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
		hr = pDevice->CreateBuffer(&desc, nullptr, &m_pConstants);
	}
	if (FAILED(hr)) {
		Release();
		return false;
	}
	m_pDevice = pDevice;
	return true;
}

void CEchoViews::ReleaseViews()
{
	for (View& v : m_view) {
		v = View{};
	}
	m_w = m_h = 0;
}

void CEchoViews::Release()
{
	ReleaseViews();
	m_pCS.Release();
	m_pConstants.Release();
	m_pDevice.Release();
}

bool CEchoViews::Get(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* const pictures[2], const uint64_t ids[2],
	const uint32_t w, const uint32_t h, const uint32_t encoding, const float white, ID3D11ShaderResourceView* views[2])
{
	if (encoding == 0u) {
		if (m_w) {
			ReleaseViews();   // an SDR picture now: nothing reads them
		}
		views[0] = pictures[0];
		views[1] = pictures[1];
		return true;
	}
	if (!m_pCS) {
		return false;
	}
	if (w != m_w || h != m_h || !m_view[1].pUav) {
		ReleaseViews();
		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width = w;
		desc.Height = h;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
		for (View& v : m_view) {
			if (FAILED(m_pDevice->CreateTexture2D(&desc, nullptr, &v.pTex))
					|| FAILED(m_pDevice->CreateShaderResourceView(v.pTex, nullptr, &v.pSrv))
					|| FAILED(m_pDevice->CreateUnorderedAccessView(v.pTex, nullptr, &v.pUav))) {
				ReleaseViews();
				return false;
			}
		}
		m_w = w;
		m_h = h;
	}
	if (encoding != m_encoding || white != m_white) {
		m_view[0].id = m_view[1].id = 0;
		m_encoding = encoding;
		m_white = white;
	}
	// A picture whose view is there keeps its place; one that has none takes the place left.
	int at[2] = { -1, -1 };
	for (int p = 0; p < 2; p++) {
		for (int v = 0; v < 2 && ids[p] && at[p] < 0; v++) {
			at[p] = m_view[v].id == ids[p] ? v : -1;
		}
	}
	const bool bDraw[2] = { at[0] < 0, at[1] < 0 };
	if (bDraw[0]) {
		at[0] = bDraw[1] ? 0 : 1 - at[1];
	}
	if (bDraw[1]) {
		at[1] = 1 - at[0];
	}
	for (int p = 0; p < 2; p++) {
		if (bDraw[p]) {
			View& v = m_view[at[p]];
			v.id = 0;
			D3D11_MAPPED_SUBRESOURCE mapped = {};
			if (FAILED(pContext->Map(m_pConstants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
				return false;
			}
			Constants c = {};
			c.fw = w;
			c.fh = h;
			c.encoding = encoding;
			c.white = white;
			memcpy(mapped.pData, &c, sizeof(c));
			pContext->Unmap(m_pConstants, 0);
			pContext->CSSetShader(m_pCS, nullptr, 0);
			pContext->CSSetConstantBuffers(0, 1, &m_pConstants.p);
			pContext->CSSetShaderResources(0, 1, &pictures[p]);
			pContext->CSSetUnorderedAccessViews(13, 1, &v.pUav.p, nullptr);
			if (CEchoSynth11::s_passHook) {
				CEchoSynth11::s_passHook(pContext, CEchoSynth11::MakeView, false);
			}
			pContext->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
			if (CEchoSynth11::s_passHook) {
				CEchoSynth11::s_passHook(pContext, CEchoSynth11::MakeView, true);
			}
			ID3D11ShaderResourceView* noSrv = nullptr;
			ID3D11UnorderedAccessView* noUav = nullptr;
			pContext->CSSetShaderResources(0, 1, &noSrv);
			pContext->CSSetUnorderedAccessViews(13, 1, &noUav, nullptr);
			v.id = ids[p];
		}
		views[p] = m_view[at[p]].pSrv;
	}
	return true;
}

bool CEchoSynth11::Init(ID3D11Device* pDevice)
{
	if (IsReady()) {
		return true;
	}
	if (!pDevice || pDevice->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_1) {
		m_status = L"EchoFG needs Direct3D feature level 11_1";
		return false;
	}
	static const UINT ids[EntryCount] = {
		IDF_CS_11_ECHO_SYNTH_CLEAR, IDF_CS_11_ECHO_SYNTH_ERR0, IDF_CS_11_ECHO_SYNTH_BOX5, IDF_CS_11_ECHO_SYNTH_ERRA,
		IDF_CS_11_ECHO_SYNTH_SPLAT, IDF_CS_11_ECHO_SYNTH_HYP1, IDF_CS_11_ECHO_SYNTH_HYP2, IDF_CS_11_ECHO_SYNTH_HOLES,
		IDF_CS_11_ECHO_SYNTH_SYNTH, IDF_CS_11_ECHO_SYNTH_GRAINSTAT
	};
	HRESULT hr = S_OK;
	for (int e = 0; e < EntryCount && SUCCEEDED(hr); e++) {
		LPVOID data = nullptr;
		DWORD size = 0;
		hr = GetDataFromResource(data, size, ids[e]);
		if (SUCCEEDED(hr)) {
			hr = pDevice->CreateComputeShader(data, size, nullptr, &m_pCS[e]);
		}
	}
	if (SUCCEEDED(hr)) {
		D3D11_BUFFER_DESC desc = {};
		desc.ByteWidth = 64;
		desc.Usage = D3D11_USAGE_DYNAMIC;
		desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		hr = pDevice->CreateBuffer(&desc, nullptr, &m_pConstants);
	}
	if (SUCCEEDED(hr) && !m_views.Init(pDevice)) {
		hr = E_FAIL;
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
		m_status = std::format(L"EchoFG's shaders could not be made, 0x{:08X}", (unsigned)hr);
		return false;
	}
	m_status.clear();
	return true;
}

void CEchoSynth11::ReleaseBuffers()
{
	for (int b = 0; b < kBuffers; b++) {
		m_pBufUav[b].Release();
		m_pBuf[b].Release();
	}
	m_views.ReleaseViews();
	m_w = m_h = m_aw = m_ah = 0;
	m_pairKey = 0;
}

void CEchoSynth11::Release()
{
	ReleaseBuffers();
	m_views.Release();
	for (auto& cs : m_pCS) {
		cs.Release();
	}
	m_pConstants.Release();
	m_pLinear.Release();
}

bool CEchoSynth11::Ensure(ID3D11Device* pDevice, const uint32_t w, const uint32_t h)
{
	if (w == m_w && h == m_h && m_scale == m_wantScale && m_pBuf[0]) {
		return true;
	}
	ReleaseBuffers();
	if (!IsReady() || !w || !h) {
		return false;
	}
	m_scale = m_wantScale;
	const uint32_t aw = (w + m_scale - 1) / m_scale, ah = (h + m_scale - 1) / m_scale;
	D3D11_BUFFER_DESC desc = {};
	desc.ByteWidth = aw * ah * 4;
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
	desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
	desc.StructureByteStride = 4;
	D3D11_UNORDERED_ACCESS_VIEW_DESC uav = {};
	uav.Format = DXGI_FORMAT_UNKNOWN;
	uav.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
	uav.Buffer.NumElements = aw * ah;
	HRESULT hr = S_OK;
	for (int b = 0; b < kBuffers && SUCCEEDED(hr); b++) {
		if (b == kNoBuffer) {
			continue;
		}
		hr = pDevice->CreateBuffer(&desc, nullptr, &m_pBuf[b]);
		if (SUCCEEDED(hr)) {
			hr = pDevice->CreateUnorderedAccessView(m_pBuf[b], &uav, &m_pBufUav[b]);
		}
	}
	if (FAILED(hr)) {
		ReleaseBuffers();
		m_status = std::format(L"EchoFG's buffers for {}x{} could not be made, 0x{:08X}", w, h, (unsigned)hr);
		return false;
	}
	m_w = w;
	m_h = h;
	m_aw = aw;
	m_ah = ah;
	m_status = std::format(L"EchoFG, {}x{} in cells of {}", w, h, m_scale);
	return true;
}

bool CEchoSynth11::Make(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pBefore, ID3D11ShaderResourceView* pNow,
	ID3D11ShaderResourceView* pMotion, ID3D11UnorderedAccessView* pOut, const float t,
	const uint32_t encoding, const float whiteNits, const float soften, const float grain, const uint64_t pairKey,
	const uint64_t beforeId, const uint64_t nowId)
{
	if (!IsReady() || !m_pBuf[0] || !pContext || !pBefore || !pNow || !pMotion || !pOut) {
		return false;
	}
	// A compute pass sets no render target: what was drawn last is let go of, or its view
	// would be dropped from the passes that read it.
	pContext->OMSetRenderTargets(0, nullptr, nullptr);

	const float white = whiteNits > 0.0f ? whiteNits : 80.0f;
	ID3D11ShaderResourceView* const pictures[2] = { pBefore, pNow };
	const uint64_t ids[2] = { beforeId, nowId };
	ID3D11ShaderResourceView* views[2] = {};
	if (!m_views.Get(pContext, pictures, ids, m_w, m_h, encoding, white, views)) {
		return false;
	}

	// The vectors a pixel each, or a cell each.
	uint32_t cellVectors = 0;
	if (m_scale > 1) {
		CComPtr<ID3D11Resource> pResource;
		pMotion->GetResource(&pResource);
		CComQIPtr<ID3D11Texture2D> pField(pResource);
		if (pField) {
			D3D11_TEXTURE2D_DESC desc = {};
			pField->GetDesc(&desc);
			cellVectors = desc.Width == m_aw && desc.Height == m_ah ? 1 : 0;
		}
	}

	// t3 to t8 are OccFG's.
	ID3D11ShaderResourceView* srvs[11] = { pBefore, pNow, pMotion };
	srvs[9] = views[0];
	srvs[10] = views[1];
	ID3D11UnorderedAccessView* uavs[kBuffers + 1] = {};
	for (int b = 0; b < kBuffers; b++) {
		uavs[b] = m_pBufUav[b];
	}
	uavs[kBuffers] = pOut;
	pContext->CSSetShaderResources(0, (UINT)std::size(srvs), srvs);
	pContext->CSSetUnorderedAccessViews(0, (UINT)std::size(uavs), uavs, nullptr);
	pContext->CSSetConstantBuffers(0, 1, &m_pConstants.p);
	pContext->CSSetSamplers(0, 1, &m_pLinear.p);

	const UINT gx = (m_aw + 7) / 8, gy = (m_ah + 7) / 8, fx = (m_w + 7) / 8, fy = (m_h + 7) / 8;
	const bool bGrain = grain > 0.001f && encoding == 0u;
	++m_seed;
	float now = 0.5f;   // the pair's passes run at the middle, as CEchoSynth's
	// Direct3D 11 orders a dispatch after the one before that wrote the same views: every
	// pass reads what the one before wrote without a barrier of its own.
	auto pass = [&](Entry e, uint32_t mode, uint32_t phase, float k, bool bFull = false) {
		const Constants c = { m_aw, m_ah, m_w, m_h, mode, phase, now, k, encoding, white, m_scale,
			std::clamp(soften, 0.0f, 1.0f), cellVectors, bGrain ? std::clamp(grain, 0.0f, 1.0f) : 0.0f, m_seed };
		D3D11_MAPPED_SUBRESOURCE mapped = {};
		if (FAILED(pContext->Map(m_pConstants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
			return false;
		}
		memcpy(mapped.pData, &c, sizeof(c));
		pContext->Unmap(m_pConstants, 0);
		pContext->CSSetShader(m_pCS[e], nullptr, 0);
		if (s_passHook) {
			s_passHook(pContext, e, false);
		}
		pContext->Dispatch(e == GrainStat ? (m_aw + 15) / 16 : bFull ? fx : gx, e == GrainStat ? (m_ah + 15) / 16 : bFull ? fy : gy, 1);
		if (s_passHook) {
			s_passHook(pContext, e, true);
		}
		return true;
	};
	bool bOk = true;
	// Once for the pair: the errors and the vectors onto a's cells -- and not again for the
	// next picture of the same pair, motion, encoding, white and grain. What they leave (bB,
	// bB2, bK2, bV2 and bG) no pass for a picture writes, and none of them reads the time or
	// the seed: the picture made from them is the one made from nothing, to the bit.
	const bool bKept = pairKey && pairKey == m_pairKey && pBefore == m_pairBefore && pNow == m_pairNow && pMotion == m_pairMotion
		&& encoding == m_pairEncoding && white == m_pairWhite && bGrain == m_bPairGrain;
	if (!bKept) {
		m_pairKey = 0;
		if (bGrain) {
			bOk = bOk && pass(GrainStat, 0, 0, 0.0f);
		}
		bOk = bOk && pass(Clear, 0, 0, 0.0f);
		bOk = bOk && pass(Err0, 0, 0, 0.0f);
		bOk = bOk && pass(Box5, 0, 0, 0.0f);
		bOk = bOk && pass(Splat, 1, 0, 1.0f);
		bOk = bOk && pass(Splat, 1, 1, 1.0f);
		bOk = bOk && pass(ErrA, 0, 0, 0.0f);
		bOk = bOk && pass(Box5, 1, 0, 0.0f);
		if (bOk) {
			m_pairKey = pairKey;
			m_pairBefore = pBefore;
			m_pairNow = pNow;
			m_pairMotion = pMotion;
			m_pairEncoding = encoding;
			m_pairWhite = white;
			m_bPairGrain = bGrain;
		}
	}
	// Then the frame made, at its own time.
	now = std::clamp(t, 0.0f, 1.0f);
	bOk = bOk && pass(Clear, 1, 0, 0.0f);
	bOk = bOk && pass(Splat, 0, 0, 1.0f - now);   // c's vectors to the frame made
	bOk = bOk && pass(Splat, 0, 1, 1.0f - now);
	bOk = bOk && pass(Splat, 2, 0, now);          // a's reversed vectors to the frame made
	bOk = bOk && pass(Splat, 2, 1, now);
	bOk = bOk && pass(Hyp1, 0, 0, 0.0f);
	bOk = bOk && pass(Hyp2, 0, 0, 0.0f);
	bOk = bOk && pass(Holes, 0, 0, 0.0f);
	bOk = bOk && pass(Synth, 0, 0, 0.0f, true);
	if (!bOk) {
		m_pairKey = 0;
	}

	ID3D11ShaderResourceView* noSrv[11] = {};
	ID3D11UnorderedAccessView* noUav[kBuffers + 1] = {};
	ID3D11Buffer* noCb = nullptr;
	pContext->CSSetShaderResources(0, (UINT)std::size(noSrv), noSrv);
	pContext->CSSetUnorderedAccessViews(0, (UINT)std::size(noUav), noUav, nullptr);
	pContext->CSSetConstantBuffers(0, 1, &noCb);
	pContext->CSSetShader(nullptr, nullptr, 0);
	return bOk;
}
