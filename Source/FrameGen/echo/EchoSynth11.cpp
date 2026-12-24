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
	HRESULT hr = GpuPass::LoadShader(pDevice, IDF_CS_11_ECHO_SYNTH_MAKEVIEW, &m_pCS);
	if (SUCCEEDED(hr)) {
		hr = GpuPass::CreateConstants(pDevice, 64, &m_pConstants);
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
	if (w != m_w || h != m_h || !m_view[1].tex.pUav) {
		ReleaseViews();
		for (View& v : m_view) {
			if (FAILED(v.tex.Create(m_pDevice, w, h, DXGI_FORMAT_R10G10B10A2_UNORM))) {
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
			Constants c = {};
			c.fw = w;
			c.fh = h;
			c.encoding = encoding;
			c.white = white;
			if (!GpuPass::WriteConstants(pContext, m_pConstants, &c, sizeof(c))) {
				return false;
			}
			pContext->CSSetShader(m_pCS, nullptr, 0);
			pContext->CSSetConstantBuffers(0, 1, &m_pConstants.p);
			pContext->CSSetShaderResources(0, 1, &pictures[p]);
			pContext->CSSetUnorderedAccessViews(13, 1, &v.tex.pUav.p, nullptr);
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
		views[p] = m_view[at[p]].tex.pSrv;
	}
	return true;
}

HRESULT CEchoSynth11::InitJudge(ID3D11Device* pDevice)
{
	static const UINT ids[JudgeCount] = {
		IDF_CS_11_ECHO_JUDGE_HALF, IDF_CS_11_ECHO_JUDGE_FIELD, IDF_CS_11_ECHO_JUDGE_REFINE, IDF_CS_11_ECHO_JUDGE_MEDIAN,
		IDF_CS_11_ECHO_JUDGE_FROMA, IDF_CS_11_ECHO_JUDGE_OWN, IDF_CS_11_ECHO_JUDGE_KEEP, IDF_CS_11_ECHO_JUDGE_JUDGE,
		IDF_CS_11_ECHO_JUDGE_WEIGH, IDF_CS_11_ECHO_JUDGE_DRAW, IDF_CS_11_ECHO_JUDGE_GRAIN
	};
	HRESULT hr = S_OK;
	for (int e = 0; e < JudgeCount && SUCCEEDED(hr); e++) {
		if (!m_pCSJudge[e]) {
			hr = GpuPass::LoadShader(pDevice, ids[e], &m_pCSJudge[e]);
		}
	}
	for (int k = 0; k < 2 && SUCCEEDED(hr); k++) {
		if (!m_pCSLearned[k]) hr = GpuPass::LoadShader(pDevice, k ? IDF_CS_11_ECHO_JUDGE_WEIGH_LEARNED : IDF_CS_11_ECHO_JUDGE_JUDGE_LEARNED, &m_pCSLearned[k]);
	}
	return hr;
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
		hr = GpuPass::LoadShader(pDevice, ids[e], &m_pCS[e]);
	}
	if (SUCCEEDED(hr)) {
		hr = GpuPass::CreateConstants(pDevice, 64, &m_pConstants);
	}
	if (SUCCEEDED(hr) && !m_views.Init(pDevice)) {
		hr = E_FAIL;
	}
	if (SUCCEEDED(hr)) {
		hr = GpuPass::CreateLinearClamp(pDevice, &m_pLinear);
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
	m_judge = {};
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
	for (auto& cs : m_pCSJudge) {
		cs.Release();
	}
	m_pConstants.Release();
	m_pLinear.Release();
}

bool CEchoSynth11::Ensure(ID3D11Device* pDevice, const uint32_t w, const uint32_t h)
{
	const uint32_t wantScale = m_bWantJudged ? (w > 2560 ? 8 : 4) : m_wantScale;
	if (w == m_w && h == m_h && m_scale == wantScale && m_bJudged == m_bWantJudged && m_pBuf[0]) {
		return true;
	}
	ReleaseBuffers();
	if (!IsReady() || !w || !h) {
		return false;
	}
	m_scale = wantScale;
	m_bJudged = m_bWantJudged;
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
		if (b == kKept && !m_bJudged) {
			continue;
		}
		hr = pDevice->CreateBuffer(&desc, nullptr, &m_pBuf[b]);
		if (SUCCEEDED(hr)) {
			hr = pDevice->CreateUnorderedAccessView(m_pBuf[b], &uav, &m_pBufUav[b]);
		}
	}
	if (SUCCEEDED(hr) && m_bJudged) {
		hr = InitJudge(pDevice);
		const uint32_t down = m_scale / 2;
		const UINT hw = m_judge.hw = (w + down - 1) / down, hh = m_judge.hh = (h + down - 1) / down;
		for (int p = 0; p < 2 && SUCCEEDED(hr); p++) {
			hr = m_judge.half[p].Create(pDevice, hw, hh, DXGI_FORMAT_R8G8B8A8_UNORM);
			if (SUCCEEDED(hr)) hr = m_judge.own[p].Create(pDevice, hw, hh, DXGI_FORMAT_R16G16B16A16_FLOAT);
			if (SUCCEEDED(hr)) hr = m_judge.field[p][0].Create(pDevice, aw, ah, DXGI_FORMAT_R16G16_FLOAT);
			if (SUCCEEDED(hr)) hr = m_judge.field[p][1].Create(pDevice, aw, ah, DXGI_FORMAT_R16G16_FLOAT);
		}
		if (SUCCEEDED(hr) && m_scale > 4) {
			hr = m_judge.moves.Create(pDevice, (w + 1) / 2, (h + 1) / 2, DXGI_FORMAT_R16G16B16A16_FLOAT);
			if (SUCCEEDED(hr)) hr = m_judge.parts.Create(pDevice, (w + 1) / 2, (h + 1) / 2, DXGI_FORMAT_R8G8B8A8_UNORM);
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
	m_status = std::format(L"{}, {}x{} in cells of {}", m_bJudged ? L"OccFGv2" : L"EchoFG", w, h, m_scale);
	return true;
}

bool CEchoSynth11::Make(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pBefore, ID3D11ShaderResourceView* pNow,
	ID3D11ShaderResourceView* pMotion, ID3D11UnorderedAccessView* pOut, const float t,
	const uint32_t encoding, const float whiteNits, const float soften, const float grain, const uint64_t pairKey,
	const uint64_t beforeId, const uint64_t nowId, ID3D11ShaderResourceView* pBackward, ID3D11ShaderResourceView* pLearned)
{
	if (!IsReady() || !m_pBuf[0] || !pContext || !pBefore || !pNow || !pMotion || (!pOut && !pairKey)) {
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
		if (!GpuPass::WriteConstants(pContext, m_pConstants, &c, sizeof(c))) {
			return false;
		}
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
	// OccFGv2's own passes: what each reads and writes, beside what stays bound, set for it and let go.
	typedef std::pair<UINT, ID3D11ShaderResourceView*> Srv;
	typedef std::pair<UINT, ID3D11UnorderedAccessView*> Uav;
	auto judge = [&](JudgeEntry e, uint32_t mode, uint32_t phase, std::initializer_list<Srv> reads, std::initializer_list<Uav> writes, UINT dw, UINT dh) {
		const Constants c = { m_aw, m_ah, m_w, m_h, mode, phase, now, 0.0f, encoding, white, m_scale, 1.0f, cellVectors,
			bGrain ? std::clamp(grain, 0.0f, 1.0f) : 0.0f, m_seed };
		if (!GpuPass::WriteConstants(pContext, m_pConstants, &c, sizeof(c))) {
			return false;
		}
		// written first let go of, or a view read here would be dropped where the pass before wrote it
		ID3D11UnorderedAccessView* const none = nullptr;
		pContext->CSSetUnorderedAccessViews(kBuffers, 1, &none, nullptr);
		for (const Srv& r : reads) {
			pContext->CSSetShaderResources(r.first, 1, &r.second);
		}
		for (const Uav& u : writes) {
			pContext->CSSetUnorderedAccessViews(u.first, 1, &u.second, nullptr);
		}
		pContext->CSSetShader(pLearned && (e == Judge || e == Weigh) ? m_pCSLearned[e == Weigh] : m_pCSJudge[e], nullptr, 0);
		if (s_passHook) {
			s_passHook(pContext, JudgeFirst + e, false);
		}
		pContext->Dispatch((dw + 7) / 8, (dh + 7) / 8, 1);
		if (s_passHook) {
			s_passHook(pContext, JudgeFirst + e, true);
		}
		for (const Uav& u : writes) {
			ID3D11UnorderedAccessView* const back = u.first < (UINT)kBuffers ? m_pBufUav[u.first].p : pOut;
			pContext->CSSetUnorderedAccessViews(u.first, 1, &back, nullptr);
		}
		ID3D11ShaderResourceView* const nothing = nullptr;
		for (const Srv& r : reads) {
			pContext->CSSetShaderResources(r.first, 1, r.first < std::size(srvs) && srvs[r.first] ? &srvs[r.first] : &nothing);
		}
		return true;
	};
	bool bOk = true;
	// Once for the pair: the errors and the vectors onto a's cells -- and not again for the
	// next picture of the same pair, motion, encoding, white and grain. What they leave (bB,
	// bB2, bK2, bV2 and bG) no pass for a picture writes, and none of them reads the time or
	// the seed: the picture made from them is the one made from nothing, to the bit.
	const bool bKept = pairKey && pairKey == m_pairKey && pBefore == m_pairBefore && pNow == m_pairNow && pMotion == m_pairMotion
		&& pBackward == m_pairBackward && encoding == m_pairEncoding && white == m_pairWhite && bGrain == m_bPairGrain;
	if (!bKept && m_bJudged) {
		m_pairKey = 0;
		if (bGrain) {
			bOk = bOk && (m_scale > 4 ? judge(Grain, 0, 0, {}, {}, m_aw, m_ah) : pass(GrainStat, 0, 0, 0.0f));
		}
		for (UINT p = 0; p < 2; p++) {
			bOk = bOk && judge(Half, 0, 0, { { 0, views[p] } }, { { kBuffers, m_judge.half[p].pUav } }, m_judge.hw, m_judge.hh);
		}
		auto& field = m_judge.field;   // [0] this picture's vectors, [1] the one before's
		bOk = bOk && judge(Field, 0, 0, {}, { { kBuffers, field[0][0].pUav } }, m_aw, m_ah);
		bOk = bOk && judge(Field, pBackward ? 0 : 1, 0, { { 2, pBackward ? pBackward : pMotion } }, { { kBuffers, field[1][0].pUav } }, m_aw, m_ah);
		m_field = 0;
		auto both = [&](JudgeEntry e, uint32_t mode, uint32_t step) {
			for (int p = 0; p < 2; p++) {
				bOk = bOk && judge(e, mode, step, { { 3, m_judge.half[1 - p].pSrv }, { 4, m_judge.half[p].pSrv }, { 5, field[p][m_field].pSrv }, { 6, field[1 - p][m_field].pSrv } },
					{ { kBuffers, field[p][1 - m_field].pUav } }, m_aw, m_ah);
			}
			m_field = 1 - m_field;
		};
		both(Refine, 0, 0);
		for (uint32_t step = 16; step; step /= 2) {
			both(Refine, 1, step);
		}
		both(Median, 0, 0);
	}
	if (m_bJudged) {
		// What EchoStorm's passes stand on from here: the vectors put right, a cell each.
		srvs[2] = m_judge.field[0][m_field].pSrv;
		cellVectors = 1;
		pContext->CSSetShaderResources(2, 1, &srvs[2]);
	}
	if (!bKept && m_bJudged) {
		bOk = bOk && pass(Err0, 0, 0, 0.0f);
		bOk = bOk && pass(Box5, 0, 0, 0.0f);
		bOk = bOk && judge(FromA, 0, 0, { { 8, m_judge.field[1][m_field].pSrv } }, {}, m_aw, m_ah);
		bOk = bOk && pass(Box5, 1, 0, 0.0f);
		for (UINT p = 0; p < 2; p++) {
			bOk = bOk && judge(Own, 0, 0, { { 9, views[p] }, { 10, views[1 - p] }, { 5, m_judge.field[1 - p][m_field].pSrv } },
				{ { kBuffers, m_judge.own[p].pUav } }, m_judge.hw, m_judge.hh);
		}
	} else if (!bKept) {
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
	}
	if (!bKept) {
		if (bOk) {
			m_pairKey = pairKey;
			m_pairBefore = pBefore;
			m_pairNow = pNow;
			m_pairMotion = pMotion;
			m_pairBackward = pBackward;
			m_pairEncoding = encoding;
			m_pairWhite = white;
			m_bPairGrain = bGrain;
		}
	}
	// Then the frame made, at its own time, if one is asked for.
	if (pOut) {
		now = std::clamp(t, 0.0f, 1.0f);
		bOk = bOk && pass(Clear, 1, 0, 0.0f);
		bOk = bOk && pass(Splat, 0, 0, 1.0f - now);   // c's vectors to the frame made
		bOk = bOk && pass(Splat, 0, 1, 1.0f - now);
		bOk = bOk && pass(Splat, 2, 0, now);          // a's reversed vectors to the frame made
		bOk = bOk && pass(Splat, 2, 1, now);
		if (m_bJudged) {
			bOk = bOk && judge(Keep, 0, 0, {}, {}, m_aw, m_ah);
		}
		bOk = bOk && pass(Hyp1, 0, 0, 0.0f);
		bOk = bOk && pass(Hyp2, 0, 0, 0.0f);
		bOk = bOk && pass(Holes, 0, 0, 0.0f);
		if (!m_bJudged) {
			bOk = bOk && pass(Synth, 0, 0, 0.0f, true);
		} else {
			pContext->CSSetShaderResources(12, 1, &pLearned);
			const std::initializer_list<Srv> known = { { 3, m_judge.half[0].pSrv }, { 4, m_judge.half[1].pSrv }, { 5, m_judge.own[0].pSrv }, { 6, m_judge.own[1].pSrv } };
			if (m_scale <= 4) {
				bOk = bOk && judge(Judge, 0, 0, known, { { kBuffers, pOut } }, m_w, m_h);
			} else {
				bOk = bOk && judge(Weigh, 0, 0, known, { { 0, m_judge.moves.pUav }, { 1, m_judge.parts.pUav } }, (m_w + 1) / 2, (m_h + 1) / 2);
				bOk = bOk && judge(Draw, 0, 0, { { 3, m_judge.moves.pSrv }, { 4, m_judge.parts.pSrv } }, { { kBuffers, pOut } }, m_w, m_h);
			}
		}
	}
	if (!bOk) {
		m_pairKey = 0;
	}

	ID3D11ShaderResourceView* noSrv[13] = {};
	ID3D11UnorderedAccessView* noUav[kBuffers + 1] = {};
	ID3D11Buffer* noCb = nullptr;
	pContext->CSSetShaderResources(0, (UINT)std::size(noSrv), noSrv);
	pContext->CSSetUnorderedAccessViews(0, (UINT)std::size(noUav), noUav, nullptr);
	pContext->CSSetConstantBuffers(0, 1, &noCb);
	pContext->CSSetShader(nullptr, nullptr, 0);
	return bOk;
}
