// The cadence slips: CPresentSchedule::SetCadenceSlips, the scene cut detector they wait
// for (CSceneCut) and the picture made for one no cut came in time for (CEchoFlow, then
// CEchoSynth11), all the filter's own code.
//
//   --tcadence       the schedule against a simulated screen. A film at 23.976, 29.97 and
//                    59.94 pictures a second on a screen at 60 Hz, with cuts every 4 s, every
//                    29 s and none; 24, 25 and 30 left as they were; a film at the screen's own
//                    rate drifting both ways. Each slip is taken on a cut, forced at its limit,
//                    or covered by a made picture, and no picture is shown more than 13 ms
//                    before or after its time in a 3:2 cadence, 17.5 ms in a whole step
//   --tcadencecut FILM [--cutfrom s] [--cutfor s] [--hdr]
//                    the detector over a stretch of a film, beside ffmpeg's scene score, as
//                    --tcutscan does for DLSS SR's: where its thresholds are judged
//   --tcadencemade [--timage PICTURE]
//                    the made picture. EchoStorm's own synthesis, where its code is beside the
//                    harness (HAVE_ECHOSTORM), and the filter's Direct3D 11 port of it make
//                    the same picture of the same pair, to the byte, in cells of 2 and of 4;
//                    the motion from the picture before's pyramid alone (CEchoFlow::Prime) is
//                    the motion from its vectors, to the byte; how near it comes to the
//                    picture truly between them, beside the plain blend; and what the detector,
//                    the motion and the synthesis cost the GPU at 1080p and 4K. And the
//                    detector's answer is there the one time the renderer reads it, as soon as
//                    CGpuDone says the picture is done

#include <map>
#include <set>
#include <wincodec.h>
#include "DLSS/DlssTiming.h"
#include "Times.h"
#ifndef UNITS
#define UNITS 10000000LL   // the base classes', which the filter's frame statistics count in
#endif
#include "FrameStats.h"
#include "Cadence/SceneCut.h"
#include "GpuDone.h"
#include "FrameGen/echo/EchoFlow.h"
#include "FrameGen/echo/EchoSynth11.h"
#include "FrameGen/FrameMaker.h"
#include "FrameGen/ScreenRate.h"

#ifdef HAVE_ECHOSTORM
#include <d3d12.h>
#include <d3dcompiler.h>
#include "engine/own_synth.h"
#include "engine/flow_estimator.h"
#include "engine/flow_fix.h"
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "d3dcompiler.lib")

// EchoStorm keeps its compiled shaders in a cache under the user's profile; here they are
// compiled each time instead, and nothing is written (as the frame generation branch does).
namespace nr {
HRESULT CompileCached(const char* source, size_t length, const char* name, const D3D_SHADER_MACRO* defines, const char* entry,
	const char* target, UINT flags, ID3DBlob** code, ID3DBlob** errors)
{
	return D3DCompile(source, length, name, defines, nullptr, entry, target, flags, 0, code, errors);
}
} // namespace nr
#endif

#include <deque>

namespace temporal {

namespace {

// ---- the schedule ---------------------------------------------------------------------

struct CadenceResult {
	unsigned pictures = 0, slipsOnCut = 0, slipsForced = 0, made = 0, repeated = 0, dropped = 0;
	double worstEarlyMs = 0, worstLateMs = 0;   // shown before / after its own time
	unsigned gaps[8] = {};                      // refreshes between two drawn pictures
	unsigned late = 0, stuck = 0;               // what the schedule counts late, and how often it says the flips are held back
	// Of the pictures of the run's second half, how many the schedule said were in a cadence
	// the renderer copies pictures out and looks for cuts for (SlipsPlaced).
	unsigned later = 0, watched = 0;
	int firstWatched = -1;                      // and the first picture of all it said so of
};

// The filter's CPresentSchedule against a screen of periodMs, Present shown on the first
// refresh after its call, pictures due every frameMs on a clock that may drift against the
// screen's, scene cuts at the pictures given. astray: from each refresh given, DXGI's count
// that many refreshes more (or fewer) than there were, its times staying right, as Windows
// was seen to do. late: the refreshes whose time DXGI gives that many ms late, its count
// right, as a window composed by the desktop had it. shiftAt, shiftMs: from that refresh on,
// the screen's refreshes themselves that much later. missed: the refreshes the system lets go by
// without the picture meant for them, which the next one replaces (a sync interval of 0). bMeasured:
// the pictures' times rounded to the millisecond, as a Matroska file has them, and how long one lasts
// measured on them by the filter's own CFrameStats, from the first.
CadenceResult RunSchedule(double frameMs, double periodMs, int mode, const std::set<int>& cuts, int pictures, double clockPpm = 0,
	double madeMs = 0, const std::map<long long, int>& astray = {}, const std::map<long long, double>& late = {},
	long long shiftAt = -1, double shiftMs = 0, const std::set<long long>& missed = {}, bool bMeasured = false)
{
	CFrameStats stats;
	const bool bReplace = !missed.empty();
	CPresentSchedule s;
	s.SetCadenceSlips(mode);
	s.SetMadeMs(madeMs);
	LARGE_INTEGER f;
	QueryPerformanceFrequency(&f);
	const double tpm = f.QuadPart / 1000.0;
	const long long t0 = 10000000000LL;
	const long long shiftTicks = (long long)(shiftMs * tpm);
	auto refreshTime = [&](long long r) { return t0 + (long long)(r * periodMs * tpm) + (shiftAt >= 0 && r >= shiftAt ? shiftTicks : 0); };
	auto refreshIndex = [&](long long tick) {
		const double i = (double)(tick - t0) / (periodMs * tpm);
		return shiftAt >= 0 && i - shiftMs / periodMs >= (double)shiftAt ? i - shiftMs / periodMs : i;
	};
	const unsigned sync0 = 1000;
	unsigned id = 0;
	struct Shown { unsigned id; long long refresh; };
	std::vector<Shown> shown;
	long long reported = -1;
	unsigned lastShownId = 0;
	long long lastShownRefresh = 0;
	auto seeUntil = [&](long long tick) {
		const long long upTo = (long long)std::floor(refreshIndex(tick));
		for (long long r = reported + 1; r <= upTo; r++) {
			for (const Shown& sh : shown) {
				if (sh.refresh == r) {
					lastShownId = sh.id;
					lastShownRefresh = r;
				}
			}
			auto counted = [&](long long refresh) {
				long long off = 0;
				for (auto it = astray.begin(); it != astray.end() && it->first <= refresh; ++it) {
					off += it->second;
				}
				return sync0 + (unsigned)(refresh + off);
			};
			DXGI_FRAME_STATISTICS st = {};
			st.PresentCount = lastShownId;
			st.PresentRefreshCount = counted(lastShownRefresh);
			st.SyncRefreshCount = counted(r);
			const auto lateIt = late.find(r);
			st.SyncQPCTime.QuadPart = refreshTime(r) + (lateIt != late.end() ? (long long)(lateIt->second * tpm) : 0);
			s.Seen(lastShownId, st, periodMs);
			reported = r;
		}
	};
	CadenceResult res;
	const double frame = frameMs * (1.0 + clockPpm * 1e-6);
	const long long due0 = refreshTime(20) + (long long)(3.1 * tpm);
	long long now = refreshTime(2);
	long long lastDrawnRefresh = -1;
	seeUntil(now);
	for (int k = 0; k < pictures; k++) {
		const double stampMs = bMeasured ? std::round(k * frame) : k * frame;
		const long long due = due0 + (long long)(stampMs * tpm);
		now = std::max(now + (long long)(1 * tpm), due - (long long)(60 * tpm));
		seeUntil(now);
		stats.Add((REFERENCE_TIME)(stampMs * 10000.0));
		CPresentSchedule::Plan plan = s.Choose(now, due, bMeasured ? stats.GetAverageFrameDuration() / 10000.0 : frameMs, 8.0);
		if (!plan.bValid) {
			continue;
		}
		if (k >= pictures / 2) {
			res.later++;
			res.watched += s.SlipsPlaced() ? 1 : 0;
		}
		if (res.firstWatched < 0 && s.SlipsPlaced()) {
			res.firstWatched = k;
		}
		s.ApplyCut(plan, cuts.count(k) != 0);
		if (plan.bDrop) {
			continue;
		}
		if (plan.bSlipForced && plan.bSlipMade) {
			double t = 0;
			const CPresentSchedule::Plan made = s.MadePlan(now, plan, t);
			if (made.bValid) {
				// As the renderer has it: DXGI read before a picture is chosen and after it is
				// presented, never between, where a count that starts again would have the
				// picture presented on a refresh of the count before.
				now = std::max(now, made.tickCall);
				s.Presented(++id, made, now, 0.07, true);
				shown.push_back({ id, (long long)std::ceil(refreshIndex(now)) });
			}
		}
		now = std::max(now, plan.tickCall);
		s.Presented(++id, plan, now, 0.07, true, bReplace);
		const long long on = (long long)std::ceil(refreshIndex(now));
		if (missed.count(on)) {
			seeUntil(now);
			continue;   // never on the screen: the one before stays, and the next comes at its own time
		}
		shown.push_back({ id, on });
		seeUntil(now);
		res.stuck += s.FlipsStuck() ? 1 : 0;
		res.pictures++;
		const double offMs = (double)(refreshTime(on) - due) / tpm;
		if (k > 40) {
			res.worstEarlyMs = std::min(res.worstEarlyMs, offMs);
			res.worstLateMs = std::max(res.worstLateMs, offMs);
			if (lastDrawnRefresh >= 0) {
				res.gaps[std::min<long long>(on - lastDrawnRefresh, 7)]++;
			}
		}
		lastDrawnRefresh = on;
	}
	seeUntil(now + (long long)(200 * tpm));
	res.slipsOnCut = s.SlipsOnCut();
	res.slipsForced = s.SlipsForced();
	res.made = s.MadeShown();
	res.repeated = s.RepeatedCount();
	res.dropped = s.DroppedCount();
	res.late = s.LateCount();
	return res;
}

void ReportSchedule(const char* name, const CadenceResult& r, bool ok)
{
	Out("  %-50s gaps 1-4 %5u %5u %5u %5u  on a cut %3u forced %3u made %3u  repeated %u dropped %u  %+6.1f %+6.1f ms\n",
		name, r.gaps[1], r.gaps[2], r.gaps[3], r.gaps[4], r.slipsOnCut, r.slipsForced, r.made, r.repeated, r.dropped,
		r.worstEarlyMs, r.worstLateMs);
	Check(ok, name);
}

// ---- the frame generation's schedule ---------------------------------------------------

struct FramesResult {
	unsigned frames = 0;            // shown after the film settled
	unsigned drawn = 0;             // of them, pictures as they were drawn
	unsigned pictures = 0;          // the film's pictures in that time
	unsigned gaps = 0;              // two frames not `every` refreshes apart
	unsigned late = 0, slips = 0;
	double delayMin = 1e9, delayMax = -1e9;   // ms: each refresh against the film's time it shows
	double paceMin = 1e9, paceMax = -1e9;     // the film's time between two frames, over the screen's
	double worstSnapMs = 0;         // a drawn picture shown this far from the moment asked for
	unsigned waited = 0;            // Presents that waited for the one before to be taken
	unsigned waitedAtEnd = 0;       // of them, in the last hundred pictures
	double delayEndMax = -1e9;      // ms: the most in those
	unsigned lateAtEnd = 0;         // shown after their own refresh, in those
	double leadMin = 1e9;           // ms from the render thread being free to the first frame's last moment
	double leadEndMin = 1e9;        // the same, in the last hundred pictures
	int queue = 0;                  // frames waiting in the swap chain beyond the one
	// With the film's pictures so many times over (times):
	unsigned shownWhole = 0;        // the film's own pictures, shown as they are
	double worstEvenMs = 0;         // a frame on a refresh this far from the even place it has
	double strayMs = 0;             // the film on the screen against its time, the spread of it (RMS)
	double strayEvenMs = 0;         // the same, had the made pictures been of their even places
	unsigned elsewhere = 0;         // shown on another refresh than their own
	unsigned leftOut = 0;           // pictures of the film left undrawn to catch up
	unsigned shortAtEnd = 0;        // intervals short of a frame, in the last hundred pictures
	unsigned holdsMoved = 0;        // frames held longer or shorter than the one a turn of the cadence before
	std::vector<std::pair<long long, double>> list;   // every frame's refresh and the film's time on it
};

// CPresentSchedule::ChooseFrames against a screen of periodMs: a film of frameMs, its clock
// clockPpm off the screen's, every refresh or every `every`-th. What each refresh shows of the
// film -- the instant a made picture is of, the stamp of a drawn one -- against the refresh.
// The last frame of each interval is held until the next picture's frames are chosen, as the
// renderer holds it. A frame stays on the screen for the sync interval it was presented with, as
// DXGI has it. At picture missAt the desktop takes a frame one refresh late. Present holds
// one back while as many as may wait have not been taken, and lets it in as that changes, a fifth
// of a refresh before it. The first lateUntil pictures come 40 ms after their time. With bGpuLate
// the GPU is a refresh late with the first frame of every picture. The first composedUntil pictures
// are composed by the desktop, a refresh later than they went in: a player that goes full screen
// as the film starts. times: the film's pictures so many times over instead (every is 1), the
// cadence they fall in coming round every turn frames. drawMs: what each picture takes the GPU from the
// sample, one after the other, the first frame made of it waiting for that; bTold, the schedule is given
// it, as the renderer has it from the pictures before, and what comes short is caught up (CCatchUp).
FramesResult RunFrames(double frameMs, double periodMs, int every, int pictures, double clockPpm = 0, int missAt = -1,
	int lateUntil = 0, bool bGpuLate = false, int composedUntil = 0, int times = 0, int turn = 0,
	const std::function<double(int)>& drawMs = {}, const bool bTold = true)
{
	long long gpuFree = 0;
	double drawn = 0;
	CCatchUp catchUp;
	bool bLeaveNext = false;
	unsigned lateSeen = 0;
	CPresentSchedule s;
	s.SetFrameGeneration(every, times);
	const double stepRefreshes = times ? frameMs / periodMs / times : 0.0;
	std::vector<long long> holds;
	double sums[2] = {}, squares[2] = {};
	s.SetFrameQueueMost(CPresentSchedule::kFrameQueueMost);
	LARGE_INTEGER f;
	QueryPerformanceFrequency(&f);
	const double tpm = f.QuadPart / 1000.0;
	const long long t0 = 10000000000LL;
	auto refreshTime = [&](long long r) { return t0 + (long long)(r * periodMs * tpm); };
	auto refreshIndex = [&](long long tick) { return (double)(tick - t0) / (periodMs * tpm); };
	const unsigned sync0 = 1000;
	unsigned id = 0, lastShownId = 0;
	long long lastShownRefresh = 0, reported = -1;
	std::vector<std::pair<unsigned, long long>> shown;
	auto seeUntil = [&](long long tick) {
		const long long upTo = (long long)std::floor(refreshIndex(tick));
		for (long long r = reported + 1; r <= upTo; r++) {
			while (!shown.empty() && shown.front().second <= r) {
				lastShownId = shown.front().first;
				lastShownRefresh = shown.front().second;
				shown.erase(shown.begin());
			}
			DXGI_FRAME_STATISTICS st = {};
			st.PresentCount = lastShownId;
			st.PresentRefreshCount = sync0 + (unsigned)lastShownRefresh;
			st.SyncRefreshCount = sync0 + (unsigned)r;
			st.SyncQPCTime.QuadPart = refreshTime(r);
			s.Seen(lastShownId, st, periodMs);
			reported = r;
		}
	};
	FramesResult res;
	const double frame = frameMs * (1.0 + clockPpm * 1e-6);
	const long long due0 = refreshTime(40) + (long long)(3.1 * tpm);
	long long now = refreshTime(2);
	long long lastRefresh = -1, duePrevious = 0;
	double lastFilm = 0;
	std::vector<long long> taken;   // the refreshes the Presents were taken by
	int stays = 1;                  // the sync interval of the last
	bool bComposed = false;
	seeUntil(now);
	// A Present called at `now`: the refresh it is taken by, `now` moved to its return, and whether
	// it waited. The swap chain takes them in order, each its interval after the one before.
	auto present = [&](const CPresentSchedule::Plan& plan, const bool bMiss, const bool bLate) {
		double inside = 0.07;
		const long long called = now;
		const size_t latency = 1 + (plan.bFrame ? s.FrameQueue() : 0);
		if (taken.size() >= latency && taken[taken.size() - latency] >= (long long)std::ceil(refreshIndex(now))) {
			now = std::max(called, refreshTime(taken[taken.size() - latency]) - (long long)(0.2 * periodMs * tpm));
			inside = std::max((now - called) / tpm, 0.07);
		}
		long long on = (long long)std::ceil(refreshIndex(now)) + (bComposed ? 1 : 0);
		if (!taken.empty()) {
			on = std::max(on, taken.back() + stays);
		}
		stays = std::max(plan.interval, 1);
		on = bLate ? std::max(on, plan.refresh + 1) : on;
		on += bMiss ? 1 : 0;
		taken.push_back(on);
		s.Presented(++id, plan, called, inside, true);
		shown.push_back({ id, on });
		return std::pair{ on, inside > 1.0 };
	};
	// One frame on the screen, of picture k at due, the one before it at before.
	auto show = [&](const CPresentSchedule::Plan& p, const int k, const long long before, const long long due, const bool bMiss,
			const bool bLate) {
		now = std::max(now, p.tickCall);
		const auto [on, bWaited] = present(p, bMiss, bLate);
		res.lateAtEnd += k >= pictures - 100 && on > p.refresh ? 1 : 0;
		seeUntil(now);
		res.waited += bWaited ? 1 : 0;
		res.waitedAtEnd += bWaited && k >= pictures - 100 ? 1 : 0;
		if (k <= 120) {
			lastRefresh = -1;
			return;
		}
		// The film's time on this refresh, ms from its start: a made picture is of t between the
		// two drawn ones, as the generator is told.
		const double film = ((double)(before - due0) + p.t * (double)(due - before)) / tpm;
		const double delay = (double)(refreshTime(on) - due0) / tpm - film;
		res.frames++;
		res.drawn += p.t <= 0.0f || p.t >= 1.0f ? 1 : 0;
		res.delayMin = std::min(res.delayMin, delay);
		res.delayMax = std::max(res.delayMax, delay);
		res.delayEndMax = k >= pictures - 100 ? std::max(res.delayEndMax, delay) : res.delayEndMax;
		res.list.push_back({ on, film });
		res.elsewhere += on != p.refresh ? 1 : 0;
		if (stepRefreshes > 0) {
			res.shownWhole += p.t >= 1.0f ? 1 : 0;
			const double place = p.t * times - std::round(p.t * times);
			res.worstEvenMs = std::max(res.worstEvenMs, std::abs(place) * frameMs / times);
			const double even = film - place / times * (double)(due - before) / tpm;
			for (const auto [i, stray] : { std::pair{ 0, delay }, std::pair{ 1, delay + film - even } }) {
				sums[i] += stray;
				squares[i] += stray * stray;
			}
			if (lastRefresh >= 0) {
				holds.push_back(on - lastRefresh);
				res.holdsMoved += turn && holds.size() > (size_t)turn && holds.back() != holds[holds.size() - 1 - turn] ? 1 : 0;
			}
		}
		if (lastRefresh >= 0) {
			// Evenly apart, or on the refresh before or after where the frames are not a whole number
			// of refreshes from one another.
			const long long held = on - lastRefresh;
			res.gaps += (stepRefreshes >= 1.02 ? held >= (long long)std::floor(stepRefreshes - 0.02) && held <= (long long)std::ceil(stepRefreshes + 0.02)
				: held == every) ? 0 : 1;
			const double pace = (film - lastFilm) / ((double)(on - lastRefresh) * periodMs);
			res.paceMin = std::min(res.paceMin, pace);
			res.paceMax = std::max(res.paceMax, pace);
		}
		lastRefresh = on;
		lastFilm = film;
	};
	struct Held { CPresentSchedule::Plan plan; long long before = 0, due = 0; int k = -1; } held;
	CPresentSchedule::Plan frames[16];
	for (int k = 0; k < pictures; k++) {
		if (bLeaveNext) {
			bLeaveNext = false;
			res.leftOut++;
			continue;
		}
		const long long due = due0 + (long long)(k * frame * tpm);
		const double lead = frameMs + 3 * periodMs + 60;
		now = std::max(now + (long long)(1 * tpm), due - (long long)(lead * tpm));
		if (k < lateUntil) {
			now = std::max(now, due + (long long)(40 * tpm));
		}
		bComposed = k < composedUntil;
		const long long tickFree = now;
		seeUntil(now);
		const int n = s.ChooseFrames(now, due, frameMs, frames, (int)std::size(frames), bTold ? tickFree + (long long)(drawn * tpm) : 0);
		if (drawMs) {
			gpuFree = std::max(gpuFree, tickFree) + (long long)(drawMs(k) * tpm);
			const double took = (gpuFree - tickFree) / tpm;
			drawn = drawn > 0 ? drawn + (took - drawn) * 0.2 : took;
		}
		if (held.k >= 0) {
			held.plan.interval = n && s.HeldInterval() ? s.HeldInterval() : held.plan.interval;
			show(held.plan, held.k, held.before, held.due, false, false);
			held.k = -1;
		}
		if (!n) {
			CPresentSchedule::Plan plan = s.Choose(now, due, frameMs, 8.0);
			if (plan.bValid && !plan.bDrop) {
				now = std::max(now, plan.tickCall);
				present(plan, false, false);
				seeUntil(now);
			}
			lastRefresh = -1;
			duePrevious = due;
			continue;
		}
		res.pictures += k > 120 ? 1 : 0;
		if (k > 120) {
			res.leadMin = std::min(res.leadMin, (s.ReadyBy(frames[0]) - tickFree) / tpm);
			res.leadEndMin = k >= pictures - 100 ? std::min(res.leadEndMin, (s.ReadyBy(frames[0]) - tickFree) / tpm) : res.leadEndMin;
		}
		now = std::max(now, gpuFree);
		if (drawMs && bTold) {
			bool bShort = s.FramesLate() > lateSeen;
			lateSeen = s.FramesLate();
			for (int i = 0; i < n && !bShort; i++) {
				if (frames[i].t > 0.0f && frames[i].t < 1.0f) {
					bShort = now + (long long)(5 * tpm) > s.ReadyBy(frames[i]);
					break;
				}
			}
			if (catchUp.Picture(bShort)) {
				bLeaveNext = !s.FramesBehind();
			}
			res.shortAtEnd += bShort && k >= pictures - 100;
		}
		for (int i = 0; i + 1 < n; i++) {
			show(frames[i], k, duePrevious, due, k == missAt && i == 0, bGpuLate && i == 0);
		}
		held.plan = frames[n - 1];
		held.before = duePrevious;
		held.due = due;
		held.k = k;
		duePrevious = due;
	}
	res.late = s.FramesLate();
	res.slips = s.FrameSlips();
	res.queue = s.FrameQueue();
	if (stepRefreshes > 0 && res.frames) {
		const auto Spread = [&](const int i) { return std::sqrt(std::max(squares[i] / res.frames - std::pow(sums[i] / res.frames, 2), 0.0)); };
		res.strayMs = Spread(0);
		res.strayEvenMs = Spread(1);
	}
	return res;
}

// ---- the made picture -----------------------------------------------------------------

#ifdef HAVE_ECHOSTORM
// EchoStorm's own synthesis on a Direct3D 12 device of its own: the picture at t between a
// and c (BGRA8), from vectors of c to a, without the marks, which the filter's port leaves out.
class COwnSynthRun
{
public:
	~COwnSynthRun()
	{
		m_orig.Shutdown();
		if (m_event) {
			CloseHandle(m_event);
		}
	}

	bool Init(std::string& error, int scale = 2)
	{
		D3D12_COMMAND_QUEUE_DESC qd = {};
		qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
		if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_dev)))
				|| FAILED(m_dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&m_queue)))
				|| FAILED(m_dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_alloc)))
				|| FAILED(m_dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_alloc, nullptr, IID_PPV_ARGS(&m_list)))
				|| FAILED(m_dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)))) {
			error = "no Direct3D 12 device and queue";
			return false;
		}
		m_list->Close();
		m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		m_orig.SetAnalysisScale(scale);
		if (!m_orig.Init(m_dev, [this](const char* s) { m_log = s; })) {
			error = "EchoStorm's own synthesis: " + m_log;
			return false;
		}
		return true;
	}

	bool Run(UINT W, UINT H, const std::vector<uint8_t>& a, const std::vector<uint8_t>& c, const std::vector<HALF>& v,
		float t, std::vector<uint8_t>& out)
	{
		bool ok = Tex(W, H, DXGI_FORMAT_B8G8R8A8_UNORM, false, m_a) && Tex(W, H, DXGI_FORMAT_B8G8R8A8_UNORM, false, m_c)
			&& Tex(W, H, DXGI_FORMAT_R16G16_FLOAT, false, m_v) && Tex(W, H, DXGI_FORMAT_B8G8R8A8_UNORM, true, m_out);
		D3D12_RESOURCE_DESC d = m_a->GetDesc();
		UINT64 bytes = 0;
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT colorFoot = {}, vecFoot = {};
		m_dev->GetCopyableFootprints(&d, 0, 1, 0, &colorFoot, nullptr, nullptr, &bytes);
		CComPtr<ID3D12Resource> upA, upC, upV, back;
		ok = ok && Buf(bytes, D3D12_HEAP_TYPE_UPLOAD, upA) && Buf(bytes, D3D12_HEAP_TYPE_UPLOAD, upC) && Buf(bytes, D3D12_HEAP_TYPE_READBACK, back);
		d = m_v->GetDesc();
		m_dev->GetCopyableFootprints(&d, 0, 1, 0, &vecFoot, nullptr, nullptr, &bytes);
		ok = ok && Buf(bytes, D3D12_HEAP_TYPE_UPLOAD, upV) && m_orig.Ensure(W, H);
		if (!ok) {
			return false;
		}
		BYTE* p = nullptr;
		for (auto [up, src] : { std::pair{ upA.p, &a }, std::pair{ upC.p, &c } }) {
			if (FAILED(up->Map(0, nullptr, (void**)&p))) {
				return false;
			}
			for (UINT y = 0; y < H; y++) {
				memcpy(p + colorFoot.Offset + (size_t)colorFoot.Footprint.RowPitch * y, src->data() + 4 * (size_t)W * y, 4 * (size_t)W);
			}
			up->Unmap(0, nullptr);
		}
		if (FAILED(upV->Map(0, nullptr, (void**)&p))) {
			return false;
		}
		for (UINT y = 0; y < H; y++) {
			memcpy(p + vecFoot.Offset + (size_t)vecFoot.Footprint.RowPitch * y, v.data() + 2 * (size_t)W * y, 2 * sizeof(HALF) * (size_t)W);
		}
		upV->Unmap(0, nullptr);

		m_alloc->Reset();
		m_list->Reset(m_alloc, nullptr);
		for (auto [tex, up, foot] : { std::tuple{ m_a.p, upA.p, &colorFoot }, std::tuple{ m_c.p, upC.p, &colorFoot }, std::tuple{ m_v.p, upV.p, &vecFoot } }) {
			Barrier(tex, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
			D3D12_TEXTURE_COPY_LOCATION dst = { tex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX };
			D3D12_TEXTURE_COPY_LOCATION src = { up, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT };
			src.PlacedFootprint = *foot;
			m_list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
			Barrier(tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		}
		const nr::OwnSynth::Target to = { m_out, t };
		const bool bOrig = m_orig.Record(m_list, 0, m_a, DXGI_FORMAT_B8G8R8A8_UNORM, m_c, DXGI_FORMAT_B8G8R8A8_UNORM, m_v,
			DXGI_FORMAT_B8G8R8A8_UNORM, &to, 1, 0, 203.0f, 0.6f, 0.0f, nullptr, 1.0f);
		Barrier(m_out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
		D3D12_TEXTURE_COPY_LOCATION dst = { back, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT };
		dst.PlacedFootprint = colorFoot;
		D3D12_TEXTURE_COPY_LOCATION src = { m_out, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX };
		m_list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
		Barrier(m_out, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		if (FAILED(m_list->Close())) {
			return false;
		}
		ID3D12CommandList* lists[] = { m_list };
		m_queue->ExecuteCommandLists(1, lists);
		m_queue->Signal(m_fence, ++m_fenceValue);
		if (m_fence->GetCompletedValue() < m_fenceValue) {
			m_fence->SetEventOnCompletion(m_fenceValue, m_event);
			WaitForSingleObject(m_event, INFINITE);
		}
		if (!bOrig || FAILED(back->Map(0, nullptr, (void**)&p))) {
			return false;
		}
		out.resize(4 * (size_t)W * H);
		for (UINT y = 0; y < H; y++) {
			memcpy(out.data() + 4 * (size_t)W * y, p + colorFoot.Offset + (size_t)colorFoot.Footprint.RowPitch * y, 4 * (size_t)W);
		}
		const D3D12_RANGE none = { 0, 0 };
		back->Unmap(0, &none);
		return true;
	}

private:
	bool Tex(UINT w, UINT h, DXGI_FORMAT f, bool bUav, CComPtr<ID3D12Resource>& out)
	{
		D3D12_HEAP_PROPERTIES hp = {};
		hp.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC d = {};
		d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		d.Width = w;
		d.Height = h;
		d.DepthOrArraySize = 1;
		d.MipLevels = 1;
		d.Format = f;
		d.SampleDesc.Count = 1;
		d.Flags = bUav ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
		out.Release();
		return SUCCEEDED(m_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d,
			bUav ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&out)));
	}
	bool Buf(UINT64 bytes, D3D12_HEAP_TYPE type, CComPtr<ID3D12Resource>& out)
	{
		D3D12_HEAP_PROPERTIES hp = {};
		hp.Type = type;
		D3D12_RESOURCE_DESC d = {};
		d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		d.Width = bytes;
		d.Height = 1;
		d.DepthOrArraySize = 1;
		d.MipLevels = 1;
		d.SampleDesc.Count = 1;
		d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		out.Release();
		return SUCCEEDED(m_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d,
			type == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&out)));
	}
	void Barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
	{
		D3D12_RESOURCE_BARRIER b = {};
		b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		b.Transition = { r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to };
		m_list->ResourceBarrier(1, &b);
	}

	CComPtr<ID3D12Device> m_dev;
	CComPtr<ID3D12CommandQueue> m_queue;
	CComPtr<ID3D12CommandAllocator> m_alloc;
	CComPtr<ID3D12GraphicsCommandList> m_list;
	CComPtr<ID3D12Fence> m_fence;
	UINT64 m_fenceValue = 0;
	HANDLE m_event = nullptr;
	nr::OwnSynth m_orig;
	std::string m_log;
	CComPtr<ID3D12Resource> m_a, m_c, m_v, m_out;
};
#endif

// A texture of 8-bit colour from BGRA bytes, that a shader reads and that is copied out of.
bool UploadBgra(ID3D11Device* dev, UINT W, UINT H, const std::vector<uint8_t>& bgra, Tex2D_t& tex)
{
	if (FAILED(tex.CheckCreate(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader))) {
		return false;
	}
	CComPtr<ID3D11DeviceContext> ctx;
	dev->GetImmediateContext(&ctx);
	ctx->UpdateSubresource(tex.pTexture, 0, nullptr, bgra.data(), 4 * W, 0);
	return true;
}

// Any texture's bytes, row after row, element size `bytes`.
bool ReadTexture(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, UINT bytes, std::vector<uint8_t>& out)
{
	D3D11_TEXTURE2D_DESC desc = {};
	tex->GetDesc(&desc);
	desc.Usage = D3D11_USAGE_STAGING;
	desc.BindFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	desc.MiscFlags = 0;
	CComPtr<ID3D11Texture2D> stage;
	if (FAILED(dev->CreateTexture2D(&desc, nullptr, &stage))) {
		return false;
	}
	ctx->CopyResource(stage, tex);
	D3D11_MAPPED_SUBRESOURCE mr = {};
	if (FAILED(ctx->Map(stage, 0, D3D11_MAP_READ, 0, &mr))) {
		return false;
	}
	out.resize((size_t)bytes * desc.Width * desc.Height);
	for (UINT y = 0; y < desc.Height; y++) {
		memcpy(out.data() + (size_t)bytes * desc.Width * y, (const uint8_t*)mr.pData + (size_t)mr.RowPitch * y, (size_t)bytes * desc.Width);
	}
	ctx->Unmap(stage, 0);
	return true;
}

// The picture moved by (sx, sy) pixels, bilinear, as BGRA bytes: what is at x was at x - s.
std::vector<uint8_t> Shifted(const std::vector<float>& rgba, int W, int H, double sx, double sy)
{
	std::vector<uint8_t> out(4 * (size_t)W * H);
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			const double fx = std::clamp(x - sx, 0.0, W - 1.0), fy = std::clamp(y - sy, 0.0, H - 1.0);
			const int x0 = (int)fx, y0 = (int)fy, x1 = std::min(x0 + 1, W - 1), y1 = std::min(y0 + 1, H - 1);
			const double ax = fx - x0, ay = fy - y0;
			for (int ch = 0; ch < 3; ch++) {
				auto at = [&](int xx, int yy) { return (double)rgba[4 * ((size_t)yy * W + xx) + ch]; };
				const double v = (1 - ay) * ((1 - ax) * at(x0, y0) + ax * at(x1, y0)) + ay * ((1 - ax) * at(x0, y1) + ax * at(x1, y1));
				out[4 * ((size_t)y * W + x) + (2 - ch)] = (uint8_t)std::clamp((int)std::lround(v * 255.0), 0, 255);
			}
			out[4 * ((size_t)y * W + x) + 3] = 255;
		}
	}
	return out;
}

// PSNR of two BGRA pictures (or RGBA against BGRA, with bSwap), on the colour channels,
// leaving a margin out where a moved picture runs out.
double PsnrBgra(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int W, int H, bool bSwap, int margin)
{
	double sum = 0;
	size_t n = 0;
	for (int y = margin; y < H - margin; y++) {
		for (int x = margin; x < W - margin; x++) {
			const size_t p = 4 * ((size_t)y * W + x);
			for (int ch = 0; ch < 3; ch++) {
				const double d = (double)a[p + ch] - (double)b[p + (bSwap ? 2 - ch : ch)];
				sum += d * d;
				n++;
			}
		}
	}
	const double mse = n ? sum / n : 0;
	return mse > 0 ? 10.0 * std::log10(255.0 * 255.0 / mse) : 99.0;
}

} // namespace

// DLSS 5 NR's working size at Auto (CNRWorkingSize), played against the times the manual gives for an
// RTX 4060 (README-DLSS5.md, A working size below the picture's): the network's by size and the rest of
// the chain's. No card and no DLL: the rule alone, fed as the renderer feeds it -- a picture's times
// known three pictures late, nothing at all for one left out, and the pictures lost counted: a
// picture that takes more than a frame to draw loses the next.
struct NRCard {
	double msPerMPixel;               // the network's, at the card's full clock
	double others100, othersBelow;    // the rest, at the full size and at one below it
	double clock = 1.0;               // times are so many times longer while no picture is lost
};

struct NRAutoResult { int first = 0, last = 0, changes = 0, settledAt = -1; unsigned lost = 0; };

static NRAutoResult PlayNRAuto(CNRWorkingSize& size, const NRCard& card, const UINT w, const UINT h, const double frameMs, const double madeMs, const int pictures, const int changeAt = -1, const double more = 0)
{
	NRAutoResult r;
	std::mt19937 rng(7);
	std::uniform_real_distribution<double> noise(-1.0, 1.0);
	size.SetFilm(w, h, frameMs, false);
	r.first = size.Percent();
	double extra = 0;
	std::deque<std::pair<double, double>> times;
	int drawn = 0, sinceLost = 0;
	for (int n = 0; n < pictures; n++) {
		if (n == changeAt) {
			extra = more;
			size.Again();
			size.SetFilm(w, h, frameMs, false);
		}
		const int p = size.Percent();
		const double full = card.msPerMPixel * w * h / 1e6 * p * p / 1e4, rest = (p < 100 ? card.othersBelow : card.others100) + extra;
		// Its driver raises the clock for a card that has no time left, and leaves it low otherwise.
		const double stretch = std::max(1.0, std::min(card.clock, 0.83 * frameMs / (full + rest)));
		const double network = full * stretch * (1.0 + 0.02 * noise(rng)), span = network + rest * stretch - CNRWorkingSize::kLeadMs + noise(rng);
		times.push_back({ span, network });
		const std::pair<double, double> known = times.size() > 3 ? times[times.size() - 4] : std::pair{ -1.0, -1.0 };
		size.SetFilm(w, h, frameMs, true);
		if (size.Add(known.first, known.second, madeMs, r.lost)) {
			r.changes++;
			r.lost += 7;   // the network starting over
			n += 7;
		}
		if (size.Settled() && r.settledAt < 0) {
			r.settledAt = n;
		}
		// drawn from the sample to the GPU being done, give or take what a desktop does; a frame at most
		if (frameMs > 0 && span + CNRWorkingSize::kLeadMs + madeMs + 6.0 * noise(rng) > 0.995 * frameMs) {
			r.lost++;
			n++;
			sinceLost = 0;
		}
		drawn++;
		sinceLost++;
	}
	r.last = size.Percent();
	return r;
}

static void RunNRAuto()
{
	Out("\n  DLSS 5 NR's working size at Auto, on the times an RTX 4060 took: started at, left at, changes, settled at picture, lost of 5000\n");
	const double f24 = 1000.0 / 24.0, f60 = 1000.0 / 60.0;
	const NRCard uhd = { 7.32, 10.9, 15.0 }, wide = { 7.13, 12.8, 11.1 }, hd = { 7.4, 9.0, 10.0 }, idle = { 7.4, 9.0, 10.0, 2.5 };
	const auto say = [](const char* what, const NRAutoResult& r, const bool ok) {
		Out("  %-62s %3d %% -> %3d %%, %d change(s), %d, %u\n", what, r.first, r.last, r.changes, r.settledAt, r.lost);
		Check(ok, what);
	};
	CNRWorkingSize::Forget();
	{
		CNRWorkingSize size;
		const NRAutoResult r = PlayNRAuto(size, uhd, 3840, 2160, f24, 0, 5000);
		say("a 3840x2160 film, half its pictures lost: 55 %, as by hand", r, r.first == 100 && r.last == 55 && r.changes <= 3 && r.lost < 60);
		CNRWorkingSize next;
		const NRAutoResult again = PlayNRAuto(next, uhd, 3840, 2160, f24, 0, 5000);
		say("the same size of film after it, begun where it was left", again, again.first == 55 && again.last == 55 && !again.changes);
		CNRWorkingSize other;
		const NRAutoResult o = PlayNRAuto(other, wide, 3840, 1600, f24, 0, 5000);
		say("a 3840x1600 film after it, begun near its own", o, o.first >= 60 && o.first <= 75 && o.last >= 65 && o.last <= 75 && o.changes <= 2);
	}
	CNRWorkingSize::Forget();
	{
		CNRWorkingSize size;
		const NRAutoResult r = PlayNRAuto(size, wide, 3840, 1600, f24, 0, 5000);
		say("a 3840x1600 film first: 70 %, 75 having played as well", r, r.first == 100 && (r.last == 70 || r.last == 75) && r.changes <= 2);
	}
	CNRWorkingSize::Forget();
	{
		CNRWorkingSize size;
		const NRAutoResult r = PlayNRAuto(size, hd, 1920, 1080, f24, 0, 5000);
		say("a 1080p film: whole", r, r.last == 100 && !r.changes);
		CNRWorkingSize low;
		const NRAutoResult l = PlayNRAuto(low, idle, 1920, 1080, f24, 0, 5000);
		say("the same on a card its driver leaves at a low clock: whole", l, l.last == 100 && !l.changes);
		const NRAutoResult heavy = PlayNRAuto(size, hd, 1920, 1080, f24, 0, 5000, 300, 24.0);
		say("the first, the chain 24 ms heavier while it plays", heavy, heavy.last < 100 && heavy.last >= 50 && heavy.changes <= 3);
		const NRAutoResult light = PlayNRAuto(size, hd, 1920, 1080, f24, 0, 5000, 300, 0.0);
		say("and light again: larger, once", light, light.last == 100 && light.changes == 1);
	}
	CNRWorkingSize::Forget();
	{
		CNRWorkingSize size;
		const NRAutoResult r = PlayNRAuto(size, hd, 1920, 1080, f60, 0, 5000);
		say("a 1080p film at 60 fps: no room, the smallest", r, r.last == 50 && r.changes <= 3);
	}
	CNRWorkingSize::Forget();
	{
		CNRWorkingSize size;
		const NRAutoResult r = PlayNRAuto(size, hd, 1920, 1080, f24, 18.0, 5000);
		say("a 1080p film, 18 ms of pictures made a frame", r, r.last < 100 && r.last >= 60 && r.changes <= 3);
	}
	CNRWorkingSize::Forget();
	{
		// The frame generation's shortfalls, none of the film's pictures lost: heeded where the times say a
		// smaller network would do, and left alone where they say it is not the network's fault.
		const auto shorts = [&](const double spanMs, const double networkMs, const double madeMs) {
			CNRWorkingSize size;
			size.SetFilm(1920, 800, f24, true);
			unsigned n = 0;
			for (int i = 0; i < 1000; i++) {
				const double scale = size.Percent() * size.Percent() / 10000.0;
				const double network = networkMs * scale, all = spanMs - networkMs + network;
				n += all + madeMs > f24 ? 1 : 0;
				size.Add(all, network, madeMs, 0, n);
			}
			return size.Percent();
		};
		const int smaller = shorts(36.0, 17.0, 11.9), kept = shorts(20.0, 9.0, 9.0);
		Out("  no picture lost, one in every interval short of a made frame: %d %%; none short: %d %%\n", smaller, kept);
		Check(smaller < 100 && smaller >= 50 && kept == 100, "the made frames' shortfalls make the network smaller, and only those");
	}
	CNRWorkingSize::Forget();
	{
		CNRWorkingSize size;
		const NRAutoResult r = PlayNRAuto(size, uhd, 3840, 2160, 0, 0, 500);
		say("render ahead off, nothing watched: whole", r, r.first == 100 && r.last == 100 && !r.changes);
	}
	CNRWorkingSize::Forget();
	{
		// A film whose fields come and go keeps the shorter frame once a picture has said it; one that
		// stops being doubled for good is given its own again by the setting applied (Again).
		CNRWorkingSize size;
		size.SetFilm(1920, 1080, f24 / 2, false);
		const bool bType = size.SetFilm(1920, 1080, f24, true) || true;
		bool bMoved = false;
		size.SetFilm(1920, 1080, f24 / 2, true);
		for (int i = 0; i < 50; i++) {
			bMoved = size.SetFilm(1920, 1080, i % 2 ? f24 : f24 / 2, true) || bMoved;
		}
		Check(bType && !bMoved && !size.Settled(), "a film whose fields come and go is not begun again at each");
	}
	CNRWorkingSize::Forget();
}

// The frames a generator comes short of, played against the judge that leaves it (CShortFrames): a film on
// a screen, its interval's pictures but one made, and of those the ones shortOf says at their moment.
// Returns when it was left, in seconds; negative, never in the two minutes.
template <typename F>
static double PlayShorts(const double fps, const double hz, const unsigned of, const unsigned in, F&& shortOf)
{
	CShortFrames shorts;
	for (int i = 0; i < (int)(120 * fps); i++) {
		const int shown = (int)std::floor((i + 1) * hz / fps) - (int)std::floor(i * hz / fps);
		for (int k = 1; k < shown; k++) {
			const double at = (i + (double)k / shown) / fps;
			shorts.Add(1, shortOf(at) ? 1 : 0, 0, (unsigned long long)(at * 1000.0));
		}
		if (shorts.TooMany(of, in)) {
			return (i + 1) / fps;
		}
	}
	return -1.0;
}

static void RunShortFrames()
{
	Out("\n  Frames short: a generator left for a cheaper one, by what the GPU does (RIFE's limit, one in 24, and the others', one in eight)\n");
	struct Screen { double fps, hz; };
	static const Screen screens[] = { { 24000.0 / 1001.0, 60 }, { 24000.0 / 1001.0, 120 }, { 30000.0 / 1001.0, 120 }, { 60, 120 }, { 24000.0 / 1001.0, 240 } };
	for (const unsigned in : { 24u, 8u }) {
		for (const Screen& sc : screens) {
			// Held up once, for up to a second, whenever it falls in the stretches.
			double left = -1;
			for (const double ms : { 50.0, 130.0, 250.0, 500.0, 900.0 }) {
				for (double from = 5; from < 12 && left < 0; from += 0.13) {
					left = PlayShorts(sc.fps, sc.hz, 1, in, [&](const double at) { return at >= from && at < from + ms / 1000.0; });
				}
			}
			// The same 130 ms every five seconds: a driver's, not the generator's.
			const double often = PlayShorts(sc.fps, sc.hz, 1, in, [](const double at) { return std::fmod(at, 5.0) < 0.130; });
			// Twice the limit short, evenly: this GPU has not the time.
			unsigned n = 0;
			const double slow = PlayShorts(sc.fps, sc.hz, 1, in, [&](double) { return ++n % (in / 2) == 0; });
			// As much from the tenth second on: the scene, or the GPU, got heavier.
			n = 0;
			const double later = PlayShorts(sc.fps, sc.hz, 1, in, [&](const double at) { return at >= 10 && ++n % (in / 2) == 0; });
			// Half the limit, evenly: kept.
			n = 0;
			const double near_ = PlayShorts(sc.fps, sc.hz, 1, in, [&](double) { return ++n % (in * 2) == 0; });
			const double stretch = std::max(1.0, CShortFrames::kFrames / (sc.hz - sc.fps));
			Out("  one in %2u, %.3f fps at %3.0f Hz: held up once %s, 130 ms every 5 s %s, too slow left after %.1f s, from the 10th second %.1f, half of that %s\n",
				in, sc.fps, sc.hz, left < 0 ? "kept" : "LEFT", often < 0 ? "kept" : "LEFT", slow, later, near_ < 0 ? "kept" : "LEFT");
			Check(left < 0 && often < 0 && near_ < 0, "a generator held up now and then is kept");
			Check(slow > 0 && slow < 4.5 * stretch + 0.5 && later > 10 && later < 10 + 4.5 * stretch + 0.5, "one that has not the time is left within its four stretches");
		}
	}
	// A GPU that gets few of them done at all: 12 pictures a second, a frame and a half each, none in time.
	CShortFrames few;
	double left = -1;
	for (int i = 0; i < 1000 && left < 0; i++) {
		few.Add(1, 1, 0, (unsigned long long)(i * 1000.0 / 18.0));
		left = few.Hopeless(CShortFrames::kBad) ? i / 18.0 : -1;
	}
	Out("  none in time of 18 a second: hopeless after %.1f s\n", left);
	Check(left > 0 && left < 7.0, "none in time is said within three stretches of two seconds");

	// A film fallen behind: its first pictures take the GPU 90 ms each, and the others less than they last.
	// Told when the GPU will be done, the schedule leaves out the frames that could not be there and is in step
	// again; by the clock alone, it was left presenting them late for the whole film.
	struct Behind { const char* name; double frameMs, periodMs, draw; };
	static const Behind behind[] = {
		{ "23.976@60, 33 ms a picture", 1001.0 / 24.0, 1000.0 / 60.0, 33 },
		{ "23.976@120, 30 ms a picture", 1001.0 / 24.0, 1000.0 / 120.0, 30 },
		{ "25@60, 35 ms a picture", 40.0, 1000.0 / 60.0, 35 },
		{ "30@120, 25 ms a picture", 1000.0 / 30.0, 1000.0 / 120.0, 25 },
	};
	for (const Behind& b : behind) {
		const auto draw = [&](const int k) { return k >= 130 && k < 160 ? 90.0 : b.draw; };
		const FramesResult told = RunFrames(b.frameMs, b.periodMs, 1, 1200, 0, -1, 0, false, 0, 0, 0, draw, true);
		const FramesResult not_ = RunFrames(b.frameMs, b.periodMs, 1, 1200, 0, -1, 0, false, 0, 0, 0, draw, false);
		Out("  %-30s held up for 30 pictures, %u left out: of the last hundred's frames, %3u late, %3u waited for, %2u short; by the clock alone %3u and %3u\n",
			b.name, told.leftOut, told.lateAtEnd, told.waitedAtEnd, told.shortAtEnd, not_.lateAtEnd, not_.waitedAtEnd);
		Check(told.lateAtEnd == 0 && told.shortAtEnd == 0, b.name);
	}

	// The way back into step (CCatchUp): a film behind by so many frames of it, each picture left out giving
	// one back, and a GPU that loses so much of a frame on each picture drawn.
	struct Case { const char* name; double behind, loses; int most; bool spent; };
	static const Case cases[] = {
		{ "in step", 0.0, 0.0, 0, false },
		{ "behind by nine tenths of a frame, the GPU keeping up", 0.9, 0.0, 1, false },
		{ "behind by two and a half", 2.5, 0.0, 3, false },
		{ "keeping up but for a twentieth of a frame a picture", 0.0, 0.05, 45, false },
		{ "a GPU that takes half as long again as it has", 0.0, 0.5, 25, true },
	};
	for (const Case& c : cases) {
		CCatchUp catchUp;
		double behind = c.behind;
		int out = 0, shorts = 0, lastShort = -1;
		bool spent = false;
		for (int i = 0; i < 800; i++) {
			const bool bShort = behind > 0.25;
			shorts += bShort;
			lastShort = bShort ? i : lastShort;
			if (catchUp.Picture(bShort)) {
				behind = std::max(-0.75, behind - 1.0);   // in step, its frames are called some 30 to 44 ms before they are late
				out++;
			}
			behind += c.loses;
			spent = spent || catchUp.Spent();
		}
		Out("  %-58s %2d of 800 pictures left out, %3d short of a frame, the last at %3d%s\n", c.name, out, shorts, lastShort, spent ? ", given up" : "");
		Check(out <= c.most && spent == c.spent && (c.loses > 0 || lastShort < 12), c.name);
	}
}

// A film without the frame generation on a GPU that takes drawMs a picture, one after the other: how many are
// shown a second, and the longest one stays. bLeave, a sample whose refresh has gone by while the GPU is at
// the one before is not drawn (CPresentSchedule::Gone), as the renderer has it; without it, drawn and left out.
struct HeavyResult { double shown = 0, longestMs = 0; unsigned wasted = 0, undrawn = 0; };
static HeavyResult PlayHeavy(const double fps, const double hz, const double drawMs, const bool bLeave)
{
	CPresentSchedule s;
	LARGE_INTEGER f;
	QueryPerformanceFrequency(&f);
	const double tpm = f.QuadPart / 1000.0, periodMs = 1000.0 / hz, frameMs = 1000.0 / fps;
	const long long t0 = 10000000000LL;
	const auto refreshTime = [&](const long long r) { return t0 + (long long)(r * periodMs * tpm); };
	const auto refreshIndex = [&](const long long tick) { return (double)(tick - t0) / (periodMs * tpm); };
	std::vector<std::pair<unsigned, long long>> shown;
	unsigned id = 0, lastId = 0;
	long long lastRefresh = 0, reported = -1, gpuFree = 0, now = refreshTime(2);
	const auto seeUntil = [&](const long long tick) {
		for (long long r = reported + 1; r <= (long long)std::floor(refreshIndex(tick)); r++) {
			while (!shown.empty() && shown.front().second <= r) {
				lastId = shown.front().first;
				lastRefresh = shown.front().second;
				shown.erase(shown.begin());
			}
			DXGI_FRAME_STATISTICS st = {};
			st.PresentCount = lastId;
			st.PresentRefreshCount = 1000 + (unsigned)lastRefresh;
			st.SyncRefreshCount = 1000 + (unsigned)r;
			st.SyncQPCTime.QuadPart = refreshTime(r);
			s.Seen(lastId, st, periodMs);
			reported = r;
		}
	};
	seeUntil(now);
	HeavyResult res;
	std::vector<long long> on;
	bool bSkip = false;
	const int pictures = (int)(40 * fps);
	CRenderAhead ahead;   // how early the pictures are asked for, as the filter learns it
	ahead.AddLatency(3, periodMs, frameMs);
	for (int k = 0; k < pictures; k++) {
		const long long due = refreshTime(40) + (long long)(k * frameMs * tpm);
		now = std::max(now + (long long)(0.4 * tpm), due - (long long)((CRenderAhead::kRendererAllowanceMs + ahead.GetAhead() / 10000.0) * tpm));
		seeUntil(now);
		if (bSkip) {
			bSkip = false;
			s.LeftOut();
			res.undrawn++;
			continue;
		}
		if (bLeave && gpuFree > now && s.Gone(now, due, frameMs)) {
			s.LeftOut();
			res.undrawn++;
			continue;
		}
		const long long start = now;
		gpuFree = std::max(gpuFree, now) + (long long)(drawMs * tpm);
		now += (long long)(0.3 * tpm);
		const CPresentSchedule::Plan plan = s.Choose(now, due, frameMs, ahead.MaxLatencyMs());
		bSkip = plan.bSkipNext;
		const double leadMs = plan.bValid ? (plan.tickDue - plan.tickWanted) / tpm : periodMs;
		if (plan.bValid && plan.bDrop) {
			ahead.AddLatency(0.3, leadMs, frameMs);
			res.wasted++;
			continue;
		}
		const long long called = now = std::max(now, plan.bValid ? plan.tickCall : now);
		ahead.AddLatency((std::min(gpuFree, now) - start) / tpm, leadMs, frameMs);
		// Two may wait; the third Present returns as the first of them is taken.
		if (on.size() >= 2) {
			now = std::max(now, refreshTime(on[on.size() - 2]));
		}
		const long long r = std::max(on.empty() ? 0LL : on.back() + 1, (long long)std::ceil(refreshIndex(std::max(now, gpuFree))));
		on.push_back(r);
		shown.push_back({ ++id, r });
		s.Presented(id, plan, called, (now - called) / tpm, gpuFree <= called);
	}
	const size_t from = on.size() / 4;
	for (size_t i = from + 1; i < on.size(); i++) {
		res.longestMs = std::max(res.longestMs, (on[i] - on[i - 1]) * periodMs);
	}
	res.shown = on.size() > from + 1 ? (on.size() - 1 - from) * 1000.0 / ((on.back() - on[from]) * periodMs) : 0;
	return res;
}

static void RunHeavyFilm()
{
	Out("\n  Pictures that take the GPU longer than they last, without the frame generation: shown a second, the longest stay, drawn for nothing\n");
	struct Film { double fps, hz, draw, least; };
	static const Film films[] = { { 60, 60, 24, 41 }, { 60, 60, 40, 24.5 }, { 50, 50, 26, 38 }, { 60, 120, 24, 41 }, { 24, 24, 50, 19.5 },
		{ 24, 60, 50, 19.5 }, { 30, 120, 40, 24.5 }, { 24, 60, 30, 23.9 }, { 25, 25, 33, 24.9 }, { 60, 60, 12, 59.9 }, { 25, 50, 36, 24.9 } };
	for (const Film& m : films) {
		const HeavyResult now = PlayHeavy(m.fps, m.hz, m.draw, true), before = PlayHeavy(m.fps, m.hz, m.draw, false);
		Out("  %2.0f fps at %2.0f Hz, %2.0f ms a picture: %5.1f a second, %3.0f ms, %4u; drawn whatever their refresh %5.1f, %3.0f ms, %4u\n",
			m.fps, m.hz, m.draw, now.shown, now.longestMs, now.wasted, before.shown, before.longestMs, before.wasted);
		Check(now.shown >= m.least && now.shown >= before.shown - 0.5, "a GPU behind shows what it has the time for");
	}
}

static int RunCadence()
{
	Head("Cadence slips: the schedule against a simulated screen");
	g_report = _wfopen(L"temporal_results_cadence.txt", L"w");
	const double f23 = 1000.0 * 1001.0 / 24000.0, f29 = 1000.0 * 1001.0 / 30000.0, f59 = 1000.0 * 1001.0 / 60000.0;
	const double p60 = 1000.0 / 60.0;
	const int n = 24 * 120;   // two minutes at 23.976
	std::set<int> none, cuts, rareCuts;
	for (int k = 50; k < 20000; k += 97) {
		cuts.insert(k);       // a cut every ~4 s at 23.976
	}
	for (int k = 50; k < 20000; k += 700) {
		rareCuts.insert(k);   // every ~29 s: the slips between are forced
	}
	using CS = CPresentSchedule;
	Out("  film@screen, setting: refreshes between drawn pictures (1-4), slips on a cut / forced / made,\n"
		"  repeated and dropped pictures, the earliest and latest a picture is shown against its time\n");
	const CadenceResult off = RunSchedule(f23, p60, CS::CadenceSlipsWhereTheyFall, none, n);
	ReportSchedule("23.976@60 where they fall", off, off.gaps[2] + off.gaps[3] > 0 && off.gaps[4] == 0 && off.slipsForced == 0);
	const CadenceResult oc = RunSchedule(f23, p60, CS::CadenceSlipsOnCut, cuts, n);
	ReportSchedule("23.976@60 on a cut, cuts every 4 s", oc,
		oc.slipsOnCut >= 10 && oc.slipsForced == 0 && oc.gaps[4] == 0 && oc.worstEarlyMs > -13.0 && oc.worstLateMs < 13.0);
	const CadenceResult rc = RunSchedule(f23, p60, CS::CadenceSlipsOnCut, rareCuts, n);
	ReportSchedule("23.976@60 on a cut, cuts every 29 s", rc, rc.slipsForced > 0 && rc.made == 0 && rc.gaps[4] == 0 && rc.worstEarlyMs > -13.0 && rc.worstLateMs < 13.0);
	const CadenceResult rm = RunSchedule(f23, p60, CS::CadenceSlipsOnCutOrMade, rareCuts, n);
	ReportSchedule("23.976@60 on a cut else made, cuts every 29 s", rm, rm.slipsForced > 0 && rm.made == rm.slipsForced && rm.worstEarlyMs > -13.0);
	const CadenceResult nm = RunSchedule(f23, p60, CS::CadenceSlipsOnCutOrMade, none, n);
	ReportSchedule("23.976@60 on a cut else made, no cuts", nm, nm.slipsForced >= 10 && nm.made == nm.slipsForced);
	// A made picture that the time a 2 leaves would not see ready (8 ms to draw the picture
	// after it, 40 to make it): its slip on the 3 before, the 3 made a 4. A 4 takes a whole
	// refresh where a 3,3 takes half: half as many slips, every 16.7 s.
	const CadenceResult m3 = RunSchedule(f23, p60, CS::CadenceSlipsOnCutOrMade, none, n, 0, 40.0);
	ReportSchedule("23.976@60 else made, 40 ms: on a 3", m3, m3.slipsForced >= 6 && m3.made == m3.slipsForced
		&& m3.gaps[4] == m3.made && m3.worstEarlyMs > -13.0 && m3.worstLateMs < 13.0);
	// DXGI's count going astray, its times right, as it did in MPC-HC at 60 Hz: losing a
	// refresh five times in a second and keeping the offset (full screen), losing two and
	// taking them back on one refresh (a window). The same pictures on the same refreshes
	// as with a count that keeps up.
	{
		const CadenceResult kept = RunSchedule(f23, p60, CS::CadenceSlipsOnCutOrMade, rareCuts, n);
		const std::map<long long, int> lost = { { 3000, -1 }, { 3018, -1 }, { 3038, -1 }, { 3047, -1 }, { 3063, -1 } };
		const std::map<long long, int> back = { { 3000, -1 }, { 3001, -1 }, { 3240, 2 } };
		for (const auto& [name, glitch] : { std::pair{ "23.976@60 else made, DXGI's count losing 5 refreshes", &lost },
				std::pair{ "23.976@60 else made, DXGI's count losing 2 and back", &back } }) {
			const CadenceResult astray = RunSchedule(f23, p60, CS::CadenceSlipsOnCutOrMade, rareCuts, n, 0, 0, *glitch);
			bool same = true;
			for (int g = 0; g < 8; g++) {
				same = same && kept.gaps[g] == astray.gaps[g];
			}
			ReportSchedule(name, astray, same && astray.slipsOnCut == kept.slipsOnCut && astray.slipsForced == kept.slipsForced
				&& astray.made == kept.made && astray.repeated == 0 && astray.dropped == 0
				&& astray.worstEarlyMs > -13.0 && astray.worstLateMs < 13.0);
		}
	}
	{
		// DXGI's times late, its count right, as a window composed by the desktop gave them:
		// a third of them 1 to 16 ms after their refresh, in runs. And the refreshes
		// themselves moved by 5 ms, which the grid has to follow.
		std::map<long long, double> late;
		unsigned h = 12345;
		for (long long r = 600; r < 7000; r++) {
			h = h * 1103515245u + 12345u;
			if ((h >> 16) % 10 < 3) {
				late[r] = 1.0 + (double)((h >> 8) % 1500) / 100.0;
			}
		}
		const CadenceResult kept = RunSchedule(f23, p60, CS::CadenceSlipsOnCutOrMade, rareCuts, n);
		const CadenceResult r = RunSchedule(f23, p60, CS::CadenceSlipsOnCutOrMade, rareCuts, n, 0, 0, {}, late);
		bool same = true;
		for (int g = 0; g < 8; g++) {
			same = same && kept.gaps[g] == r.gaps[g];
		}
		ReportSchedule("23.976@60 else made, DXGI's times late, its count right", r, same
			&& r.slipsOnCut == kept.slipsOnCut && r.slipsForced == kept.slipsForced && r.made == kept.made
			&& r.repeated == 0 && r.dropped == 0 && r.worstEarlyMs > -13.0 && r.worstLateMs < 13.0);
		const CadenceResult moved = RunSchedule(f23, p60, CS::CadenceSlipsOnCutOrMade, rareCuts, n, 0, 0, {}, {}, 3000, 5.0);
		ReportSchedule("23.976@60 else made, the refreshes moved by 5 ms", moved,
			moved.repeated == 0 && moved.dropped <= 1 && moved.gaps[1] == 0 && moved.worstLateMs < 18.0 && moved.worstEarlyMs > -18.0);
	}
	{
		// A count that goes back is another count: the schedule starts again (Reset), and the
		// film has to go on from there.
		const std::map<long long, int> backwards = { { 3000, -2 } };
		const CadenceResult r = RunSchedule(f23, p60, CS::CadenceSlipsOnCutOrMade, rareCuts, n, 0, 0, backwards);
		ReportSchedule("23.976@60 else made, DXGI's count going back 1", r, r.dropped <= 2 && r.worstLateMs < 30.0);
	}
	// One that a 3 would not see ready either: the slips on a 2, as ever.
	const CadenceResult m9 = RunSchedule(f23, p60, CS::CadenceSlipsOnCutOrMade, none, n, 0, 60.0);
	ReportSchedule("23.976@60 else made, 60 ms: on a 2", m9, m9.slipsForced >= 10 && m9.gaps[4] == 0);
	// And with cuts every 4 s, the slips on them, whatever a made picture would take.
	const CadenceResult c3 = RunSchedule(f23, p60, CS::CadenceSlipsOnCutOrMade, cuts, n, 0, 40.0);
	ReportSchedule("23.976@60 else made, 40 ms, cuts every 4 s", c3, c3.slipsOnCut >= 10 && c3.slipsForced == 0 && c3.gaps[4] == 0);

	const CadenceResult o29 = RunSchedule(f29, p60, CS::CadenceSlipsWhereTheyFall, none, 30 * 120);
	ReportSchedule("29.97@60 where they fall", o29, o29.slipsForced == 0 && o29.slipsOnCut == 0);
	const CadenceResult c29 = RunSchedule(f29, p60, CS::CadenceSlipsOnCut, cuts, 30 * 120);
	ReportSchedule("29.97@60 on a cut", c29, c29.slipsOnCut >= 5 && c29.slipsForced == 0 && c29.worstEarlyMs > -17.5);
	const CadenceResult m29 = RunSchedule(f29, p60, CS::CadenceSlipsOnCutOrMade, none, 30 * 120);
	ReportSchedule("29.97@60 else made, no cuts", m29, m29.slipsForced >= 5 && m29.made == m29.slipsForced);
	const CadenceResult o59 = RunSchedule(f59, p60, CS::CadenceSlipsWhereTheyFall, none, 60 * 120);
	ReportSchedule("59.94@60 where they fall", o59, o59.slipsForced == 0 && o59.slipsOnCut == 0);
	const CadenceResult c59 = RunSchedule(f59, p60, CS::CadenceSlipsOnCut, cuts, 60 * 120);
	ReportSchedule("59.94@60 on a cut", c59, c59.slipsOnCut >= 5 && c59.slipsForced == 0);
	const CadenceResult m59 = RunSchedule(f59, p60, CS::CadenceSlipsOnCutOrMade, none, 60 * 120);
	ReportSchedule("59.94@60 else made, no cuts", m59, m59.slipsForced >= 5 && m59.made == m59.slipsForced);

	// Those it leaves alone: the same with the setting as without.
	for (const double fps : { 24.0, 25.0, 30.0 }) {
		const CadenceResult a = RunSchedule(1000.0 / fps, p60, CS::CadenceSlipsWhereTheyFall, cuts, (int)(fps * 60));
		const CadenceResult b = RunSchedule(1000.0 / fps, p60, CS::CadenceSlipsOnCutOrMade, cuts, (int)(fps * 60));
		const bool same = a.gaps[1] == b.gaps[1] && a.gaps[2] == b.gaps[2] && a.gaps[3] == b.gaps[3] && a.gaps[4] == b.gaps[4]
			&& b.slipsOnCut == 0 && b.slipsForced == 0 && b.made == 0;
		const std::string name = std::format("{:.0f}@60 the same with the setting", fps);
		ReportSchedule(name.c_str(), b, same);
	}
	// A film at the screen's own rate, its clock drifting against the screen's both ways
	// (300 ppm, to see it in two minutes): a picture more owed, a repeat; one less, a drop.
	const CadenceResult nf = RunSchedule(f23, f23, CS::CadenceSlipsWhereTheyFall, none, n, 300);
	ReportSchedule("23.976@23.976 +300 ppm where it falls (a repeat)", nf, nf.repeated == 1);
	const CadenceResult nc = RunSchedule(f23, f23, CS::CadenceSlipsOnCut, cuts, n, 300);
	ReportSchedule("23.976@23.976 +300 ppm, the repeat on a cut", nc, nc.slipsOnCut == 1 && nc.slipsForced == 0 && nc.repeated == 0);
	const CadenceResult ns = RunSchedule(f23, f23, CS::CadenceSlipsOnCut, cuts, n, -300);
	ReportSchedule("23.976@23.976 -300 ppm, the drop on a cut", ns, ns.slipsOnCut == 1 && ns.dropped == 1);
	const CadenceResult nm2 = RunSchedule(f23, f23, CS::CadenceSlipsOnCutOrMade, none, n, 300);
	ReportSchedule("23.976@23.976 +300 ppm, no cut: a made picture", nm2, nm2.slipsForced == 1 && nm2.made == 1);
	const CadenceResult nd2 = RunSchedule(f23, f23, CS::CadenceSlipsOnCutOrMade, none, n, -300);
	ReportSchedule("23.976@23.976 -300 ppm, no cut: a drop stays one", nd2, nd2.dropped == 1 && nd2.made == 0);

	// A refresh the system misses, its picture replaced by the next: one hitch, and every other
	// picture on the refresh it would have had. The schedule counts it, and still knows the flips held
	// back once in 1.024 s from misses that come as they please.
	{
		const std::set<long long> few = { 400, 1111, 1950 };
		for (const auto& [name, fr, pe, step] : { std::tuple("23.976@23.976, three refreshes missed", f23, f23, 1), std::tuple("60@60, three refreshes missed", p60, p60, 1),
				std::tuple("30@60, three refreshes missed", 1000.0 / 30.0, p60, 2) }) {
			std::set<long long> at;
			for (const long long r : few) {
				at.insert(r / step * step);
			}
			CadenceResult a = RunSchedule(fr, pe, CS::CadenceSlipsWhereTheyFall, none, 2400, 0, 0, {}, {}, -1, 0, {});
			CadenceResult b = RunSchedule(fr, pe, CS::CadenceSlipsWhereTheyFall, none, 2400, 0, 0, {}, {}, -1, 0, at);
			const bool ok = b.gaps[2 * step] - a.gaps[2 * step] == b.late && b.late >= 1 && b.late <= 3 && b.gaps[1] + b.gaps[3] == a.gaps[1] - (step == 1 ? 2 * b.late : 0) + a.gaps[3]
				&& b.dropped == a.dropped && b.repeated == a.repeated && b.stuck == 0 && std::abs(b.worstLateMs - a.worstLateMs) < 0.01;
			ReportSchedule(name, b, ok);
		}
		std::set<long long> held;
		for (double at = 600; at < 2300; at += 1024.0 / f23) {
			held.insert((long long)at);
		}
		const CadenceResult h = RunSchedule(f23, f23, CS::CadenceSlipsWhereTheyFall, none, 2400, 0, 0, {}, {}, -1, 0, held);
		ReportSchedule("23.976@23.976, a flip held back every 1.024 s", h, h.stuck >= 1 && h.late == held.size());
	}

	// Where the renderer watches for cuts at all, copying every picture out and measuring it:
	// only where slips come often enough to be seen (kSlipsOften). Every picture of the run's
	// second half watched where they do, none where a whole step owes a slip once an hour.
	struct Watch { const char* name; double frameMs, periodMs, ppm; bool bWanted; };
	const double p24 = 1000.0 / 24.0, p120 = 1000.0 / 120.0, p144 = 1000.0 / 144.0, p5994 = 1000.0 * 1001.0 / 60000.0;
	const Watch watch[] = {
		{ "23.976@60 watched", f23, p60, 0, true },
		{ "29.97@60 watched", f29, p60, 0, true },
		{ "59.94@60 watched", f59, p60, 0, true },
		{ "23.976@24 watched (a slip every 42 s)", f23, p24, 0, true },
		{ "24@23.976 watched (a drop every 42 s)", p24, f23, 0, true },
		{ "23.976@120 watched", f23, p120, 0, true },
		{ "23.976@144 watched", f23, p144, 0, true },
		{ "24@60 not watched (3:2 exactly)", p24, p60, 0, false },
		{ "23.976@59.94 not watched (3:2 exactly)", f23, p5994, 0, false },
		{ "25@50 not watched", 40.0, 20.0, 0, false },
		{ "60@60 not watched", p60, p60, 0, false },
		{ "24@120 not watched", p24, p120, 0, false },
		{ "23.976@23.976 +50 ppm not watched", f23, f23, 50, false },
	};
	for (const Watch& w : watch) {
		const CadenceResult r = RunSchedule(w.frameMs, w.periodMs, CS::CadenceSlipsOnCut, none, (int)(60000.0 / w.frameMs), w.ppm);
		Out("  %-50s %u of %u pictures watched\n", w.name, r.watched, r.later);
		Check(w.bWanted ? r.later > 0 && r.watched == r.later : r.watched == 0, w.name);
	}

	// The same as a film starts, its rate measured on times rounded to the millisecond: a 24 fps film
	// on a 60Hz screen looks like a 23.976 one on a picture or two of its first ones, and must not be
	// taken for it; one that owes hiccups is known within three seconds. On this machine's 59.997Hz too.
	{
		const double p59997 = 1000.0 / 59.997;
		const Watch start[] = {
			{ "23.976@60 measured", f23, p60, 0, true },
			{ "23.976@59.997 measured", f23, p59997, 0, true },
			{ "29.97@59.997 measured", f29, p59997, 0, true },
			{ "59.94@59.997 measured", f59, p59997, 0, true },
			{ "24@60 measured", p24, p60, 0, false },
			{ "24@59.997 measured", p24, p59997, 0, false },
			{ "25@60 measured", 40.0, p60, 0, false },
			{ "25@59.997 measured", 40.0, p59997, 0, false },
			{ "30@59.997 measured", 1000.0 / 30.0, p59997, 0, false },
		};
		for (const Watch& w : start) {
			const int count = (int)(60000.0 / w.frameMs);
			const CadenceResult r = RunSchedule(w.frameMs, w.periodMs, CS::CadenceSlipsOnCut, none, count, 0, 0, {}, {}, -1, 0, {}, true);
			Out("  %-50s %s\n", w.name, r.firstWatched < 0 ? "never watched" : std::format("watched from picture {}", r.firstWatched).c_str());
			Check(w.bWanted ? r.firstWatched >= CS::kSlipsSure - 1 && r.firstWatched * w.frameMs < 3000.0 && r.watched == r.later : r.firstWatched < 0,
				std::format("{}: {}", w.name, w.bWanted ? "watched within three seconds, and to the end" : "never watched").c_str());
		}
	}

	// The frame generation's schedule: five minutes of each film on each screen.
	{
		const double f25 = 40.0, f24 = 1000.0 / 24.0, p50 = 20.0, p100 = 10.0;
		const double p90 = 1000.0 / 90.0, p240 = 1000.0 / 240.0, p30 = 1000.0 / 30.0, p72 = 1000.0 / 72.0, p48 = 1000.0 / 48.0;
		struct Case { const char* name; double frameMs, periodMs; int every; double ppm; int slips; double drawn; };
		const Case cases[] = {
			{ "24@30", f24, p30, 1, 0, 0, 19 },
			{ "23.976@30", f23, p30, 1, 0, 36, 18 },
			{ "24@48", f24, p48, 1, 0, 0, 49 },
			{ "23.976@48", f23, p48, 1, 0, 14, 45 },
			{ "24@50", f24, p50, 1, 0, 0, 0 },
			{ "23.976@50", f23, p50, 1, 0, 0, 0 },
			{ "25@50", f25, p50, 1, 0, 0, 49 },
			{ "25@50 +30 ppm", f25, p50, 1, 30, 0, 49 },
			{ "25@50 -30 ppm", f25, p50, 1, -30, 0, 49 },
			{ "25@50 +300 ppm", f25, p50, 1, 300, 4, 45 },
			{ "25@50 -300 ppm", f25, p50, 1, -300, 4, 45 },
			{ "29.97@50", f29, p50, 1, 0, 44, 18 },
			{ "30@50", 1000.0 / 30.0, p50, 1, 0, 0, 19 },
			{ "24@60", f24, p60, 1, 0, 0, 19 },
			{ "23.976@60", f23, p60, 1, 0, 36, 18 },
			{ "25@60", f25, p60, 1, 0, 0, 8 },
			{ "29.97@60", f29, p60, 1, 0, 18, 45 },
			{ "23.976@72", f23, p72, 1, 0, 22, 29 },
			{ "23.976@90", f23, p90, 1, 0, 108, 5 },
			{ "25@100", f25, p100, 1, 0, 0, 24 },
			{ "23.976@100", f23, p100, 1, 0, 0, 0 },
			{ "24@120", f24, p120, 1, 0, 0, 19 },
			{ "23.976@120", f23, p120, 1, 0, 36, 17 },
			{ "25@120", f25, p120, 1, 0, 0, 0 },
			{ "29.97@120", f29, p120, 1, 0, 36, 22 },
			{ "50@100", p50, p100, 1, 0, 0, 49 },
			{ "59.94@120", f59, p120, 1, 0, 36, 43 },
			{ "23.976@144", f23, p144, 1, 0, 43, 14 },
			{ "25@144", f25, p144, 1, 0, 0, 0 },
			{ "24@240", f24, p240, 1, 0, 0, 9 },
			{ "23.976@240", f23, p240, 1, 0, 72, 8 },
			{ "23.976@120, 60 a second", f23, p120, 2, 0, 36, 18 },
			{ "25@120, 60 a second", f25, p120, 2, 0, 0, 0 },
			{ "24@120, 30 a second", f24, p120, 4, 0, 0, 19 },
		};
		Out("\n  the frame generation's frames, five minutes\n");
		Out("  %-28s %8s %8s %6s %6s %6s   %-22s %-18s   %s\n", "", "frames", "drawn", "gaps", "late", "slips", "behind the film, ms", "pace",
			"waiting, and the time for the first");
		for (const Case& c : cases) {
			const FramesResult r = RunFrames(c.frameMs, c.periodMs, c.every, (int)(300000.0 / c.frameMs), c.ppm);
			Out("  %-28s %8u %7.1f%% %6u %6u %6u   %7.2f to %7.2f      %.3f to %.3f   %d  %.1f ms\n", c.name, r.frames,
				r.frames ? 100.0 * r.drawn / r.frames : 0.0, r.gaps, r.late, r.slips, r.delayMin, r.delayMax, r.paceMin, r.paceMax,
				r.queue, r.leadMin);
			// The render thread is free early enough for the first frame, whatever the screen's rate,
			// where there is a frame for every refresh: the time a 24 fps film's interval lasts, all
			// of which a GPU that keeps up may need for that one (DlssTiming.h), but at 240 Hz, where
			// four frames waiting are not enough for as much.
			if (c.every == 1) {
				Check(r.leadMin >= (c.periodMs < 5.0 ? 22.0 : c.periodMs < 7.5 ? 36.0 : 41.0), (std::string(c.name) + ": the time for the first frame").c_str());
			}
			// A frame for every refresh wanted, none late, and the film never further from its
			// time than the notch it may stray by: a delay that grows is a picture leaving its
			// sound. The hiccups interpolated, as many as the two rates owe in five minutes, give
			// or take one; none where they fit.
			const double spread = c.periodMs * c.every * 1.4 + 2.1;
			Check(r.frames > 0 && r.gaps == 0 && r.late == 0 && r.delayMax - r.delayMin < spread
				&& std::abs((int)r.slips - c.slips) <= 1 && (c.slips > 1 || (int)r.slips <= c.slips), c.name);
			// Where they nearly fit, the drawn pictures on refreshes of their own but while a
			// hiccup is interpolated: at least that share of what the fit would show.
			if (c.drawn > 0) {
				Check(100.0 * r.drawn / r.frames > c.drawn, (std::string(c.name) + ": the drawn pictures kept").c_str());
			}
		}
	}

	// The film's pictures two, three or four times over, on the screen as it is: five minutes of
	// each. Every picture of the film shown as it is and so many less one made after it, none left
	// out, each on the refresh nearest its place and held as evenly as the screen lets it be; the
	// film no further from its time than the notch it may stray by and half a refresh.
	{
		const double f25 = 40.0, f30 = 1000.0 / 30.0, f50 = 20.0;
		struct Screen { const char* name; double hz; };
		const Screen screens[] = { { "60", 60 }, { "59.94", 60000.0 / 1001.0 }, { "75", 75 }, { "100", 100 }, { "120", 120 }, { "144", 144 },
			{ "165", 165 }, { "180", 180 }, { "240", 240 } };
		struct Film { const char* name; double frameMs; };
		const Film films[] = { { "23.976", f23 }, { "25", f25 }, { "29.97", f29 }, { "50", f50 }, { "59.94", f59 } };
		Out("\n  the film's pictures two, three or four times over, five minutes\n");
		Out("  off: a made picture from its even place, at most; stray: the film on the screen from its time, RMS, and had the made ones been of their even places\n");
		Out("  %-20s %8s %8s %6s %6s %6s %7s   %-22s %-9s %-12s   %s\n", "", "frames", "a pict.", "gaps", "late", "slips", "moved", "behind the film, ms",
			"off, ms", "stray, ms", "waiting, and the time for the first");
		for (const Film& f : films) {
			for (const Screen& c : screens) {
				for (int times = 2; times <= 4; times++) {
					const double periodMs = 1000.0 / c.hz, step = f.frameMs / periodMs / times;
					if (step < 1.02) {
						continue;   // every refresh has its frame, as below
					}
					int turn = 0;
					for (int k = 1; k <= 5 && !turn; k++) {
						const double n = f.frameMs / periodMs * k;
						turn = std::abs(n / std::round(n) - 1.0) <= CPresentSchedule::kFgNear ? k * times : 0;
					}
					const std::string name = std::string(f.name) + "@" + c.name + ", " + std::to_string(times) + "x";
					const FramesResult r = RunFrames(f.frameMs, periodMs, 1, (int)(300000.0 / f.frameMs), 0, -1, 0, false, 0, times, turn);
					Out("  %-20s %8u %8.3f %6u %6u %6u %7u   %7.2f to %7.2f     %5.2f     %5.2f, %5.2f    %d  %.1f ms\n", name.c_str(), r.frames,
						r.pictures ? (double)r.frames / r.pictures : 0.0, r.gaps, r.late, r.slips, r.holdsMoved, r.delayMin, r.delayMax,
						r.worstEvenMs, r.strayMs, r.strayEvenMs, r.queue, r.leadMin);
					if (r.elsewhere) {
						Out("    %u of them on another refresh than their own\n", r.elsewhere);
					}
					// The last picture's own frame is held for the one after it, which does not come. On a
					// screen that is a multiple of what is asked a hiccup is interpolated as for a target:
					// for the half second it takes every frame is a made one, and there is one more.
					const double whole = std::round(step);
					const bool bWhole = std::abs(step / whole - 1.0) <= CPresentSchedule::kFgNear;
					const unsigned gliding = bWhole ? r.slips : 0;
					Check(r.frames > 0 && std::abs((double)r.frames - (double)r.pictures * times - gliding) <= times + 1
						&& r.pictures - r.shownWhole <= 1 + gliding * (unsigned)std::ceil(1.1 / (CPresentSchedule::kFgGlide * times))
						&& r.late == 0 && r.waited == 0 && r.elsewhere == 0, (name + ": the film's pictures, and those between them").c_str());
					Check(r.gaps == 0 && (turn == 0 || r.holdsMoved <= (r.slips + 1) * 4 * times) && (bWhole || r.worstEvenMs <= 0.62 * periodMs + 0.1),
						(name + ": held as evenly as the screen allows").c_str());
					Check(r.delayMax - r.delayMin < periodMs * (bWhole ? whole * 1.4 : 2.4) + 2.1, (name + ": the film against its time").c_str());
					// Two of them apart, the refreshes making it up to one less now and then.
					Check(r.leadMin >= std::min(CPresentSchedule::kFgLeadLeastMs, 2 * f.frameMs / times) - periodMs, (name + ": the time for the first frame").c_str());
				}
			}
		}
		// Where the screen is a multiple of what is asked, or has no more than that, it is what a
		// target of that rate, or none, gives it: the same frames on the same refreshes.
		struct Same { const char* name; double frameMs, periodMs; int times, every; };
		const Same same[] = {
			{ "23.976@144 2x, as 48 a second", f23, p144, 2, 3 },
			{ "23.976@95.9 4x, as the screen's own", f23, 1000.0 / 95.904, 4, 1 },
			{ "25@100 2x, as 50 a second", f25, 10.0, 2, 2 },
			{ "30@120 2x, as 60 a second", f30, p120, 2, 2 },
			{ "23.976@60 3x, as the screen's own", f23, p60, 3, 1 },
			{ "23.976@60 4x, as the screen's own", f23, p60, 4, 1 },
			{ "50@60 2x, as the screen's own", f50, p60, 2, 1 },
			{ "29.97@60 2x, as the screen's own", f29, p60, 2, 1 },
		};
		for (const Same& c : same) {
			const FramesResult a = RunFrames(c.frameMs, c.periodMs, 1, (int)(60000.0 / c.frameMs), 0, -1, 0, false, 0, c.times);
			const FramesResult b = RunFrames(c.frameMs, c.periodMs, c.every, (int)(60000.0 / c.frameMs));
			// To a microsecond of the film: the last digits go by the order the sums are made in.
			const bool bSame = a.frames > 0 && std::equal(a.list.begin(), a.list.end(), b.list.begin(), b.list.end(),
				[](const auto& x, const auto& y) { return x.first == y.first && std::abs(x.second - y.second) < 0.001; });
			Out("  %-48s %u frames, %u; the same: %s\n", c.name, a.frames, b.frames, bSame ? "yes" : "NO");
			Check(bSame, c.name);
		}
	}

	// A refresh the desktop misses, the film playing: the queue is one behind from there, and each
	// frame waits for the one before. A frame is left out and it is right again, the film where it
	// was against its time.
	{
		struct Case { const char* name; double frameMs, periodMs; int every; int times = 0; };
		const Case cases[] = {
			{ "25@60, a refresh missed", 40.0, 1000.0 / 60.0, 1 },
			{ "24@120, a refresh missed", 1000.0 / 24.0, 1000.0 / 120.0, 1 },
			{ "25@100, a refresh missed", 40.0, 10.0, 1 },
			{ "23.976@60, a refresh missed", 1001.0 / 24.0, 1000.0 / 60.0, 1 },
			{ "50@60, a refresh missed", 20.0, 1000.0 / 60.0, 1 },
			{ "25@120, 60 a second, a refresh missed", 40.0, 1000.0 / 120.0, 2 },
			{ "24@120, 2x, a refresh missed", 1000.0 / 24.0, 1000.0 / 120.0, 1, 2 },
			{ "24@120, 3x, a refresh missed", 1000.0 / 24.0, 1000.0 / 120.0, 1, 3 },
			{ "24@120, 4x, a refresh missed", 1000.0 / 24.0, 1000.0 / 120.0, 1, 4 },
			{ "24@144, 3x, a refresh missed", 1000.0 / 24.0, 1000.0 / 144.0, 1, 3 },
			{ "23.976@180, 2x, a refresh missed", 1001.0 / 24.0, 1000.0 / 180.0, 1, 2 },
			{ "23.976@180, 3x, a refresh missed", 1001.0 / 24.0, 1000.0 / 180.0, 1, 3 },
			{ "25@165, 4x, a refresh missed", 40.0, 1000.0 / 165.0, 1, 4 },
			{ "50@240, 2x, a refresh missed", 20.0, 1000.0 / 240.0, 1, 2 },
		};
		Out("\n  a refresh the desktop misses: the frames that waited after it, and the film against its time before and at the end\n");
		for (const Case& c : cases) {
			const FramesResult before = RunFrames(c.frameMs, c.periodMs, c.every, 600, 0, -1, 0, false, 0, c.times);
			const FramesResult r = RunFrames(c.frameMs, c.periodMs, c.every, 600, 0, 300, 0, false, 0, c.times);
			Out("  %-40s %4u waited, %u at the end, %u left out; at most %.2f ms behind, %.2f at the end\n", c.name,
				r.waited, r.waitedAtEnd, r.late, before.delayMax, r.delayEndMax);
			Check(before.waited == 0 && r.waited <= 40 && r.waitedAtEnd == 0 && r.lateAtEnd == 0 && r.late <= 2
				&& r.delayEndMax <= before.delayMax + 0.5, c.name);
		}
	}

	// A player that goes full screen as the film starts: the desktop composed the first pictures,
	// and the depth they showed is a refresh too much from there. With frames waiting it is not
	// measured again, every Present waits, and what is given the first frame is a refresh short:
	// taken down, the film as it would have been.
	{
		struct Case { const char* name; double frameMs, periodMs; };
		const Case cases[] = {
			{ "24@60, composed at first", 1000.0 / 24.0, 1000.0 / 60.0 },
			{ "25@60, composed at first", 40.0, 1000.0 / 60.0 },
			{ "24@120, composed at first", 1000.0 / 24.0, 1000.0 / 120.0 },
			{ "25@100, composed at first", 40.0, 10.0 },
			{ "25@50, composed at first", 40.0, 20.0 },
		};
		Out("\n  a film whose first pictures the desktop composed: the frames that waited, and the time for the first of an interval\n");
		for (const Case& c : cases) {
			const FramesResult plain = RunFrames(c.frameMs, c.periodMs, 1, 900);
			const FramesResult r = RunFrames(c.frameMs, c.periodMs, 1, 900, 0, -1, 0, false, 9);
			Out("  %-40s %4u waited, %u at the end, %u left out; %.1f ms at the end, %.1f without it\n", c.name, r.waited, r.waitedAtEnd,
				r.late, r.leadEndMin, plain.leadEndMin);
			Check(r.waitedAtEnd == 0 && r.lateAtEnd == 0 && r.late <= 2 && r.leadEndMin >= plain.leadEndMin - 0.5 * c.periodMs, c.name);
		}
	}

	// A GPU that is a refresh late with the first frame of every picture: the frames follow it a
	// refresh late, and what is tried to put them right is tried every few seconds, no more.
	{
		struct Case { const char* name; double frameMs, periodMs; };
		const Case cases[] = {
			{ "24@60, the GPU late", 1000.0 / 24.0, 1000.0 / 60.0 },
			{ "24@120, the GPU late", 1000.0 / 24.0, 1000.0 / 120.0 },
			{ "25@100, the GPU late", 40.0, 10.0 },
		};
		Out("\n  a GPU a refresh late with the first frame of every picture, 1200 of them: frames repeated or left out\n");
		for (const Case& c : cases) {
			const FramesResult r = RunFrames(c.frameMs, c.periodMs, 1, 1200, 0, -1, 0, true);
			Out("  %-40s %u refreshes without a frame of their own, %u left out of %u\n", c.name, r.gaps, r.late, r.frames);
			Check(r.gaps <= 16 && r.late <= 16, c.name);
		}
		// The film's pictures two, three and four times over: no worse.
		for (const auto [hz, times] : { std::pair{ 60.0, 2 }, std::pair{ 120.0, 2 }, std::pair{ 120.0, 3 }, std::pair{ 120.0, 4 }, std::pair{ 180.0, 2 },
				std::pair{ 180.0, 3 }, std::pair{ 240.0, 4 } }) {
			const FramesResult r = RunFrames(1000.0 / 24.0, 1000.0 / hz, 1, 1200, 0, -1, 0, true, 0, times);
			const std::string name = std::format("24@{:.0f}, {}x, the GPU late", hz, times);
			// With none waiting each is late on its own, the first of two then a refresh nearer the second.
			Out("  %-40s %u frames held for longer or less than any should be, %u left out of %u, %d waiting\n", name.c_str(), r.gaps, r.late, r.frames, r.queue);
			Check((r.queue == 0 || r.gaps <= 24) && r.late <= 16, name.c_str());
		}
	}

	// A film whose first pictures come late, the screen having changed mode under it: it does not
	// stay late for it.
	{
		struct Case { const char* name; double frameMs, periodMs; int every; int times = 0; };
		const Case cases[] = {
			{ "25@100, a late start", 40.0, 10.0, 1 },
			{ "24@60, a late start", 1000.0 / 24.0, 1000.0 / 60.0, 1 },
			{ "23.976@120, a late start", 1001.0 / 24.0, 1000.0 / 120.0, 1 },
			{ "24@50, a late start", 1000.0 / 24.0, 20.0, 1 },
			{ "25@120, 60 a second, a late start", 40.0, 1000.0 / 120.0, 2 },
			{ "24@60, 2x, a late start", 1000.0 / 24.0, 1000.0 / 60.0, 1, 2 },
			{ "23.976@120, 4x, a late start", 1001.0 / 24.0, 1000.0 / 120.0, 1, 4 },
			{ "23.976@180, 2x, a late start", 1001.0 / 24.0, 1000.0 / 180.0, 1, 2 },
		};
		Out("\n  a film whose first pictures come 40 ms late: the film against its time once it has settled\n");
		for (const Case& c : cases) {
			const FramesResult r = RunFrames(c.frameMs, c.periodMs, c.every, 600, 0, -1, 14, false, 0, c.times);
			Out("  %-40s %u waited, %u left out; %.2f to %.2f ms behind\n", c.name, r.waited, r.late, r.delayMin, r.delayMax);
			Check(r.frames > 0 && std::max(std::abs(r.delayMin), std::abs(r.delayMax)) <= 1.5 * c.periodMs * c.every + 0.1, c.name);
		}
	}

	// The frame generation's target as the screen's rate (ScreenRate::Pick): the target itself of
	// what a 4K television offers, and a monitor; its slowest multiple where the screen has no
	// such mode; none otherwise. And the refreshes a picture is then held for (Every).
	{
		const int tv[] = { 23, 24, 25, 29, 30, 50, 59, 60, 100, 119, 120 };
		const int monitor[] = { 60, 120, 144, 240 };
		struct Case { const char* name; const int* rates; int count; int target; int want; double hz; int every; };
		const Case cases[] = {
			{ "a television, 24", tv, (int)std::size(tv), 24, 24, 24, 1 },
			{ "a television, 25", tv, (int)std::size(tv), 25, 25, 25, 1 },
			{ "a television, 30", tv, (int)std::size(tv), 30, 30, 30, 1 },
			{ "a television, 48: no such mode, none of its multiples", tv, (int)std::size(tv), 48, 0, 60, 1 },
			{ "a television, 50", tv, (int)std::size(tv), 50, 50, 50, 1 },
			{ "a television, 60", tv, (int)std::size(tv), 60, 60, 60, 1 },
			{ "a television, 100", tv, (int)std::size(tv), 100, 100, 100, 1 },
			{ "a television, 120", tv, (int)std::size(tv), 120, 120, 120, 1 },
			{ "a television, 144: none", tv, (int)std::size(tv), 144, 0, 60, 1 },
			{ "a television, 240: none", tv, (int)std::size(tv), 240, 0, 60, 1 },
			{ "a monitor, 24: 120, every 5th", monitor, (int)std::size(monitor), 24, 120, 120, 5 },
			{ "a monitor, 30: 60, every 2nd", monitor, (int)std::size(monitor), 30, 60, 60, 2 },
			{ "a monitor, 48: 144, every 3rd", monitor, (int)std::size(monitor), 48, 144, 144, 3 },
			{ "a monitor, 50: none", monitor, (int)std::size(monitor), 50, 0, 60, 1 },
			{ "a monitor, 72: 144, every 2nd", monitor, (int)std::size(monitor), 72, 144, 144, 2 },
			{ "a monitor, 144", monitor, (int)std::size(monitor), 144, 144, 144, 1 },
			{ "a monitor, 240", monitor, (int)std::size(monitor), 240, 240, 240, 1 },
			{ "no target", tv, (int)std::size(tv), 0, 0, 60, 1 },
		};
		Out("\n  the frame generation's target, the screen's rate for it (0: the screen left as it is) and the refreshes a picture\n");
		for (const Case& c : cases) {
			const int given = ScreenRate::Pick(c.rates, c.count, c.target);
			const int every = ScreenRate::Every(c.hz, c.target);
			Out("  %-56s %d Hz, %d\n", c.name, given, every);
			Check(given == c.want && every == c.every, c.name);
		}
		Check(ScreenRate::Every(59.94, 60) == 1 && ScreenRate::Every(119.88, 60) == 2 && ScreenRate::Every(144.0, 60) == 1,
			"a rate near the target's, or a multiple, is taken for it; another leaves every refresh its picture");
	}

	RunNRAuto();
	RunShortFrames();
	RunHeavyFilm();
	if (g_report) {
		fclose(g_report);
		g_report = nullptr;
	}
	return g_failures ? 1 : 0;
}

static int RunCadenceCut(ID3D11Device* dev, ID3D11DeviceContext* ctx, const wchar_t* film, double from, double seconds, bool bHdr)
{
	Head("Cadence slips: the scene cut detector over a stretch of a film");

	const std::wstring path(film);
	const std::wstring name = path.substr(path.find_last_of(L"\\/") + 1);
	const std::wstring range = std::format(L"-ss {:.3f} -t {:.3f}", from, seconds);
	int W = 0, H = 0;
	double fps = 0;
	if (FILE* probe = OpenPipe(std::format(L"ffprobe -v error -select_streams v:0 -show_entries stream=width,height,r_frame_rate -of csv=p=0 \"{}\"", path))) {
		char line[256] = {};
		if (fgets(line, sizeof(line), probe)) {
			int num = 0, den = 1;
			if (sscanf_s(line, "%d,%d,%d/%d", &W, &H, &num, &den) == 4 && den > 0) {
				fps = (double)num / den;
			}
		}
		_pclose(probe);
	}
	Check(W >= 64 && H >= 64 && fps > 0, "the film's size and rate (ffprobe)");
	if (W < 64 || H < 64 || fps <= 0) {
		return 1;
	}

	// ffmpeg's scene score of every picture, from a decode of its own.
	std::vector<double> scene;
	{
		const wchar_t* scores = L"cadencecut_scene.txt";
		DeleteFileW(scores);
		if (FILE* run = OpenPipe(std::format(L"ffmpeg -v error {} -i \"{}\" -an -sn -fps_mode passthrough -vf \"select='gte(scene,0)',metadata=print:file={}\" -f null - 2>&1", range, path, scores))) {
			char line[512];
			while (fgets(line, sizeof(line), run)) {
			}
			_pclose(run);
		}
		FILE* in = nullptr;
		if (!_wfopen_s(&in, scores, L"r") && in) {
			char line[512];
			while (fgets(line, sizeof(line), in)) {
				if (!strncmp(line, "frame:", 6)) {
					scene.push_back(-1);
				} else if (!scene.empty() && !strncmp(line, "lavfi.scene_score=", 18)) {
					scene.back() = atof(line + 18);
				}
			}
			fclose(in);
		}
		DeleteFileW(scores);
	}

	// The pictures as the back buffer would hold them: 8-bit, or 10-bit PQ for an HDR film.
	CSceneCut cut;
	Tex2D_t picture;
	const DXGI_FORMAT format = bHdr ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
	const bool ok = cut.Init(dev) && SUCCEEDED(picture.Create(dev, format, W, H, Tex2D_DefaultShader));
	Check(ok, "the detector and a picture of the film's size");
	if (!ok) {
		return 1;
	}
	FILE* frames = OpenPipe(std::format(L"ffmpeg -v error {} -i \"{}\" -an -sn -fps_mode passthrough -f rawvideo -pix_fmt rgba64le -", range, path));
	Check(frames != nullptr, "ffmpeg's pipe");
	if (!frames) {
		return 1;
	}
	g_report = _wfopen(std::format(L"temporal_results_cadencecut_{}.txt", name).c_str(), L"w");
	FILE* csv = _wfopen(std::format(L"cadencecut_{}.csv", name).c_str(), L"w");
	if (csv) {
		fprintf(csv, "frame,seconds,ffmpeg_scene,cut,histogram,ratio,residual,correlation\n");
	}
	std::vector<uint16_t> raw(4 * (size_t)W * H);
	std::vector<uint32_t> packed((size_t)W * H);
	struct Called { int frame; float hist, ratio, resid, corr; };
	std::vector<Called> called;
	int n = 0, measured = 0;
	double gpuMs = 0;
	for (; fread(raw.data(), 8 * (size_t)W * H, 1, frames) == 1; n++) {
		for (size_t i = 0; i < packed.size(); i++) {
			const uint16_t* q = &raw[4 * i];
			if (bHdr) {
				packed[i] = (q[0] >> 6) | ((uint32_t)(q[1] >> 6) << 10) | ((uint32_t)(q[2] >> 6) << 20) | (3u << 30);
			} else {
				packed[i] = (uint32_t)(q[2] >> 8) | ((uint32_t)(q[1] >> 8) << 8) | ((uint32_t)(q[0] >> 8) << 16) | 0xFF000000u;
			}
		}
		ctx->UpdateSubresource(picture.pTexture, 0, nullptr, packed.data(), 4 * W, 0);
		float state[16];
		std::fill(std::begin(state), std::end(state), -1.0f);
		if (cut.Measure(dev, ctx, picture.pShaderResource, W, H, bHdr ? 2 : 0, 203.0f, (uint64_t)n + 1)) {
			ctx->Flush();
			while (cut.Read(ctx, (uint64_t)n + 1, state) < 0) {
				Sleep(0);
			}
			measured++;
		}
		const double ff = n < (int)scene.size() ? scene[n] : -1;
		if (csv) {
			fprintf(csv, "%d,%.3f,%.4f,%d,%.4f,%.2f,%.6f,%.4f\n", n, from + n / fps, ff,
				state[0] < 0 ? -1 : state[0] > 0.5f ? 1 : 0, state[1], state[3], state[2], state[14]);
		}
		if (state[0] > 0.5f) {
			called.push_back({ n, state[1], state[3], state[2], state[14] });
		}
		if (n == 50) {
			// What the detector costs the GPU on a picture of this size.
			uint64_t id = 1000000;
			gpuMs = GpuMs(dev, ctx, 20, [&] { cut.Measure(dev, ctx, picture.pShaderResource, W, H, bHdr ? 2 : 0, 203.0f, ++id); });
		}
	}
	_pclose(frames);
	if (csv) {
		fclose(csv);
	}

	Out("\n%S from %.1f s for %.1f s: %d pictures of %dx%d at %.3f a second, %d measured, %.3f ms each on the GPU; ffmpeg scored %zu.\n",
		film, from, seconds, n, W, H, fps, measured, gpuMs, scene.size());
	Out("Called a cut (histogram, ratio, residual, correlation), with ffmpeg's scene score:\n");
	int calledLow = 0;
	for (const Called& c : called) {
		const double ff = c.frame < (int)scene.size() ? scene[c.frame] : -1.0;
		Out("  %6d  %9.3f s  %.2f  x%-7.0f %.4f  %5.2f   ffmpeg %.2f%s\n", c.frame, from + c.frame / fps, c.hist, c.ratio, c.resid,
			c.corr, ff, ff >= 0 && ff < 0.1 ? "   <- ffmpeg sees none" : "");
		calledLow += ff >= 0 && ff < 0.1 ? 1 : 0;
	}
	Out("ffmpeg's scene score past 0.3 on a picture not called:\n");
	int notCalled = 0;
	for (int i = 0; i < (int)scene.size() && i < n; i++) {
		if (scene[i] > 0.3 && std::none_of(called.begin(), called.end(), [i](const Called& c) { return c.frame == i; })) {
			Out("  %6d  %9.3f s  ffmpeg %.2f\n", i, from + i / fps, scene[i]);
			notCalled++;
		}
	}
	Out("  %zu called, %d of them where ffmpeg sees none (under 0.1); %d past 0.3 not called\n", called.size(), calledLow, notCalled);
	Check(n > 0 && measured > 0, "pictures measured");
	if (g_report) {
		fclose(g_report);
		g_report = nullptr;
	}
	return (n > 0 && measured > 0 && !g_failures) ? 0 : 1;
}

// The renderer reads the detector's answer once a picture, when CGpuDone has said the GPU is done
// with it, and takes no answer for no cut. Shots of four pictures, two by turns -- the detector calls
// none before it has seen three pictures of a shot --: every answer told at that one reading, and
// every cut called, on the picture that opens a shot.
static void CutTold(ID3D11Device* dev, ID3D11DeviceContext* ctx, const Tex2D_t& texA, const std::vector<uint8_t>& a, const UINT W, const UINT H)
{
	std::vector<uint8_t> other(a.size());   // the other shot: the picture upside down, in negative
	for (size_t y = 0; y < H; y++) {
		for (size_t x = 0; x < 4 * (size_t)W; x++) {
			other[4 * W * y + x] = (x & 3) == 3 ? 255 : 255 - a[4 * W * (H - 1 - y) + x];
		}
	}
	Tex2D_t texB;
	CSceneCut cut;
	CGpuDone done;
	CPreciseSleep sleep;
	int asked = 0, told = 0, right = 0, cuts = 0;
	if (UploadBgra(dev, W, H, other, texB) && cut.Init(dev)) {
		for (int n = 0; n < 60; n++) {
			ID3D11ShaderResourceView* pShot = (n / 4) & 1 ? texB.pShaderResource.p : texA.pShaderResource.p;
			if (!cut.Measure(dev, ctx, pShot, W, H, 0, 203.0f, (uint64_t)n + 1)) {
				continue;   // the first, which nothing comes before
			}
			done.Mark(dev, ctx);
			const long long tickLatest = (long long)GetPreciseTick() + (long long)GetPreciseTicksPerSecond();
			const bool bDone = done.WaitUntil(ctx, sleep, tickLatest, [] { return true; }) != 0;
			const int answer = bDone ? cut.Read(ctx, (uint64_t)n + 1) : -1;
			asked++;
			told += answer >= 0 ? 1 : 0;
			cuts += answer == 1 ? 1 : 0;
			right += answer == (n % 4 == 0 ? 1 : 0) ? 1 : 0;
		}
	}
	Out("  the detector's answer at %ux%u, read once as soon as the GPU is done: told %d of %d, %d cuts, %d right\n", W, H, told, asked, cuts, right);
	Check(asked == 59 && told == asked && right == asked,
		std::format("the detector's answer is there the one time it is read at {}x{}", W, H).c_str());
}

// EchoFG's synthesis or OccFGv3's, for the checks they share: a picture of a pair from nothing, or with a key
// from what the pair's passes left.
struct MadeBy {
	explicit MadeBy(bool bOcc) : bOcc(bOcc) {}
	bool Ready(ID3D11Device* dev, ID3D11DeviceContext* ctx, int W, int H, uint32_t cells)
	{
		if (bOcc) {
			return occ.Init(dev) && occ.Ensure(dev, ctx, W, H);
		}
		echo.SetAnalysisScale(cells);
		return echo.Init(dev) && echo.Ensure(dev, W, H);
	}
	bool Make(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* before, ID3D11ShaderResourceView* now, ID3D11ShaderResourceView* motion,
		ID3D11UnorderedAccessView* out, float t, uint64_t key = 0)
	{
		const uint64_t beforeId = key ? 1 : 0, nowId = key ? 2 : 0;
		return bOcc ? occ.Make(ctx, before, now, motion, nullptr, out, t, 0, 203.0f, 1.0f, key, beforeId, nowId)
			: echo.Make(ctx, before, now, motion, out, t, 0, 203.0f, 0.6f, 1.0f, key, beforeId, nowId);
	}
	uint32_t Cells() const { return bOcc ? 8 : echo.AnalysisScale(); }

	const bool bOcc;
	CEchoSynth11 echo;
	COccSynth3 occ;
};

static int RunCadenceMade(ID3D11Device* dev, ID3D11DeviceContext* ctx, const wchar_t* image)
{
	Head("Cadence slips: the picture made between two");
	g_report = _wfopen(L"temporal_results_cadencemade.txt", L"w");
	CComPtr<IWICImagingFactory> factory;
	const HRESULT coInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
	int rc = 0;
	for (const auto [W, H] : { std::pair{ 1920, 1080 }, std::pair{ 3840, 2160 } }) {
		std::vector<float> rgba;
		std::string error;
		if (!factory || !LoadPicture(factory, image, W, H, rgba, error)) {
			Check(false, ("the picture: " + error).c_str());
			rc = 1;
			break;
		}
		// A pan of (5.3, 1.7) pixels from a to c, and the picture truly a fraction t of the way.
		const double sx = 5.3 * W / 1920, sy = 1.7 * W / 1920;
		const float t = 0.4f;
		const std::vector<uint8_t> a = Shifted(rgba, W, H, 0, 0), c = Shifted(rgba, W, H, sx, sy), truth = Shifted(rgba, W, H, t * sx, t * sy);
		std::vector<uint8_t> blend(a.size());
		for (size_t i = 0; i < a.size(); i++) {
			blend[i] = (uint8_t)std::lround((1.0 - t) * a[i] + t * c[i]);
		}

		Tex2D_t texA, texC, texOut;
		CComPtr<ID3D11UnorderedAccessView> outUav;
		CEchoFlow flow;
		CEchoSynth11 synth;
		const bool ok = UploadBgra(dev, W, H, a, texA) && UploadBgra(dev, W, H, c, texC)
			&& SUCCEEDED(texOut.Create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, W, H, Tex2D_DefaultShaderRTargetUAV))
			&& SUCCEEDED(dev->CreateUnorderedAccessView(texOut.pTexture, nullptr, &outUav))
			&& flow.Init(dev) && flow.Ensure(dev, W, H) && synth.Init(dev) && synth.Ensure(dev, W, H);
		Check(ok, std::format("EchoStorm's motion and the filter's EchoFG at {}x{} ({} / {})", W, H,
			(const char*)CW2A(flow.Status().c_str()), (const char*)CW2A(synth.Status().c_str())).c_str());
		if (!ok) {
			rc = 1;
			continue;
		}
		// As the renderer makes it (CadenceMake): the picture before's pyramid, then the pair.
		// Its own vectors from nothing (Measure with no picture before) would be zeros nothing
		// reads: the motion comes out the same to the byte either way.
		std::vector<uint8_t> fromNothing;
		flow.Forget();
		flow.Measure(ctx, texA.pShaderResource, nullptr, 0, 203.0f);
		flow.Measure(ctx, texC.pShaderResource, texA.pShaderResource, 0, 203.0f);
		const bool bFromNothing = ReadTexture(dev, ctx, flow.Motion(), 4, fromNothing);
		flow.Prime(ctx, texA.pShaderResource, 0, 203.0f);
		flow.Measure(ctx, texC.pShaderResource, texA.pShaderResource, 0, 203.0f);
		const bool made = synth.Make(ctx, texA.pShaderResource, texC.pShaderResource, flow.MotionView(), outUav, t, 0, 203.0f, 0.6f, 1.0f);
		std::vector<uint8_t> port, motion;
		const bool read = made && ReadTexture(dev, ctx, texOut.pTexture, 4, port) && ReadTexture(dev, ctx, flow.Motion(), 4, motion);
		Check(read, "the made picture and its motion read back");
		if (!read) {
			rc = 1;
			continue;
		}
		Check(bFromNothing && fromNothing == motion, std::format("the motion from the picture before's pyramid alone is the motion from its vectors at {}x{}", W, H).c_str());
		const int margin = (int)std::ceil(std::max(sx, sy)) + 4;
		Out("  %dx%d, a pan of (%.1f, %.1f) pixels, t %.1f: PSNR against the picture truly there %.2f dB, the plain blend %.2f dB\n",
			W, H, sx, sy, t, PsnrBgra(truth, port, W, H, true, margin), PsnrBgra(truth, blend, W, H, false, margin));

#ifdef HAVE_ECHOSTORM
		// In cells of 2, EchoStorm's default, and in cells of 4, which the renderer takes for a
		// picture more than 2560 wide.
		for (const uint32_t scale : { 2u, 4u }) {
			std::vector<uint8_t> portScaled = port;
			if (scale != 2) {
				// A synthesis of its own: its grain's seed counts from its first picture, as
				// EchoStorm's does.
				CEchoSynth11 scaled;
				scaled.SetAnalysisScale(scale);
				const bool bScaled = scaled.Init(dev) && scaled.Ensure(dev, W, H)
					&& scaled.Make(ctx, texA.pShaderResource, texC.pShaderResource, flow.MotionView(), outUav, t, 0, 203.0f, 0.6f, 1.0f)
					&& ReadTexture(dev, ctx, texOut.pTexture, 4, portScaled);
				Check(bScaled, std::format("the port in cells of {} at {}x{}", scale, W, H).c_str());
				if (!bScaled) {
					continue;
				}
			}
			COwnSynthRun orig;
			std::string err;
			std::vector<uint8_t> origOut;
			std::vector<HALF> vectors((size_t)2 * W * H);
			memcpy(vectors.data(), motion.data(), motion.size());
			const bool bRan = orig.Init(err, (int)scale) && orig.Run(W, H, a, c, vectors, t, origOut);
			Check(bRan, ("EchoStorm's own synthesis on the same pair " + err).c_str());
			if (bRan) {
				size_t differ = 0;
				int worst = 0;
				for (size_t p = 0; p < origOut.size(); p += 4) {
					for (int ch = 0; ch < 3; ch++) {
						const int d = std::abs((int)origOut[p + ch] - (int)portScaled[p + (2 - ch)]);
						differ += d ? 1 : 0;
						worst = std::max(worst, d);
					}
				}
				Out("  EchoStorm's own synthesis against the filter's Direct3D 11 port, cells of %u: %zu values differ, by %d at most\n",
					scale, differ, worst);
				Check(differ == 0, std::format("the port makes EchoStorm's picture to the byte at {}x{} in cells of {}", W, H, scale).c_str());
			}
		}
#else
		Out("  (EchoStorm's own code is not beside the harness: the port is not compared with it)\n");
#endif

		// Through the renderer's own frame maker (CFrameMaker), as CadenceMake has it now: the
		// two pictures taken as from a back buffer; given EchoStorm's motion it makes the very
		// picture above, and on its own it measures the pair with Optical Flow, or EchoStorm's
		// where that does not run.
		{
			CStabilizerPasses sp;
			std::string spError;
			CFrameMaker maker;
			bool bStarted = false;
			const CRect whole(0, 0, W, H);
			bool bMaker = sp.Init(dev, spError) && maker.Take(dev, ctx, texA.pTexture, whole, bStarted)
				&& maker.Take(dev, ctx, texC.pTexture, whole, bStarted)
				&& maker.Prepare(dev, ctx, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(), sp.SamplerLinear());
			std::vector<uint8_t> given, own;
			bMaker = bMaker && maker.Make(ctx, t, 0, flow.MotionView(), 0, false) && ReadTexture(dev, ctx, maker.Made(0).pTexture, 4, given)
				&& maker.Make(ctx, t, 1, nullptr, 0, false) && ReadTexture(dev, ctx, maker.Made(1).pTexture, 4, own);
			Check(bMaker, std::format("the frame maker at {}x{} ({})", W, H, (const char*)CW2A(maker.Status().c_str())).c_str());
			if (bMaker) {
				// What it should make: a synthesis of its own, its first picture, in the cells the
				// renderer takes at this size and for this motion.
				CEchoSynth11 expectedSynth;
				expectedSynth.SetAnalysisScale(maker.SynthCells());
				std::vector<uint8_t> expected;
				const bool bExpected = expectedSynth.Init(dev) && expectedSynth.Ensure(dev, W, H)
					&& expectedSynth.Make(ctx, texA.pShaderResource, texC.pShaderResource, flow.MotionView(), outUav, t, 0, 203.0f, 0.6f, 1.0f)
					&& ReadTexture(dev, ctx, texOut.pTexture, 4, expected);
				Check(bExpected && given == expected, std::format("the frame maker given the motion makes the same picture to the byte at {}x{}", W, H).c_str());
				const char* how = maker.LastMotion() == CFrameMaker::Motion::OpticalFlow ? "Optical Flow on the pair"
					: maker.LastMotion() == CFrameMaker::Motion::EchoStorm ? "EchoStorm on the pair" : "no motion";
				Out("  the frame maker on its own, %s: PSNR against the picture truly there %.2f dB\n", how, PsnrBgra(truth, own, W, H, true, margin));

				const auto make = [&](std::vector<uint8_t>& out) {
					return maker.Make(ctx, t, 0, flow.MotionView(), 0, false) && ReadTexture(dev, ctx, maker.Made(0).pTexture, 4, out);
				};
				const uint32_t echoCells = maker.SynthCells();
				using Own = CFrameMaker::Own;
				// VFG asked for, OccFGv3 standing in: each too slow in its turn, one after the other;
				// OccFGv3 left first, on the hiccups VFG had no time for, is not taken up again; and
				// all of it again once asked for again.
				using Gen = CFrameMaker::Generator;
				const unsigned mode = maker.VfgMode();
				bool bLadder = true;
				for (const bool bOccFirst : { false, true }) {
					maker.SetGenerator(Gen::Vfg, CVfgGenerator::Medium, Own::OccFGv3);
					bLadder = bLadder && maker.Wanted() == Gen::Vfg && maker.VfgMode() == CVfgGenerator::Medium && maker.Maker() == Own::OccFGv3;
					bLadder = bLadder && maker.StepDown() && maker.Wanted() == Gen::Vfg && maker.VfgMode() == CVfgGenerator::Low;
					bLadder = bLadder && (!bOccFirst || maker.StepDownOwn());
					bLadder = bLadder && maker.StepDown() && maker.Wanted() == Gen::OccFGv3 && maker.SteppedOffVfg()
						&& maker.Maker() == (bOccFirst ? Own::EchoFG : Own::OccFGv3);
					bLadder = bLadder && !maker.StepDown() && maker.StepDownOwn() == !bOccFirst && maker.Maker() == Own::EchoFG && maker.SteppedOffOwn();
				}
				maker.SetGenerator(Gen::EchoFG, mode);
				Check(bLadder, "too slow, VFG gives way to its low model, to OccFGv3, then to EchoFG");

				// OccFGv3 asked for, stepped down where the GPU has no time for it (CFrameMaker::StepDownOwn): the
				// picture its own class makes of the same pair and the same vectors; EchoFG's then, and its own again
				// once asked for again. Each expected from a synthesis that has made as many pictures, which the
				// grain's seed counts: two so far, by EchoFG.
				std::vector<uint8_t> occ, light, back, occWant, lightWant, backWant;
				maker.SetGenerator(Gen::OccFGv3, mode);
				bool bSteps = maker.Maker() == Own::OccFGv3 && maker.WantsBackward() && make(occ) && maker.StepDownOwn()
					&& maker.Maker() == Own::EchoFG && !maker.WantsBackward() && maker.SteppedOffOwn() && !maker.StepDownOwn() && make(light);
				maker.SetGenerator(Gen::OccFGv3, mode);
				bSteps = bSteps && maker.Maker() == Own::OccFGv3 && make(back);
				maker.SetGenerator(Gen::EchoFG, mode);
				bSteps = bSteps && maker.Maker() == Own::EchoFG && !maker.SteppedOffOwn();
				{
					CEchoSynth11 echo;
					echo.SetAnalysisScale(echoCells);
					bSteps = bSteps && echo.Init(dev) && echo.Ensure(dev, W, H);
					for (int i = 1; i <= 3 && bSteps; i++) {
						bSteps = echo.Make(ctx, texA.pShaderResource, texC.pShaderResource, flow.MotionView(), outUav, t, 0, 203.0f, 0.6f, 1.0f)
							&& ReadTexture(dev, ctx, texOut.pTexture, 4, lightWant);
					}
					COccSynth3 synth;
					bSteps = bSteps && synth.Init(dev) && synth.Ensure(dev, ctx, W, H);
					for (std::vector<uint8_t>* const out : { &occWant, &backWant }) {
						bSteps = bSteps && synth.Make(ctx, texA.pShaderResource, texC.pShaderResource, flow.MotionView(), nullptr, outUav, t, 0, 203.0f, 1.0f, 0, 0, 0)
							&& ReadTexture(dev, ctx, texOut.pTexture, 4, *out);
					}
				}
				Check(bSteps && occ == occWant && light == lightWant && back == backWant && occ != light,
					std::format("OccFGv3 stepped down makes EchoFG's picture, and its own again once asked for, at {}x{}", W, H).c_str());
				if (bSteps) {
					Out("  the picture truly there, PSNR: EchoFG %.2f dB, OccFGv3 %.2f\n", PsnrBgra(truth, light, W, H, true, margin),
						PsnrBgra(truth, occ, W, H, true, margin));
				}

				// OccFGv3 + RIFE: RIFE's motion given to the picture it was asked for, and to that one alone; asked
				// for as pictures instead, a session of another kind. Where RIFE's folder is there (MPCVR_RIFE_DIR,
				// or RIFE beside the harness).
				if (W <= 1920 && !CRifeGenerator::FindRuntime().empty()) {
					const auto settle = [&] {
						maker.Prepare(dev, ctx, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(), sp.SamplerLinear());
						for (int i = 0; i < 300 && maker.RifeLoading(); i++) {
							Sleep(100);
						}
						return maker.RifeReady();
					};
					bool bRife = false;
					{
						std::vector<uint8_t> without, with, after;
						maker.SetGenerator(Gen::Occ3Rife, mode);
						bRife = maker.Maker() == Own::OccFGv3 && settle() && maker.RifeIsMotion() && make(without) && maker.RifePair(ctx) && maker.RifeAsk(t, 0);
						ctx->Flush();
						for (int i = 0; i < 2000 && bRife && !maker.RifeDone(0); i++) {
							Sleep(1);
						}
						bRife = bRife && !maker.TakeRife(ctx, 0, 0) && maker.GiveRife(ctx, 0, t) && !maker.GiveRife(ctx, 0, t) && make(with) && make(after);
						// Given to a picture that is then not made, it is not the next one's.
						std::vector<uint8_t> other;
						bRife = bRife && maker.RifePair(ctx) && maker.RifeAsk(0.25f, 0);
						ctx->Flush();
						for (int i = 0; i < 2000 && bRife && !maker.RifeDone(0); i++) {
							Sleep(1);
						}
						bRife = bRife && maker.GiveRife(ctx, 0, 0.25f) && make(other);
						// The grain matching's seed moves from one picture to the next: what RIFE's motion changes is
						// told from it by how much.
						const auto Apart = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
							double sum = 0;
							for (size_t i = 0; i < a.size() && i < b.size(); i++) {
								sum += ((double)a[i] - b[i]) * ((double)a[i] - b[i]);
							}
							return 10 * std::log10(65025.0 * std::max<size_t>(a.size(), 1) / std::max(sum, 1.0));
						};
						const double seeds = bRife ? Apart(without, after) : 0, moved = bRife ? Apart(without, with) : 0, astray = bRife ? Apart(without, other) : 0;
						Check(bRife && moved < seeds - 1 && std::abs(astray - seeds) < 1, std::format("OccFGv3 weighs RIFE's motion in the picture given it, and in no other, at {}x{} ({})",
							W, H, (const char*)CW2A(maker.RifeStatus().c_str())).c_str());
						if (bRife) {
							Out("  OccFGv3 + RIFE: PSNR against the picture truly there %.2f dB, %.2f without; the two %.2f dB apart, two seeds of the grain %.2f; RIFE %.1f ms\n",
								PsnrBgra(truth, with, W, H, true, margin), PsnrBgra(truth, without, W, H, true, margin), moved, seeds, maker.RifeMs());
						}
					}
					maker.SetGenerator(Gen::Rife, mode);
					bRife = !maker.RifeIsMotion() && maker.Maker() == Own::EchoFG && settle() && maker.RifePair(ctx) && maker.RifeAsk(t, 0);
					ctx->Flush();
					for (int i = 0; i < 2000 && bRife && !maker.RifeDone(0); i++) {
						Sleep(1);
					}
					Check(bRife && !maker.GiveRife(ctx, 0, t) && maker.TakeRife(ctx, 0, 0) && maker.Made(0).desc.Width == (UINT)W,
						std::format("RIFE asked for its pictures after its motion makes them, at {}x{}", W, H).c_str());
					// From one to the other and back, as a finger on the list does it: the session let go of
					// ends on its own thread while the next one is made, and ONNX Runtime has one
					// environment a process, whose end is not to be met half way by the next one's start.
					// Its status is the name of its model and engine, one a kind; anything else says what it
					// was refused.
					std::wstring model[2] = { {}, maker.RifeStatus() }, refused;
					int nReady = 0;
					constexpr int kSwitches = 10;
					for (int i = 0; i < kSwitches; i++) {
						maker.SetGenerator(i & 1 ? Gen::Rife : Gen::Occ3Rife, mode);
						const bool bReady = settle();
						const std::wstring status = maker.RifeStatus();
						if (i == 0) {
							model[0] = status;
						}
						if (bReady && status == model[i & 1] && status.find(L"(TensorRT:") == std::wstring::npos) {
							nReady++;
						} else if (refused.empty()) {
							refused = status;
						}
					}
					Check(nReady == kSwitches, std::format("RIFE's motion, then its pictures, and back, ready on the same engine {} times of {} at {}x{} ({}{})",
						nReady, kSwitches, W, H, (const char*)CW2A(model[1].c_str()), refused.empty() ? std::string() : ", then " + std::string(CW2A(refused.c_str()))).c_str());
					maker.SetGenerator(Gen::EchoFG, mode);
				}
			}
		}

		// The pictures of one pair, as the frame generation makes several: EchoFG and OccFGv3 keep the pair's
		// passes from the first to the next (a name for the pair and its motion), and each is the
		// picture made from nothing, to the byte, grain matching and all. Straight, then through
		// the frame maker given the vectors in a view of the caller's, as the renderer gives the
		// stage's, under a name -- the vectors changed in the middle of the pair under a new one,
		// which must be analysed again: kept under the old name, the picture comes out otherwise.
		for (const bool bOcc : { false, true }) {
			const char* const who = bOcc ? "OccFGv3" : "EchoFG";
			const float times[4] = { 0.2f, 0.4f, 0.6f, 0.8f };
			D3D11_TEXTURE2D_DESC md = {};
			flow.Motion()->GetDesc(&md);
			md.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			md.Usage = D3D11_USAGE_DEFAULT;
			md.CPUAccessFlags = 0;
			md.MiscFlags = 0;
			const std::vector<uint8_t> zero((size_t)md.Width * md.Height * 4, 0);
			const D3D11_SUBRESOURCE_DATA zeroData = { zero.data(), md.Width * 4, 0 };
			CComPtr<ID3D11Texture2D> slot, still;
			CComPtr<ID3D11ShaderResourceView> slotView;
			// (each its own, from its first picture: the grain's seed counts the pictures made)
			MadeBy kept(bOcc), fresh(bOcc), fresh2(bOcc), stale(bOcc);
			bool bKeep = SUCCEEDED(dev->CreateTexture2D(&md, nullptr, &slot)) && SUCCEEDED(dev->CreateTexture2D(&md, &zeroData, &still))
				&& SUCCEEDED(dev->CreateShaderResourceView(slot, nullptr, &slotView))
				&& kept.Ready(dev, ctx, W, H, 4) && fresh.Ready(dev, ctx, W, H, 4);
			int same = 0, made = 0;
			for (const float tk : times) {
				std::vector<uint8_t> k, f;
				bKeep = bKeep && kept.Make(ctx, texA.pShaderResource, texC.pShaderResource, flow.MotionView(), outUav, tk, 1)
					&& ReadTexture(dev, ctx, texOut.pTexture, 4, k)
					&& fresh.Make(ctx, texA.pShaderResource, texC.pShaderResource, flow.MotionView(), outUav, tk)
					&& ReadTexture(dev, ctx, texOut.pTexture, 4, f);
				made += bKeep ? 1 : 0;
				same += bKeep && k == f ? 1 : 0;
			}

			CStabilizerPasses sp;
			std::string spError;
			CFrameMaker maker;
			bool bStarted = false;
			const CRect whole(0, 0, W, H);
			bool bMaker = bKeep && sp.Init(dev, spError) && maker.Take(dev, ctx, texA.pTexture, whole, bStarted)
				&& maker.Take(dev, ctx, texC.pTexture, whole, bStarted)
				&& maker.Prepare(dev, ctx, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(), sp.SamplerLinear());
			maker.SetGenerator(bOcc ? CFrameMaker::Generator::OccFGv3 : CFrameMaker::Generator::EchoFG, maker.VfgMode());
			for (MadeBy* s : { &fresh2, &stale }) {
				bMaker = bMaker && s->Ready(dev, ctx, W, H, maker.SynthCells());
			}
			int sameMaker = 0, madeMaker = 0;
			bool bStaleDiffers = false;
			for (int i = 0; i < 4 && bMaker; i++) {
				// The first two on the measured vectors, named 7; the last two on none, named 8.
				ctx->CopyResource(slot, i < 2 ? flow.Motion() : still.p);
				std::vector<uint8_t> k, f, o;
				bMaker = maker.Make(ctx, times[i], i, slotView, 0, false, nullptr, nullptr, false, i < 2 ? 7 : 8)
					&& ReadTexture(dev, ctx, maker.Made(i).pTexture, 4, k)
					&& fresh2.Make(ctx, texA.pShaderResource, texC.pShaderResource, slotView, outUav, times[i])
					&& ReadTexture(dev, ctx, texOut.pTexture, 4, f)
					&& stale.Make(ctx, texA.pShaderResource, texC.pShaderResource, slotView, outUav, times[i], 7)
					&& ReadTexture(dev, ctx, texOut.pTexture, 4, o);
				madeMaker += bMaker ? 1 : 0;
				sameMaker += bMaker && k == f ? 1 : 0;
				bStaleDiffers = bStaleDiffers || (bMaker && i >= 2 && o != f);
			}
			Out("  %s, %dx%d, cells of %u, four pictures of one pair, the pair's passes kept: %d of %d the same to the byte as made from nothing;"
				" through the frame maker, the vectors renamed after two, %d of %d; kept under the old name, the renamed ones %s\n",
				who, W, H, kept.Cells(), same, made, sameMaker, madeMaker, bStaleDiffers ? "come out otherwise" : "come out the same");
			Check(made == 4 && same == 4, std::format("{}'s pictures from the pair's kept passes are those made from nothing at {}x{}", who, W, H).c_str());
			Check(madeMaker == 4 && sameMaker == 4, std::format("the frame maker keeps {}'s passes of a pair only under the same name at {}x{}", who, W, H).c_str());
			Check(bStaleDiffers, std::format("the vectors renamed change {}'s picture, so the check above can fail at {}x{}", who, W, H).c_str());
		}

		CutTold(dev, ctx, texA, a, (UINT)W, (UINT)H);

		// What each part costs the GPU: the detector, the copy of the video area, the motion of
		// both pictures from nothing, the synthesis.
		CSceneCut cut;
		Tex2D_t copy;
		uint64_t id = 0;
		const bool bCost = cut.Init(dev) && SUCCEEDED(copy.Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader));
		if (bCost) {
			const D3D11_BOX box = { 0, 0, 0, (UINT)W, (UINT)H, 1 };
			const double copyMs = GpuMs(dev, ctx, 20, [&] { ctx->CopySubresourceRegion(copy.pTexture, 0, 0, 0, 0, texC.pTexture, 0, &box); });
			const double cutMs = GpuMs(dev, ctx, 20, [&] { cut.Measure(dev, ctx, texC.pShaderResource, W, H, 0, 203.0f, ++id); });
			const double flowMs = GpuMs(dev, ctx, 10, [&] {
				flow.Forget();
				flow.Measure(ctx, texA.pShaderResource, nullptr, 0, 203.0f);
				flow.Measure(ctx, texC.pShaderResource, texA.pShaderResource, 0, 203.0f);
			});
			Out("  GPU, %dx%d: every picture, the copy %.3f ms and the detector %.3f ms; a made picture's motion %.2f ms\n",
				W, H, copyMs, cutMs, flowMs);
			for (const bool bOcc : { false, true }) {
				MadeBy own(bOcc);
				// EchoFG's in the cells the filter gives it: EchoStorm's vectors, 2 up to 2560 wide
				Check(own.Ready(dev, ctx, W, H, W > 2560 ? 4 : 2), bOcc ? "OccFGv3 for its cost" : "EchoFG for its cost");
				const double firstMs = GpuMs(dev, ctx, 10, [&] {
					own.Make(ctx, texA.pShaderResource, texC.pShaderResource, flow.MotionView(), outUav, t);
				});
				// The pictures after the first of a pair: the warming up leaves the pair's passes, which
				// every timed one keeps.
				const double keptMs = GpuMs(dev, ctx, 10, [&] {
					own.Make(ctx, texA.pShaderResource, texC.pShaderResource, flow.MotionView(), outUav, t, 1);
				});
				Out("  GPU, %dx%d: %s's synthesis %.2f ms the first of a pair, %.2f ms each after it, the pair's passes kept\n",
					W, H, bOcc ? "OccFGv3" : "EchoFG", firstMs, keptMs);
			}
		}
		Check(bCost, "the costs measured");

		// What a hiccup's frame takes, as the renderer times it (CDX11VideoProcessor::CadenceTimeUnseen): known
		// after three, the two before them made cold and left out, and of nothing once the pictures are of
		// another size. The times of the size before, brought to this one, were wrong by up to twice.
		// After the costs, which are measured on pictures nothing else has copied: the copy's own time is not
		// the same once this has been over them.
		{
			CStabilizerPasses sp;
			std::string spError;
			CFrameMaker maker;
			maker.SetGenerator(CFrameMaker::Generator::OccFGv3, maker.VfgMode());
			bool bOk = sp.Init(dev, spError);
			for (const CRect& place : { CRect(0, 0, W / 2, H / 2), CRect(0, 0, W, H) }) {
				int made = 0, pictures = 0;
				bool bStarted = false, bForgotten = false;
				for (; pictures == 0 || (pictures < 60 && bOk && !maker.OwnTimesKnown()); pictures++) {
					maker.ReadTimes(ctx);
					maker.BeginProbe(dev, ctx);
					bOk = bOk && maker.Take(dev, ctx, (pictures & 1) ? texC.pTexture : texA.pTexture, place, bStarted);
					maker.EndProbe(ctx);
					if (pictures == 0) {
						bForgotten = bStarted && !maker.OwnTimesKnown() && !maker.PaceKnown();
					}
					bOk = bOk && maker.Prepare(dev, ctx, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(), sp.SamplerLinear());
					if (bOk && maker.HavePair() && maker.PaceKnown() && !maker.TimingPending()) {
						bOk = maker.PreparePair(ctx, nullptr, 0, nullptr, nullptr, 0) && maker.Make(ctx, 0.5f, 0, nullptr, 0, true);
						made++;
					}
					ctx->Flush();
					Sleep(maker.TimingPending() ? 30 : 5);
				}
				Check(bOk && bForgotten && maker.OwnTimesKnown() && made >= 5 && made <= 7,
					std::format("a hiccup's frame is timed anew at {}x{}, the first two made there left out", place.Width(), place.Height()).c_str());
			}
		}
	}
	factory.Release();   // before COM goes, not after it: released after, it crashed the harness on its way out
	if (SUCCEEDED(coInit)) {
		CoUninitialize();
	}
	if (g_report) {
		fclose(g_report);
		g_report = nullptr;
	}
	return (rc || g_failures) ? 1 : 0;
}

} // namespace temporal
