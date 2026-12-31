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
#include "OccSynth3.h"

void (*COccSynth3::s_passHook)(ID3D11DeviceContext*, int, bool) = nullptr;

HRESULT COccSynth3::Array(ID3D11Device* pDevice, const UINT w, const UINT h, const UINT layers, const DXGI_FORMAT format, Tex& tex)
{
	tex.Release();
	D3D11_TEXTURE2D_DESC desc = {};
	desc.Width = w;
	desc.Height = h;
	desc.MipLevels = 1;
	desc.ArraySize = layers;
	desc.Format = format;
	desc.SampleDesc.Count = 1;
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
	D3D11_SHADER_RESOURCE_VIEW_DESC srv = {};
	srv.Format = format;
	srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
	srv.Texture2DArray = { 0, 1, 0, layers };
	D3D11_UNORDERED_ACCESS_VIEW_DESC uav = {};
	uav.Format = format;
	uav.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
	uav.Texture2DArray = { 0, 0, layers };
	HRESULT hr = pDevice->CreateTexture2D(&desc, nullptr, &tex.pTex);
	if (SUCCEEDED(hr)) hr = pDevice->CreateShaderResourceView(tex.pTex, &srv, &tex.pSrv);
	if (SUCCEEDED(hr)) hr = pDevice->CreateUnorderedAccessView(tex.pTex, &uav, &tex.pUav);
	return hr;
}

HRESULT COccSynth3::Buffer(ID3D11Device* pDevice, const UINT count, const UINT stride, Buf& buf)
{
	buf = Buf{};
	const D3D11_BUFFER_DESC desc = { count * stride, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS, 0,
		D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, stride };
	HRESULT hr = pDevice->CreateBuffer(&desc, nullptr, &buf.pBuf);
	if (SUCCEEDED(hr)) hr = pDevice->CreateShaderResourceView(buf.pBuf, nullptr, &buf.pSrv);
	if (SUCCEEDED(hr)) hr = pDevice->CreateUnorderedAccessView(buf.pBuf, nullptr, &buf.pUav);
	return hr;
}

bool COccSynth3::Init(ID3D11Device* pDevice)
{
	if (IsReady()) {
		return true;
	}
	if (!pDevice || pDevice->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0) {
		m_status = L"OccFGv3 needs Direct3D feature level 11_0";
		return false;
	}
	// Numbered in the order of Pass, the network's layers among them (resource.h).
	HRESULT hr = S_OK;
	for (int p = 0; p < PassCount && SUCCEEDED(hr); p++) {
		hr = GpuPass::LoadShader(pDevice, IDF_CS_11_OCC3_FIRST + p, &m_pCS[p]);
	}
	if (SUCCEEDED(hr)) hr = GpuPass::CreateConstants(pDevice, sizeof(Constants), &m_pConstants);
	if (SUCCEEDED(hr)) hr = GpuPass::CreateLinearClamp(pDevice, &m_pLinear);
	if (SUCCEEDED(hr) && !m_views.Init(pDevice)) hr = E_FAIL;
	if (FAILED(hr)) {
		Release();
		m_status = std::format(L"OccFGv3's shaders could not be made, 0x{:08X}", (unsigned)hr);
		return false;
	}
	m_status.clear();
	return true;
}

void COccSynth3::ReleaseTextures()
{
	for (PictureWork& p : m_picture) {
		p = PictureWork{};
	}
	m_CoarseFlow.Release();
	for (Tex* t : { &m_small, &m_fields[0], &m_fields[1], &m_coarse[0], &m_coarse[1], &m_own[0], &m_own[1], &m_grainFloor, &m_blocks[0], &m_blocks[1], &m_blocks[2], &m_carried,
			&m_way, &m_miss, &m_seen, &m_two, &m_weigh, &m_still, &m_moves[0], &m_moves[1],
			&m_parts[0], &m_parts[1] }) {
		t->Release();
	}
	for (Tex& t : m_layer) {
		t.Release();
	}
	for (int i = 0; i < 2; i++) {
		m_tried[i] = m_said[i][0] = m_said[i][1] = Buf{};
	}
	m_views.ReleaseViews();
	m_w = m_h = m_hw = m_hh = m_fieldW = m_fieldH = 0;
	m_coarseId = m_pairKey = 0;
}

void COccSynth3::Release()
{
	ReleaseTextures();
	m_views.Release();
	for (auto& cs : m_pCS) {
		cs.Release();
	}
	m_pConstants.Release();
	m_pLinear.Release();
}

bool COccSynth3::Ensure(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, const uint32_t w, const uint32_t h)
{
	if (w == m_w && h == m_h && m_parts[1].pTex) {
		return true;
	}
	ReleaseTextures();
	if (!IsReady() || !w || !h) {
		return false;
	}
	// The half of a 1080p picture, or of any up to 2560 wide; a quarter of a larger one.
	m_down = w > 2560 ? 4 : 2;
	m_hw = (w + m_down - 1) / m_down;
	m_hh = (h + m_down - 1) / m_down;
	const UINT cw = (m_hw + 15) / 16 * 4, ch = (m_hh + 15) / 16 * 4;   // cells of 8 pixels, four times a whole number of them
	m_fieldW = (m_hw + 3) / 4;
	m_fieldH = (m_hh + 3) / 4;
	const UINT b32w = cw / 4, b32h = ch / 4, b16w = cw / 2, b16h = ch / 2;
	const DXGI_FORMAT four = DXGI_FORMAT_R16G16B16A16_FLOAT, two = DXGI_FORMAT_R16G16_FLOAT;
	HRESULT hr = S_OK;
	auto make = [&](Tex& t, UINT tw, UINT th, DXGI_FORMAT f) { if (SUCCEEDED(hr)) hr = t.Create(pDevice, tw, th, f); };
	auto array = [&](Tex& t, UINT tw, UINT th, UINT layers, DXGI_FORMAT f) { if (SUCCEEDED(hr)) hr = Array(pDevice, tw, th, layers, f, t); };
	auto buffer = [&](Buf& b, UINT count, UINT stride) { if (SUCCEEDED(hr)) hr = Buffer(pDevice, count, stride, b); };
	for (PictureWork& p : m_picture) {
		make(p.half, m_hw, m_hh, DXGI_FORMAT_R8G8B8A8_UNORM);
		make(p.luma, m_hw, m_hh, DXGI_FORMAT_R8_UNORM);
		make(p.quarter, (m_hw + 1) / 2, (m_hh + 1) / 2, DXGI_FORMAT_R8G8B8A8_UNORM);
		array(p.sketch[0], cw, ch, kOcc3Layer[0].layers, four);
		array(p.sketch[1], cw, ch, kOcc3Layer[1].layers, four);
	}
	for (int i = 0; i < 2; i++) {
		make(m_fields[i], m_fieldW, m_fieldH, two);
		make(m_coarse[i], (m_fieldW + 1) / 2, (m_fieldH + 1) / 2, two);
	}
	make(m_own[0], cw * 2, ch * 2, four);
	make(m_own[1], cw * 2, ch * 2, four);
	make(m_blocks[0], b32w, b32h, DXGI_FORMAT_R32G32_FLOAT);
	make(m_blocks[1], b32w, b32h, DXGI_FORMAT_R32G32_FLOAT);
	make(m_blocks[2], b16w, b16h, DXGI_FORMAT_R32G32_FLOAT);
	make(m_carried, b16w, b16h, DXGI_FORMAT_R32G32_FLOAT);
	buffer(m_tried[0], b32w * b32h * kOcc3Tried32, 12);
	buffer(m_tried[1], b16w * b16h * kOcc3Tried16, 12);
	for (int i = 0; i < 2; i++) {
		buffer(m_said[0][i], b32w * b32h * kOcc3Tried32, 16);
		buffer(m_said[1][i], b16w * b16h * kOcc3Tried16, 16);
	}
	make(m_way, cw, ch, four);
	array(m_miss, cw, ch, 7, four);
	array(m_seen, cw, ch, kOcc3Seen, four);
	make(m_two, cw, ch, DXGI_FORMAT_R32G32B32A32_FLOAT);
	make(m_weigh, cw, ch, four);
	make(m_still, cw, ch, two);
	for (int i = 2; i < kOcc3Layers; i++) {   // the first two are the sketches, a picture's
		array(m_layer[i], cw / kOcc3Layer[i].cell, ch / kOcc3Layer[i].cell, kOcc3Layer[i].layers, four);
	}
	for (int i = 0; i < 2; i++) {
		array(m_moves[i], m_hw, m_hh, 3, four);
		array(m_parts[i], m_hw, m_hh, 2, DXGI_FORMAT_R8G8B8A8_UNORM);
	}
	make(m_grainFloor, (w + 7) / 8, (h + 7) / 8, DXGI_FORMAT_R16_FLOAT);
	if (FAILED(hr)) {
		ReleaseTextures();
		m_status = std::format(L"OccFGv3's textures for {}x{} could not be made, 0x{:08X}", w, h, (unsigned)hr);
		return false;
	}
	// Optical Flow on the pictures reduced: it mistakes a storey for another in other places than on the
	// larger ones. Where it does not run, the mean of the vectors given.
	CDlssOpticalFlow::Options options;
	options.cost = false;
	if (m_CoarseFlow.Init(pDevice, pContext, m_hw / 2, m_hh / 2, options) && m_CoarseFlow.Bidirectional()) {
		if (FAILED(m_small.Create(pDevice, m_hw / 2, m_hh / 2, DXGI_FORMAT_R8_UNORM))) {
			m_CoarseFlow.Release();
		}
	} else {
		m_CoarseFlow.Release();
	}
	m_w = w;
	m_h = h;
	m_c = {};
	m_c.cells[0] = (int)cw;
	m_c.cells[1] = (int)ch;
	m_c.size[0] = 2.0f * m_hw;
	m_c.size[1] = 2.0f * m_hh;
	m_c.shown = 0.5f * m_down;
	m_c.made[0] = w;
	m_c.made[1] = h;
	m_c.last[0] = (int)m_hw - 1;
	m_c.last[1] = (int)m_hh - 1;
	m_c.down = m_down;
	m_status = std::format(L"OccFGv3, {}x{}", w, h);
	return true;
}

bool COccSynth3::Run(ID3D11DeviceContext* pContext, const int pass, std::initializer_list<ID3D11ShaderResourceView*> srvs,
	std::initializer_list<ID3D11UnorderedAccessView*> uavs, const UINT w, const UINT h, const UINT deep)
{
	if (!GpuPass::WriteConstants(pContext, m_pConstants, &m_c, sizeof(m_c))) {
		return false;
	}
	ID3D11ShaderResourceView* const noSrvs[14] = {};
	ID3D11UnorderedAccessView* const noUavs[3] = {};
	pContext->CSSetShader(m_pCS[pass], nullptr, 0);
	pContext->CSSetShaderResources(0, (UINT)srvs.size(), srvs.begin());
	pContext->CSSetUnorderedAccessViews(0, (UINT)uavs.size(), uavs.begin(), nullptr);
	if (s_passHook) {
		s_passHook(pContext, pass, false);
	}
	pContext->Dispatch((w + 7) / 8, (h + 7) / 8, deep);
	if (s_passHook) {
		s_passHook(pContext, pass, true);
	}
	pContext->CSSetUnorderedAccessViews(0, (UINT)uavs.size(), noUavs, nullptr);
	pContext->CSSetShaderResources(0, (UINT)srvs.size(), noSrvs);
	return true;
}

// A picture at half size, its luma and what the network sketches of it, kept for the next pair, whose picture
// before it is. at: where; never `taken`, which the other picture of the pair has.
bool COccSynth3::Picture(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pView, const uint64_t id, int& at, const int taken)
{
	for (int p = 0; p < 2; p++) {
		if (id && m_picture[p].id == id && p != taken) {
			at = p;
			return true;
		}
	}
	at = taken < 0 ? 0 : 1 - taken;
	PictureWork& w = m_picture[at];
	const UINT cw = (UINT)m_c.cells[0], ch = (UINT)m_c.cells[1];
	w.id = 0;
	const bool bOk = Run(pContext, HalfPicture, { pView }, { w.half.pUav, w.luma.pUav }, m_hw, m_hh)
		&& Run(pContext, Quarter, { w.half.pSrv }, { w.quarter.pUav }, (m_hw + 1) / 2, (m_hh + 1) / 2)
		&& Run(pContext, Layers, { w.half.pSrv }, { w.sketch[0].pUav }, cw, ch)
		&& Run(pContext, Layers + 1, { w.sketch[0].pSrv }, { w.sketch[1].pUav }, cw, ch);
	w.id = bOk ? id : 0;
	return bOk;
}

bool COccSynth3::Make(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pBefore, ID3D11ShaderResourceView* pNow,
	ID3D11ShaderResourceView* pMotion, ID3D11ShaderResourceView* pBackward, ID3D11UnorderedAccessView* pOut, const float t,
	const uint32_t encoding, const float whiteNits, const float grain, const uint64_t pairKey, uint64_t beforeId, uint64_t nowId,
	ID3D11ShaderResourceView* pRife)
{
	if (!IsReady() || !m_w || !pContext || !pBefore || !pNow || !pMotion || (!pOut && !pairKey)) {
		return false;
	}
	// A compute pass sets no render target: what was drawn last is let go of, or its view
	// would be dropped from the passes that read it.
	pContext->OMSetRenderTargets(0, nullptr, nullptr);
	const float white = whiteNits > 0.0f ? whiteNits : 80.0f;
	const bool bGrain = grain > 0.001f && encoding == 0u;
	// Names of the caller's are his; without them, one of ours, never his nor given twice.
	if (!beforeId) beforeId = ++m_named | 1ull << 63;
	if (!nowId) nowId = ++m_named | 1ull << 63;
	if (encoding != m_pairEncoding || white != m_pairWhite) {
		m_picture[0].id = m_picture[1].id = 0;
		m_coarseId = 0;
	}
	ID3D11ShaderResourceView* const pictures[2] = { pBefore, pNow };
	const uint64_t ids[2] = { beforeId, nowId };
	ID3D11ShaderResourceView* views[2] = {};
	if (!m_views.Get(pContext, pictures, ids, m_w, m_h, encoding, white, views)) {
		return false;
	}
	pContext->CSSetConstantBuffers(0, 1, &m_pConstants.p);
	pContext->CSSetSamplers(0, 1, &m_pLinear.p);
	const UINT cw = (UINT)m_c.cells[0], ch = (UINT)m_c.cells[1];
	bool bOk = true;

	const bool bKept = pairKey && pairKey == m_pairKey && pMotion == m_pairMotion && pBackward == m_pairBackward
		&& encoding == m_pairEncoding && white == m_pairWhite && bGrain == m_bPairGrain
		&& m_picture[m_at[0]].id == beforeId && m_picture[m_at[1]].id == nowId;
	if (!bKept) {
		m_pairKey = 0;
		// Once for the pair: the two pictures worked into what the passes read, this one's alone when the one
		// before was the last pair's; the vectors, a cell each; and how well they find each picture again.
		m_at[0] = -1;
		for (int p = 0; p < 2; p++) {
			m_at[0] = m_picture[p].id == beforeId ? p : m_at[0];
		}
		int other = -1;
		for (int p = 0; p < 2; p++) {
			other = m_picture[p].id == nowId && p != m_at[0] ? p : other;
		}
		bOk = Picture(pContext, views[0], beforeId, m_at[0], other) && Picture(pContext, views[1], nowId, m_at[1], m_at[0]);
		const PictureWork &a = m_picture[m_at[0]], &c = m_picture[m_at[1]];
		m_c.first = pBackward ? 0 : 1;   // the other way round, or the same turned about
		bOk = bOk && Run(pContext, Fields, { pBackward ? pBackward : pMotion, pMotion }, { m_fields[0].pUav, m_fields[1].pUav }, m_fieldW, m_fieldH);
		m_bCoarse = false;
		if (bOk && m_CoarseFlow.IsReady()) {
			auto give = [&](const PictureWork& p) {
				if (!Run(pContext, Small, { p.half.pSrv }, { m_small.pUav }, m_hw / 2, m_hh / 2)) {
					return false;
				}
				pContext->CopyResource(m_CoarseFlow.FrameTexture(), m_small.pTex);
				return true;
			};
			if (m_coarseId != beforeId) {
				m_CoarseFlow.Reset();
				if (give(a)) m_CoarseFlow.Execute();
			}
			m_coarseId = 0;
			if (give(c) && m_CoarseFlow.Execute()) {
				m_bCoarse = Run(pContext, Coarse, { m_CoarseFlow.BackwardFlow(), m_CoarseFlow.ForwardFlow() }, { m_coarse[0].pUav, m_coarse[1].pUav },
					(m_fieldW + 1) / 2, (m_fieldH + 1) / 2);
				m_coarseId = nowId;
			}
		}
		if (!m_bCoarse) {
			bOk = bOk && Run(pContext, CoarseMean, { m_fields[0].pSrv, m_fields[1].pSrv }, { m_coarse[0].pUav, m_coarse[1].pUav }, (m_fieldW + 1) / 2, (m_fieldH + 1) / 2);
		}
		bOk = bOk && Run(pContext, Own, { a.half.pSrv, c.half.pSrv, nullptr, m_fields[0].pSrv, m_fields[1].pSrv }, { m_own[0].pUav, m_own[1].pUav }, cw * 2, ch * 2);
		// The contest, half way between the two: a motion for each block of 32, then of 16.
		m_c.t = 0.5f;
		ID3D11ShaderResourceView* const fa = m_fields[0].pSrv, * const fc = m_fields[1].pSrv;
		m_c.blocks[0] = cw / 4;
		m_c.blocks[1] = ch / 4;
		bOk = bOk && Run(pContext, Blocks, { nullptr, nullptr, fa, fc, m_coarse[0].pSrv, m_coarse[1].pSrv }, { m_blocks[0].pUav }, 2 * m_c.blocks[0], 2 * m_c.blocks[1]);
		for (int level = 0; level < 2; level++) {
			const UINT bw = m_c.blocks[0] = level ? cw / 2 : cw / 4, bh = m_c.blocks[1] = level ? ch / 2 : ch / 4;
			const int step = level ? Try16 - Try32 : 0;
			bOk = bOk && Run(pContext, Try32 + step, { a.luma.pSrv, c.luma.pSrv, nullptr, nullptr, nullptr, nullptr, m_blocks[level].pSrv }, { m_tried[level].pUav },
				bw, 2 * bh, level ? kOcc3Tried16 : kOcc3Tried32);
			int said = 0;
			for (int i = 0; i < (level ? kOcc3Rounds16 : kOcc3Rounds32); i++) {
				m_c.first = i == 0;
				bOk = bOk && Run(pContext, Settle32 + step, { m_tried[level].pSrv, m_said[level][1 - said].pSrv }, { m_said[level][said].pUav }, 2 * bw, 2 * bh);
				said = 1 - said;
			}
			bOk = bOk && Run(pContext, Take32 + step, { m_tried[level].pSrv, m_said[level][1 - said].pSrv }, { m_blocks[level + 1].pUav }, bw, bh);
		}
		if (bGrain) {
			bOk = bOk && Run(pContext, GrainFloor, { views[0], views[1] }, { m_grainFloor.pUav }, (m_w + 7) / 8, (m_h + 7) / 8);
		}
		if (bOk) {
			m_pairKey = pairKey;
			m_pairMotion = pMotion;
			m_pairBackward = pBackward;
			m_pairEncoding = encoding;
			m_pairWhite = white;
			m_bPairGrain = bGrain;
		}
	}
	if (pOut && bOk) {
		const PictureWork &a = m_picture[m_at[0]], &c = m_picture[m_at[1]];
		m_c.t = std::clamp(t, 0.0f, 1.0f);
		if (m_c.t <= 0.0f || m_c.t >= 1.0f) {
			pRife = nullptr;   // one of the two pictures: nothing to carry its motion on from
		}
		m_c.grain = bGrain ? std::clamp(grain, 0.0f, 1.0f) : 0.0f;
		m_c.seed = ++m_seed;
		ID3D11ShaderResourceView* const fa = m_fields[0].pSrv, * const fc = m_fields[1].pSrv;
		const bool bCarry = std::abs(m_c.t - 0.5f) > 0.001f;
		bOk = !bCarry || Run(pContext, Carry, { nullptr, nullptr, m_blocks[2].pSrv }, { m_carried.pUav }, cw / 2, ch / 2);
		ID3D11ShaderResourceView* const g = bCarry ? m_carried.pSrv : m_blocks[2].pSrv, * const way = m_way.pSrv, * const miss = m_miss.pSrv;
		bOk = bOk && Run(pContext, Way, { nullptr, nullptr, nullptr, fa, fc }, { m_way.pUav }, cw, ch)
			&& Run(pContext, pRife ? TriesRife : Tries, { a.half.pSrv, c.half.pSrv, g, fa, fc, way, nullptr, nullptr, nullptr, pRife }, { m_miss.pUav }, cw, ch)
			&& Run(pContext, Gather, { a.sketch[1].pSrv, c.sketch[1].pSrv, g, fa, fc, way, miss }, { m_seen.pUav }, cw, ch);
		for (int i = 2; i < kOcc3Layers; i++) {
			const Occ3Layer& l = kOcc3Layer[i];
			auto from = [&](int k) { return k == 0 ? m_seen.pSrv.p : m_layer[k].pSrv.p; };
			bOk = bOk && (l.from[1] < 0 ? Run(pContext, Layers + i, { from(l.from[0]) }, { m_layer[i].pUav }, cw / l.cell, ch / l.cell)
				: Run(pContext, Layers + i, { from(l.from[0]), from(l.from[1]) }, { m_layer[i].pUav }, cw / l.cell, ch / l.cell));
		}
		ID3D11ShaderResourceView* const ctx = m_layer[kOcc3Context].pSrv, * const out = m_layer[kOcc3Out].pSrv;
		bOk = bOk && Run(pContext, pRife ? ScoreRife : Score, { ctx, out, g, fa, fc, way, miss, m_own[0].pSrv, m_own[1].pSrv, pRife },
				{ m_two.pUav, m_weigh.pUav, m_still.pUav }, cw, ch)
			&& Run(pContext, pRife ? WeighRife : Weigh, { a.half.pSrv, c.half.pSrv, views[0], views[1], m_two.pSrv, m_weigh.pSrv, out, ctx,
				m_own[0].pSrv, m_own[1].pSrv, a.quarter.pSrv, c.quarter.pSrv, m_still.pSrv, pRife }, { m_moves[0].pUav, m_parts[0].pUav }, m_hw, m_hh)
			&& Run(pContext, Smooth, { m_moves[0].pSrv, m_parts[0].pSrv }, { m_moves[1].pUav, m_parts[1].pUav }, m_hw, m_hh)
			&& Run(pContext, Draw, { pBefore, pNow, m_moves[1].pSrv, m_parts[1].pSrv, bGrain ? m_grainFloor.pSrv.p : nullptr }, { pOut }, m_w, m_h);
	}
	if (!bOk) {
		m_pairKey = 0;
	}
	ID3D11Buffer* noCb = nullptr;
	pContext->CSSetConstantBuffers(0, 1, &noCb);
	pContext->CSSetShader(nullptr, nullptr, 0);
	return bOk;
}
