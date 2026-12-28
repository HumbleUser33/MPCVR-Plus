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

// CDX11VideoProcessor: the scheduled presentation, render ahead and the pacing trace.
// All of it is this fork's, and kept out of DX11VideoProcessor.cpp so that a merge of
// upstream's file meets as little of ours as possible (MERGING-UPSTREAM.md).

#include "stdafx.h"
#include "Helper.h"
#include "Times.h"
#include "resource.h"
#include "VideoRenderer.h"
#include "DX11VideoProcessor.h"
#include "DX11VideoProcessorShared.h"
#include "FrameGen/ScreenRate.h"
#include "Shaders.h"

// Present returns when the picture has been queued, not when it is shown. With a
// refresh for every frame -- a 24 fps film on a 24 Hz screen -- a picture that once
// arrived late sits behind the one before it, and so does every picture after: the
// queue never empties by itself, and the film runs a refresh behind until something
// flushes it. Nothing the renderer times can see that, so DXGI is asked.
void CDX11VideoProcessor::MeasurePresentQueue()
{
	m_tickOnScreen = 0;
	UINT last = 0;
	DXGI_FRAME_STATISTICS stats = {};
	if (!m_pDXGISwapChain1 || FAILED(m_pDXGISwapChain1->GetLastPresentCount(&last))
			|| FAILED(m_pDXGISwapChain1->GetFrameStatistics(&stats)) || !stats.SyncQPCTime.QuadPart) {
		return;   // disjoint, or a presentation model that keeps no count
	}
	// PresentCount is the last picture that reached the screen and PresentRefreshCount
	// the refresh it reached it on; everything presented since is still waiting, this
	// one included. SyncQPCTime is another thing again -- when refresh SyncRefreshCount
	// happened, which is simply the latest one DXGI sampled.
	m_uPresentQueue = last - stats.PresentCount;
	if (m_dRefreshPeriodMs > 0) {
		const double periodTicks = m_dRefreshPeriodMs * GetPreciseTicksPerSecond() / 1000.0;
		const double sinceSync = (double)GetPreciseTick() - (double)stats.SyncQPCTime.QuadPart;
		// A picture takes its place in the queue, one refresh each, and cannot be
		// shown on a refresh that has already gone by.
		const int64_t byQueue = (int64_t)stats.PresentRefreshCount + m_uPresentQueue;
		const int64_t byClock = (int64_t)stats.SyncRefreshCount + (int64_t)std::floor(std::max(sinceSync, 0.0) / periodTicks) + 1;
		const int64_t refresh = std::max(byQueue, byClock);
		m_tickOnScreen = (uint64_t)((double)stats.SyncQPCTime.QuadPart
			+ (double)(refresh - (int64_t)stats.SyncRefreshCount) * periodTicks);
	}
}

// DXGI's account of the swap chain, handed to the schedule: where the refreshes are,
// and which Present has reached the screen.
void CDX11VideoProcessor::ReadPresentSchedule()
{
	UINT last = 0;
	DXGI_FRAME_STATISTICS stats = {};
	if (!m_pDXGISwapChain1 || FAILED(m_pDXGISwapChain1->GetLastPresentCount(&last))) {
		return;
	}
	const HRESULT hr = m_pDXGISwapChain1->GetFrameStatistics(&stats);
	if (hr == DXGI_ERROR_FRAME_STATISTICS_DISJOINT) {
		m_PresentSchedule.Reset(); // the counts start again: a mode change, a new output
	} else if (SUCCEEDED(hr)) {
		const int astray = m_PresentSchedule.Seen(last, stats, m_dRefreshPeriodMs, (long long)GetPreciseTick());
		if (astray && m_PacingTrace.Enabled()) {
			m_PacingTrace.Note(std::format(L"DXGI's refresh count {} {} refresh(es) against its own times: gone by the times",
				astray < 0 ? L"lost" : L"gained", std::abs(astray)));
		}
		// Times off the refreshes come in the hundreds in a window: the first is noted, then
		// one in a hundred.
		const unsigned offGrid = m_PresentSchedule.TimesOffGrid();
		if (offGrid && (m_offGridNoted == 0 || offGrid >= m_offGridNoted + 100) && m_PacingTrace.Enabled()) {
			m_offGridNoted = offGrid;
			m_PacingTrace.Note(std::format(L"DXGI's refresh times off the refreshes' grid {} time(s) so far: gone by the count", offGrid));
		}
	}
}

// A swap chain whose flips the system has begun to hold back, one picture in about a
// second shown a refresh late although it was ready in time, is resized to its own size,
// which ended it every time it was tried (CPresentSchedule::kStuckRun): a few pictures
// lost once, where it would otherwise have cost two hitches a second for as long as the
// film went on. Done before the back buffer is taken, so that nothing holds it. Should it
// come back within a minute, renewing is not what it needs, and it is not tried again on
// this swap chain.
//
// The setting (Frame pacing workarounds, bSwapChainRenew) unticked, or MPCVR_SWAPCHAIN_RENEW=0 in the
// environment, leaves them held back, with a note in the trace each time the swap chain
// would have been renewed: the system's own tools see what holds them back only while it
// lasts.
void CDX11VideoProcessor::RenewSwapChainIfStuck()
{
	static const bool s_bRenew = [] {
		wchar_t value[16] = {};
		const DWORD length = GetEnvironmentVariableW(L"MPCVR_SWAPCHAIN_RENEW", value, (DWORD)std::size(value));
		return !(length == 1 && value[0] == L'0');
	}();
	if (!m_bScheduled || m_bExclusiveScreen || m_bSwapChainRenewGivenUp || !m_pDXGISwapChain1) {
		return;
	}
	if (!m_PresentSchedule.FlipsStuck()) {
		return;
	}
	if (!s_bRenew || !m_bSwapChainRenew) {
		m_PacingTrace.Note(std::format(L"swap chain not renewed ({}): {} pictures ready in time shown late, {:.1f} refreshes apart",
			s_bRenew ? L"the setting is off" : L"MPCVR_SWAPCHAIN_RENEW=0", CPresentSchedule::kStuckRun, m_PresentSchedule.StuckSpacing()));
		return;
	}
	const uint64_t tickNow = GetPreciseTick();
	if (m_tickSwapChainRenewed && (double)(tickNow - m_tickSwapChainRenewed) < 60.0 * GetPreciseTicksPerSecond()) {
		m_bSwapChainRenewGivenUp = true;
		DLog(L"CDX11VideoProcessor::RenewSwapChainIfStuck() : skipped flips again within a minute, renewing given up");
		m_PacingTrace.Note(L"swap chain: flips skipped again within a minute of renewing it, not renewed again");
		UpdateStatsPresent();
		return;
	}
	const UINT w = m_windowRect.Width();
	const UINT h = m_windowRect.Height();
	const HRESULT hr = m_pDXGISwapChain1->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
	m_tickSwapChainRenewed = tickNow;
	m_nSwapChainRenewed++;
	const double spacing = m_PresentSchedule.StuckSpacing();
	DLog(L"CDX11VideoProcessor::RenewSwapChainIfStuck() : {} pictures ready in time shown late, {:.1f} refreshes apart, resized to {}x{}: {}",
		CPresentSchedule::kStuckRun, spacing, w, h, HR2Str(hr));
	m_PacingTrace.Note(std::format(L"swap chain renewed ({}x{}, {:#x}): {} pictures ready in time shown late, {:.1f} refreshes apart",
		w, h, (unsigned)hr, CPresentSchedule::kStuckRun, spacing));
	UpdateStatsPresent();
}

// The sync interval of a picture the schedule chose a refresh for: 0. The schedule presents one
// picture a refresh by itself, so that 1 would add one thing only: a picture whose refresh the
// system missed keeps its place, and the next one waits for it. At a film's own rate that was two
// hitches, the picture held and another left out two seconds later, with every picture between
// them a refresh late; with 0 the next takes the place of the one that missed, and that is all
// there is to see (measured, holding the GPU up on purpose: MPCVR_GPU_STALL). It tears nowhere:
// that takes a flag the swap chain is not made with. Not where the swap chain owns the screen, nor
// for the frame generation's, whose frames wait in turn for theirs. MPCVR_PRESENT_INTERVAL=1 in
// the environment gives it back.
UINT CDX11VideoProcessor::PresentInterval(const CPresentSchedule::Plan& plan) const
{
	static const bool s_bReplace = [] {
		wchar_t value[8] = {};
		return !(GetEnvironmentVariableW(L"MPCVR_PRESENT_INTERVAL", value, (DWORD)std::size(value)) == 1 && value[0] == L'1');
	}();
	return (s_bReplace && plan.bValid && !plan.bFrame && !m_bExclusiveScreen) ? 0u : 1u;
}

// A test's aid, MPCVR_GPU_STALL=<pictures>,<copies>: every so many pictures the GPU is given so
// many copies of the picture before it, which holds it up as a system that misses a refresh does
// -- when it is asked to, and not once in twenty minutes.
void CDX11VideoProcessor::StallForTest()
{
	static const std::pair<unsigned, unsigned> s_stall = [] {
		wchar_t value[32] = {};
		unsigned every = 0, copies = 0;
		if (GetEnvironmentVariableW(L"MPCVR_GPU_STALL", value, (DWORD)std::size(value))) {
			swscanf_s(value, L"%u,%u", &every, &copies);
		}
		return std::make_pair(every, copies);
	}();
	static unsigned s_pictures = 0;
	if (!s_stall.first || ++s_pictures % s_stall.first) {
		return;
	}
	static Tex2D_t s_from, s_to;
	if (SUCCEEDED(s_from.CheckCreate(m_pDevice, DXGI_FORMAT_R16G16B16A16_FLOAT, 3840, 2160, Tex2D_Default))
			&& SUCCEEDED(s_to.CheckCreate(m_pDevice, DXGI_FORMAT_R16G16B16A16_FLOAT, 3840, 2160, Tex2D_Default))) {
		for (unsigned i = 0; i < s_stall.second; i++) {
			m_pDeviceContext->CopyResource(s_to.pTexture, s_from.pTexture);
		}
		m_PacingTrace.Note(L"test: the GPU held up");
	}
}

// Another, MPCVR_FLIP_HOLD=<pictures>: every so many pictures one that is ready is presented once its
// refresh has gone by, which the next then takes the place of or finds on the screen a refresh late
// -- what Windows does to a film at 23.976 Hz after half an hour, one picture in 24.56, and what
// RenewSwapChainIfStuck is there for. No more once the swap chain has been renewed, as there.
void CDX11VideoProcessor::HoldFlipForTest(const CPresentSchedule::Plan& plan)
{
	static const unsigned s_every = [] {
		wchar_t value[16] = {};
		return GetEnvironmentVariableW(L"MPCVR_FLIP_HOLD", value, (DWORD)std::size(value)) ? (unsigned)_wtoi(value) : 0u;
	}();
	static unsigned s_pictures = 0;
	if (!s_every || !plan.bValid || plan.bFrame || m_nSwapChainRenewed || ++s_pictures % s_every) {
		return;
	}
	WaitUntilTick(plan.tickRefresh + (long long)(3.0 * GetPreciseTicksPerSecond() / 1000.0));
	m_PacingTrace.Note(L"test: a flip held back");
}

// The wait between a picture being drawn and the moment chosen to present it. The GPU
// finishes the picture meanwhile, and how long it took from the sample arriving tells
// how early the next ones have to be asked for.
//
// Nothing here waits for the GPU: a picture it has not finished by then is presented
// anyway and reaches the screen when it is done (see HoldUntilPresentTime).
void CDX11VideoProcessor::WaitForScheduledPresent(const CPresentSchedule::Plan& plan, const bool bMeasure)
{
	const double ticksPerMs = GetPreciseTicksPerSecond() / 1000.0;
	const uint64_t tickStart = GetPreciseTick();
	// A picture is never more than a frame early, since the one before it has only
	// just left; a wait much longer than that is a clock that has jumped, and the
	// renderer keeps its locks while it waits.
	const double maxWaitMs = 250.0;

	uint64_t tickDone = 0;
	for (;;) {
		tickDone = m_PictureDone.Done(m_pDeviceContext);
		const uint64_t tickNow = GetPreciseTick();
		const double remainingMs = (double)(plan.tickCall - (long long)tickNow) / ticksPerMs;
		if (remainingMs <= 0 || m_pFilter->m_filterState != State_Running || (double)(tickNow - tickStart) / ticksPerMs >= maxWaitMs) {
			break;
		}
		// Woken as the GPU is done, which is timed, and every 10 ms at most.
		m_PictureDone.Sleep(m_PreciseSleep, std::min(remainingMs, 10.0));
	}

	// Not done at its present time. A frame of the frame generation is put in the back buffer
	// just before it, with the refresh before the screen takes it: not counted.
	if (!tickDone && !plan.bFrame) {
		m_RenderAhead.CountLate();
	}
	m_tickPictureDone = tickDone;
	if (bMeasure) {
		const uint64_t tickEnd = tickDone ? tickDone : GetPreciseTick();
		// Present is called this long before the picture's time, to be on its refresh.
		const double leadMs = (double)(plan.tickDue - plan.tickWanted) / ticksPerMs;
		m_RenderAhead.AddLatency((double)(tickEnd - m_tickSampleStart) / ticksPerMs, leadMs,
			m_pFilter->m_FrameStats.GetAverageFrameDuration() / 10000.0);
	}

	m_rtHeld += (REFERENCE_TIME)((GetPreciseTick() - tickStart) * 10000000.0 / GetPreciseTicksPerSecond());
}

// For the trace: DXGI's account of the swap chain as it stands.
void CDX11VideoProcessor::ReadShownForTrace(CPacingTrace::Shown& shown)
{
	UINT last = 0;
	DXGI_FRAME_STATISTICS stats = {};
	if (m_pDXGISwapChain1 && SUCCEEDED(m_pDXGISwapChain1->GetLastPresentCount(&last))) {
		shown.lastPresent = last;
		if (SUCCEEDED(m_pDXGISwapChain1->GetFrameStatistics(&stats))) {
			shown.presentCount = stats.PresentCount;
			shown.presentRefresh = stats.PresentRefreshCount;
			shown.syncRefresh = stats.SyncRefreshCount;
			shown.syncQpc = stats.SyncQPCTime.QuadPart;
		}
	}
}

// For the trace: what the pictures that follow are presented into, said once and
// again whenever it changes.
void CDX11VideoProcessor::NoteSwapChainForTrace()
{
	DXGI_SWAP_CHAIN_DESC1 desc = {};
	if (!m_pDXGISwapChain1 || FAILED(m_pDXGISwapChain1->GetDesc1(&desc))) {
		return;
	}
	std::wstring note = std::format(
		L"swap chain {}x{} format {} buffers {} effect {} flags {:#x}, refresh {:.4f} ms, wait for vblank {}, adjust present time {}, render ahead {}, exclusive {}, video delay {} ms, dwm kept composing {}",
		desc.Width, desc.Height, (int)desc.Format, desc.BufferCount, (int)desc.SwapEffect, desc.Flags,
		m_dRefreshPeriodMs, m_bVBlankBeforePresent ? 1 : 0, m_bAdjustPresentTime ? 1 : 0, RenderAheadActive() ? 1 : 0,
		m_bExclusiveScreen ? 1 : 0, m_rtVideoDelay / 10000,
		m_DwmKeepAlive.Now() == CDwmKeepAlive::Drawing ? L"yes" : m_DwmKeepAlive.Now() == CDwmKeepAlive::Waiting ? L"no, not in a window" : L"no");
	// The frame generation's target, and the display mode it took the place of (ScreenRate.h).
	if (const ScreenRate::State state = ScreenRate::Now(); state.target > 0) {
		note += std::format(L", frame generation target {}{}", state.target, state.bNone ? L", no such mode on this screen" : L"");
		if (state.askedHz > 0) {
			note += std::format(L", the player's {} Hz given as it", state.askedHz);
		}
	}
	if (note != m_strTraceNote) {
		m_strTraceNote = note;
		m_PacingTrace.Note(note);
	}
}

// For the trace: what the two DLSS sessions say of themselves, said once and again
// whenever it changes. A session that has latched itself off is a line here, where
// otherwise it is a picture that quietly stopped being processed.
void CDX11VideoProcessor::NoteDlssForTrace()
{
	std::wstring note = L"dlss:";
	if (m_bDlssNR) {
		note += std::format(L" NR {} ({})", m_bDlssNRActive ? L"on" : L"off", GetDlssStatus());
		if (m_bDlssNRActive && m_DlssCompose.IsCreated()) {
			note += std::format(L" at {}{}% {}x{}", m_iDlssNRWorkingScale == DLSSNR_SCALE_AUTO ? L"Auto " : L"", NRWorkingScale(), m_DlssCompose.WorkWidth(), m_DlssCompose.WorkHeight());
		}
	}
	if (m_bDlssSR) {
		note += std::format(L" SR {} ({})", m_bDlssSRActive ? L"on" : L"off", GetDlssSRStatus());
	} else if (m_bDlaaAfterScaling) {
		// DLSS SR's session, run as the Picture cleaner: its pictures count as SR's in the trace.
		note += std::format(L" DLAA cleaner {} scaling {} ({})", m_iDlaaPlace == DLAA_PLACE_Before ? L"before" : L"after",
			m_bDlaaAfterActive ? L"on" : L"off", GetDlssSRStatus());
	}
	if (!m_bDlssNR && !m_bDlssSR && !m_bDlaaAfterScaling) {
		note += L" none asked for";
	}
	if (note != m_strTraceDlss) {
		m_strTraceDlss = note;
		m_PacingTrace.Note(note);
	}
}

int CDX11VideoProcessor::GetRenderAhead()
{
	// A cadence slip that may end on a made picture wants the sample a refresh and the
	// made picture earlier (CadenceUpdateAhead); never more than render ahead's own bound.
	return RenderAheadActive()
		? std::min(m_RenderAhead.GetAhead() + m_cadenceAhead.load(std::memory_order_relaxed), (int)(CRenderAhead::kMaxAheadMs * 10000.0))
		: 0;
}

// Render ahead, first half: a marker after the picture's last command, which tells
// when the GPU is done with it -- DLSS SR included, which runs after the render
// thread has moved on.
void CDX11VideoProcessor::MarkPictureSubmitted()
{
	m_PictureDone.Mark(m_pDevice, m_pDeviceContext);
}

// Render ahead, second half: hold the picture until the moment SyncFrameToStreamTime
// presents at, half a refresh before its time on the reference clock, and learn how
// long the picture took.
//
// Nothing here waits for the GPU. It finishes DLSS SR while the renderer holds the
// picture, and a picture it has not finished at its present time is presented anyway:
// the screen shows it once it is done, as it would have without render ahead. Waiting
// for the GPU instead took that time from the next sample, which measured 25 skipped
// frames in 20 s of 29.97 fps film whose DLSS chain took 30 ms.
void CDX11VideoProcessor::HoldUntilPresentTime(const REFERENCE_TIME frameStartTime, const bool bMeasure)
{
	const REFERENCE_TIME rtTarget = frameStartTime - (REFERENCE_TIME)m_uHalfRefreshPeriodMs * 10000;
	const uint64_t tickStart = GetPreciseTick();
	const double ticksPerMs = GetPreciseTicksPerSecond() / 1000.0;
	// Never longer than a hundred milliseconds, two frames of 24 fps and a little: past
	// that the clock has jumped, and the renderer keeps its locks while it waits.
	const double maxHoldMs = 102.0;

	uint64_t tickDone = 0;
	for (;;) {
		tickDone = m_PictureDone.Done(m_pDeviceContext);
		if (m_pFilter->m_filterState != State_Running || FAILED(m_pFilter->StreamTime(m_streamTime))) {
			break;
		}
		const REFERENCE_TIME rtRemaining = rtTarget - m_streamTime;
		if (rtRemaining <= 0 || (GetPreciseTick() - tickStart) / ticksPerMs >= maxHoldMs) {
			break;
		}
		// Woken as the GPU is done, and in steps of at most 10 ms, reading the clock
		// again after each: the reference clock need not run at the pace of the
		// performance counter.
		m_PictureDone.Sleep(m_PreciseSleep, std::min(rtRemaining / 10000.0, 10.0));
	}

	if (!tickDone) {
		m_RenderAhead.CountLate(); // not done at its present time
	}
	m_tickPictureDone = tickDone;
	if (bMeasure) {
		// Exact when the GPU was done in time. Otherwise the picture took at least
		// until now, and the start moves earlier until pictures are done in time.
		const uint64_t tickEnd = tickDone ? tickDone : GetPreciseTick();
		const REFERENCE_TIME rtFrameDur = m_pFilter->m_FrameStats.GetAverageFrameDuration();
		m_RenderAhead.AddLatency((tickEnd - m_tickSampleStart) / ticksPerMs, (double)m_uHalfRefreshPeriodMs, rtFrameDur / 10000.0);
	}

	m_rtHeld += (REFERENCE_TIME)((GetPreciseTick() - tickStart) * 10000000.0 / GetPreciseTicksPerSecond());
}

// The trace of this picture, when one is asked for (CPacingTrace), and what the
// GPU has finished measuring of those before it.
// True when it is traced.
bool CDX11VideoProcessor::TraceBegin(CPacingTrace::Picture& traced, const int field, const REFERENCE_TIME frameStartTime, const uint64_t tickDrawn)
{
	if (m_PacingTrace.Enabled()) {
		m_SRCutReadback.Collect(m_pDeviceContext, [this](long long rtStart, const float* state) {
			m_PacingTrace.SetCut(rtStart, state);
		});
		m_DlssStageTimes.Take([this](const CGpuStageTimes::Measured& measured) {
			m_PacingTrace.SetGpu(measured.tag, measured.vpMs, measured.allMs);
		});
		m_HdrTraceReadback.Collect(m_pDeviceContext, [this](long long rtStart, const float* state) {
			m_PacingTrace.SetHdr(rtStart, state);
		});
	}
	const bool bTrace = m_PacingTrace.Enabled() && field && frameStartTime != INVALID_TIME;
	if (bTrace) {
		NoteSwapChainForTrace();
		NoteDlssForTrace();
		traced.rtStart = frameStartTime;
		traced.tickSample = (long long)m_tickSampleStart;
		traced.tickDrawn = (long long)tickDrawn;
		traced.renderAhead = GetRenderAhead();
		traced.flags = (field == 2 ? CPacingTrace::SecondField : 0)
			| (m_D3D11VP.IsReady() ? CPacingTrace::HardwareVP : 0)
			| (m_bVPUseRTXVideoHDR ? CPacingTrace::RtxVideoHDR : 0)
			| (m_currentSwapChainColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ? CPacingTrace::HdrOutput : 0)
			| (m_pFilter->m_bIsD3DFullscreen ? CPacingTrace::Exclusive : 0)
			| m_tracePasses;
		traced.nrWaitUs   = (int)(m_traceNRTiming.inputWaitMs * 1000.0);
		traced.nrRecordUs = (int)(m_traceNRTiming.recordMs * 1000.0);
		traced.nrGpuUs    = (int)(std::max(m_traceNRTiming.gpuMs, 0.0) * 1000.0);
	}
	return bTrace;
}

// The refresh this picture is for, and the moment to call Present to get it
// (CPresentSchedule). It is what "render ahead" has become: every picture asked for
// early and presented for a refresh chosen in advance, whatever drew it.
// nFrames, where the frame generation has pictures to make up to this one; plan is then its last frame's.
void CDX11VideoProcessor::PlanPicture(CPresentSchedule::Plan& plan, int& nFrames, long long& tickPictureDue, const int field,
	const REFERENCE_TIME frameDueTime, const uint64_t tickStart)
{
	ReadPresentSchedule();
	CRefTime rtNow;
	if (SUCCEEDED(m_pFilter->StreamTime(rtNow))) {
		const long long tickNow = (long long)GetPreciseTick();
		const long long tickDue = tickNow
			+ (long long)((double)(frameDueTime - rtNow) * GetPreciseTicksPerSecond() / 10000000.0);
		const double frameMs = m_pFilter->m_FrameStats.GetAverageFrameDuration() / 10000.0 / (m_bDoubleFrames ? 2 : 1);
		// What a picture costs before it can be presented: this one's drawing, or the
		// longest the GPU has lately taken to be done with one, which the render
		// thread does not wait for.
		const double drawMs = std::max((double)(tickNow - (long long)tickStart) * 1000.0 / GetPreciseTicksPerSecond(),
			m_RenderAhead.MaxLatencyMs());
		// What a made picture would take now, with the margin CadencePresentMade allows it.
		m_PresentSchedule.SetMadeMs(CadenceSlips() == CADENCE_SLIPS_OnCutOrMade && m_FrameMaker.Ready() ? m_FrameMaker.MadeMs() + 1.0 : 0.0);
		// The frame generation's frames once the film has settled; Choose's plan until then,
		// and wherever it has nothing to make, which the screen's rate says.
		m_PresentSchedule.SetFrameGeneration(FgEvery(), FrameGenTimes(m_iFrameGenTarget));
		m_PresentSchedule.SetFrameQueueMost((int)m_flipBuffers - 3);   // one shown, one drawn into, one waiting anyhow
		m_PresentSchedule.SetCadenceSlips(CadenceSlips());
		nFrames = field ? m_PresentSchedule.ChooseFrames(tickNow, tickDue, frameMs, m_fgFrames, kMaxFrames) : 0;
		tickPictureDue = tickDue;
		plan = nFrames > 0 ? m_fgFrames[nFrames - 1] : m_PresentSchedule.Choose(tickNow, tickDue, frameMs, drawMs);
		// One picture waits at a time; two where the second may take the first's place.
		SetFrameLatency(nFrames > 0 ? 1 + m_PresentSchedule.FrameQueue() : 2 - PresentInterval(plan));
		CadenceUpdateAhead();
		// A second field belongs to its sample, and the sample is all that can be left out.
		if (plan.bSkipNext && !m_bDoubleFrames) {
			m_bSkipNextSample = true;
		}
	}
}

// The back buffer presented, for the refresh the plan is about if there is one, which the schedule is
// told of. bDone: the GPU was seen to be done with the picture before this call. tickReturn: when
// Present gave the hand back.
HRESULT CDX11VideoProcessor::PresentFor(const CPresentSchedule::Plan& plan, const UINT interval, const bool bDone, uint64_t& tickReturn)
{
	m_tickPresentCall = GetPreciseTick();
	g_bPresent = true;
	const HRESULT hr = m_pDXGISwapChain1->Present(interval, 0);
	g_bPresent = false;
	tickReturn = GetPreciseTick();
	DLogIf(FAILED(hr), L"CDX11VideoProcessor::PresentFor() : Present() failed with error {}", HR2Str(hr));
	UINT presentId = 0;
	if (plan.bValid && SUCCEEDED(hr) && SUCCEEDED(m_pDXGISwapChain1->GetLastPresentCount(&presentId))) {
		m_PresentSchedule.Presented(presentId, plan, (long long)m_tickPresentCall,
			(double)(tickReturn - m_tickPresentCall) * 1000.0 / GetPreciseTicksPerSecond(), bDone, interval == 0);
	} else if (!plan.bValid) {
		m_PresentSchedule.UnjudgePending(); // paused, or drawn again: for no refresh of its own
	}
	return hr;
}

// The end of a presented picture's line in the trace: when Present was called and gave the hand
// back, the reference clock then (bClock: not for a picture made for a slip, whose time is another
// one's), and how the last one shown went on the screen.
void CDX11VideoProcessor::TracePresented(CPacingTrace::Picture& traced, const uint64_t tickReturn, const bool bClock)
{
	traced.tickPresentCall = (long long)m_tickPresentCall;
	traced.tickPresentReturn = (long long)tickReturn;
	CRefTime rtClock;
	if (bClock && SUCCEEDED(m_pFilter->StreamTime(rtClock))) {
		traced.rtClockAtReturn = rtClock;
	}
	ReadShownForTrace(traced.after);
	if (CComQIPtr<IDXGISwapChainMedia> pMedia = m_pDXGISwapChain1.p) {
		DXGI_FRAME_STATISTICS_MEDIA media = {};
		if (SUCCEEDED(pMedia->GetFrameStatisticsMedia(&media))) {
			traced.flags |= media.CompositionMode == DXGI_FRAME_PRESENTATION_MODE_COMPOSED ? CPacingTrace::Composed
				: media.CompositionMode == DXGI_FRAME_PRESENTATION_MODE_OVERLAY ? CPacingTrace::Overlay
				: media.CompositionMode == DXGI_FRAME_PRESENTATION_MODE_NONE ? CPacingTrace::DirectFlip : 0;
		}
	}
	m_PacingTrace.Add(traced);
}
