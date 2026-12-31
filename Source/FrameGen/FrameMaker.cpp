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
// a measurement that cannot be trusted (disjoint, the counter moved). With pMid, a timestamp
// between the two, and the time from q[1] to it in midMs.
HRESULT ReadTiming(ID3D11DeviceContext* pContext, CComPtr<ID3D11Query> (&q)[3], double& ms,
	ID3D11Query* pMid = nullptr, double* pMidMs = nullptr)
{
	D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint = {};
	UINT64 t0 = 0, t1 = 0, tm = 0;
	if (pContext->GetData(q[0], &disjoint, sizeof(disjoint), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
			|| pContext->GetData(q[1], &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
			|| pContext->GetData(q[2], &t1, sizeof(t1), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
			|| (pMid && pContext->GetData(pMid, &tm, sizeof(tm), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)) {
		return S_FALSE;
	}
	if (disjoint.Disjoint || !disjoint.Frequency || t1 < t0 || (pMid && (tm < t0 || tm > t1))) {
		return E_FAIL;
	}
	ms = (double)(t1 - t0) * 1000.0 / (double)disjoint.Frequency;
	if (pMidMs) {
		*pMidMs = pMid ? (double)(tm - t0) * 1000.0 / (double)disjoint.Frequency : -1.0;
	}
	return S_OK;
}

} // namespace

void CFrameMaker::SetGenerator(const Generator generator, const unsigned vfgMode, const Own standIn)
{
	const unsigned mode = std::min(vfgMode, (unsigned)CVfgGenerator::High);
	m_ownWanted = generator == Generator::OccFGv3 || generator == Generator::Occ3Rife ? Own::OccFGv3
		: generator == Generator::OccFGv2 || generator == Generator::OccRife ? Own::OccFGv2 : standIn;
	if (m_own != m_ownWanted) {
		SetOwn(m_ownWanted);   // asked for, asked for again after a step down, or no more
	}
	if (generator == m_wanted && mode == m_vfgAsked && mode == m_vfgMode) {
		return;
	}
	// RIFE's pictures and its motion are two sessions; its motion is one, whoever weighs it.
	const bool bAnother = generator != m_wanted, bSameRife = !bAnother || (RifeIsMotion(generator) && RifeIsMotion());
	m_wanted = generator;
	m_vfgAsked = mode;
	m_bSteppedOffVfg = false;
	if (!WantsRife() || !bSameRife) {
		StopRife(false);
	}
	if (!WantsRife() || bAnother) {
		m_bRifeFailed = m_bRifeTooSlow = false;
	}
	if (generator != Generator::Vfg) {
		StopVfg();
		m_Vfg.Release();
		m_vfgState.store(kVfgNone);
	} else if (mode != m_vfgMode) {
		// Another model, loaded as the first was, EchoFG making the pictures meanwhile.
		StopVfgModel();
	}
	m_vfgMode = mode;
}

void CFrameMaker::SetVfgFlow(const UINT lines)
{
	if (lines == m_vfgFlow) {
		return;
	}
	m_vfgFlow = lines;
	if (m_wanted == Generator::Vfg) {
		StopVfgModel();
	}
}

const wchar_t* CFrameMaker::ModeName(const unsigned mode)
{
	return mode == CVfgGenerator::Low ? L"low" : mode == CVfgGenerator::High ? L"high" : L"medium";
}

void CFrameMaker::SetEdgeAegis(const bool bOn, const bool bHalf)
{
	if (bOn == m_bEdgeAegis && bHalf == m_bEdgeAegisHalf) {
		return;
	}
	m_bEdgeAegis = bOn;
	m_bEdgeAegisHalf = bHalf;
	m_measuredPair = 0;   // measured again at the next pair
	m_pairMotion = Motion::None;
	m_synthPair = 0;
	ForgetMotionTimes();
	ReleaseUnusedMotion();
}

// What another source of motion left behind, up to 250 MB at 2160p. Made again where it is wanted
// after all: EchoStorm where Optical Flow does not start (EnsurePairMotion).
void CFrameMaker::ReleaseUnusedMotion()
{
	const bool bAegis = m_source == Source::Merged || (m_source == Source::EchoStorm && m_bEdgeAegis);
	if (!bAegis) {
		m_Aegis.Release();
	}
	if (!bAegis || m_source != Source::EchoStorm) {
		m_EchoBack.Release();
	}
	if (m_source != Source::EchoStorm) {
		m_EchoFlow.Release();
	}
}

// Another motion costs another time: EchoFG's are timed again from the next pair (the renderer
// times one as soon as there are none, CadenceTimeUnseen), rather than the budget and the
// statistics keeping those of the motion before.
void CFrameMaker::ForgetMotionTimes()
{
	TimeEchoAgain();
	m_shownMotion = Motion::None;
}

void CFrameMaker::SetMotion(const Source source, const CMotionStage::FlowSettings& pairFlow, const UINT echoScale)
{
	if (source == m_source && pairFlow == m_pairFlow && echoScale == m_echoScale) {
		return;
	}
	m_source = source;
	m_pairFlow = pairFlow;
	// EchoStorm both ways at the same size, the vectors Edge Aegis checks against as well; its
	// textures made again for it at the next measure (CEchoFlow::Ensure).
	m_echoScale = echoScale;
	m_EchoFlow.SetAnalysisScale(echoScale);
	m_EchoBack.SetAnalysisScale(echoScale);
	// Measured again at the next pair, by what is asked for now; Optical Flow made anew there
	// when its settings changed.
	m_measuredPair = 0;
	m_mergedPair = 0;
	m_pairMotion = Motion::None;
	m_synthPair = 0;
	m_bMotionSet = true;
	ForgetMotionTimes();
	ReleaseUnusedMotion();
}

std::wstring CFrameMaker::MotionText() const
{
	const wchar_t* const aegis = m_bEdgeAegisHalf && Width() > 2560 ? L"Edge Aegis at half resolution" : L"Edge Aegis";
	switch (m_shownMotion) {
	case Motion::OpticalFlow: return std::format(L"{}, {}, for {}", m_PairFlow.GetStatusLine(),
		m_source == Source::Merged ? std::format(L"camera and raw, {}", aegis)
		: m_source != Source::Cleaned ? L"raw" : m_pairFlow.globalModel > 0 ? L"camera" : L"cleaned", OwnName());
	case Motion::StageMerged: return std::format(L"{} for {}", aegis, OwnName());
	case Motion::EchoStorm:   return std::format(L"EchoStorm {}x{}{}, for {}",
		m_EchoFlow.AnalysisWidth(), m_EchoFlow.AnalysisHeight(),
		!m_bPairAegis ? std::wstring() : std::wstring(L", ") + aegis, OwnName());
	case Motion::Vfg:         return m_vfgMode < CVfgGenerator::High ? std::format(L"NVIDIA VFG's own, {} lines", VfgMotionLines())
		: std::wstring(L"NVIDIA VFG's own");
	default:                  return {};   // the stage's, which says so itself
	}
}

UINT CFrameMaker::VfgMotionLines() const
{
	return std::min(m_vfgFlow ? m_vfgFlow : 540u, Height());
}

bool CFrameMaker::StepDown()
{
	if (m_wanted != Generator::Vfg) {
		return false;
	}
	if (m_vfgMode > CVfgGenerator::Low) {
		// The model below: loaded as the first was, EchoFG making the pictures meanwhile.
		StopVfgModel();
		m_vfgMode--;
		return true;
	}
	// Its stand-in as it stands: stepped down already on the hiccups VFG left it, it stays EchoFG.
	m_wanted = m_ownWanted == Own::OccFGv3 ? Generator::OccFGv3 : m_ownWanted == Own::OccFGv2 ? Generator::OccFGv2 : Generator::EchoFG;
	m_vfgMode = m_vfgAsked;
	m_bSteppedOffVfg = true;
	StopVfg();
	m_Vfg.Release();
	m_vfgState.store(kVfgNone);
	return true;
}

bool CFrameMaker::StepDownOwn()
{
	if (m_own == Own::EchoFG || !m_bReady) {
		return false;
	}
	SetOwn(Own::EchoFG);
	return true;
}

// What a picture takes is timed again, and the pair's motion measured again: the cells of one are
// not another's, nor the vectors measured for them.
void CFrameMaker::SetOwn(const Own own)
{
	m_own = own;
	m_bMotionSet = true;   // Optical Flow asked for the way back, or no more (EnsurePairMotion)
	TimeEchoAgain();
	m_measuredPair = 0;
	m_mergedPair = 0;
	if (m_bReady && !EnsureSynth()) {
		m_bReady = false;   // made again at the next Prepare, or given up there
	}
}

void CFrameMaker::TimeEchoAgain()
{
	m_echoTimes.Clear();
	m_pairTimes.Clear();
	m_bTimingPending = false;
	m_bPairTimingPending = false;
	m_madeCold = m_pairCold = kCold;
	m_lastMadeMs = m_lastPairMs = 0.0;
}

std::wstring CFrameMaker::VfgStatus() const
{
	switch (m_vfgState.load()) {
	case kVfgLoading: return L"VFG loading";
	case kVfgReady:   return std::wstring(ModeName(m_vfgMode))
		+ (m_vfgMode != m_vfgAsked ? std::format(L" ({} too slow)", ModeName(m_vfgMode + 1)) : std::wstring());
	case kVfgFailed:  return m_Vfg.Status();
	default:          return {};
	}
}

std::wstring CFrameMaker::VfgWhyNot() const
{
	if (m_wanted != Generator::Vfg) {
		return m_bSteppedOffVfg ? std::wstring(L"VFG too slow") : std::wstring();
	}
	if (VfgReady()) {
		return {};
	}
	const std::wstring why = VfgStatus();
	return why.empty() ? std::wstring(L"VFG not started") : why;
}

// VFG's runtime and model, loaded on a thread of their own: the model alone takes some 220 ms
// (tools/dlssnr_probe --tfgport, RTX 4060), five pictures of a film. Nothing of Direct3D's
// context is touched there, only the device's adapter and CUDA.
void CFrameMaker::StartVfg()
{
	if (m_vfgState.load() != kVfgNone || !m_pDevice || !m_pictures[0].pTexture) {
		return;
	}
	const DXGI_FORMAT format = m_format;
	if (format != DXGI_FORMAT_B8G8R8A8_UNORM && format != DXGI_FORMAT_R8G8B8A8_UNORM && format != DXGI_FORMAT_R10G10B10A2_UNORM) {
		m_vfgState.store(kVfgFailed);
		return;
	}
	if (m_vfgThread.joinable()) {
		m_vfgThread.join();
	}
	m_vfgState.store(kVfgLoading);
	m_vfgTimes.Clear();
	m_vfgTimedOnPictures = 0;
	CComPtr<ID3D11Device> pDevice = m_pDevice;
	const UINT w = Width(), h = Height(), mode = m_vfgMode, flow = m_vfgFlow;
	m_vfgThread = std::thread([this, pDevice, w, h, format, mode, flow]() {
		// Its first pictures are made here too, and shown to nobody: the first one costs two to
		// three times the others, and made by the render thread for the film it had that thread
		// and the GPU late for the pictures after it -- and, for want of a time of its own, VFG's
		// was guessed at 26 to 35 ms, which made none and kept none from being late.
		const bool ok = m_Vfg.Init(pDevice) && m_Vfg.Ensure(w, h, format, mode, flow);
		m_vfgWarmMs = ok ? m_Vfg.WarmUp() : -1.0;
		if (!ok) {
			m_Vfg.Release();   // CUDA's context with it, held for the whole film otherwise, for nothing
		}
		m_vfgState.store(ok ? kVfgReady : kVfgFailed);
	});
}

// The model let go, its pictures and the textures it was given kept: another model, or other
// lines, the same size.
void CFrameMaker::StopVfgModel()
{
	if (m_vfgThread.joinable()) {
		m_vfgThread.join();
	}
	m_vfgPair = 0;
	m_bVfgTimed = false;
	m_vfgTimes.Clear();
	m_vfgTimedOnPictures = 0;
	if (m_vfgState.load() != kVfgFailed) {
		m_vfgState.store(kVfgNone);   // made again at the next Prepare
	}
}

// Its pictures let go of, before the textures they are go: another size, another device.
void CFrameMaker::StopVfg()
{
	StopVfgModel();
	m_Vfg.Unregister();
	for (auto& t : m_vfgOut) {
		t.Release();
	}
	std::fill(std::begin(m_madeByVfg), std::end(m_madeByVfg), false);
}

bool CFrameMaker::MakeVfg(ID3D11DeviceContext* pContext, const float t, const int index)
{
	if (!m_vfgOut[index].pTexture && FAILED(m_vfgOut[index].Create(m_pDevice, m_format, Width(), Height(), Tex2D_DefaultShader))) {
		return false;
	}
	// The pair after the one it made pictures for last: its picture before is that one's now.
	const bool bFollows = m_vfgPair && m_vfgPair + 1 == m_pair;
	if (!m_Vfg.Make(pContext, BeforeTexture(), LastTexture(), m_vfgPair != m_pair, false, t, m_vfgOut[index].pTexture, 0, 0, bFollows)) {
		return false;
	}
	m_vfgPair = m_pair;
	m_bVfgTimed = true;
	m_motion = m_shownMotion = Motion::Vfg;
	return true;
}

std::wstring CFrameMaker::RifeStatus() const
{
	if (m_bRifeFailed) {
		return m_rifeWhy;
	}
	return m_pRife ? m_pRife->Status() : std::wstring();
}

std::wstring CFrameMaker::RifeWhyNot() const
{
	if (!WantsRife() || RifeReady()) {
		return {};
	}
	return m_bRifeTooSlow ? L"RIFE too slow"
		: RifeFailed() ? (m_pRife ? L"RIFE failed to load" : L"RIFE not detected")
		: RifeLoading() ? L"RIFE loading" : L"RIFE not started";
}

std::wstring CFrameMaker::RifeEngine() const
{
	return !RifeReady() ? std::wstring() : m_pRife->OnTensorRT() ? std::wstring(L"TensorRT")
		: m_pRife->TensorRTWhy().empty() ? std::wstring(L"DirectML") : std::wstring(L"DirectML (TensorRT failed to load)");
}

// Its runtime, its model, the Direct3D 12 device and the session at the pictures' size, made on its
// thread: seconds (CRifeGenerator::Start). The pictures are EchoFG's meanwhile.
void CFrameMaker::StartRife()
{
	ReapRife(false);
	if (m_pRife || m_bRifeFailed || !m_pDevice || !m_pictures[0].pTexture) {
		return;
	}
	const std::wstring dir = CRifeGenerator::FindRuntime();
	if (dir.empty()) {
		m_bRifeFailed = true;
		m_rifeWhy = L"no folder RIFE beside the filter";
		return;
	}
	m_pRife = std::make_unique<CRifeGenerator>();
	m_rifeFrames = m_rifeAsked = m_rifeTaken = 0;
	m_pRife->SetMotion(RifeIsMotion());
	if (!m_pRife->Start(m_pDevice, Width(), Height(), m_format, dir)) {
		m_pRife.reset();
		m_bRifeFailed = true;
		m_rifeWhy = L"not started";
	}
}

void CFrameMaker::GiveUpRife(const std::wstring& why)
{
	StopRife(false);
	m_bRifeFailed = m_bRifeTooSlow = true;
	m_rifeWhy = why;
}

void CFrameMaker::StopRife(const bool bWait)
{
	std::fill(std::begin(m_rifeJob), std::end(m_rifeJob), 0);
	std::fill(std::begin(m_rifeMade), std::end(m_rifeMade), nullptr);
	m_pRifeMotion = nullptr;
	m_rifeLastJob = 0;
	if (!m_pRife) {
		return;
	}
	if (bWait) {
		m_pRife->Release();
		m_pRife.reset();
		return;
	}
	m_pRife->Stop();
	m_rifeStopping.push_back(std::move(m_pRife));
}

void CFrameMaker::ReapRife(const bool bWait)
{
	std::erase_if(m_rifeStopping, [bWait](std::unique_ptr<CRifeGenerator>& p) {
		if (!bWait && !p->Finished()) {
			return false;
		}
		p->Release();
		return true;
	});
}

bool CFrameMaker::RifePair(ID3D11DeviceContext* pContext)
{
	std::fill(std::begin(m_rifeJob), std::end(m_rifeJob), 0);
	// The pictures numbered as they come (m_pair): Last is m_pair, Before the one before it.
	return MakesRife() && HavePair() && m_pRife->SetPair(pContext, BeforeTexture(), m_pair - 1, LastTexture(), m_pair);
}

bool CFrameMaker::RifeAsk(const float t, const int k)
{
	if (!MakesRife() || k < 0 || k >= CRifeGenerator::kOutputs) {
		return false;
	}
	m_rifeJob[k] = m_pRife->Submit(t, k);
	if (!m_rifeJob[k]) {
		return false;
	}
	m_rifeLastJob = m_rifeJob[k];
	m_rifeAsked++;
	return true;
}

bool CFrameMaker::RifeDone(const int k) const
{
	return k >= 0 && k < CRifeGenerator::kOutputs && m_rifeJob[k] && m_pRife && m_pRife->Done(m_rifeJob[k]);
}

bool CFrameMaker::TakeRife(ID3D11DeviceContext* pContext, const int k, const int index)
{
	if (RifeIsMotion() || index < 0 || index >= kMaxMade || !RifeDone(k)) {
		return false;
	}
	Tex2D_t* const p = m_pRife->Output(pContext, m_rifeJob[k], k);
	m_rifeJob[k] = 0;
	if (!p) {
		return false;
	}
	m_rifeMade[index] = p;
	m_madeByVfg[index] = false;
	m_rifeTaken++;
	return true;
}

bool CFrameMaker::GiveRife(ID3D11DeviceContext* pContext, const int k, const float t)
{
	if (!RifeIsMotion() || m_own == Own::EchoFG || !RifeDone(k)) {
		return false;
	}
	Tex2D_t* const p = m_pRife->Output(pContext, m_rifeJob[k], k);
	m_rifeJob[k] = 0;
	if (!p) {
		return false;
	}
	m_pRifeMotion = p->pShaderResource;
	m_rifeMotionT = t;
	m_rifeMotionPair = m_pair;
	m_rifeTaken++;
	return true;
}

void CFrameMaker::Release(const bool bWait, const bool bAskVfgAgain)
{
	StopVfg();
	m_Vfg.Release();
	if (bAskVfgAgain || !VfgFailed()) {
		m_vfgState.store(kVfgNone);
	}
	StopRife(bWait);
	ReapRife(bWait);
	m_bRifeFailed = m_bRifeTooSlow = false;
	m_own = m_ownWanted;
	Reset();
	m_Synth.Release();
	m_Third.Release();
	m_PairFlow.Release();
	m_EchoFlow.Release();
	m_EchoBack.Release();
	m_Aegis.Release();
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
	m_pTimingPair.Release();
	for (auto& q : m_pProbe) {
		q.Release();
	}
	for (auto& q : m_pPairTiming) {
		q.Release();
	}
	m_pPairTimingMid.Release();
	m_bProbePending = false;
	m_bProbeOpen = false;
	m_bProbeCold = false;
	TimeEchoAgain();
	m_vfgTimes.Clear();
	m_vfgTimedOnPictures = 0;
	m_probeCount = m_probeNext = 0;
	m_rect.SetRectEmpty();
	m_format = DXGI_FORMAT_UNKNOWN;
	m_bReady = false;
	m_bFailed = false;
	m_shownMotion = Motion::None;
	m_bPairAegis = false;
	m_pDevice.Release();
}

// The pair's motion is measured again at the next picture made (MeasurePair, which says again
// whether Edge Aegis ran): what the statistics show of it stays until then.
void CFrameMaker::Reset()
{
	m_bHaveLast = false;
	m_bHaveBefore = false;
	m_measuredPair = 0;
	m_mergedPair = 0;
	m_synthPair = 0;
	m_EchoFlow.Forget();
	m_EchoBack.Forget();
	m_PairFlow.Reset();
	m_motion = Motion::None;
	m_pairMotion = Motion::None;
}

bool CFrameMaker::Take(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, ID3D11Texture2D* pBackBuffer, const CRect& rect, bool& bStartedOver)
{
	bStartedOver = false;
	D3D11_TEXTURE2D_DESC bb = {};
	pBackBuffer->GetDesc(&bb);
	const UINT w = (UINT)rect.Width(), h = (UINT)rect.Height();
	if (rect != m_rect || m_format != bb.Format || !m_pictures[1].pTexture) {
		// Another size, another place: nothing before it to compare with or make from.
		StopVfg();
		StopRife(false);
		m_bRifeFailed = m_bRifeTooSlow = false;
		m_own = m_ownWanted;   // tried again at this size after a step down: what it takes is not known
		m_rect = rect;
		m_format = bb.Format;
		Reset();
		m_bReady = false;
		bStartedOver = true;
		// The probe's work is the size's: its times start again, and a made picture's with them. Those
		// were kept as a multiple of the probe until 3.8.1, but one does not follow the other from size to
		// size: a player opened in a window and then given the whole screen said 2.0 to 5.6 ms for
		// OccFGv2 at 2160p, and 1.6 to 9.7 for its motion, by what the window had been, where they
		// took 2.9 and 0.85 -- and the hiccups were judged by it.
		m_probeCount = 0;
		m_probeNext = 0;
		m_bProbeCold = true;
		TimeEchoAgain();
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
		ReapRife(false);
		if (m_bMotionSet) {
			EnsurePairMotion(pContext);   // another source: its cells with it
			EnsureSynth();
		}
		if (m_wanted == Generator::Vfg) {
			StartVfg();   // asked for once EchoFG was ready, or another size
		} else if (WantsRife()) {
			StartRife();
		}
		return true;
	}
	if (m_bFailed || !m_pictures[0].pTexture) {
		return false;
	}
	m_pDevice = pDevice;
	m_pInputLayout = pInputLayout;
	m_pVertexShader = pVertexShader;
	m_pSamplerPoint = pSamplerPoint;
	m_pSamplerLinear = pSamplerLinear;
	const UINT w = Width(), h = Height();
	// The motion on the pair, for when the renderer's stage has none for it: NVIDIA Optical
	// Flow as SetMotion asks (as it comes, about 540 lines, unless told otherwise); EchoStorm's
	// where it cannot start, and EchoStorm's alone when that is asked for (EnsurePairMotion).
	bool bReady = m_Synth.Init(pDevice) && EnsurePairMotion(pContext) && EnsureSynth();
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
	if (m_wanted == Generator::Vfg) {
		StartVfg();
	} else if (WantsRife()) {
		StartRife();
	}
	return true;
}

std::wstring CFrameMaker::Status() const
{
	std::wstring motion = m_PairFlow.HasFlow() ? m_PairFlow.GetStatusLine() : m_EchoFlow.Status();
	return std::format(L"{} / {}", motion, m_own == Own::OccFGv3 ? m_Third.Status() : m_Synth.Status());
}

// EchoFG's cells for the motion it is given. Optical Flow's is a vector for 8 x 8 pixels of a
// 1080p picture, so that cells of 2 hold no more of it than cells of 4, which come 0.04 dB nearer the
// film's own pictures at half the time (harness --tfggen --fgcells, 1080p, one picture in 2 and in 4).
// EchoStorm's is a vector a pixel, for which its own cells of 2 are kept, but for a picture more
// than 2560 wide, whose motion is analysed at half its size: on the RTX 4060, a 4K HDR film's made
// picture took 6.6 ms in cells of 2 and 4.6 in cells of 4, and it came as near the picture truly
// between the two (43.66 dB against 43.51; harness --techoperf --techotriplet).
bool CFrameMaker::EnsureSynth()
{
	m_bMotionSet = false;
	if (m_own == Own::OccFGv3) {
		CComPtr<ID3D11DeviceContext> pContext;
		m_pDevice->GetImmediateContext(&pContext);
		if (m_Third.Init(m_pDevice) && m_Third.Ensure(m_pDevice, pContext, Width(), Height())) {
			return true;
		}
		DLog(L"CFrameMaker::EnsureSynth() : EchoFG in OccFGv3's place: {}", m_Third.Status());
		m_own = Own::EchoFG;
	}
	m_Third.Release();
	m_Synth.SetJudged(m_own == Own::OccFGv2);
	m_Synth.SetAnalysisScale(Width() > 2560 || (m_source != Source::EchoStorm && m_PairFlow.HasFlow()) ? 4 : 2);
	if (m_Synth.Ensure(m_pDevice, Width(), Height())) {
		return true;
	}
	if (m_own == Own::EchoFG) {
		return false;
	}
	// OccFGv2 wants shaders and textures of its own: without them EchoFG's picture, and not none.
	DLog(L"CFrameMaker::EnsureSynth() : EchoFG in OccFGv2's place: {}", m_Synth.Status());
	m_own = Own::EchoFG;
	m_Synth.SetJudged(false);
	return m_Synth.Ensure(m_pDevice, Width(), Height());
}

// The picture at t from the pair, or the pair's own work alone (no pOut), by whoever makes them.
bool CFrameMaker::Synthesize(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pMotion, ID3D11ShaderResourceView* pBackward,
	ID3D11UnorderedAccessView* pOut, const float t, const UINT encoding, const uint64_t key, ID3D11ShaderResourceView* pLearned)
{
	const float grain = encoding == 0 ? kGrain : 0.0f;
	return m_own == Own::OccFGv3
		? m_Third.Make(pContext, Before(), Last(), pMotion, pBackward, pOut, t, encoding, kWhiteNits, grain, key, m_pair - 1, m_pair, pLearned)
		: m_Synth.Make(pContext, Before(), Last(), pMotion, pOut, t, encoding, kWhiteNits, kSoften, grain, key, m_pair - 1, m_pair, pBackward, pLearned);
}

// What measuring on the pair needs for the source asked: Optical Flow made for its settings
// unless EchoStorm alone is asked for, and EchoStorm where Optical Flow does not run or it is
// asked for. False when nothing can measure.
bool CFrameMaker::EnsurePairMotion(ID3D11DeviceContext* pContext)
{
	const UINT w = Width(), h = Height();
	if (m_source == Source::EchoStorm) {
		m_PairFlow.Release();
	} else {
		// The way back and the costs are there to clean the vectors, to check them and to trust
		// them: taken raw, nobody reads either, and the engine is not asked for them.
		CMotionStage::FlowSettings flow = m_pairFlow;
		if (m_source == Source::OpticalFlow) {
			flow.cost = false;
			flow.bidirectional = m_own == Own::OccFGv3;   // which reads both ways round
		}
		// Nothing when it matches, nor again at a size it could not make.
		m_PairFlow.Create(m_pDevice, pContext, w, h, m_pInputLayout, m_pVertexShader, m_pSamplerPoint, m_pSamplerLinear, flow);
	}
	if (m_source == Source::EchoStorm || !m_PairFlow.HasFlow()) {
		return m_EchoFlow.Init(m_pDevice) && m_EchoFlow.Ensure(m_pDevice, w, h);
	}
	return true;
}

bool CFrameMaker::MeasurePair(ID3D11DeviceContext* pContext, const UINT encoding)
{
	m_measuredPair = m_pair;
	m_pairMotion = Motion::None;
	if (!EnsurePairMotion(pContext)) {
		return false;
	}
	m_bPairAegis = m_bPairBack = false;
	if (m_source != Source::EchoStorm && m_PairFlow.HasFlow()) {
		// From nothing: the picture before, then this one, and the vectors between them, raw
		// or cleaned as asked; merged, both, made one and through Edge Aegis.
		m_PairFlow.Reset();
		const bool bMerged = m_source == Source::Merged;
		const bool bCleaned = m_source == Source::Cleaned || bMerged;
		CMotionStage::Work work;
		work.bClean = bCleaned;
		m_PairFlow.Measure(pContext, Before(), work);
		m_PairFlow.Measure(pContext, Last(), work);
		CMotionStage::Output o;
		o.kind = bCleaned ? CMotionStage::Kind::Cleaned : CMotionStage::Kind::Raw;
		o.width = MotionWidth();
		o.height = MotionHeight();
		o.bShared = false;
		if (m_PairFlow.Vectors(pContext, 0, o) && m_PairFlow.HaveMotion()) {
			m_pairMotion = Motion::OpticalFlow;
			if (m_own == Own::OccFGv3 && !bMerged && m_PairFlow.GetFlow().Bidirectional()) {
				CMotionStage::Output back = o;
				back.kind = CMotionStage::Kind::RawBack;
				m_bPairBack = m_PairFlow.Vectors(pContext, 2, back) != nullptr;
			}
			if (bMerged && m_Aegis.Init(m_pDevice) && m_Aegis.Ensure(m_pDevice, Width(), Height())) {
				CMotionStage::Output raw = o;
				raw.kind = CMotionStage::Kind::Raw;
				if (m_PairFlow.Vectors(pContext, 1, raw)) {
					// And the raw ones the other way, the same measurement's, to check against.
					CMotionStage::Output back = o;
					back.kind = CMotionStage::Kind::RawBack;
					ID3D11ShaderResourceView* pBack = m_PairFlow.GetFlow().Bidirectional() && m_PairFlow.Vectors(pContext, 2, back)
						? m_PairFlow.VectorsView(2) : nullptr;
					m_Aegis.RunMerged(pContext, Last(), Before(), m_PairFlow.VectorsView(0), m_PairFlow.VectorsView(1), pBack,
						encoding, kWhiteNits, m_bEdgeAegisHalf && Width() > 2560);
					m_bPairAegis = true;
				}
			}
			return true;
		}
	}
	if (m_EchoFlow.IsReady()) {
		// The picture before needs only its pyramid: the vectors of its own from nothing would be
		// zeros written at the full size and never read.
		m_EchoFlow.Prime(pContext, Before(), encoding, kWhiteNits);
		m_EchoFlow.Measure(pContext, Last(), Before(), encoding, kWhiteNits);
		m_pairMotion = Motion::EchoStorm;
		// Edge Aegis, where EchoStorm is the source asked for: the pair the other way round for the
		// vectors to be checked against, then the two passes. Where it cannot be had, the vectors
		// as they are.
		if (m_bEdgeAegis && m_source == Source::EchoStorm
				&& m_EchoBack.Init(m_pDevice) && m_EchoBack.Ensure(m_pDevice, Width(), Height())
				&& m_Aegis.Init(m_pDevice) && m_Aegis.Ensure(m_pDevice, Width(), Height())) {
			m_EchoBack.Prime(pContext, Last(), encoding, kWhiteNits);
			m_EchoBack.Measure(pContext, Before(), Last(), encoding, kWhiteNits);
			m_Aegis.Run(pContext, Last(), Before(), m_EchoFlow.MotionView(), m_EchoBack.MotionView(), encoding, kWhiteNits,
				m_bEdgeAegisHalf && Width() > 2560);
			m_bPairAegis = true;
		}
		return true;
	}
	return false;
}

bool CFrameMaker::Make(ID3D11DeviceContext* pContext, const float t, const int index, ID3D11ShaderResourceView* pMotion,
	const UINT encoding, bool bTime, ID3D11ShaderResourceView* pRaw, ID3D11ShaderResourceView* pBackward, const bool bEchoFG,
	const uint64_t motionName)
{
	if (!m_bReady || !HavePair() || index < 0 || index >= kMaxMade) {
		return false;
	}
	m_rifeMade[index] = nullptr;
	ID3D11ShaderResourceView* const pRifeMotion = m_rifeMotionT == t && m_rifeMotionPair == m_pair ? m_pRifeMotion : nullptr;
	m_pRifeMotion = nullptr;
	// VFG once its model is loaded, timed by CUDA's events; EchoFG until then, if it fails, and
	// where it is asked for in VFG's place.
	if (!bEchoFG && m_wanted == Generator::Vfg && VfgReady() && MakeVfg(pContext, t, index)) {
		m_madeByVfg[index] = true;
		return true;
	}
	m_madeByVfg[index] = false;
	if (!m_madeUav[index]) {
		const D3D11_TEXTURE2D_DESC& d = m_made[0].desc;
		if (FAILED(m_made[index].Create(m_pDevice, d.Format, d.Width, d.Height, Tex2D_DefaultShaderRTargetUAV))
				|| FAILED(m_pDevice->CreateUnorderedAccessView(m_made[index].pTexture, nullptr, &m_madeUav[index]))) {
			m_made[index].Release();
			return false;
		}
	}
	bTime = bTime && !m_bTimingPending && MakeTimingQueries(m_pDevice, m_pTiming);
	if (bTime && !m_pTimingPair) {
		const D3D11_QUERY_DESC qd = { D3D11_QUERY_TIMESTAMP, 0 };
		m_pDevice->CreateQuery(&qd, &m_pTimingPair);
	}
	bTime = bTime && m_pTimingPair;
	if (bTime) {
		pContext->Begin(m_pTiming[0]);
		pContext->End(m_pTiming[1]);
	}
	const PairWork pair = PairFor(pContext, pMotion, encoding, pRaw, pBackward, motionName);
	// The motion measured on the pair and the picture made from it, timed apart: the statistics
	// show the first on the Motion step, where the stage's is.
	if (bTime) {
		pContext->End(m_pTimingPair);
	}
	const bool bMade = pair.pMotion && Synthesize(pContext, pair.pMotion, pair.pBackward, m_madeUav[index], t, encoding, pair.key, pRifeMotion);
	if (bTime) {
		pContext->End(m_pTiming[2]);
		pContext->End(m_pTiming[0]);
		m_bTimingPending = true;
		m_bTimedPair = pair.bMeasured && MotionMeasuredHere();
	}
	return bMade;
}

bool CFrameMaker::PreparePair(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pMotion, const UINT encoding,
	ID3D11ShaderResourceView* pRaw, ID3D11ShaderResourceView* pBackward, const uint64_t motionName)
{
	if (!m_bReady || !HavePair()) {
		return false;
	}
	bool bTime = !m_bPairTimingPending && MakeTimingQueries(m_pDevice, m_pPairTiming);
	if (bTime && !m_pPairTimingMid) {
		const D3D11_QUERY_DESC qd = { D3D11_QUERY_TIMESTAMP, 0 };
		m_pDevice->CreateQuery(&qd, &m_pPairTimingMid);
	}
	bTime = bTime && m_pPairTimingMid;
	if (bTime) {
		pContext->Begin(m_pPairTiming[0]);
		pContext->End(m_pPairTiming[1]);
	}
	const PairWork pair = PairFor(pContext, pMotion, encoding, pRaw, pBackward, motionName);
	if (bTime) {
		pContext->End(m_pPairTimingMid);
	}
	const bool bDone = pair.pMotion && pair.key && Synthesize(pContext, pair.pMotion, pair.pBackward, nullptr, 0.5f, encoding, pair.key);
	if (bTime) {
		pContext->End(m_pPairTiming[2]);
		pContext->End(m_pPairTiming[0]);
		m_bPairTimingPending = true;
		m_bPairTimedMotion = pair.bMeasured && MotionMeasuredHere();
	}
	return bDone;
}

CFrameMaker::PairWork CFrameMaker::PairFor(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pMotion, const UINT encoding,
	ID3D11ShaderResourceView* pRaw, ID3D11ShaderResourceView* pBackward, const uint64_t motionName)
{
	ID3D11ShaderResourceView* motion = pMotion;
	bool bMeasured = false;
	if (motion && pRaw && m_source == Source::Merged && m_Aegis.Init(m_pDevice) && m_Aegis.Ensure(m_pDevice, Width(), Height())) {
		// The stage's two fields made one, once a pair: every picture made of it stands on that.
		if (m_mergedPair != m_pair) {
			m_Aegis.RunMerged(pContext, Last(), Before(), pMotion, pRaw, pBackward, encoding, kWhiteNits,
				m_bEdgeAegisHalf && Width() > 2560);
			m_mergedPair = m_pair;
			bMeasured = true;
		}
		m_motion = Motion::StageMerged;
		motion = m_Aegis.MotionView();
	} else if (motion) {
		m_motion = Motion::Stage;
	} else {
		if (m_measuredPair != m_pair) {
			MeasurePair(pContext, encoding);
			bMeasured = true;
		}
		m_motion = m_pairMotion;
		motion = m_motion == Motion::OpticalFlow ? (m_bPairAegis ? m_Aegis.MotionView() : m_PairFlow.VectorsView(0))
			: m_motion == Motion::EchoStorm ? (m_bPairAegis ? m_Aegis.MotionView() : m_EchoFlow.MotionView()) : nullptr;
	}
	m_shownMotion = m_motion;
	// What EchoFG may keep of the pair from one picture to the next: the same pair, nothing
	// measured or made here since (two motions here write the same view), the same motion, the
	// caller's vectors named the same. Vectors given without a name are analysed every picture.
	const uint64_t given = m_motion == Motion::Stage ? motionName : 0;
	if (bMeasured || m_synthPair != m_pair || m_synthMotion != m_motion || m_synthGiven != given) {
		m_synthName++;
		m_synthPair = m_pair;
		m_synthMotion = m_motion;
		m_synthGiven = given;
	}
	const bool bOfStage = m_motion == Motion::Stage || m_motion == Motion::StageMerged;
	return { motion, (m_motion == Motion::Stage && !motionName) ? 0 : m_synthName, bMeasured,
		bOfStage ? pBackward : m_motion == Motion::OpticalFlow && m_bPairBack ? m_PairFlow.VectorsView(2) : nullptr };
}

// What a made picture costs the GPU now: the last nine times one was made, timed on the GPU,
// each brought to the GPU's pace of the moment, and their median; until one has been made,
// guessed from the size, from what was measured in MPC-HC on an RTX 4060 (about 3 ms a million
// pixels) with room to spare. The pace is the probe's: work every picture has, timed while made
// pictures may be wanted. A card playing a film is left by its driver at a fraction of its
// clock -- 450 to 570 MHz of 2865 on the RTX 4060, under a 4K film drawn by the shaders -- and
// raises it now and then, so the same work took 8 to 52 ms from one moment to the next: timed
// once at one clock and trusted at another, EchoFG was started where it could not be ready,
// came out late, and held up the picture after it on the GPU. The median and not the longest:
// a guess held at the longest made none at all, never to learn again.
//
// VFG's is neither: the GPU shares its time between CUDA and Direct3D, and what CUDA's events
// give is the picture's time and that of whatever of ours was drawn meanwhile. Under FSRCNNX and
// RTX Video HDR at 4K its medium model, 11.7 ms on its own, was timed at 12 to 16, its high one,
// 45, at 78. Nothing makes it shorter than it is: a low one of the last nine. The probe is
// stretched the same way and says nothing here; a GPU that makes two pictures an interval with
// VFG is not left at a fraction of its clock.
double CFrameMaker::MadeMs() const
{
	return MadeMsOf(MakesVfg());
}

double CFrameMaker::EchoMs() const
{
	return MadeMsOf(false);
}

double CFrameMaker::MadeMsOf(const bool bVfg) const
{
	if ((bVfg ? m_vfgTimes : m_echoTimes).count <= 0) {
		return bVfg && m_vfgWarmMs > 0 ? m_vfgWarmMs : 2.0 + 4.0 * m_rect.Width() * m_rect.Height() / 1e6;
	}
	return Median(Part::All, bVfg);
}

// The parts are for the statistics alone: what decides is the whole, MadeMs. Their medians are
// not exactly the whole's, which is a median of sums.
double CFrameMaker::PairMotionMs() const
{
	if (m_shownMotion != Motion::OpticalFlow && m_shownMotion != Motion::EchoStorm && m_shownMotion != Motion::StageMerged) {
		return -1.0;   // EchoFG's alone measures motion here
	}
	return m_pairTimes.count ? Median(Part::Motion, m_pairTimes, false) : Median(Part::Motion, false);
}

double CFrameMaker::SynthMs() const
{
	return Median(Part::Synthesis, MakesVfg());
}

double CFrameMaker::Median(const Part part, const MadeTimes& times, const bool bVfg) const
{
	const double probe = bVfg ? 0.0 : ProbeMs();
	float now[MadeTimes::kMost];
	int n = 0;
	for (int i = 0; i < times.count; i++) {
		const float motion = times.motion[i];
		if (part == Part::Motion && motion < 0.0f) {
			continue;
		}
		const float ms = part == Part::All ? times.ms[i]
			: part == Part::Motion ? motion
			: std::max(times.ms[i] - std::max(motion, 0.0f), 0.0f);
		now[n++] = probe > 0.0 && times.probe[i] > 0.0f
			? (float)std::clamp(ms * probe / times.probe[i], part == Part::All ? 0.5 : 0.0, 150.0)
			: ms;
	}
	if (n == 0) {
		return -1.0;
	}
	std::sort(now, now + n);
	return now[bVfg ? n / 4 : n / 2];
}

void CFrameMaker::MadeTimes::Add(const double time, const double probeMs, const int most, const double motionMs)
{
	ms[next] = (float)std::clamp(time, 0.5, 100.0);
	motion[next] = motionMs < 0.0 ? -1.0f : (float)std::clamp(motionMs, 0.0, 100.0);
	probe[next] = (float)probeMs;
	next = (next + 1) % most;
	count = std::min(count + 1, most);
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
	if (m_pRife) {
		m_pRife->ReadTimes();
	}
	// The made picture's first, with the probe as it stood: then the probe's.
	double made = -1;
	if (MakesVfg() && m_vfgTimes.count == 0 && m_vfgWarmMs > 0) {
		m_vfgTimes.Add(m_vfgWarmMs, 0.0, MadeTimes::kMost);
	}
	if (m_bVfgTimed) {
		const double ms = m_Vfg.ReadMs();
		if (ms >= 0) {
			m_bVfgTimed = false;
			m_vfgTimes.Add(ms, 0.0, MadeTimes::kMost);
			m_vfgTimedOnPictures++;
			m_bLastReadVfg = true;
			made = ms;
		}
	}
	if (m_bTimingPending) {
		double ms = 0, motionMs = -1;
		const HRESULT hr = ReadTiming(pContext, m_pTiming, ms, m_pTimingPair, &motionMs);
		if (hr != S_FALSE) {
			m_bTimingPending = false;
		}
		if (hr == S_OK) {
			m_lastMadeMs = ms;
			if (m_madeCold > 0) {
				m_madeCold--;
			} else {
				m_echoTimes.Add(ms, ProbeMs(), kEchoTimes, m_bTimedPair ? motionMs : -1.0);
				m_bLastReadVfg = false;
				made = ms;
			}
		}
	}
	if (m_bPairTimingPending) {
		double ms = 0, motionMs = -1;
		const HRESULT hr = ReadTiming(pContext, m_pPairTiming, ms, m_pPairTimingMid, &motionMs);
		if (hr != S_FALSE) {
			m_bPairTimingPending = false;
		}
		if (hr == S_OK) {
			m_lastPairMs = ms;
			if (m_pairCold > 0) {
				m_pairCold--;
			} else {
				m_pairTimes.Add(ms, ProbeMs(), kEchoTimes, m_bPairTimedMotion ? motionMs : -1.0);
			}
		}
	}
	if (m_bProbePending) {
		double ms = 0;
		const HRESULT hr = ReadTiming(pContext, m_pProbe, ms);
		if (hr != S_FALSE) {
			m_bProbePending = false;
		}
		if (hr != S_FALSE && m_bProbeCold) {
			m_bProbeCold = false;
		} else if (hr == S_OK && ms > 0) {
			m_probeMs[m_probeNext] = (float)ms;
			m_probeNext = (m_probeNext + 1) % (int)std::size(m_probeMs);
			m_probeCount = std::min(m_probeCount + 1, (int)std::size(m_probeMs));
		}
	}
	return made;
}
