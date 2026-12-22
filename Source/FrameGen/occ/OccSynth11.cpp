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
#include <format>
#include "../../resource.h"
#include "../../Helper.h"
#include "OccSynth11.h"

namespace {

// EchoStorm's constants (cs_echo_synth.hlsl's cbuffer C), as CEchoSynth11 gives them: 60 bytes in
// a buffer of 64.
struct Constants {
	uint32_t w, h, fw, fh, mode, phase;
	float t, k;
	uint32_t encoding;
	float white;
	uint32_t scale;
	float soft;
	uint32_t cellVectors;   // none: OccFG's rules read the field a pixel at a time
	float grain;
	uint32_t seed;
};
static_assert(sizeof(Constants) == 60);

// The drawing pass's own (cs_occ_synth.hlsl's cbuffer O).
struct RuleConstants {
	uint32_t flags;
	float tau, kappa, ramp, cap;
	uint32_t pad[3];
};
static_assert(sizeof(RuleConstants) == 32);

// EchoFG's entry points, for the profile hook: CEchoSynth11::Entry's numbers.
constexpr int kEchoEntry[] = { 0, 1, 2, 3, 4, 5, 6, 7, 9 };

} // namespace

void (*COccSynth11::s_passHook)(ID3D11DeviceContext*, int, bool) = nullptr;

bool COccSynth11::Init(ID3D11Device* pDevice)
{
	if (IsReady()) {
		return true;
	}
	if (!pDevice || pDevice->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_1) {
		m_status = L"OccFG needs Direct3D feature level 11_1";
		return false;
	}
	static const UINT ids[PassCount] = {
		IDF_CS_11_ECHO_SYNTH_CLEAR, IDF_CS_11_ECHO_SYNTH_ERR0, IDF_CS_11_ECHO_SYNTH_BOX5, IDF_CS_11_ECHO_SYNTH_ERRA,
		IDF_CS_11_ECHO_SYNTH_SPLAT, IDF_CS_11_ECHO_SYNTH_HYP1, IDF_CS_11_ECHO_SYNTH_HYP2, IDF_CS_11_ECHO_SYNTH_HOLES,
		IDF_CS_11_ECHO_SYNTH_GRAINSTAT
	};
	HRESULT hr = S_OK;
	auto load = [&](UINT id, CComPtr<ID3D11ComputeShader>& cs) {
		LPVOID data = nullptr;
		DWORD size = 0;
		hr = GetDataFromResource(data, size, id);
		if (SUCCEEDED(hr)) {
			hr = pDevice->CreateComputeShader(data, size, nullptr, &cs);
		}
	};
	for (int e = 0; e < PassCount && SUCCEEDED(hr); e++) {
		load(ids[e], m_pCS[e]);
	}
	if (SUCCEEDED(hr)) {
		load(IDF_CS_11_OCC_SYNTH, m_pDraw);
	}
	auto constants = [&](UINT bytes, CComPtr<ID3D11Buffer>& buf) {
		D3D11_BUFFER_DESC desc = {};
		desc.ByteWidth = bytes;
		desc.Usage = D3D11_USAGE_DYNAMIC;
		desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		hr = pDevice->CreateBuffer(&desc, nullptr, &buf);
	};
	if (SUCCEEDED(hr)) {
		constants(64, m_pConstants);
	}
	if (SUCCEEDED(hr)) {
		constants(32, m_pRule);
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
		m_status = std::format(L"OccFG's shaders could not be made, 0x{:08X}", (unsigned)hr);
		return false;
	}
	m_status.clear();
	return true;
}

void COccSynth11::ReleaseBuffers()
{
	for (int b = 0; b < kBuffers; b++) {
		m_pBufUav[b].Release();
		m_pBuf[b].Release();
	}
	m_views.ReleaseViews();
	m_w = m_h = m_aw = m_ah = 0;
	m_pairKey = 0;
}

void COccSynth11::Release()
{
	ReleaseBuffers();
	m_views.Release();
	for (auto& cs : m_pCS) {
		cs.Release();
	}
	m_pDraw.Release();
	m_pConstants.Release();
	m_pRule.Release();
	m_pLinear.Release();
}

bool COccSynth11::Ensure(ID3D11Device* pDevice, const uint32_t w, const uint32_t h)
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
		hr = pDevice->CreateBuffer(&desc, nullptr, &m_pBuf[b]);
		if (SUCCEEDED(hr)) {
			hr = pDevice->CreateUnorderedAccessView(m_pBuf[b], &uav, &m_pBufUav[b]);
		}
	}
	if (FAILED(hr)) {
		ReleaseBuffers();
		m_status = std::format(L"OccFG's buffers for {}x{} could not be made, 0x{:08X}", w, h, (unsigned)hr);
		return false;
	}
	m_w = w;
	m_h = h;
	m_aw = aw;
	m_ah = ah;
	m_status = std::format(L"OccFG, {}x{} in cells of {}", w, h, m_scale);
	return true;
}

bool COccSynth11::Make(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pBefore, ID3D11ShaderResourceView* pNow,
	ID3D11ShaderResourceView* pMotion, ID3D11ShaderResourceView* pBackward, ID3D11UnorderedAccessView* pOut, const float t,
	const uint32_t encoding, const float whiteNits, const float soften, const float grain, const Rule& rule, const uint64_t pairKey,
	ID3D11ShaderResourceView* pNext, ID3D11ShaderResourceView* pPrev, ID3D11ShaderResourceView* pNextBack,
	ID3D11ShaderResourceView* pPrevBack, ID3D11ShaderResourceView* pCamera)
{
	if (!IsReady() || !m_pBuf[0] || !pContext || !pBefore || !pNow || !pMotion || !pOut) {
		return false;
	}
	// A compute pass sets no render target: what was drawn last is let go of, or its view
	// would be dropped from the passes that read it.
	pContext->OMSetRenderTargets(0, nullptr, nullptr);

	// The two pictures as EchoFG's passes see them, an HDR one's view drawn for every picture made:
	// the bench names none.
	const float white = whiteNits > 0.0f ? whiteNits : 80.0f;
	ID3D11ShaderResourceView* const pictures[2] = { pBefore, pNow };
	const uint64_t ids[2] = {};
	ID3D11ShaderResourceView* views[2] = {};
	if (!m_views.Get(pContext, pictures, ids, m_w, m_h, encoding, white, views)) {
		return false;
	}

	uint32_t flags = rule.flags;
	if (!pBackward) {
		flags &= ~(uint32_t)kBackward;
	}
	if (!pNext) {
		flags &= ~(uint32_t)kNext;
	}
	if (!pPrev) {
		flags &= ~(uint32_t)kPrev;
	}
	// the layer's motion: the camera's, the far side's (the pair's own fields), or the picture after's
	const bool bLayerNext = !(flags & (kLayerCam | kLayerFar));
	if (!(flags & kBackward) || ((flags & kLayerCam) && !pCamera) || (bLayerNext && !pNext)) {
		flags &= ~(uint32_t)(kLayer | kLayerCam | kLayerFar);
	}
	const bool bNextField = (flags & kNext) || ((flags & kLayer) && bLayerNext);
	if ((bNextField && !pNextBack) || ((flags & kPrev) && !pPrevBack)) {
		flags &= ~(uint32_t)kSideCheck;
	}
	const bool bCheck = (flags & kSideCheck) != 0;
	ID3D11ShaderResourceView* srvs[11] = { pBefore, pNow, pMotion, (flags & kBackward) ? pBackward : nullptr,
		bNextField ? pNext : nullptr, (flags & kPrev) ? pPrev : nullptr,
		bCheck && bNextField ? pNextBack : nullptr, bCheck && (flags & kPrev) ? pPrevBack : nullptr,
		(flags & kLayerCam) ? pCamera : nullptr, views[0], views[1] };
	ID3D11UnorderedAccessView* uavs[kBuffers + 1] = {};
	for (int b = 0; b < kBuffers; b++) {
		uavs[b] = m_pBufUav[b];
	}
	uavs[kBuffers] = pOut;
	ID3D11Buffer* cbs[2] = { m_pConstants, m_pRule };
	pContext->CSSetShaderResources(0, (UINT)std::size(srvs), srvs);
	pContext->CSSetUnorderedAccessViews(0, (UINT)std::size(uavs), uavs, nullptr);
	pContext->CSSetConstantBuffers(0, (UINT)std::size(cbs), cbs);
	pContext->CSSetSamplers(0, 1, &m_pLinear.p);

	const UINT gx = (m_aw + 7) / 8, gy = (m_ah + 7) / 8, fx = (m_w + 7) / 8, fy = (m_h + 7) / 8;
	const bool bGrain = grain > 0.001f && encoding == 0u;
	++m_seed;
	float now = 0.5f;   // the pair's passes run at the middle, as CEchoSynth11's
	auto dispatch = [&](ID3D11ComputeShader* cs, int hookEntry, uint32_t mode, uint32_t phase, float k, bool bFull) {
		const bool bGroups16 = cs == m_pCS[GrainStat];   // its groups are of 16 x 16 cells
		const Constants c = { m_aw, m_ah, m_w, m_h, mode, phase, now, k, encoding, white, m_scale,
			std::clamp(soften, 0.0f, 1.0f), 0, bGrain ? std::clamp(grain, 0.0f, 1.0f) : 0.0f, m_seed };
		D3D11_MAPPED_SUBRESOURCE mapped = {};
		if (FAILED(pContext->Map(m_pConstants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
			return false;
		}
		memcpy(mapped.pData, &c, sizeof(c));
		pContext->Unmap(m_pConstants, 0);
		pContext->CSSetShader(cs, nullptr, 0);
		if (s_passHook) {
			s_passHook(pContext, hookEntry, false);
		}
		pContext->Dispatch(bGroups16 ? (m_aw + 15) / 16 : bFull ? fx : gx, bGroups16 ? (m_ah + 15) / 16 : bFull ? fy : gy, 1);
		if (s_passHook) {
			s_passHook(pContext, hookEntry, true);
		}
		return true;
	};
	auto pass = [&](Pass e, uint32_t mode, uint32_t phase, float k) {
		return dispatch(m_pCS[e], kEchoEntry[e], mode, phase, k, false);
	};
	bool bOk = true;
	// Once for the pair, as CEchoSynth11 runs them -- unless they were run for this very pair,
	// motion, grain and encoding: no pass for a picture writes what they leave (bB, bB2, bK2,
	// bV2, bG).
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
	// Then the picture made, at its own time.
	now = std::clamp(t, 0.0f, 1.0f);
	bOk = bOk && pass(Clear, 1, 0, 0.0f);
	bOk = bOk && pass(Splat, 0, 0, 1.0f - now);
	bOk = bOk && pass(Splat, 0, 1, 1.0f - now);
	bOk = bOk && pass(Splat, 2, 0, now);
	bOk = bOk && pass(Splat, 2, 1, now);
	bOk = bOk && pass(Hyp1, 0, 0, 0.0f);
	bOk = bOk && pass(Hyp2, 0, 0, 0.0f);
	bOk = bOk && pass(Holes, 0, 0, 0.0f);
	if (bOk) {
		const RuleConstants r = { flags, rule.tau, rule.kappa, std::max(rule.ramp, 0.0f), std::clamp(rule.cap, 0.0f, 1.0f), {} };
		D3D11_MAPPED_SUBRESOURCE mapped = {};
		bOk = SUCCEEDED(pContext->Map(m_pRule, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped));
		if (bOk) {
			memcpy(mapped.pData, &r, sizeof(r));
			pContext->Unmap(m_pRule, 0);
		}
	}
	bOk = bOk && dispatch(m_pDraw, kDrawEntry, 0, 0, 0.0f, true);
	if (!bOk) {
		m_pairKey = 0;
	}

	ID3D11ShaderResourceView* noSrv[11] = {};
	ID3D11UnorderedAccessView* noUav[kBuffers + 1] = {};
	ID3D11Buffer* noCb[2] = {};
	pContext->CSSetShaderResources(0, (UINT)std::size(noSrv), noSrv);
	pContext->CSSetUnorderedAccessViews(0, (UINT)std::size(noUav), noUav, nullptr);
	pContext->CSSetConstantBuffers(0, (UINT)std::size(noCb), noCb);
	pContext->CSSetShader(nullptr, nullptr, 0);
	return bOk;
}
