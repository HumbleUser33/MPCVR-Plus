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
#include <cmath>
#include <cstdio>
#include <iterator>
#include <mutex>
#include "DlssTiming.h"

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002 // Windows 10 1803; the SDK hides it below that target
#endif

// CNRWorkingSize

namespace {

// What the process keeps from one film to the next, and from one renderer to another.
struct NRKnown {
	std::mutex lock;
	double msPerMPixel = 0, othersMs = 0;
	UINT w = 0, h = 0;
	double frameMs = 0;
	int percent = 0;
};
NRKnown s_nrKnown;

// Negative where there is none.
double MedianOf(std::vector<double> values)
{
	if (values.empty()) {
		return -1.0;
	}
	std::sort(values.begin(), values.end());
	return values[(values.size() - 1) / 2];
}

// Two frames' lasting the same: 23.976 and 24 fps are.
bool SameFrame(const double a, const double b)
{
	return std::abs(a - b) <= 0.02 * std::max(a, b);
}

double MPixels(const UINT w, const UINT h, const int percent)
{
	return (double)w * h * percent * percent / 1e10;
}

} // namespace

int CNRWorkingSize::Fit(const double msPerMPixel, const double othersMs, const double frameMs, const UINT w, const UINT h)
{
	const double room = kShare * frameMs - othersMs, whole = msPerMPixel * MPixels(w, h, 100);
	if (whole <= 0) {
		return kMax;
	}
	const int percent = (int)std::floor(100.0 * std::sqrt(std::max(room, 0.0) / whole) / kStep + 1e-6) * kStep;
	return std::clamp(percent, kMin, kMax);
}

void CNRWorkingSize::Forget()
{
	const std::lock_guard hold(s_nrKnown.lock);
	s_nrKnown.msPerMPixel = s_nrKnown.othersMs = s_nrKnown.frameMs = 0;
	s_nrKnown.w = s_nrKnown.h = 0;
	s_nrKnown.percent = 0;
}

void CNRWorkingSize::Begin(const bool bRaise)
{
	m_bSettled = m_frameMs <= 0;
	m_bRaise = bRaise;
	m_changes = 0;
	m_looks = 0;
	m_skip = kSkip;
	Look();
}

void CNRWorkingSize::Look()
{
	m_count = 0;
	m_span.clear();
	m_network.clear();
}

void CNRWorkingSize::Keep() const
{
	const std::lock_guard hold(s_nrKnown.lock);
	s_nrKnown.w = m_w;
	s_nrKnown.h = m_h;
	s_nrKnown.frameMs = m_frameMs;
	s_nrKnown.percent = m_percent;
}

bool CNRWorkingSize::SetFilm(const UINT w, const UINT h, const double frameMs, const bool bPicture)
{
	if (w == m_w && h == m_h && (frameMs > 0) == (m_frameMs > 0)
			&& (SameFrame(frameMs, m_frameMs) || (m_bPicture && frameMs > m_frameMs))) {
		m_bPicture = m_bPicture || (bPicture && SameFrame(frameMs, m_frameMs));
		return false;
	}
	m_w = w;
	m_h = h;
	m_frameMs = frameMs;
	m_bPicture = bPicture;
	const int before = m_percent;
	m_percent = kMax;
	if (frameMs > 0) {
		const std::lock_guard hold(s_nrKnown.lock);
		if (s_nrKnown.percent && s_nrKnown.w == w && s_nrKnown.h == h && SameFrame(s_nrKnown.frameMs, frameMs)) {
			m_percent = s_nrKnown.percent;
		} else if (s_nrKnown.msPerMPixel > 0) {
			m_percent = Fit(s_nrKnown.msPerMPixel, s_nrKnown.othersMs, frameMs, w, h);
		}
	}
	Begin(true);
	return m_percent != before;
}

void CNRWorkingSize::Again()
{
	m_bPicture = false;   // the fields may have gone for good
	Begin(true);
}

bool CNRWorkingSize::Add(const double spanMs, const double networkMs, const double madeMs, const unsigned lost, const unsigned shortOf)
{
	if (m_bSettled || !m_w || !m_h) {
		return false;
	}
	if (m_skip > 0) {
		m_skip--;
		m_lostBefore = lost;
		m_shortBefore = shortOf;
		return false;
	}
	if (lost < m_lostBefore || shortOf < m_shortBefore) {
		m_lostBefore = lost;   // counted from nought again, after a seek
		m_shortBefore = shortOf;
		Look();
	}
	if (spanMs > 0) {
		m_span.push_back(spanMs);
	}
	if (networkMs > 0) {
		m_network.push_back(networkMs);
	}
	if (++m_count < (m_looks ? kWatch : kFirst)) {
		return false;
	}

	const unsigned gone = lost - m_lostBefore;
	const bool bLoses = gone >= 2 && gone * kLostIn > m_count + gone;
	const bool bShort = (shortOf - m_shortBefore) * kShortIn > (unsigned)m_count;
	const double network = MedianOf(m_network), span = MedianOf(m_span);
	int want = m_percent;
	if (network > 0 && span > 0) {
		const double rate = network / MPixels(m_w, m_h, m_percent);
		const double others = std::max(span - network, 0.0) + kLeadMs + std::max(madeMs, 0.0);
		const int fit = Fit(rate, others, m_frameMs, m_w, m_h);
		if (bLoses || (bShort && fit < m_percent)) {
			want = bLoses ? std::min(fit, m_percent - kStep) : fit;
			const std::lock_guard hold(s_nrKnown.lock);   // at its full clock: what it takes is known
			s_nrKnown.msPerMPixel = rate;
			s_nrKnown.othersMs = others;
		} else if (m_bRaise && fit >= m_percent + kRaise) {
			want = fit;
		}
	} else if (bLoses) {
		want = m_percent - 2 * kStep;   // nothing timed here: by what is lost alone
	}
	want = std::clamp(want, kMin, kMax);
	const bool bChange = want != m_percent && m_changes < kChanges;
	m_bRaise = false;
	m_lostBefore = lost;
	m_shortBefore = shortOf;
	Look();
	if (bChange) {
		m_percent = want;
		m_changes++;
		m_looks = 0;
		m_skip = kSkip;
	} else if (++m_looks > kWatches) {
		m_bSettled = true;
	}
	Keep();
	return bChange;
}

// CGpuSpan

void CGpuSpan::Begin(ID3D11Device* pDevice, ID3D11DeviceContext* pContext)
{
	Set& set = m_sets[m_next];
	if (m_open >= 0 || set.bPending) {
		return;
	}
	if (!set.pLast) {
		D3D11_QUERY_DESC desc = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
		pDevice->CreateQuery(&desc, &set.pDisjoint);
		desc.Query = D3D11_QUERY_TIMESTAMP;
		pDevice->CreateQuery(&desc, &set.pFirst);
		pDevice->CreateQuery(&desc, &set.pLast);
	}
	if (!set.pDisjoint || !set.pFirst || !set.pLast) {
		return;
	}
	pContext->Begin(set.pDisjoint);
	pContext->End(set.pFirst);
	m_open = m_next;
}

void CGpuSpan::End(ID3D11DeviceContext* pContext)
{
	if (m_open < 0) {
		return;
	}
	Set& set = m_sets[m_open];
	pContext->End(set.pLast);
	pContext->End(set.pDisjoint);
	set.bPending = true;
	m_next = (m_open + 1) % kSets;
	m_open = -1;
}

double CGpuSpan::Read(ID3D11DeviceContext* pContext)
{
	double ms = -1.0;
	for (int i = 0; i < kSets; i++) {
		Set& set = m_sets[(m_next + i) % kSets];   // the oldest first
		if (!set.bPending) {
			continue;
		}
		D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint = {};
		UINT64 first = 0, last = 0;
		if (pContext->GetData(set.pDisjoint, &disjoint, sizeof(disjoint), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
				|| pContext->GetData(set.pFirst, &first, sizeof(first), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
				|| pContext->GetData(set.pLast, &last, sizeof(last), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) {
			break;
		}
		set.bPending = false;
		if (!disjoint.Disjoint && disjoint.Frequency && last >= first) {
			ms = (double)(last - first) * 1000.0 / (double)disjoint.Frequency;
		}
	}
	return ms;
}

void CGpuSpan::Release()
{
	for (Set& set : m_sets) {
		set = {};
	}
	m_open = -1;
	m_next = 0;
}

// CRollingMs

void CRollingMs::Add(double ms)
{
	m_values[m_next] = (float)ms;
	m_next = (m_next + 1) % kSize;
	if (m_count < kSize) {
		m_count++;
	}
}

double CRollingMs::Mean() const
{
	if (!m_count) {
		return -1.0;
	}
	double sum = 0;
	for (int i = 0; i < m_count; i++) {
		sum += m_values[i];
	}
	return sum / m_count;
}

double CRollingMs::Max() const
{
	if (!m_count) {
		return -1.0;
	}
	return *std::max_element(m_values, m_values + m_count);
}

// CRenderAhead

void CRenderAhead::Reset()
{
	m_latency.Reset();
	m_aheadMs = 0;
	m_ahead.store(0, std::memory_order_relaxed);
}

void CRenderAhead::AddLatency(double latencyMs, double presentLeadMs, double frameMs)
{
	m_latency.Add(latencyMs);

	// Processing starts kRendererAllowanceMs + ahead before the picture's time and
	// the picture is presented presentLeadMs before it, so it is ready in time when
	// ahead >= latency + margin + presentLead - allowance, for the slowest recent picture.
	//
	// The two parts are not bounded alike. A picture cannot start before the one
	// before it has left, about a frame earlier, so more than a frame of drawing is
	// never to be had. How long before its time it is presented is another matter:
	// that only moves the whole film earlier against the clock, the picture before
	// having left that much earlier too. A queue a refresh deep on a screen at 24 Hz
	// wants Present 70 ms before the picture's time; it is asked for, and given.
	const double drawMs = std::min(m_latency.Max() + kMarginMs, frameMs > 0 ? frameMs : kMaxAheadMs);
	const double needMs = std::clamp(drawMs + presentLeadMs - kRendererAllowanceMs, 0.0, kMaxAheadMs);

	if (needMs >= m_aheadMs) {
		m_aheadMs = needMs;
	} else {
		m_aheadMs = std::max(needMs, m_aheadMs - kFallMsPerPicture);
	}
	m_ahead.store((int)(m_aheadMs * 10000.0), std::memory_order_relaxed);
}

// CPreciseSleep

CPreciseSleep::~CPreciseSleep()
{
	if (m_hTimer) {
		CloseHandle(m_hTimer);
	}
}

// The timer set to go off in so long; false where Windows has none so fine.
bool CPreciseSleep::Set(double ms)
{
	if (!m_bTried) {
		m_bTried = true;
		m_hTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
	}
	LARGE_INTEGER due;
	due.QuadPart = -std::max<LONGLONG>(1, (LONGLONG)(ms * 10000.0)); // relative, in 100 ns
	return m_hTimer && SetWaitableTimer(m_hTimer, &due, 0, nullptr, nullptr, FALSE);
}

void CPreciseSleep::Sleep(double ms)
{
	if (ms <= 0) {
		return;
	}
	if (Set(ms)) {
		WaitForSingleObject(m_hTimer, INFINITE);
	} else {
		::Sleep((DWORD)std::max(1.0, ms + 0.5));
	}
}

void CPreciseSleep::SleepOr(double ms, HANDLE hEvent)
{
	if (ms <= 0) {
		return;
	}
	if (Set(ms)) {
		const HANDLE handles[2] = { hEvent, m_hTimer };
		WaitForMultipleObjects(2, handles, FALSE, INFINITE);
	} else {
		WaitForSingleObject(hEvent, (DWORD)std::max(1.0, ms + 0.5));
	}
}

// CPresentSchedule

static double TicksPerMs()
{
	static const double ticks = []() {
		LARGE_INTEGER frequency = {};
		QueryPerformanceFrequency(&frequency);
		return frequency.QuadPart / 1000.0;
	}();
	return ticks;
}

void CPresentSchedule::Reset()
{
	const int cadenceSlips = m_cadenceSlips;
	const unsigned timesOffGrid = m_timesOffGrid;
	const int fgAsked = m_fgAsked, fgTimes = m_fgTimes;
	const Counts counts = m_counts;
	*this = CPresentSchedule();
	m_counts = counts;
	m_cadenceSlips = cadenceSlips;
	m_timesOffGrid = timesOffGrid;
	SetFrameGeneration(fgAsked, fgTimes);
}

void CPresentSchedule::Flush()
{
	m_bLast = false;
	m_sinceFlush = 0;
	m_dropRun = 0;
	m_bDue = false;
	m_lastGap = 0;
	m_bSlipWaiting = false;
	m_bSlipNext = false;
	m_bFgLocked = false;
	m_fgOffBy = 0;
	m_fgOffNeeded = kFgOff;
	m_bFgOnTime = false;
	m_fgWaits = 0;
	m_fgSeenFrom = m_lastPresentId + 1;
	UnjudgePending();
}

void CPresentSchedule::UnjudgePending()
{
	for (int i = 0; i < m_nPending; i++) {
		m_pending[i].bReplaceable = false;
	}
}

void CPresentSchedule::SetFrameGeneration(const int every, const int times)
{
	const int asked = std::clamp(every, 0, 8);
	const int timesAsked = asked ? std::clamp(times, 0, 8) : 0;
	if (asked != m_fgAsked || timesAsked != m_fgTimes) {
		m_fgAsked = m_fgEvery = asked;
		m_fgTimes = timesAsked;
		m_bFgUneven = timesAsked > 0;   // until ChooseFrames has the film and the screen
		m_fgStep = 0;
		m_bFgLocked = false;   // set again from the picture shown next
	}
}

// After how many pictures a film and a screen that nearly fit are where they were against each
// other: 1, a whole number of refreshes a frame; 2, the 3:2 cadence; 3, 30 fps at 50 Hz; 4, 24 at
// 30; 5, 25 at 60. 0: no such fit, 24 fps at 50 Hz -- every refresh is then of its own instant,
// and some are near enough to a drawn picture all the time.
static int FramePattern(const double refreshesPerFrame)
{
	for (int pictures = 1; pictures <= 5; pictures++) {
		const double n = refreshesPerFrame * pictures;
		const double whole = std::round(n);
		if (whole >= 1 && std::abs(n / whole - 1.0) <= CPresentSchedule::kFgNear) {
			return pictures;
		}
	}
	return 0;
}

double CPresentSchedule::FrameDelayMs() const
{
	return m_bFgLocked ? m_fgDelta / TicksPerMs() : 0.0;
}

int CPresentSchedule::ChooseFrames(const long long tickNow, const long long tickStamp, const double frameMs, Plan* out, const int max,
	const long long tickDrawn)
{
	m_fgHeldInterval = 0;
	// Nothing to do until Choose has settled the film, and nothing for a film with a picture
	// for every refresh it would present on, or more.
	if (!m_fgEvery || !Ready(tickNow) || frameMs <= 0 || !m_bLast || m_sinceFlush < kSettling || max < 1) {
		return 0;
	}
	const double frameTicks = frameMs * TicksPerMs();
	const double perFrame = frameTicks / m_period;
	if (m_fgTimes > 0) {
		// The film's pictures so many times over: every refresh where the screen has no more than
		// that, every k-th where it has k times as many, and otherwise the refreshes nearest them.
		// Left for the last only a little further on than it is come back from: the film's rate is
		// measured, and one that wavered about the bound would set the delay again each time.
		const double step = perFrame / m_fgTimes, whole = std::round(step), slack = m_bFgUneven ? 1.0 : 2.0;
		const bool bEvery = step < 1.0 + 0.02 * slack;
		const bool bWhole = !bEvery && whole <= 8 && std::abs(step / whole - 1.0) <= kFgNear * slack;
		const int every = bWhole ? (int)whole : 1;
		if (every != m_fgEvery || (!bEvery && !bWhole) != m_bFgUneven) {
			m_fgEvery = every;
			m_bFgUneven = !bEvery && !bWhole;
			m_bFgLocked = false;
		}
	}
	if (perFrame < (double)m_fgEvery + 0.02) {
		return 0;
	}
	m_fgStep = m_bFgUneven ? frameTicks / m_fgTimes : m_period * m_fgEvery;
	const double slots = perFrame / m_fgEvery;
	const int pattern = FramePattern(slots);
	const double notch = m_period * m_fgEvery / std::max(pattern, 1);
	if (!m_bFgLocked) {
		// The delay the film settled on: the last picture's refresh against its time. Where that is
		// further than the cadence would keep a film (kRelock) -- its pictures came late, the screen
		// having changed mode under it -- what it is too far by is glided back.
		m_fgDelta = m_fgHome = (double)(RefreshTime(m_lastRefresh) - m_lastDue);
		m_fgGlide = 0;
		if (std::abs(m_fgDelta) > kRelock * m_period * m_fgEvery) {
			m_fgGlide = -std::round(m_fgDelta / notch) * notch;
			m_fgHome += m_fgGlide;
		}
		m_fgPhase = m_fgPrev = m_lastRefresh;
		std::fill(std::begin(m_fgRecent), std::end(m_fgRecent), m_lastRefresh);
		m_bFgFirst = true;
		m_bFgLocked = true;
	}
	const long long tickDue = SmoothDue(tickStamp, frameMs);
	double span = (double)(tickDue - m_lastDue);
	if (span < 0.5 * frameTicks || span > 8.5 * frameTicks) {
		span = frameTicks;   // a clock that moved: the step as the film has it
	}
	m_bSlipCadence = false;
	m_bFgSlipsOwed = pattern > 0 && std::abs(slots * pattern - std::round(slots * pattern)) >= kSlipsOften;
	if (pattern > 0 && m_fgGlide == 0 && std::abs(m_fgDelta - m_fgHome) > kFgSlip * notch) {
		m_fgGlide = m_fgDelta > m_fgHome ? -notch : notch;
		m_counts.fgSlips++;
	}
	if (m_fgGlide != 0) {
		// A hiccup, interpolated: the pictures made on the way take the refresh more or less.
		const double step = std::clamp(m_fgGlide, -kFgGlide * frameTicks, kFgGlide * frameTicks);
		m_fgDelta += step;
		m_fgGlide -= step;
	} else if (pattern > 0) {
		// The delay drawn towards the fit, an eighth of the way a picture: the drawn pictures
		// on refreshes of their own, the two clocks' drift followed.
		const double x = (RefreshIndex((long long)std::llround((double)tickDue + m_fgDelta)) - (double)m_fgPhase)
			* m_period / notch;
		m_fgDelta += (std::round(x) - x) * notch / 8.0;
	}
	const double callPhase = std::min(kCallPhase * m_period, kCallPhaseMaxMs * TicksPerMs());
	const double guard = std::min(kGuardPhase * m_period, kGuardMaxMs * TicksPerMs());
	// None before the GPU is done with the picture that ends the interval, which the first of them waits for.
	// Planned by the clock alone, those whose refresh went by meanwhile were presented all the same, late,
	// each holding the next up: a film once behind had its queue of frames full, a refresh shown a refresh
	// late for each, and no way back, on a GPU that had the time for all of them (an RTX 4060 held to 600 MHz:
	// 44 frames a second with one in two short, and 60 with none in another run of the same).
	const long long first = (long long)std::ceil(RefreshIndex(std::max(tickNow, tickDrawn) + (long long)guard)) + m_depth;
	// A refresh this near a drawn picture's time shows it as it was drawn. A share of a refresh
	// too: at 240 Hz 0.05 of a frame is half a refresh, and the same picture twice.
	const double asDrawn = std::min(0.05 * span, 0.12 * m_period * m_fgEvery);
	const int queue = FrameQueue();
	// Off their refreshes for long enough: so many left out, or the first held that much longer.
	int leaveOut = 0, hold = 0;
	if (m_fgOffBy != 0 && (m_bFgOffNow || (int)(m_fgOffLast - m_fgOffFirst) >= m_fgOffNeeded)) {
		leaveOut = std::clamp(m_fgOffBy, 0, 3);
		hold = queue > 0 ? std::clamp(-m_fgOffBy, 0, 3) : 0;
		m_fgOffBy = 0;
		m_fgOffNeeded = m_bFgOffNow ? m_fgOffNeeded : std::min(2 * m_fgOffNeeded, kFgOffMost);
		m_bFgOnTime = false;
		m_fgWaits = 0;
		if (m_bFgDepthLowered) {
			m_depth++;
			m_bFgDepthLowered = false;
		}
		m_fgSeenFrom = m_lastPresentId + 2;   // the one held from the interval before goes first
	}
	m_bFgOffNow = false;
	int skipped = 0;   // of those left out, not yet in an interval
	// And the frames left out for want of time give the late ones back as many refreshes: counted in the
	// interval of the next, as where none is late, they kept them as late as they were.
	const int behind = std::clamp(m_fgOffBy, 0, 3);
	int caught = 0;
	// When a frame for refresh r is presented, and how long after the one before it. DXGI counts
	// four refreshes at most. As many refreshes ahead of its own as frames wait, and one; where they
	// are not on every refresh, once the frame that many before it, and one, is on the screen, the
	// one before it being held until its own.
	const bool bApart = m_fgTimes > 0 && (m_bFgUneven || m_fgEvery > 1);
	int* pHeld = &m_fgHeldInterval;
	const auto call = [&](Plan& p, const long long r) {
		const long long gap = std::max(1LL, r - m_fgPrev - skipped) + hold;
		// The first of them follows a picture that was not told to wait for it.
		const int early = gap <= 4 && !(bApart && m_bFgFirst) ? queue : 0;
		if (bApart) {
			*pHeld = queue > 0 ? (int)std::min(gap, 4LL) : 1;
			p.interval = 1;
			pHeld = &p.interval;
			m_bFgFirst = false;
		} else {
			p.interval = early > 0 ? (int)gap : 1;
		}
		p.tickWanted = RefreshTime((bApart && early > 0 ? m_fgRecent[early] : r - early - 1) - m_depth) + (long long)callPhase;
		p.tickCall = std::max(tickNow, p.tickWanted);
		m_fgPrev = r;
		std::copy_backward(std::begin(m_fgRecent), std::end(m_fgRecent) - 1, std::end(m_fgRecent));
		m_fgRecent[0] = r;
		skipped = hold = 0;
	};
	int n = 0;
	long long last = m_lastRefresh;
	const unsigned lateBefore = m_counts.fgLate;
	// Refresh r given the frame of t, the film's moment on it tau.
	const auto give = [&](const long long r, const double tau, const double t) {
		last = r;
		if (r < first) {
			// Its refresh can no longer be had: what it would have shown is left out.
			if (m_sinceFlush >= kSettling) {
				m_counts.fgLate++;
			}
			if (caught < behind && !bApart) {
				caught++;
				skipped++;
			}
			return;
		}
		if (leaveOut > 0) {
			leaveOut--;
			skipped++;
			// Refreshes apart, the one before is held one less instead, and none is left out.
			if (!bApart || r - m_fgPrev - skipped < 1) {
				m_counts.fgLate++;
				return;
			}
		}
		Plan& p = out[n++];
		p = Plan();
		p.bValid = true;
		p.bFrame = true;
		p.bBetween = t < 1.0;
		p.t = (float)t;
		p.refresh = r;
		p.tickRefresh = RefreshTime(r);
		call(p, r);
		p.tickDue = t >= 1.0 ? tickDue : (long long)std::llround(tau);
		p.tickStamp = t >= 1.0 ? tickStamp : p.tickDue;
	};
	if (m_bFgUneven) {
		// So many even steps to this picture, itself the last of them, more where samples were left
		// out. Where the film and the screen fit, a step can fall half way between two refreshes for
		// as long as the film plays -- every other picture of a 3:2 cadence, on 60 and on 180 Hz --
		// and the clocks' noise would send it now to one and now to the other: it leans the way the
		// film is drawn along the fit already, a quarter of the way to the next place a step can have.
		int steps = m_fgTimes * std::max(1, (int)std::lround(span / frameTicks));
		steps = steps > max ? m_fgTimes : steps;
		const double from = (double)tickDue - span;
		const double fit = slots * pattern;
		const double lean = pattern == 0 ? 0.0 : (m_bFgSlipsOwed && fit < std::round(fit) ? -0.25 : 0.25) / (pattern * m_fgTimes);
		for (int k = 1; k <= steps && n < max; k++) {
			const double x = RefreshIndex((long long)std::llround(from + span * k / steps + m_fgDelta));
			const long long r = std::max(last + 1, (long long)std::floor(x + 0.5 + lean));
			const double tau = (double)RefreshTime(r) - m_fgDelta;
			give(r, tau, k == steps ? 1.0 : std::clamp((tau - from) / span, 0.02, 0.98));
		}
	} else {
		for (long long r = m_lastRefresh + 1; n < max; r++) {
			const double tau = (double)RefreshTime(r) - m_fgDelta;
			if (tau > (double)tickDue + asDrawn) {
				break;
			}
			if (m_fgEvery > 1 && ((r - m_fgPhase) % m_fgEvery + m_fgEvery) % m_fgEvery != 0) {
				continue;
			}
			give(r, tau, tau >= (double)m_lastDue + span - asDrawn ? 1.0
				: tau <= (double)m_lastDue + asDrawn ? 0.0 : (tau - (double)m_lastDue) / span);
		}
	}
	if (caught > 0) {
		m_fgOffBy -= caught;
		m_fgOffRecent[0] = m_fgOffRecent[1] = m_fgOffRecent[2] = m_fgOffBy;
		m_fgSeenFrom = m_lastPresentId + 2;
	}
	// The step goes by the pictures drawn, whatever was shown for them.
	m_lastDue = tickDue;
	m_lastRefresh = last;
	m_lastGap = 0;
	m_dropRun = 0;
	if (n == 0) {
		// Every refresh it had has passed: it is shown on the first it can, as Choose would. Behind by more
		// than its own interval, the picture before having taken a refresh past it, it had none to lose and
		// nothing said so: a frame short, or the film goes on with none made and nobody the wiser.
		if (m_counts.fgLate == lateBefore && m_sinceFlush >= kSettling) {
			m_counts.fgLate++;
		}
		Plan& p = out[n++];
		p = Plan();
		p.bValid = true;
		p.bFrame = true;
		p.t = 1.0f;
		p.refresh = std::max(first, m_lastRefresh + 1);
		p.tickRefresh = RefreshTime(p.refresh);
		call(p, p.refresh);
		p.tickDue = tickDue;
		p.tickStamp = tickStamp;
		m_lastRefresh = p.refresh;
	}
	return n;
}

int CPresentSchedule::FrameQueue() const
{
	if (!m_fgEvery || !m_bClock || m_period <= 0) {
		return 0;
	}
	if (m_fgEvery == 1 && !m_bFgUneven) {
		return (int)std::clamp(std::lround(kFgLeadMs * TicksPerMs() / m_period - kFgLeadRefreshes), 0L, (long)m_fgQueueMost);
	}
	// The film's pictures so many times over: DXGI holds a frame four refreshes at most.
	if (!m_fgTimes || m_fgStep <= 0 || m_fgStep > 4.01 * m_period) {
		return 0;
	}
	const double frames = (kFgLeadLeastMs * TicksPerMs() - (kFgLeadRefreshes - 2.0) * m_period) / m_fgStep - 2.0;
	return std::clamp((int)std::ceil(frames), 0, m_fgQueueMost);
}

double CPresentSchedule::FrameAheadMs(const double refreshMs) const
{
	if (!m_fgTimes || m_fgStep <= 0 || (m_fgEvery == 1 && !m_bFgUneven)) {
		return (m_depth + FrameQueue() + 2) * refreshMs;
	}
	return (FrameQueue() + 1) * m_fgStep / TicksPerMs() + (m_depth + 1) * refreshMs;
}

void CPresentSchedule::FrameSeen(const unsigned id, const int by)
{
	if ((int)(id - m_fgSeenFrom) < 0) {
		return;
	}
	if (by == 0) {
		if (!m_bFgOnTime) {
			m_bFgOnTime = true;
			m_fgOnTimeFirst = id;
		}
		if ((int)(id - m_fgOnTimeFirst) >= kFgOnTime) {
			m_fgOffNeeded = kFgOff;
		}
		m_fgOffBy = 0;
		return;
	}
	m_bFgOnTime = false;
	if (m_fgOffBy == 0 || (m_fgOffBy > 0) != (by > 0)) {
		m_fgOffFirst = id;
		m_fgOffRecent[0] = m_fgOffRecent[1] = m_fgOffRecent[2] = by;
	}
	// The least of the last three: one reading further off is not where the frames are.
	m_fgOffRecent[m_fgOffSeen++ % 3] = by;
	m_fgOffBy = by;
	for (const int recent : m_fgOffRecent) {
		m_fgOffBy = std::abs(recent) < std::abs(m_fgOffBy) ? recent : m_fgOffBy;
	}
	m_fgOffLast = id;
}

void CPresentSchedule::SetCadenceSlips(const int mode)
{
	const int clamped = std::clamp(mode, (int)CadenceSlipsWhereTheyFall, (int)CadenceSlipsOnCutOrMade);
	if (clamped != m_cadenceSlips) {
		m_cadenceSlips = clamped;
		m_bSlipWaiting = false;
		m_bSlipNext = false;
	}
}

long long CPresentSchedule::SmoothDue(long long tickStamp, double frameMs)
{
	const double frameTicks = frameMs * TicksPerMs();
	double due = (double)tickStamp;
	if (m_bDue && frameTicks > 0) {
		// How many frames on from the last picture: one, or more when samples were left out.
		const double frames = std::round((double)(tickStamp - m_dueStamp) / frameTicks);
		if (frames >= 1 && frames <= 8) {
			const double carried = m_dueSmooth + frames * frameTicks;
			const double error = (double)tickStamp - carried;
			if (std::abs(error) < kDueResetMs * TicksPerMs()) {
				due = carried + kDueGain * error;
			}
		}
	}
	m_bDue = true;
	m_dueSmooth = due;
	m_dueStamp = tickStamp;
	return std::llround(due);
}

long long CPresentSchedule::RefreshTime(long long index) const
{
	return m_anchorTick + (long long)std::llround((double)(index - m_anchorIndex) * m_period);
}

double CPresentSchedule::RefreshIndex(long long tick) const
{
	return (double)m_anchorIndex + (double)(tick - m_anchorTick) / m_period;
}

double CPresentSchedule::PeriodMs() const
{
	return m_bClock ? m_period / TicksPerMs() : 0.0;
}

bool CPresentSchedule::Ready(long long tickNow) const
{
	// A refresh time two seconds old is a screen that has not been presented to for as
	// long, and says nothing of where its refreshes are now.
	return m_bClock && m_period > 0 && tickNow - m_anchorTick < (long long)(2000.0 * TicksPerMs());
}

int CPresentSchedule::Seen(unsigned lastPresent, const DXGI_FRAME_STATISTICS& stats, double nominalPeriodMs, long long tickNow)
{
	if (!stats.SyncQPCTime.QuadPart || nominalPeriodMs <= 0) {
		return 0;
	}
	const double nominal = nominalPeriodMs * TicksPerMs();
	const long long tick = stats.SyncQPCTime.QuadPart;
	int astray = 0;

	if (m_bClock && nominalPeriodMs != m_nominalMs) {
		Reset(); // another display mode
	}
	bool bShownSure = true;   // the refresh this reading puts the last Present on can be relied on
	if (m_bClock && stats.SyncRefreshCount != m_lastSync) {
		// The refresh count and its time, each against the grid of refreshes found so far.
		// Either can go astray on its own, and the one that agrees with the grid is gone by:
		//
		// - The count, its time on the grid. In MPC-HC at 60 Hz on an RTX 4060, full screen,
		//   it lost a refresh five times in one second and kept that offset for the minute
		//   and a half that followed, its times exact all along. Taken for another count
		//   altogether, each reset the schedule, its cadence and the queue's depth with it,
		//   and the screen showed a second of 3,3s and 2,2s. A count off the grid by the same
		//   refreshes twice in a row is taken as astray and the times are gone by; once, it
		//   may be a time that happens to fall a whole refresh late.
		// - The time, its count right. In a window composed by the desktop, the same machine
		//   gave a third of its times 1 to 16 ms after the refresh its count named, in runs
		//   of up to forty readings: the moment the desktop composed, not the refresh. Each
		//   taken as the grid moved the refreshes the schedule aims at by as much, pictures
		//   went on the wrong refresh, and the statistics' graph showed it. Such a time is
		//   left out, the count followed and the grid kept; kRegrid in a row off it by the
		//   same amount are the refreshes truly moved, and the grid moves with them.
		//
		// A count that goes back, or a time neither on the grid nor where its count puts it
		// give or take a refresh, is another count altogether: the schedule starts again.
		const long long step = (long long)(int)(stats.SyncRefreshCount - m_lastSync);
		const double periods = (double)(tick - m_anchorTick) / m_period;
		const long long whole = std::llround(periods);
		const double phase = periods - (double)whole;
		const double tol = std::max(kOnGridPhase, kOnGridMinMs * TicksPerMs() / m_period);
		const bool bOnGrid = std::abs(phase) < tol;
		long long advance = -1;   // refreshes the anchor moves on; -1: start again
		bool bTimed = false;      // the anchor takes this reading's time
		if (step < 0) {
			advance = -1;
		} else if (bOnGrid && whole == step) {
			advance = step;
			bTimed = true;
			m_bCountDoubt = false;
			m_offGridRun = 0;
		} else if (bOnGrid) {
			m_offGridRun = 0;
			if (m_bCountDoubt && whole - step == m_countDoubtBy) {
				advance = whole;
				bTimed = true;
				astray = (int)(step - whole);
				m_bCountDoubt = false;
			} else {
				// Once: the anchor stays where it was, the count is not taken yet.
				m_bCountDoubt = true;
				m_countDoubtBy = whole - step;
				advance = 0;
				bShownSure = false;
			}
		} else if (periods - (double)step > -0.5 && periods - (double)step < 1.5) {
			m_bCountDoubt = false;
			m_timesOffGrid++;
			if (m_offGridRun > 0 && std::abs(phase - m_offGridPhase) < tol) {
				m_offGridRun++;
			} else {
				m_offGridRun = 1;
				m_offGridPhase = phase;
			}
			advance = step;
			bTimed = m_offGridRun >= kRegrid;   // the refreshes moved: the grid follows
			if (bTimed) {
				advance = whole;
				m_offGridRun = 0;
			}
		}
		if (advance < 0) {
			Reset();
		} else if (advance == 0 && !bTimed) {
			// The count not taken: read again from the same anchor.
		} else {
			m_anchorIndex += advance;
			m_anchorTick = bTimed ? tick : m_anchorTick + std::llround((double)advance * m_period);
			m_lastSync = stats.SyncRefreshCount;
			if (bTimed && m_offGridRun == 0 && std::abs(phase) >= tol) {
				// A grid moved: the period is measured afresh from here.
				m_baseIndex = m_midIndex = m_anchorIndex;
				m_baseTick = m_midTick = m_anchorTick;
			}
			// The period, over the last four to eight seconds of refreshes: successive
			// times are good to a few microseconds, and the display mode's own figure
			// is off by tens of parts in a million.
			const long long window = (long long)(4000.0 / nominalPeriodMs);
			if (m_anchorIndex - m_midIndex >= window) {
				if (m_midIndex > m_baseIndex) {
					m_baseIndex = m_midIndex;
					m_baseTick = m_midTick;
				}
				m_midIndex = m_anchorIndex;
				m_midTick = m_anchorTick;
			}
			if (m_anchorIndex - m_baseIndex >= window) {
				const double measured = (double)(m_anchorTick - m_baseTick) / (double)(m_anchorIndex - m_baseIndex);
				if (std::abs(measured - nominal) < 0.01 * nominal) {
					m_period = measured;
				}
			}
		}
	}
	if (!m_bClock) {
		m_bClock = true;
		m_nominalMs = nominalPeriodMs;
		m_period = nominal;
		m_anchorIndex = m_baseIndex = m_midIndex = 0;
		m_anchorTick = m_baseTick = m_midTick = tick;
		m_lastSync = stats.SyncRefreshCount;
	}

	// Which Present reached the screen, and on which refresh: not from a count in doubt.
	const long long shownOn = m_anchorIndex + (int)(stats.PresentRefreshCount - stats.SyncRefreshCount);
	// A picture whose refresh has come while DXGI still names the one before it has missed it. By the
	// time it is asked, and not by the refresh it names: nothing new on the screen, it says nothing
	// new, its count of the refreshes included.
	const long long tickAsked = tickNow ? tickNow - (long long)(kSeenAfterMs * TicksPerMs()) : RefreshTime(m_anchorIndex);
	for (int i = 0; i < m_nPending && bShownSure; i++) {
		Pending& p = m_pending[i];
		p.bMissed |= (int)(p.id - stats.PresentCount) > 0 && tickAsked >= RefreshTime(p.refresh);
	}
	for (int i = 0; i < m_nPending && bShownSure; i++) {
		if (m_pending[i].id != stats.PresentCount) {
			continue;
		}
		const Pending shown = m_pending[i];
		// It and everything presented before it are accounted for: the frames among them, which
		// follow one another, as it was.
		if (shown.bFrame && shown.bCounted && shownOn > shown.refresh) {
			for (int k = 0; k < i; k++) {
				m_counts.late += m_pending[k].bFrame && m_pending[k].bCounted ? 1 : 0;
			}
		}
		// A picture the one after it took the place of, and the late one. Never having been named is
		// not enough: DXGI is asked twice a picture, some 34 ms apart at 24 fps, and one held for two
		// refreshes of 60 Hz can come and go in between.
		for (int k = 0; k < i; k++) {
			if (m_pending[k].bReplaceable && m_pending[k].bMissed && m_pending[k].bCounted) {
				m_counts.late++;
				if (m_pending[k].bReady) {
					LateReady(m_pending[k].refresh);
				}
			}
		}
		m_nPending -= i + 1;
		std::copy(m_pending + i + 1, m_pending + i + 1 + m_nPending, m_pending);

		m_bShownKnown = true;
		m_shownOffsetMs = (double)(RefreshTime(shownOn) - shown.tickDue) / TicksPerMs();
		if (shownOn > shown.refresh && shown.bCounted) {
			m_counts.late++;
			if (shown.bReady) {
				LateReady(shownOn);
			}
		}
		if (shown.bFrame) {
			FrameSeen(shown.id, (int)(shownOn - shown.refresh));
		}
		if (shown.bSafe) {
			m_observed[m_nObserved++ % 3] = (int)(shownOn - shown.firstAfter);
			const int depth = m_observed[0];
			if (m_nObserved >= 3 && depth != m_depth && depth == m_observed[1] && depth == m_observed[2]
					&& depth >= 0 && depth <= 4) {
				// Everything chosen on the old depth lands that much further on.
				const int moved = depth - m_depth;
				m_depth = depth;
				m_lastRefresh += moved;
				m_fgPrev += moved;
				for (long long& recent : m_fgRecent) {
					recent += moved;
				}
				for (int k = 0; k < m_nPending; k++) {
					m_pending[k].refresh += moved;
				}
			}
		}
		break;
	}
	(void)lastPresent;
	return astray;
}

CPresentSchedule::Plan CPresentSchedule::Choose(long long tickNow, long long tickStamp, double frameMs, double drawMs)
{
	Plan plan;
	if (!Ready(tickNow) || frameMs <= 0) {
		m_bDue = false;
		return plan;
	}
	const long long tickDue = SmoothDue(tickStamp, frameMs);
	const double callPhase = std::min(kCallPhase * m_period, kCallPhaseMaxMs * TicksPerMs());
	const double guard = std::min(kGuardPhase * m_period, kGuardMaxMs * TicksPerMs());

	// Where the picture's time falls among the refreshes, and how many a frame lasts.
	const double x = RefreshIndex(tickDue);
	const double perFrame = frameMs * TicksPerMs() / m_period;
	const long long whole = std::llround(perFrame);
	const bool bWholeStep = whole >= 1 && std::abs(perFrame - (double)whole) < 0.02;
	const long long nearest = (long long)std::floor(x + 0.5);

	long long refresh = nearest;
	bool bDrop = false;
	long long slotAfter = 0;   // were this one left out: the refresh the next would be given
	// Cadence slips placed (SetCadenceSlips), once the film has settled. The limit is the
	// picture shown kSlipLimitMs before its time, or kRelock of a refresh if that is more.
	const bool bPlace = m_cadenceSlips != CadenceSlipsWhereTheyFall && m_sinceFlush >= kSettling;
	const double slipLimit = std::max(kRelock, kSlipLimitMs * TicksPerMs() / m_period);
	const bool bMayMake = m_cadenceSlips == CadenceSlipsOnCutOrMade;
	bool bSlipIfCut = false, bSlipNextIfCut = false, bDropIfCut = false, bSlipForced = false, bSlipMade = false, bSlipOnCut = false;
	const bool bSlipNow = m_bSlipNext;   // the picture before opened a shot on a 3
	m_bSlipNext = false;
	const bool bNear32 = std::abs(perFrame / 2.5 - (1.0 + kNearCadence)) <= kNearCadenceTol;
	m_bSlipWaiting = false;
	// Watched only where slips come often enough to be seen (kSlipsOften): a slip a film at
	// the screen's own rate owes once an hour goes where it falls.
	const bool bWholeSlips = bWholeStep && std::abs(perFrame - (double)whole) >= kSlipsOften;
	const bool bSlipCadence = m_cadenceSlips != CadenceSlipsWhereTheyFall && (bWholeSlips || bNear32);
	m_slipRun = bSlipCadence != m_bSlipCadence ? m_slipRun + 1 : 0;
	if (m_slipRun >= (bSlipCadence ? kSlipsSure : kSlipsGone) || m_cadenceSlips == CadenceSlipsWhereTheyFall) {
		m_bSlipCadence = bSlipCadence;
		m_slipRun = 0;
	}
	if (m_bLast && bWholeStep) {
		// The step is kept while the picture stays within reach of its own time.
		refresh = m_lastRefresh + whole;
		const double off = (double)refresh - x;
		const double reach = m_sinceFlush < kSettling ? 0.5 : kRelock;
		const double reachEarly = bPlace ? slipLimit : reach;
		if (off > reach) {
			// Shown too long after its time. An earlier refresh if one is free, which
			// there is only when a frame lasts several; otherwise this picture goes,
			// and the next finds itself a refresh nearer its own.
			const long long earlier = std::max(m_lastRefresh + 1, nearest);
			if (earlier < refresh) {
				refresh = earlier;
			} else {
				bDrop = true;
				slotAfter = refresh;
			}
		} else if (off < -reachEarly) {
			refresh = nearest; // too soon: the picture before it keeps the screen longer
			if (bPlace) {
				bSlipForced = true;
				bSlipMade = bMayMake && refresh == m_lastRefresh + whole + 1;
			}
		} else if (bPlace && off <= -0.5) {
			// Owed a refresh more: on a cut, or at the limit.
			bSlipIfCut = true;
			m_bSlipWaiting = true;
		} else if (bPlace && whole == 1 && off >= 0.5) {
			// Owed a picture less, at a film's own rate: on a cut, or at kRelock as ever.
			// Only where the next one can be drawn in time for this one's refresh, from the
			// moment the cut is known: this picture's own turn to be presented.
			const long long tickDecided = std::max(tickNow, RefreshTime(refresh - m_depth - 1) + (long long)callPhase);
			const long long tickNextReady = tickDecided + (long long)(drawMs * TicksPerMs());
			bDropIfCut = m_dropRun < kMaxDropRun
				&& tickNextReady <= RefreshTime(refresh - m_depth) - (long long)guard;
			m_bSlipWaiting = bDropIfCut;
		}
	} else if (m_bLast && bPlace && (m_lastGap == 2 || m_lastGap == 3) && bNear32) {
		// A 3:2 cadence on a screen a little faster than it: the 3 and 2 kept by turns past
		// the point where the nearest refresh would give a 3,3, the slip -- always a 2 made a
		// 3, never a 3 made a 4, but for a made picture that needs a 3 -- taken on a cut from
		// kSlipEarly of a refresh before that point, or at the limit.
		const long long gap = m_lastGap == 3 ? 2 : 3;
		const long long held = m_lastRefresh + gap;
		const double e = (double)held - x;
		// From the Present of the picture before the slip to the moment the made picture has
		// to be ready, after a 2 (one refresh fewer after a 3): the picture after it drawn, and
		// the made one made, in that time.
		const double periodMs = m_period / TicksPerMs();
		const double madeSpanMs = 3.0 * periodMs - (callPhase + guard) / TicksPerMs();
		const bool bMadeOnThree = bMayMake && m_madeMs > 0.0 && drawMs + m_madeMs > madeSpanMs
			&& drawMs + m_madeMs <= madeSpanMs + periodMs;
		if (e < -2.0 || e > 1.5) {
			// Nowhere near the cadence (a clock that jumped): the nearest refresh again.
			refresh = std::max(nearest, m_lastRefresh + 1);
		} else {
			refresh = held;
			if (gap == 2) {
				if (bSlipNow && e < -0.5 + kSlipEarly) {
					// The picture before opened a shot: this one, its second, is the slip.
					refresh = held + 1;
					bSlipOnCut = true;
				} else if (e < -0.5 - kSlipEarly) {
					refresh = held + 1;
					bSlipForced = true;
					bSlipMade = bMayMake;
				} else if (e < -0.5 + kSlipEarly) {
					bSlipIfCut = true;
					m_bSlipWaiting = true;
				}
			} else if (bMadeOnThree && (double)held + 2.0 - (x + perFrame) < -0.5 - kSlipEarly) {
				// A 3, and the 2 after it would be forced with too little time for its made
				// picture: the slip here, the 3 made a 4 and the made picture on its fourth
				// refresh.
				refresh = held + 1;
				bSlipForced = true;
				bSlipMade = true;
			} else if ((double)held + 2.0 - (x + perFrame) < -0.5 + kSlipEarly) {
				// A 3, with the 2 after it in the window: a cut here slips that one.
				bSlipNextIfCut = true;
				m_bSlipWaiting = true;
			}
		}
	} else if (m_bLast && refresh <= m_lastRefresh) {
		// Never two pictures for one refresh: the next one, then. But a film with more
		// pictures than the screen has refreshes -- 50 fps at 25 Hz, or played at twice
		// its speed -- cannot have one for each, and moving every picture on would
		// send the whole film later and later. One that would be shown more than a
		// refresh after its time is the one that goes.
		refresh = m_lastRefresh + 1;
		if ((double)refresh - x > 1.0) {
			bDrop = true;
			slotAfter = refresh;
		}
	}

	const long long planned = refresh;
	plan.tickWanted = RefreshTime(refresh - m_depth - 1) + (long long)callPhase;
	// The first refresh it can still have, drawn as it is now. A film has to start
	// with something, however late. After that, a picture more than half a frame
	// behind its time has the next one closer to that refresh than itself.
	const long long first = (long long)std::ceil(RefreshIndex(tickNow + (long long)guard)) + m_depth;
	bool bBehindDrop = false;
	if (!bDrop && tickNow > RefreshTime(refresh - m_depth) - (long long)guard) {
		// It did not come in time for the refresh chosen: its turn simply passes and the
		// step is kept, or it takes the first it can.
		if (m_bLast && (double)first - x > std::max(0.5, perFrame / 2)) {
			bDrop = bBehindDrop = true;
			slotAfter = bWholeStep ? refresh + whole
				: std::max(m_lastRefresh + 1, (long long)std::floor(x + perFrame + 0.5));
		} else {
			refresh = first;
		}
	}
	if (bDrop) {
		// Is the next one in time for its refresh, with this one left out? (kMaxDropRun)
		const long long tickNextReady = tickNow + (long long)(drawMs * TicksPerMs());
		const bool bWorks = tickNextReady <= RefreshTime(slotAfter - m_depth) - (long long)guard;
		if (!bWorks || m_dropRun >= kMaxDropRun) {
			bDrop = bBehindDrop = false;
			refresh = std::max({ refresh, first, m_lastRefresh + 1 });
			plan.bSkipNext = !bWorks;
		}
	}
	if (bBehindDrop && bWholeStep) {
		m_lastRefresh += whole;
	}

	plan.bValid = true;
	plan.bDrop = bDrop;
	plan.tickDue = tickDue;
	plan.tickStamp = tickStamp;
	if (bDrop) {
		m_dropRun++;
		// The pictures a film loses as it starts are the price of starting on time and
		// are not what the count is for: it says what happened while it played.
		if (m_sinceFlush >= kSettling) {
			m_counts.dropped++;
		}
		return plan;
	}
	plan.bRepeat = m_bLast && bWholeStep && refresh > m_lastRefresh + whole;
	plan.refresh = refresh;
	plan.tickRefresh = RefreshTime(refresh);
	plan.tickCall = std::max(tickNow, RefreshTime(refresh - m_depth - 1) + (long long)callPhase);
	// A slip planned for a refresh this picture no longer has (it came late) is not one.
	if (refresh == planned) {
		plan.bSlipIfCut = bSlipIfCut;
		plan.bSlipNextIfCut = bSlipNextIfCut;
		plan.bDropIfCut = bDropIfCut;
		plan.bSlipForced = bSlipForced;
		plan.bSlipMade = bSlipMade;
		plan.bSlipOnCut = bSlipOnCut;
	}
	return plan;
}

bool CPresentSchedule::Gone(const long long tickNow, const long long tickStamp, const double frameMs) const
{
	if (!Ready(tickNow) || frameMs <= 0 || !m_bLast || m_sinceFlush < kSettling) {
		return false;
	}
	const double guard = std::min(kGuardPhase * m_period, kGuardMaxMs * TicksPerMs());
	const long long first = (long long)std::ceil(RefreshIndex(tickNow + (long long)guard)) + m_depth;
	const double perFrame = frameMs * TicksPerMs() / m_period, x = RefreshIndex(tickStamp);
	// The refresh Choose would plan for it, if it can still be had: a film at the screen's own rate is kept to
	// its step up to kRelock of a refresh from its time, further than what makes a picture late.
	const long long whole = std::llround(perFrame), nearest = (long long)std::floor(x + 0.5);
	const bool bWholeStep = whole >= 1 && std::abs(perFrame - (double)whole) < 0.02;
	if (bWholeStep && (double)(m_lastRefresh + whole) - x > kRelock && std::max(m_lastRefresh + 1, nearest) >= m_lastRefresh + whole) {
		return true;
	}
	if (first <= (bWholeStep ? m_lastRefresh + whole : std::max(m_lastRefresh + 1, nearest))) {
		return false;
	}
	return (double)first - x > std::max(0.5, perFrame / 2);   // bBehindDrop's
}

void CPresentSchedule::ApplyCut(Plan& plan, const bool bCut)
{
	if (!bCut || !plan.bValid || plan.bDrop || plan.bBetween) {
		return;
	}
	if (plan.bSlipIfCut) {
		const long long period = (long long)m_period;
		plan.refresh += 1;
		plan.tickRefresh = RefreshTime(plan.refresh);
		plan.tickCall += period;
		plan.tickWanted += period;
		plan.bSlipIfCut = false;
		plan.bSlipOnCut = true;
		m_bSlipWaiting = false;
	} else if (plan.bSlipNextIfCut) {
		// The cut opened on a 3: the next picture takes the slip (Choose).
		plan.bSlipNextIfCut = false;
		m_bSlipNext = true;
		m_bSlipWaiting = false;
	} else if (plan.bDropIfCut) {
		plan.bDrop = true;
		plan.bDropIfCut = false;
		plan.bSlipOnCut = true;
		m_bSlipWaiting = false;
		m_dropRun++;
		if (m_sinceFlush >= kSettling) {
			m_counts.dropped++;
			m_counts.slipsOnCut++;
		}
	}
}

CPresentSchedule::Plan CPresentSchedule::MadePlan(const long long tickNow, const Plan& next, double& t) const
{
	Plan made;
	t = 0.5;
	if (!next.bValid || next.bDrop || !next.bSlipForced || !next.bSlipMade || !m_bLast) {
		return made;
	}
	// The refresh the slip adds is the one before the drawn picture's own.
	const long long refresh = next.refresh - 1;
	if (refresh <= m_lastRefresh) {
		return made;
	}
	const double callPhase = std::min(kCallPhase * m_period, kCallPhaseMaxMs * TicksPerMs());
	const double guard = std::min(kGuardPhase * m_period, kGuardMaxMs * TicksPerMs());
	if (tickNow > RefreshTime(refresh - m_depth) - (long long)guard) {
		return made; // too late for it: the slip stays a plain one
	}
	// Each picture goes on the refresh nearest its own time, so a refresh shows the film as
	// it is at that refresh's moment: the made picture is the film at the moment of the
	// refresh it is for, between the two pictures' own times.
	const double span = (double)(next.tickDue - m_lastDue);
	if (span <= 0) {
		return made;
	}
	t = std::clamp((double)(RefreshTime(refresh) - m_lastDue) / span, 0.05, 0.95);
	made.bValid = true;
	made.bBetween = true;
	made.refresh = refresh;
	made.tickRefresh = RefreshTime(refresh);
	made.tickWanted = RefreshTime(refresh - m_depth - 1) + (long long)callPhase;
	made.tickCall = std::max(tickNow, made.tickWanted);
	made.tickDue = m_lastDue + (long long)(t * span);
	made.tickStamp = made.tickDue;
	return made;
}

double CPresentSchedule::MadeRoomMs(const double frameMs) const
{
	if (!m_bClock || m_period <= 0 || frameMs <= 0) {
		return 0.0;
	}
	const double periodMs = m_period / TicksPerMs();
	const double perFrame = frameMs / periodMs;
	// The refreshes the picture before the slip keeps, the one the slip adds, and, made on a 3 of a
	// 3:2 cadence, one more than that.
	const double held = std::abs(perFrame - std::round(perFrame)) < 0.02 ? std::round(perFrame) : std::ceil(perFrame);
	return (held + 1.0) * periodMs - std::min(kCallPhase * periodMs, kCallPhaseMaxMs) - std::min(kGuardPhase * periodMs, kGuardMaxMs);
}

long long CPresentSchedule::ReadyBy(const Plan& plan) const
{
	const double guard = std::min(kGuardPhase * m_period, kGuardMaxMs * TicksPerMs());
	// Held to the refresh it was chosen for while the ones before it are shown a refresh late, no
	// picture could be made in time, Present returning a refresh later for each, and none was for
	// as long as the film stayed late: 1486 of 2011 in a window, VFG stepping down all the way.
	const int late = plan.bFrame ? std::clamp(m_fgOffBy, 0, 3) : 0;
	return RefreshTime(plan.refresh + late - m_depth) - (long long)guard;
}

double CPresentSchedule::StuckSpacing() const
{
	if (m_nominalMs <= 0) {
		return 0.0;
	}
	// The display mode's own rate, as Windows' display configuration gives it (23.976 Hz)
	// and not what the refreshes measure, so that a mode of 24 Hz measured a little under it
	// is still a whole number.
	const double hz = 1000.0 / m_nominalMs;
	const double above = hz - std::floor(hz);
	return above < 0.02 ? 0.0 : hz / above;
}

void CPresentSchedule::LateReady(const long long refresh)
{
	if (m_bLateGroup && refresh - m_lateLast <= kStuckGroup) {
		m_lateLast = refresh;
		return;
	}
	const double spacing = StuckSpacing();
	const double since = (double)(refresh - m_lateStart);
	if (m_bLateGroup && spacing > 0 && std::abs(since - spacing) <= kStuckTolerance * spacing) {
		m_stuckRun++;
	} else {
		m_stuckRun = 1;
	}
	m_bLateGroup = true;
	m_lateStart = m_lateLast = refresh;
}

bool CPresentSchedule::FlipsStuck()
{
	if (m_stuckRun < kStuckRun) {
		return false;
	}
	m_stuckRun = 0;
	return true;
}

void CPresentSchedule::LeftOut()
{
	if (m_sinceFlush >= kSettling) {
		m_counts.dropped++;
	}
}

void CPresentSchedule::MadeLate()
{
	if (m_sinceFlush >= kSettling) {
		m_counts.madeLate++;
	}
}

void CPresentSchedule::Presented(unsigned presentId, const Plan& plan, long long tickCalled, double msInside, bool bReady, bool bReplaceable)
{
	const bool bSettled = m_sinceFlush >= kSettling;
	if (plan.bFrame) {
		// The frame generation's: ChooseFrames keeps the step by the drawn pictures itself.
		if (bSettled && plan.t > 0.0f && plan.t < 1.0f) {
			m_counts.fgMade++;
		}
		if (m_depth > 0 && m_bFgOnTime) {
			m_fgWaits = std::max(0, m_fgWaits + (msInside > 0.2 * m_period / TicksPerMs() ? 1 : -1));
			if (m_fgWaits >= kFgWaits) {
				m_depth--;
				m_bFgDepthLowered = true;
				m_fgWaits = 0;
			}
		} else {
			m_fgWaits = 0;
		}
	} else if (plan.bBetween) {
		// A made picture between two drawn ones: on the screen like any, but the step, the
		// cadence and the counts go by the drawn pictures alone.
		if (bSettled) {
			m_counts.madeShown++;
		}
	} else {
		if (plan.bRepeat && bSettled && !plan.bSlipOnCut && !plan.bSlipForced) {
			m_counts.repeated++;
		}
		if (bSettled) {
			m_counts.slipsOnCut += plan.bSlipOnCut ? 1 : 0;
			m_counts.slipsForced += plan.bSlipForced ? 1 : 0;
		}
		m_lastGap = m_bLast ? plan.refresh - m_lastRefresh : 0;
		if (m_lastGap == 4 && plan.bSlipForced) {
			m_lastGap = 3;   // a 3 made a 4 for a made picture: the picture after it is a 2
		}
		m_lastDue = plan.tickDue;
		m_bLast = true;
		m_lastRefresh = plan.refresh;
		m_dropRun = 0;
		if (m_sinceFlush < kSettling) {
			m_sinceFlush++;
		}
	}
	// Present returns in a fraction of a millisecond when nothing is in its way. One
	// that was waiting for the picture before it to be taken returns when that
	// happens, which is a millisecond or so before the refresh and not on it: called
	// 3 ms after a refresh at 25 Hz, such a Present took 35.5 ms, every time. It went
	// in too late for the refresh it was meant to go in before, and is shown a refresh
	// later than chosen. One that merely took its time -- the driver was busy; 18 ms
	// of it, once in two minutes, on the machine this was measured on -- and still
	// returned well before the refresh went in when it returned, and is on time.
	const double at = RefreshIndex(tickCalled);
	const long long tickReturned = tickCalled + (long long)(msInside * TicksPerMs());
	const double lateGuard = std::min(kGuardPhase * m_period, kGuardMaxMs * TicksPerMs());
	const bool bWaited = msInside > 2.0
		&& (double)tickReturned > (double)RefreshTime((long long)std::ceil(at)) - lateGuard;
	long long shownOn = plan.refresh;
	if (bWaited && !plan.bFrame) {
		// It goes in as Present returns and takes the first refresh it can from there.
		// The pictures that follow keep their step from that one: a refresh later than
		// they were, all of them, and none waits again -- or, when that puts them too
		// far from their own time, one of them is left out and the rest are back where
		// they were. Which of the two is the ordinary choice in Choose.
		shownOn = std::max(plan.refresh + 1,
			(long long)std::ceil(RefreshIndex(tickReturned + (long long)lateGuard)) + m_depth);
		if (!plan.bBetween) {
			m_lastRefresh = shownOn;
			m_lastGap = 0; // the cadence is found again from the nearest refresh
			if (bSettled) {
				m_counts.late++;
			}
		}
	}

	if (m_nPending == kPending) {
		// DXGI has stopped saying what reached the screen; the oldest go unaccounted.
		std::copy(m_pending + 1, m_pending + kPending, m_pending);
		m_nPending--;
	}
	Pending& pending = m_pending[m_nPending++];
	pending.id = presentId;
	pending.refresh = plan.refresh;
	pending.tickDue = plan.tickDue;
	pending.firstAfter = (long long)std::ceil(at);
	// Told apart from the depth of the queue only when it went in well clear of both
	// refreshes, which is when it returned and not when it was called.
	const double inAt = RefreshIndex(tickReturned);
	const double sinceRefresh = (inAt - std::floor(inAt)) * m_period;
	const double guard = std::min(kGuardPhase * m_period, kGuardMaxMs * TicksPerMs());
	pending.bSafe = !bWaited && !(plan.bFrame && FrameQueue() > 0) && sinceRefresh > 0.02 * m_period && m_period - sinceRefresh > guard;
	pending.refresh = shownOn; // where it will really be: not late a second time when DXGI says so
	pending.bCounted = bSettled && !plan.bBetween;
	pending.bReady = bReady;
	pending.bFrame = plan.bFrame;
	pending.bReplaceable = bReplaceable;
	m_lastPresentId = presentId;
}

// CPacingTrace

CPacingTrace::CPacingTrace()
{
	wchar_t path[MAX_PATH] = {};
	const DWORD length = GetEnvironmentVariableW(L"MPCVR_PACING_TRACE", path, MAX_PATH);
	if (length > 0 && length < MAX_PATH) {
		m_path = path;
		m_bEnabled = true;
		m_pictures.reserve(1024 + 64); // written out every 1024 (Add)
	}
}

void CPacingTrace::Note(const std::wstring& text)
{
	if (m_bEnabled) {
		// A note is about the pictures that follow it, so the ones before go out first.
		Write();
		m_notes.push_back(text);
	}
}

void CPacingTrace::Add(const Picture& picture)
{
	if (m_bEnabled) {
		m_pictures.push_back(picture);
		// Out to the file every forty seconds or so at 24 fps, so that a trace can be read
		// while the film plays: what goes wrong after half an hour is watched for, not waited
		// for until the player closes.
		if (m_pictures.size() >= 1024 + 32) {
			Write(32);
		}
	}
}

void CPacingTrace::SetCut(long long rtStart, const float* state)
{
	// A few pictures back at most: those the GPU had not yet run when they were added.
	const size_t n = m_pictures.size();
	for (size_t i = 0; i < n && i < 32; i++) {
		Picture& p = m_pictures[n - 1 - i];
		if (p.rtStart == rtStart && p.cutHist < 0) {
			TakeCut(p, state);
			if (state[0] > 0.5f) {
				p.flags |= SceneCut;
			}
			return;
		}
	}
}

void CPacingTrace::TakeCut(Picture& p, const float* state)
{
	p.cutHist  = (int)std::lround(std::clamp(state[1], 0.0f, 2.0f) * 1000.0f);
	p.cutResid = (int)std::lround(std::clamp(state[2], 0.0f, 1.0f) * 1e6f);
	p.cutRatio = (int)std::lround(std::clamp(state[3], 0.0f, 1e7f) * 10.0f);
	p.cutCorr  = (int)std::lround(std::clamp(state[14], -1.0f, 1.0f) * 1000.0f);
}

void CPacingTrace::SetGpu(long long rtStart, float vpMs, float allMs)
{
	const size_t n = m_pictures.size();
	for (size_t i = 0; i < n && i < 32; i++) {
		Picture& p = m_pictures[n - 1 - i];
		if (p.rtStart == rtStart && p.gpuAllUs < 0) {
			p.gpuVpUs = vpMs >= 0 ? (int)std::lround(vpMs * 1000.0f) : -1;
			p.gpuAllUs = allMs >= 0 ? (int)std::lround(allMs * 1000.0f) : -1;
			return;
		}
	}
}

void CPacingTrace::SetHdr(long long rtStart, const float* state)
{
	// The layout of cs_hdr_resolve.hlsl: state[1] = { raw peak, raw average, peak used
	// (floored), smoothed average }, nits; state[4] = { window position, frames in it, ... }.
	const size_t n = m_pictures.size();
	for (size_t i = 0; i < n && i < 32; i++) {
		Picture& p = m_pictures[n - 1 - i];
		if (p.rtStart == rtStart && p.hdrPeak < 0) {
			p.hdrPeak = (int)std::lround(std::clamp(state[4], 0.0f, 10000.0f));
			p.hdrUsed = (int)std::lround(std::clamp(state[6], 0.0f, 10000.0f));
			p.hdrFrames = (int)std::lround(std::clamp(state[17], 0.0f, 100000.0f));
			return;
		}
	}
}

void CPacingTrace::Write(const size_t keep)
{
	if (!m_bEnabled || (m_pictures.empty() && m_notes.empty())) {
		return;
	}
	const size_t count = m_pictures.size() > keep ? m_pictures.size() - keep : 0;
	FILE* file = nullptr;
	if (_wfopen_s(&file, m_path.c_str(), L"a") != 0 || !file) {
		m_pictures.clear();
		m_notes.clear();
		return;
	}
	if (!m_written) {
		LARGE_INTEGER frequency = {};
		QueryPerformanceFrequency(&frequency);
		fprintf(file, "# MPC Video Renderer pacing trace, process %lu, %lld ticks per second\n",
			GetCurrentProcessId(), frequency.QuadPart);
		fprintf(file, "# n,rtStart,rtClockAtCall,rtClockAtReturn,tickSample,tickDrawn,tickAfterVBlank,tickPresentCall,"
			"tickPresentReturn,tickTarget,renderAhead,flags,"
			"lastPresent0,presentCount0,presentRefresh0,syncRefresh0,syncQpc0,"
			"lastPresent1,presentCount1,presentRefresh1,syncRefresh1,syncQpc1,"
			"nrWaitUs,nrRecordUs,nrGpuUs,cutHist,cutRatio,cutResid,cutCorr,tickGpuDone,tickStamp,tickDue,gpuVpUs,gpuAllUs,"
			"hdrPeak,hdrUsed,hdrFrames\n");
	}
	for (const std::wstring& note : m_notes) {
		fprintf(file, "# %ls\n", note.c_str());
	}
	for (size_t i = 0; i < count; i++) {
		const Picture& p = m_pictures[i];
		fprintf(file, "%llu,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%d,%u,%u,%u,%u,%u,%lld,%u,%u,%u,%u,%lld,%d,%d,%d,%d,%d,%d,%d,%lld,%lld,%lld,%d,%d,%d,%d,%d\n",
			m_written++, p.rtStart, p.rtClockAtCall, p.rtClockAtReturn, p.tickSample, p.tickDrawn, p.tickAfterVBlank,
			p.tickPresentCall, p.tickPresentReturn, p.tickTarget, p.renderAhead, p.flags,
			p.before.lastPresent, p.before.presentCount, p.before.presentRefresh, p.before.syncRefresh, p.before.syncQpc,
			p.after.lastPresent, p.after.presentCount, p.after.presentRefresh, p.after.syncRefresh, p.after.syncQpc,
			p.nrWaitUs, p.nrRecordUs, p.nrGpuUs, p.cutHist, p.cutRatio, p.cutResid, p.cutCorr,
			p.tickGpuDone, p.tickStamp, p.tickDue, p.gpuVpUs, p.gpuAllUs, p.hdrPeak, p.hdrUsed, p.hdrFrames);
	}
	fclose(file);
	m_pictures.erase(m_pictures.begin(), m_pictures.begin() + count);
	m_notes.clear();
}

// CCutReadback

void CCutReadback::Release()
{
	for (Slot& slot : m_slots) {
		slot = Slot{};
	}
}

void CCutReadback::Copy(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, ID3D11Buffer* pState, long long rtStart,
	const UINT bytes)
{
	if (!pDevice || !pContext || !pState) {
		return;
	}
	for (Slot& slot : m_slots) {
		if (slot.bPending) {
			continue;
		}
		if (!slot.pStaging) {
			D3D11_BUFFER_DESC desc = {};
			pState->GetDesc(&desc);
			if (bytes) {
				// The head alone, into a plain buffer, as the statistics read the HDR state.
				desc.ByteWidth = std::min(bytes, desc.ByteWidth);
				desc.StructureByteStride = 0;
			}
			desc.Usage          = D3D11_USAGE_STAGING;
			desc.BindFlags      = 0;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			desc.MiscFlags      = 0;
			if (FAILED(pDevice->CreateBuffer(&desc, nullptr, &slot.pStaging))) {
				return;
			}
			slot.bytes = desc.ByteWidth;
		}
		if (bytes) {
			const D3D11_BOX box = { 0, 0, 0, slot.bytes, 1, 1 };
			pContext->CopySubresourceRegion(slot.pStaging, 0, 0, 0, 0, pState, 0, &box);
		} else {
			pContext->CopyResource(slot.pStaging, pState);
		}
		slot.rtStart = rtStart;
		slot.order = m_copies++;
		slot.bPending = true;
		return;
	}
}

// CGpuStageTimes

void CGpuStageTimes::Release()
{
	for (auto& set : m_sets) {
		set = QuerySet{};
	}
	m_iRecording = -1;
	m_bFailed = false;
	for (auto& times : m_times) {
		times.Reset();
	}
}

void CGpuStageTimes::BeginFrame(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, long long tag)
{
	if (m_iRecording >= 0) {
		EndFrame(pContext);
	}
	if (m_bFailed) {
		return;
	}
	m_pictures++;

	for (int i = 0; i < kSets; i++) {
		QuerySet& set = m_sets[i];
		if (set.bPending) {
			continue;
		}
		if (!set.pDisjoint) {
			D3D11_QUERY_DESC desc = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
			bool bOk = SUCCEEDED(pDevice->CreateQuery(&desc, &set.pDisjoint));
			desc.Query = D3D11_QUERY_TIMESTAMP;
			for (int s = 0; s < StageCount && bOk; s++) {
				bOk = SUCCEEDED(pDevice->CreateQuery(&desc, &set.pBegin[s]))
					&& SUCCEEDED(pDevice->CreateQuery(&desc, &set.pEnd[s]));
			}
			if (!bOk) {
				set = QuerySet{};
				m_bFailed = true;
				return;
			}
		}
		std::fill(std::begin(set.bOpen), std::end(set.bOpen), false);
		std::fill(std::begin(set.bUsed), std::end(set.bUsed), false);
		set.picture = m_pictures;
		set.tag = tag;
		pContext->Begin(set.pDisjoint);
		m_iRecording = i;
		return;
	}
	// Every set is still with the GPU: this picture goes untimed.
}

void CGpuStageTimes::Begin(ID3D11DeviceContext* pContext, Stage stage)
{
	if (m_iRecording >= 0) {
		QuerySet& set = m_sets[m_iRecording];
		pContext->End(set.pBegin[stage]);
		set.bOpen[stage] = true;
	}
}

void CGpuStageTimes::End(ID3D11DeviceContext* pContext, Stage stage)
{
	if (m_iRecording >= 0 && m_sets[m_iRecording].bOpen[stage]) {
		QuerySet& set = m_sets[m_iRecording];
		pContext->End(set.pEnd[stage]);
		set.bOpen[stage] = false;
		set.bUsed[stage] = true;
	}
}

void CGpuStageTimes::EndFrame(ID3D11DeviceContext* pContext)
{
	if (m_iRecording < 0) {
		return;
	}
	QuerySet& set = m_sets[m_iRecording];
	pContext->End(set.pDisjoint);
	set.bPending = true;
	m_iRecording = -1;
}

void CGpuStageTimes::Collect(ID3D11DeviceContext* pContext)
{
	for (;;) {
		// Oldest first: a later set is never ready before an earlier one.
		QuerySet* pSet = nullptr;
		for (auto& set : m_sets) {
			if (set.bPending && (!pSet || set.picture < pSet->picture)) {
				pSet = &set;
			}
		}
		if (!pSet) {
			return;
		}

		D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint = {};
		const HRESULT hr = pContext->GetData(pSet->pDisjoint, &disjoint, sizeof(disjoint), D3D11_ASYNC_GETDATA_DONOTFLUSH);
		if (hr == S_FALSE) {
			return;
		}
		if (hr == S_OK && !disjoint.Disjoint && disjoint.Frequency) {
			Measured measured = { pSet->tag, -1.0f, -1.0f };
			for (int s = 0; s < StageCount; s++) {
				UINT64 t0 = 0, t1 = 0;
				if (pSet->bUsed[s]
						&& S_OK == pContext->GetData(pSet->pBegin[s], &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH)
						&& S_OK == pContext->GetData(pSet->pEnd[s], &t1, sizeof(t1), D3D11_ASYNC_GETDATA_DONOTFLUSH)
						&& t1 >= t0) {
					const double ms = (double)(t1 - t0) * 1000.0 / (double)disjoint.Frequency;
					m_times[s].Add(ms);
					m_lastSeen[s] = pSet->picture;
					if (s == VP) {
						measured.vpMs = (float)ms;
					}
					measured.allMs = std::max(measured.allMs, 0.0f) + (float)ms;
				}
			}
			if (m_nMeasured == kMeasured) {
				std::copy(m_measured + 1, m_measured + kMeasured, m_measured);
				m_nMeasured--;
			}
			m_measured[m_nMeasured++] = measured;
		}
		pSet->bPending = false;
	}
}

double CGpuStageTimes::MeanMs(Stage stage) const
{
	if (!m_times[stage].Count() || m_pictures - m_lastSeen[stage] > kStalePictures) {
		return -1.0;
	}
	return m_times[stage].Mean();
}
