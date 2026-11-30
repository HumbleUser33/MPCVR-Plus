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
#include "../Helper.h"
#include "FrameMaker.h"

namespace {

constexpr float kSoften = 0.6f;        // as the frame generation branch gives EchoFG
constexpr float kGrain = 1.0f;         // its grain matching, SDR only

bool MakeTimingQueries(ID3D11Device* pDevice, CComPtr<ID3D11Query> (&q)[3])
{
	if (!q[0]) {
		D3D11_QUERY_DESC qd = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
		pDevice->CreateQuery(&qd, &q[0]);
		qd.Query = D3D11_QUERY_TIMESTAMP;
		pDevice->CreateQuery(&qd, &q[1]);
		pDevice->CreateQuery(&qd, &q[2]);
	}
	return q[0] && q[1] && q[2];
}

// The time between q[1] and q[2], once the GPU has it: S_OK and ms, S_FALSE not yet, E_FAIL
// a measurement that cannot be trusted (disjoint, the counter moved).
HRESULT ReadTiming(ID3D11DeviceContext* pContext, CComPtr<ID3D11Query> (&q)[3], double& ms)
{
	D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint = {};
	UINT64 t0 = 0, t1 = 0;
	if (pContext->GetData(q[0], &disjoint, sizeof(disjoint), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
			|| pContext->GetData(q[1], &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
			|| pContext->GetData(q[2], &t1, sizeof(t1), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) {
		return S_FALSE;
	}
	if (disjoint.Disjoint || !disjoint.Frequency || t1 < t0) {
		return E_FAIL;
	}
	ms = (double)(t1 - t0) * 1000.0 / (double)disjoint.Frequency;
	return S_OK;
}

} // namespace

void CFrameMaker::Release()
{
	Reset();
	m_Synth.Release();
	m_PairFlow.Release();
	m_EchoFlow.Release();
	for (auto& t : m_pictures) {
		t.Release();
	}
	for (int i = 0; i < kMaxMade; i++) {
		m_madeUav[i].Release();
		m_made[i].Release();
	}
	for (auto& q : m_pTiming) {
		q.Release();
	}
	for (auto& q : m_pProbe) {
		q.Release();
	}
	m_bTimingPending = false;
	m_bProbePending = false;
	m_bProbeOpen = false;
	m_madeCount = m_madeNext = 0;
	m_probeCount = m_probeNext = 0;
	m_rect.SetRectEmpty();
	m_format = DXGI_FORMAT_UNKNOWN;
	m_bReady = false;
	m_bFailed = false;
	m_pDevice.Release();
}

void CFrameMaker::Reset()
{
	m_bHaveLast = false;
	m_bHaveBefore = false;
	m_measuredPair = 0;
	m_EchoFlow.Forget();
	m_PairFlow.Reset();
	m_motion = Motion::None;
}

bool CFrameMaker::Take(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, ID3D11Texture2D* pBackBuffer, const CRect& rect, bool& bStartedOver)
{
	bStartedOver = false;
	D3D11_TEXTURE2D_DESC bb = {};
	pBackBuffer->GetDesc(&bb);
	const UINT w = (UINT)rect.Width(), h = (UINT)rect.Height();
	if (rect != m_rect || m_format != bb.Format || !m_pictures[1].pTexture) {
		// Another size, another place: nothing before it to compare with or make from.
		m_rect = rect;
		m_format = bb.Format;
		Reset();
		m_bReady = false;
		bStartedOver = true;
		// The probe's work is the size's: its times start again. A made picture's, kept as a
		// multiple of the probe, carry over.
		m_probeCount = 0;
		m_probeNext = 0;
		for (auto& t : m_pictures) {
			if (FAILED(t.Create(pDevice, bb.Format, w, h, Tex2D_DefaultShader))) {
				DLog(L"CFrameMaker::Take() : the copies of {}x{} could not be made", w, h);
				Release();
				return false;
			}
		}
	}
	const int cur = m_bHaveLast ? 1 - m_last : m_last;
	const D3D11_BOX box = { (UINT)rect.left, (UINT)rect.top, 0, (UINT)rect.right, (UINT)rect.bottom, 1 };
	pContext->CopySubresourceRegion(m_pictures[cur].pTexture, 0, 0, 0, 0, pBackBuffer, 0, &box);
	m_bHaveBefore = m_bHaveLast;
	m_bHaveLast = true;
	m_last = cur;
	m_pair++;
	return true;
}

bool CFrameMaker::Prepare(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, ID3D11InputLayout* pInputLayout, ID3D11VertexShader* pVertexShader,
	ID3D11SamplerState* pSamplerPoint, ID3D11SamplerState* pSamplerLinear)
{
	if (m_bReady) {
		return true;
	}
	if (m_bFailed || !m_pictures[0].pTexture) {
		return false;
	}
	m_pDevice = pDevice;
	const UINT w = Width(), h = Height();
	// A picture more than 2560 wide is synthesised in cells of 4 pixels, as its motion is
	// analysed at half its size: on the RTX 4060, a 4K HDR film's made picture took 6.6 ms
	// in cells of 2 and 4.6 in cells of 4, and it came as near the picture truly between
	// the two (43.66 dB against 43.51; harness --techoperf --techotriplet).
	m_Synth.SetAnalysisScale(w > 2560 ? 4 : 2);
	bool bReady = m_Synth.Init(pDevice) && m_Synth.Ensure(pDevice, w, h);
	// The motion on the pair, for when the renderer's stage has none for it: NVIDIA Optical
	// Flow as it comes, about 540 lines; EchoStorm's where it cannot start.
	if (bReady && !m_PairFlow.IsCreated()) {
		m_PairFlow.Create(pDevice, pContext, w, h, pInputLayout, pVertexShader, pSamplerPoint, pSamplerLinear, CMotionStage::FlowSettings());
	}
	if (bReady && !m_PairFlow.HasFlow()) {
		bReady = m_EchoFlow.Init(pDevice) && m_EchoFlow.Ensure(pDevice, w, h);
	}
	if (bReady) {
		const DXGI_FORMAT madeFormat = m_format == DXGI_FORMAT_R10G10B10A2_UNORM ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
		for (int i = 0; i < kMaxMade; i++) {
			m_madeUav[i].Release();
			m_made[i].Release();
		}
		bReady = SUCCEEDED(m_made[0].Create(pDevice, madeFormat, w, h, Tex2D_DefaultShaderRTargetUAV))
			&& SUCCEEDED(pDevice->CreateUnorderedAccessView(m_made[0].pTexture, nullptr, &m_madeUav[0]));
	}
	if (!bReady) {
		m_bFailed = true;
		DLog(L"CFrameMaker::Prepare() : no made pictures: {}", Status());
		return false;
	}
	m_bReady = true;
	return true;
}

std::wstring CFrameMaker::Status() const
{
	std::wstring motion = m_PairFlow.HasFlow() ? m_PairFlow.GetStatusLine() : m_EchoFlow.Status();
	return std::format(L"{} / {}", motion, m_Synth.Status());
}

bool CFrameMaker::MeasurePair(ID3D11DeviceContext* pContext, const UINT encoding)
{
	m_measuredPair = m_pair;
	if (m_PairFlow.HasFlow()) {
		// From nothing: the picture before, then this one, and the raw vectors between them.
		m_PairFlow.Reset();
		const CMotionStage::Work none;
		m_PairFlow.Measure(pContext, Before(), none);
		m_PairFlow.Measure(pContext, Last(), none);
		CMotionStage::Output raw;
		raw.kind = CMotionStage::Kind::Raw;
		raw.width = Width();
		raw.height = Height();
		raw.bShared = false;
		if (m_PairFlow.Vectors(pContext, 0, raw) && m_PairFlow.HaveMotion()) {
			m_motion = Motion::OpticalFlow;
			return true;
		}
	}
	if (m_EchoFlow.IsReady()) {
		// The picture before needs only its pyramid: the vectors of its own from nothing would be
		// zeros written at the full size and never read.
		m_EchoFlow.Prime(pContext, Before(), encoding, kWhiteNits);
		m_EchoFlow.Measure(pContext, Last(), Before(), encoding, kWhiteNits);
		m_motion = Motion::EchoStorm;
		return true;
	}
	m_motion = Motion::None;
	return false;
}

bool CFrameMaker::Make(ID3D11DeviceContext* pContext, const float t, const int index, ID3D11ShaderResourceView* pMotion,
	const UINT encoding, bool bTime)
{
	if (!m_bReady || !HavePair() || index < 0 || index >= kMaxMade) {
		return false;
	}
	if (!m_madeUav[index]) {
		const D3D11_TEXTURE2D_DESC& d = m_made[0].desc;
		if (FAILED(m_made[index].Create(m_pDevice, d.Format, d.Width, d.Height, Tex2D_DefaultShaderRTargetUAV))
				|| FAILED(m_pDevice->CreateUnorderedAccessView(m_made[index].pTexture, nullptr, &m_madeUav[index]))) {
			m_made[index].Release();
			return false;
		}
	}
	bTime = bTime && !m_bTimingPending && MakeTimingQueries(m_pDevice, m_pTiming);
	if (bTime) {
		pContext->Begin(m_pTiming[0]);
		pContext->End(m_pTiming[1]);
	}
	ID3D11ShaderResourceView* motion = pMotion;
	if (motion) {
		m_motion = Motion::Stage;
	} else {
		if (m_measuredPair != m_pair) {
			MeasurePair(pContext, encoding);
		}
		motion = m_motion == Motion::OpticalFlow ? m_PairFlow.VectorsView(0)
			: m_motion == Motion::EchoStorm ? m_EchoFlow.MotionView() : nullptr;
	}
	const bool bMade = motion && m_Synth.Make(pContext, Before(), Last(), motion, m_madeUav[index], t,
		encoding, kWhiteNits, kSoften, encoding == 0 ? kGrain : 0.0f);
	if (bTime) {
		pContext->End(m_pTiming[2]);
		pContext->End(m_pTiming[0]);
		m_bTimingPending = true;
	}
	return bMade;
}

// What a made picture costs the GPU now: the last five times one was made, timed on the GPU,
// each brought to the GPU's pace of the moment, and their median; until one has been made,
// guessed from the size, from what was measured in MPC-HC on an RTX 4060 (about 3 ms a million
// pixels) with room to spare. The pace is the probe's: work every picture has, timed while made
// pictures may be wanted. A card playing a film is left by its driver at a fraction of its
// clock -- 450 to 570 MHz of 2865 on the RTX 4060, under a 4K film drawn by the shaders -- and
// raises it now and then, so the same work took 8 to 52 ms from one moment to the next: timed
// once at one clock and trusted at another, EchoFG was started where it could not be ready,
// came out late, and held up the picture after it on the GPU. The median and not the longest:
// a guess held at the longest made none at all, never to learn again.
double CFrameMaker::MadeMs() const
{
	if (m_madeCount <= 0) {
		return 2.0 + 4.0 * m_rect.Width() * m_rect.Height() / 1e6;
	}
	const double probe = ProbeMs();
	float now[5];
	for (int i = 0; i < m_madeCount; i++) {
		now[i] = probe > 0.0 && m_madeProbe[i] > 0.0f
			? (float)std::clamp(m_madeMs[i] * probe / m_madeProbe[i], 0.5, 150.0)
			: m_madeMs[i];
	}
	std::sort(now, now + m_madeCount);
	return now[m_madeCount / 2];
}

double CFrameMaker::ProbeMs() const
{
	if (m_probeCount <= 0) {
		return 0.0;
	}
	float sorted[5];
	std::copy(m_probeMs, m_probeMs + m_probeCount, sorted);
	std::sort(sorted, sorted + m_probeCount);
	return sorted[m_probeCount / 2];
}

void CFrameMaker::BeginProbe(ID3D11Device* pDevice, ID3D11DeviceContext* pContext)
{
	m_bProbeOpen = !m_bProbePending && MakeTimingQueries(pDevice, m_pProbe);
	if (m_bProbeOpen) {
		pContext->Begin(m_pProbe[0]);
		pContext->End(m_pProbe[1]);
	}
}

void CFrameMaker::EndProbe(ID3D11DeviceContext* pContext)
{
	if (m_bProbeOpen) {
		pContext->End(m_pProbe[2]);
		pContext->End(m_pProbe[0]);
		m_bProbePending = true;
		m_bProbeOpen = false;
	}
}

double CFrameMaker::ReadTimes(ID3D11DeviceContext* pContext)
{
	// The made picture's first, with the probe as it stood: then the probe's.
	double made = -1;
	if (m_bTimingPending) {
		double ms = 0;
		const HRESULT hr = ReadTiming(pContext, m_pTiming, ms);
		if (hr != S_FALSE) {
			m_bTimingPending = false;
		}
		if (hr == S_OK) {
			m_madeMs[m_madeNext] = (float)std::clamp(ms, 0.5, 100.0);
			m_madeProbe[m_madeNext] = (float)ProbeMs();
			m_madeNext = (m_madeNext + 1) % (int)std::size(m_madeMs);
			m_madeCount = std::min(m_madeCount + 1, (int)std::size(m_madeMs));
			made = ms;
		}
	}
	if (m_bProbePending) {
		double ms = 0;
		const HRESULT hr = ReadTiming(pContext, m_pProbe, ms);
		if (hr != S_FALSE) {
			m_bProbePending = false;
		}
		if (hr == S_OK && ms > 0) {
			m_probeMs[m_probeNext] = (float)ms;
			m_probeNext = (m_probeNext + 1) % (int)std::size(m_probeMs);
			m_probeCount = std::min(m_probeCount + 1, (int)std::size(m_probeMs));
		}
	}
	return made;
}
