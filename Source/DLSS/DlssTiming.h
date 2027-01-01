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

#pragma once

#include <d3d11.h>
#include <atlbase.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

// Mean and maximum of the last few values, in ms.
class CRollingMs
{
public:
	void Reset() { m_count = 0; m_next = 0; }
	void Add(double ms);
	int Count() const { return m_count; }
	double Mean() const; // negative when empty
	double Max() const;  // negative when empty

private:
	static constexpr int kSize = 32; // about 1.3 s of film

	float m_values[kSize] = {};
	int m_count = 0;
	int m_next = 0;
};

// CRenderAhead
//
// The DirectShow renderer wakes up 8 ms before a picture's time and only then
// processes it, so whatever the DLSS passes take beyond those 8 ms reaches the
// screen late: 11 to 19 ms of Sync offset with DLSS 5 NR and SR on an RTX 4060,
// plus DLSS SR's own GPU time, which runs after Present has returned. The delay
// also varies from picture to picture, enough to move some of them to the next
// refresh of a 60 Hz screen.
//
// Render ahead measures each picture from the start of its processing to the GPU
// being done with it, starts the next ones that much earlier, and holds each
// picture until its time while the GPU finishes it: presentation stays on the
// reference clock, where it was before DLSS. A picture the GPU has not finished by
// then moves the start earlier. The measure rises at once and
// falls slowly, so one slow picture moves the start forward straight away and a
// quiet stretch does not pull it back too eagerly.

class CRenderAhead
{
public:
	// CBaseVideoRenderer2 already schedules every picture 8 ms early.
	static constexpr double kRendererAllowanceMs = 8.0;
	// Spare time on top of the slowest recent picture.
	static constexpr double kMarginMs = 3.0;
	// How fast the measure falls back when pictures get quicker.
	static constexpr double kFallMsPerPicture = 0.25;
	// Never earlier than this. Three refreshes at 24 Hz and a frame of drawing fit in it.
	static constexpr double kMaxAheadMs = 250.0;

	void Reset();

	// One picture: latencyMs from the start of its processing to the GPU being done
	// with it, or to its present time when the GPU was not done by then.
	// presentLeadMs is how long before its time the renderer presents a picture
	// (half a refresh), frameMs the duration of a frame.
	void AddLatency(double latencyMs, double presentLeadMs, double frameMs);

	// How much earlier than usual processing starts, in 100 ns units.
	int GetAhead() const { return m_ahead.load(std::memory_order_relaxed); }

	// For the statistics.
	double MeanLatencyMs() const { return m_latency.Mean(); }
	double MaxLatencyMs() const { return m_latency.Max(); }

private:
	CRollingMs m_latency;
	double m_aheadMs = 0;
	std::atomic<int> m_ahead = 0;
};

// CGpuSpan
//
// What a stretch of a context's work takes the GPU from its first command to its last, whatever it
// waits for in between -- another device's queue, the video processor's engine -- and whether or not
// anybody waited for it to end: read some pictures later.
class CGpuSpan
{
public:
	void Begin(ID3D11Device* pDevice, ID3D11DeviceContext* pContext);
	void End(ID3D11DeviceContext* pContext);        // nothing where none is open
	double Read(ID3D11DeviceContext* pContext);     // the latest one done since the last call, ms; negative, none
	void Release();

private:
	static constexpr int kSets = 6;
	struct Set {
		CComPtr<ID3D11Query> pDisjoint, pFirst, pLast;
		bool bPending = false;
	};
	Set m_sets[kSets];
	int m_open = -1;
	int m_next = 0;       // the set to begin with next, and so the oldest
};

// CNRWorkingSize
//
// DLSS 5 NR's working size at Auto (Settings_t::iDlssNRWorkingScale). The network costs in
// proportion to the pixels it is given, 60.7 ms for a 3840x2160 picture on an RTX 4060, and a
// picture that takes longer to draw than a frame of the film lasts costs the next one: at the full
// size half of a 4K film's pictures were left out. The viewer had to find by hand what fits.
//
// It is made smaller only for a film that loses pictures, which is seen and not foreseen: a card
// that keeps up is left by its driver at the clock that takes, and its times then say it is almost
// too slow. A card that loses pictures is at its full clock, and its times are to be believed: the
// network's on its own queue and the whole picture's on the renderer's (CGpuSpan) give what the
// rest of the chain takes, and the size is the largest, in steps of 5 %, that with the rest and the
// pictures made for the frame generation stays under kShare of a frame; one step less at least.
// The film is watched for its first ten seconds or so and the size changed kChanges times at most:
// then it does not move, so that it cannot swing nor a moment's load shrink it for good. A change
// makes the network start over, and some seven pictures go undrawn. What a card takes for a pixel
// is kept for as long as the process lives, and the size with the film's own: the next film starts
// at it.
class CNRWorkingSize
{
public:
	static constexpr int kSkip = 12;         // pictures not counted at first and after a change: render ahead finds its lead
	static constexpr int kFirst = 12;        // then a first look, which a film that loses half its pictures needs no more for
	static constexpr int kWatch = 48;        // and longer ones, for one that loses a few
	static constexpr int kWatches = 4;
	static constexpr int kChanges = 4;
	static constexpr int kLostIn = 32;       // more than one in so many, and two at least
	static constexpr int kShortIn = 8;       // and of those short of a made frame, where the times bear it out
	static constexpr double kShare = 0.85;   // at 0.9, a 4K film lost four pictures in a hundred (README-DLSS5.md, the table by size)
	static constexpr double kLeadMs = 2.0;   // from the sample arriving to the GPU's first command, which the span does not see
	static constexpr int kRaise = 10;        // not larger for less than this, which would hardly show
	static constexpr int kMin = 50, kMax = 100, kStep = 5;   // DLSSNR_SCALE_*

	// The picture the network is for and how long a frame lasts, 0 where nothing is to be chosen (no
	// render ahead): 100 then. Nothing is done when they are the ones it has. bPicture: a picture says
	// so, and not the film's type alone; a longer frame after one is then a film whose fields come and
	// go, and is left. True: Percent changed.
	bool SetFilm(UINT w, UINT h, double frameMs, bool bPicture);
	// The chain has changed: watched again, from the size it is at, which may grow too.
	void Again();
	int Percent() const { return m_percent; }
	bool Settled() const { return m_bSettled; }
	// A new picture drawn: the latest times known, the whole's and the network's, negative where not;
	// what else the GPU does in a frame's time; the pictures lost since the film began; and those whose
	// interval came short of a made frame, the frame generation's, which loses none of the film's until it is
	// far behind. True: Percent changed, and the network is to be made again.
	bool Add(double spanMs, double networkMs, double madeMs, unsigned lost, unsigned shortOf = 0);

	static int Fit(double msPerMPixel, double othersMs, double frameMs, UINT w, UINT h);
	static void Forget();                    // what the process keeps, for the bench

private:
	void Begin(bool bRaise);
	void Look();
	void Keep() const;

	UINT m_w = 0, m_h = 0;
	double m_frameMs = 0;
	bool m_bPicture = false;                 // m_frameMs is a picture's word
	int m_percent = 100;
	bool m_bSettled = true;
	bool m_bRaise = false;                   // it may grow, at the first look
	int m_skip = 0;
	int m_looks = 0;                         // done since the last change
	int m_changes = 0;
	int m_count = 0;                         // pictures in this look
	unsigned m_lostBefore = 0;
	unsigned m_shortBefore = 0;
	std::vector<double> m_span, m_network;   // this look's
};

// Sleeps to about a millisecond whatever the system timer resolution, through a
// high-resolution waitable timer (Windows 10 1803 and later), Sleep() otherwise.
class CPreciseSleep
{
public:
	CPreciseSleep() = default;
	~CPreciseSleep();
	CPreciseSleep(const CPreciseSleep&) = delete;
	CPreciseSleep& operator=(const CPreciseSleep&) = delete;

	void Sleep(double ms);
	// Until then, or until the event is raised.
	void SleepOr(double ms, HANDLE hEvent);

private:
	bool Set(double ms);

	HANDLE m_hTimer = nullptr;
	bool m_bTried = false;
};

// What came short of the frames asked of a generator, over the last four stretches of them, each of 60
// frames and a second at least -- or of 24 in two seconds, where the GPU is too slow for more: too many,
// and it is left for a cheaper one.
//
// A GPU too slow for what is asked of it comes short in every stretch. Something that held it up once
// -- another program, a driver loading what runs beside the film -- comes short in one, or in the two it
// falls across, and says nothing of the generator. Counted over all four alone, one wait of 130 ms cost a
// dozen frames at 120 Hz, and RIFE was left for the whole film though it made 224 of 240 in time
// (issue 12: TensorRT done loading with the DLAA cleaner running beside it). So three of the four have to
// be past the limit as well, each by itself. Three in a row that came short of more than half are enough.
class CShortFrames
{
public:
	static constexpr unsigned kFrames = 60;
	static constexpr unsigned long long kMs = 1000;
	static constexpr unsigned kFewFrames = 24;
	static constexpr unsigned long long kFewMs = 2000;
	static constexpr int kStretches = 4, kBad = 3;

	void Clear() { *this = CShortFrames(); }

	// So many frames planned, and so many short of them, of which late: their refresh gone before they
	// could be asked for.
	void Add(const unsigned planned, const unsigned missed, const unsigned late, const unsigned long long nowMs)
	{
		if (!m_now.planned && !m_now.missed) {
			m_fromMs = nowMs;
		}
		m_now.planned += planned;
		m_now.missed += missed;
		m_now.late += late;
		const unsigned long long ms = nowMs - m_fromMs;
		if ((m_now.planned >= kFrames && ms >= kMs) || (m_now.planned >= kFewFrames && ms >= kFewMs)) {
			m_last[m_next] = m_now;
			m_next = (m_next + 1) % kStretches;
			m_count = m_count < kStretches ? m_count + 1 : kStretches;
			m_now = {};
		}
	}

	// More than of in every in of them, all told and in three stretches of four. Never before the fourth.
	bool TooMany(const unsigned of, const unsigned in) const
	{
		int bad = 0;
		for (const Count& c : m_last) {
			bad += (unsigned long long)c.missed * in > (unsigned long long)c.planned * of;
		}
		return m_count == kStretches && bad >= kBad && (unsigned long long)Missed() * in > (unsigned long long)Planned() * of;
	}

	// More than half in each of the last so many stretches.
	bool Hopeless(const int stretches) const
	{
		for (int i = 1; i <= stretches; i++) {
			const Count& c = m_last[(m_next + kStretches - i) % kStretches];
			if (i > m_count || c.missed * 2 <= c.planned) {
				return false;
			}
		}
		return stretches > 0;
	}

	unsigned Planned() const { return Sum(&Count::planned); }
	unsigned Missed() const { return Sum(&Count::missed); }
	unsigned Late() const { return Sum(&Count::late); }

private:
	struct Count {
		unsigned planned = 0, missed = 0, late = 0;
	};
	unsigned Sum(unsigned Count::* what) const
	{
		unsigned n = 0;
		for (const Count& c : m_last) {
			n += c.*what;
		}
		return n;
	}
	Count m_now, m_last[kStretches];
	int m_next = 0, m_count = 0;
	unsigned long long m_fromMs = 0;
};

// The frame generation's way back into step.
//
// A picture of the film holds the render thread for about a frame of it, from its sample to the last frame
// of its interval on its refresh. Once it is behind -- its first pictures, a model being loaded, anything
// that held it up -- nothing gives it back the time: every interval is asked for late, loses its first
// frame, and goes on losing it on a GPU that has the time for all of them. An RTX 4060 held to 600 MHz
// played the same film with the same generator in step on one run, 60 frames a second and a new one on
// every refresh, and 40 ms behind on another, 44 of them, for as long as it lasted.
//
// So where three intervals in a row come short, something is given up for the rest to be in time: the frames
// that wait late of their refreshes, as many as they are late by, or, those on time, a picture of the film
// before anything is spent on it, the frames made across the gap taking its place. Three times at most one after
// the other, one earned back by every twelve intervals in step: where that is not enough the GPU has not the
// time, and the generator is to be left (Spent, and CShortFrames).
class CCatchUp
{
public:
	static constexpr int kRun = 3, kTokens = 3, kGood = 12, kWait = 96;

	void Reset() { *this = CCatchUp(); }

	// A picture's interval was presented, short of a frame or not. True: something is to go.
	bool Picture(const bool bShort)
	{
		if (!bShort) {
			m_run = 0;
			if (++m_good >= kGood) {
				m_good = 0;
				m_tokens = m_tokens < kTokens ? m_tokens + 1 : kTokens;
				m_bSpent = false;
				m_wait = 0;
			}
			return false;
		}
		m_good = 0;
		if (m_wait > 0) {
			m_wait--;
			return false;
		}
		if (++m_run < kRun) {
			return false;
		}
		if (m_tokens == 0) {
			m_bSpent = true;
			m_tokens = 1;   // tried once more, later
			m_wait = kWait;
			m_run = 0;
			return false;
		}
		m_tokens--;
		m_run = kRun - 1;   // still short at the next one: another at once
		return true;
	}

	// Leaving pictures out has not brought it back.
	bool Spent() const { return m_bSpent; }

private:
	int m_run = 0, m_good = 0, m_tokens = kTokens, m_wait = 0;
	bool m_bSpent = false;
};

// CPresentSchedule
//
// Which refresh each picture is for, and when to call Present so that it gets it.
//
// A renderer that presents a picture when its time comes leaves the rest to chance:
// the picture is shown on whichever refresh follows, a refresh or two later, and when
// the film has one frame per refresh -- 25 fps on a television at 25 Hz -- that chance
// is drawn once, when the film starts, and kept. Measured in MPC-HC on a television at
// 25 Hz, through the video processor with HDR output: Present called on a vertical
// blank put the picture on the screen 80 ms later, every picture, with the Sync offset
// reading anything from -8 to +46 ms from one start to the next, since it only says
// when Present returned.
//
// What decides is where in a refresh Present is called. Called at any moment from a
// blank until a few milliseconds before the next, the picture is shown on the blank
// after that one: "depth" 1, the compositor's refresh. Called in those last few
// milliseconds it slips one more, and not every time -- 5 ms before the blank at 25 Hz
// lost a picture in twelve, 2 ms before did every time; at 60 Hz the last 2 to 3 ms.
// So Present is called a third of a refresh after a blank, clear of that edge and of
// the one at the start of a refresh (kCallPhase), and the refresh it then lands on is
// known in advance.
//
// From there the rest follows. DXGI gives the time of the refreshes; the reference
// clock gives the moment the picture is due; the refresh nearest to that moment is
// the picture's. A film with a whole number of refreshes per frame then keeps that
// step, picture after picture, and is only moved -- one picture given a refresh more,
// or left out -- when the two clocks have drifted three quarters of a refresh apart:
// the nearest refresh alone would flicker between two whenever the picture's time
// fell half way. And the sample has to be asked for early enough to be drawn before
// its Present, which is what CRenderAhead is for.
//
// How deep the queue is, is measured and not assumed: DXGI says on which refresh each
// Present ended up, and three in a row that disagree with the depth in use change it.
//
// One picture waits at a time (SetMaximumFrameLatency(1)), and that is what makes a
// queue that has gone wrong visible at once. Two Presents inside one refresh -- the
// burst a film starts with -- and the second does not return until the first has been
// taken; it then goes in just after that refresh instead of well before it, is itself
// still waiting when the next Present comes, and so on for as long as the film plays:
// every picture a refresh late, and 35 ms spent inside each Present at 25 Hz. It does
// not mend by itself. A Present that had to wait says so by the time it took, and the
// pictures after it are called a refresh later than they would have been, where
// nothing is in their way; if that leaves them too far from their own time one of
// them is left out, and they are back where they were.

class CPresentSchedule
{
public:
	// Called this far after a refresh, as a part of the refresh, and never more than
	// this many milliseconds. Not later, because of the edge described above. Not
	// earlier either: the start of a refresh is an edge too. In the bench's window a
	// Present called 3 ms after a refresh was in time or not from one picture to the
	// next -- every second or third then waited a whole refresh, 22 pictures were lost
	// in the first 1.6 s of a film at 25 fps, and the depth was measured as 2, then
	// as 0. A third of the way in is clear of both, there and fullscreen in a player.
	static constexpr double kCallPhase = 1.0 / 3.0;
	static constexpr double kCallPhaseMaxMs = 15.0;
	// A Present later than this before a refresh is not counted on to make it.
	static constexpr double kGuardPhase = 0.3;
	static constexpr double kGuardMaxMs = 12.0;
	// DXGI's refresh times are good to a few microseconds; one this far from the refreshes'
	// grid is not a refresh's (Seen). kRegrid times in a row off it by the same amount are
	// the refreshes moved.
	static constexpr double kOnGridPhase = 0.05;
	static constexpr double kOnGridMinMs = 0.5;
	static constexpr int kRegrid = 8;
	// How far a picture may sit from its own time, in refreshes, before the step is broken.
	static constexpr double kRelock = 0.75;
	// A swap chain whose flips the system has begun to hold back. Measured in MPC-HC at
	// 23.976 Hz, the picture on a plane of its own: after 30 to 55 minutes of playing in
	// one session -- 30, 35, 37, 38, 39 and 45 on a 4K HDR10 film, 55 on a 1080p SDR one --
	// one picture every 1.0245 s reached the screen a refresh after the one it was
	// presented for, the GPU done with it 33 ms and Present called 27 ms before that
	// refresh, and the next was left out to catch up: two hitches a second for as long as
	// the film went on, 1110 of each in 19 minutes. That period is the beat of the screen's
	// rate with 23 Hz, 1 / (f - 23), to a few hundredths of a percent in each of four
	// sessions: the flips were let through 23 times a second. The graphics kernel's own
	// events say why: once its VSync smoothing has been reset it goes by the mode's period,
	// which it holds as 1/23 s, and the hardware flip queue spaces the flips by it
	// (README-DLSS5.md, "A swap chain that starts skipping flips"). Neither a deeper queue,
	// a pause nor a seek changed anything; resizing the swap chain to its own size ended it
	// at once, every time. With
	// the GPU's hardware scheduling off there was none in a session of 90 minutes.
	//
	// So the late pictures that were ready in time are watched for that beat. Late ones on
	// refreshes at most kStuckGroup apart are one group -- a stall of the system puts
	// several in a row late, the held-back flips one and the picture after it -- and a group
	// that begins the beat's spacing after the one before, within kStuckTolerance, carries
	// a run on; any other begins it again. kStuckRun groups in a run, three seconds at
	// 23.976 Hz, and the renderer renews the swap chain
	// (CDX11VideoProcessor::RenewSwapChainIfStuck). The rule before this one, five ready
	// pictures late in eight seconds, was set off once in 90 minutes by two stalls 0.3 s
	// apart; this one, replayed on eight hours of traces, acts at the start of each of the
	// seven times it happened and nowhere else, at three groups in a run as at five.
	// Another fractional rate, 29.97 or 59.94 Hz, would beat with its own whole number: not
	// measured. A mode of a whole number of hertz has no beat, and the rule is off.
	// How long after its refresh a picture is given for DXGI to name it: it always had 5.6 ms after,
	// the soonest it is asked (13 000 readings at 60 Hz in a window, 5 000 in MPC-HC's fullscreen).
	static constexpr double kSeenAfterMs = 4.0;
	static constexpr int kStuckGroup = 3;        // refreshes
	static constexpr int kStuckRun = 4;
	static constexpr double kStuckTolerance = 0.10;
	// The first pictures after a start or a seek come as they can, the very first late
	// by force. Until this many have been shown the nearest refresh is simply taken,
	// so that the step is the right one when it starts being kept.
	static constexpr int kSettling = 6;
	// A picture is left out so that the one after it is on time. It has been drawn by
	// then, so that only works when the next one can be drawn and still be in time
	// for its refresh, which a film whose pictures take most of a frame to draw
	// cannot do. Measured with DLSS 5 NR on a 25 fps film: at 52 ms a picture every
	// one came behind and every one was left out, 744 of 767, a screen that moved once
	// in two seconds; at 33 ms, on a 25 Hz screen, one picture a refresh late was
	// followed by one left out, whose own drawing made the next a refresh late again,
	// and the film played at 12.5 pictures a second for as long as it lasted (463 left
	// out of 944). So when leaving this one out would not put the next on time, this one
	// is shown where it still can be and it is the next that goes, before anything is
	// spent on it (Plan::bSkipNext).
	//
	// And whatever the reason, never more than this many drawn and left out in a row:
	// the screen moves.
	static constexpr int kMaxDropRun = 8;
	// A picture's time is its stamp, and a stamp is not exact: Matroska keeps them to the
	// millisecond, so a 23.976 fps film steps 41, 42, 42, 41... ms, half a millisecond
	// either way of the truth. Where a frame lasts a whole number of refreshes that is
	// nothing. Where it does not -- 2.5025 refreshes at 60 Hz -- the pictures' times cross
	// half way between two refreshes once every 8.3 s, the nearest refresh flips between
	// the two for as long as the rounding straddles it, and the 3:2 cadence breaks five or
	// six times in half a second where once was all it needed: 78 breaks in 116 s of the
	// bench's film, measured on the screen itself. So the time the schedule goes by is the stamp
	// carried forward a frame at a time and drawn a thirty-second of the way towards each
	// new stamp (kDueGain), which leaves a few hundredths of a millisecond of the rounding:
	// 18 breaks in the same 116 s, one each time the cadence has to change step. A stamp
	// further than kDueResetMs from where the frames put it is a clock or a stream that
	// moved, and is taken as it is.
	static constexpr double kDueGain = 1.0 / 32.0;
	static constexpr double kDueResetMs = 4.0;
	// Where the cadence slips, and what is shown on the refresh it adds (SetCadenceSlips).
	//
	// A screen a little faster than the film's whole step -- 23.976 fps at 60.000 Hz, 2.5025
	// refreshes a frame where the 3:2 cadence gives 2.5; 29.97 or 59.94 fps at 60.000 Hz,
	// 2.002 and 1.001 where the step is 2 and 1; a film at its own rate whose clock and the
	// screen's drift some parts in a million apart -- has to give one picture a refresh more
	// now and then: a 3,3 every 200 pictures (8.34 s) at 23.976 fps on 60 Hz, a picture held
	// 3 refreshes or repeated every 16.7 s at 29.97 and 59.94, one in an hour or so at the
	// film's own rate. Where it falls is free within a little of the picture's time, and on
	// a scene cut it does not show. So the step is kept past the point where the nearest
	// refresh would break it, and broken on the first cut found from kSlipEarly of a refresh
	// before that point (a 3:2 cadence) or half a refresh (a whole step) -- the picture that
	// opens the new shot is shown a refresh later, the last of the old one holding the screen
	// a refresh longer -- and at the latest kSlipEarly after it (3:2), or when a picture would
	// be shown kSlipLimitMs before its time, or kRelock of a refresh, whichever is more (a
	// whole step). That last one may show a picture made between the two (Plan::bSlipMade) on
	// the refresh it adds. A picture shown too late rather than too early, at a film's own
	// rate, is left out on a cut instead.
	//
	// In a 3:2 cadence only a 2 is made a 3, never a 3 a 4 -- save for a made picture that
	// would not be ready in time on a 2 (SetMadeMs): the forced slip is then taken on the 3
	// before it, a picture sooner, and the made picture goes on the 3's fourth refresh. It has
	// from the 3's Present to that refresh -- four refreshes, where a 2 leaves three -- to
	// draw the picture after it and make itself. A 4 takes a whole refresh where a 3,3 takes
	// half: such slips come half as often, every 16.7 s at 23.976 fps on 60 Hz, and the
	// pictures between them are shown up to 12.5 ms after their time as well as before it.
	//
	// A cut that opens on a picture of 3 gives the slip to the picture after it: the first
	// picture of the new shot holds the
	// screen a refresh longer. And a slip there takes half a refresh, the 3 and the 2 trading
	// places, so its window is half a refresh wide, kSlipEarly each side of the point. A
	// forced slip leaves the cadence at the window's start, and a cut soon after may take the
	// next one there and then (seen in MPC-HC, 0.7 s apart): the forced one was shown anyway,
	// the second is on a cut, and the slips come no more often for it over the film.
	enum CadenceSlips { CadenceSlipsWhereTheyFall = 0, CadenceSlipsOnCut = 1, CadenceSlipsOnCutOrMade = 2 };
	static constexpr double kSlipEarly = 0.25;        // refresh
	static constexpr double kSlipLimitMs = 17.0;
	// The screen this much faster than 2.5 refreshes a frame, give or take kNearCadenceTol:
	// a 3:2 cadence whose slip can be placed. 0.001 is 60.000 Hz against 23.976 fps.
	static constexpr double kNearCadence = 0.001;
	static constexpr double kNearCadenceTol = 0.0006;
	// A whole step is watched for cuts only where it owes a slip at least every 2500 pictures:
	// this far, in refreshes a frame, from its whole number. 29.97 or 59.94 fps on 60.000 Hz
	// are 0.002 and 0.001 from it (a slip every 500 and 1000 pictures), 23.976 fps on 24.000 Hz
	// 0.001, 23.976 on 120 Hz 0.005. A film at the screen's own rate (23.976 at 23.976 Hz, 25 at
	// 50, 24 at 120) is a few parts in a million from it, its clock's and the screen's drift: a
	// slip an hour or so, which the renderer need not copy and measure every picture for.
	static constexpr double kSlipsOften = 0.0004;
	// And only once the film has been in such a cadence for so many pictures in a row. How long one
	// lasts is measured on stamps rounded to the millisecond, and off by a thousandth over the first
	// ones: a 24 fps film on a 60Hz screen read as a 23.976 one now and then in its first second and a
	// half, never on more than two pictures running, and the renderer made all that an interpolated
	// frame takes, for a film that never needs one, and held it to the end. As many without, and more,
	// say that it is over.
	static constexpr int kSlipsSure = 24;
	static constexpr int kSlipsGone = 240;

	struct Plan {
		bool bValid = false;       // a refresh was chosen; otherwise present as before
		bool bDrop = false;        // no refresh left worth having: do not present it
		bool bSkipNext = false;    // the sample after this one is to be left out undrawn
		bool bRepeat = false;      // the picture before it is given a refresh more
		// The slip of a cadence placed on a scene cut (kSlipEarly). A cut found on this
		// picture shows it a refresh later (bSlipIfCut) or leaves it out (bDropIfCut):
		// ApplyCut does it. bSlipForced: no cut came in time, and the refresh before this
		// one is the one added; bSlipMade: a picture made between the two may go on it
		// (MadePlan). bSlipOnCut: ApplyCut took the slip on a cut. bBetween: the plan of
		// such a made picture, not of a drawn one.
		bool bSlipIfCut = false;
		bool bSlipNextIfCut = false;   // a 3 in a 3:2 cadence: a cut on it slips the next picture
		bool bDropIfCut = false;
		bool bSlipForced = false;
		bool bSlipMade = false;
		bool bSlipOnCut = false;
		bool bBetween = false;
		bool bFrame = false;       // one of the frame generation's (ChooseFrames): the step is its own
		float t = 1.0f;            // and where it falls between the last picture (0) and this one (1)
		int interval = 1;          // the sync interval to give Present (kFgLeadMs)
		long long refresh = 0;     // the refresh it is for
		long long tickCall = 0;    // when to call Present
		long long tickWanted = 0;  // when it would have been called, had the picture come in time
		long long tickRefresh = 0; // when that refresh is
		long long tickDue = 0;     // when the picture's own time is, as the schedule goes by it
		long long tickStamp = 0;   // and when its stamp is
	};

	void Reset();   // another swap chain or another display mode; the counts go on
	void Flush();   // the film goes on from somewhere else
	// The pictures still on their way are not counted late for never having been seen: what comes
	// next, or when DXGI is asked, does not tell the two apart.
	void UnjudgePending();
	// One of CadenceSlips. Kept across Reset and Flush.
	void SetCadenceSlips(int mode);
	// What a made picture takes the GPU now, once the picture after it is drawn: where a 2
	// of a 3:2 cadence leaves it too little time, a forced slip goes on a 3.
	void SetMadeMs(double ms) { m_madeMs = ms; }

	// DXGI's account of the swap chain, as often as it is read. nominalPeriodMs is the
	// display mode's, until the refreshes themselves have said better. Returns how many
	// refreshes DXGI's count was found off its own times by and gone by the times instead
	// (negative: refreshes it did not count); 0 almost always.
	// tickNow: when DXGI was asked; 0, at the refresh it names.
	int Seen(unsigned lastPresent, const DXGI_FRAME_STATISTICS& stats, double nominalPeriodMs, long long tickNow = 0);
	// How many times DXGI gave off its refreshes' grid so far, its count gone by instead.
	unsigned TimesOffGrid() const { return m_timesOffGrid; }
	bool Ready(long long tickNow) const;

	// tickStamp: when the reference clock reaches the picture's stamp, on the performance
	// counter. frameMs: how long a picture of this film lasts. drawMs: how long one
	// takes from its sample to being ready to present. The plan's tickDue is the
	// picture's time as the schedule went by it (kDueGain).
	Plan Choose(long long tickNow, long long tickStamp, double frameMs, double drawMs);

	// Whether Choose would leave out a picture due then, were it drawn in no time at all: too far behind its
	// time, or its refresh taken by the one before. Asked before anything is spent on it, where the GPU is
	// still at the one before.
	bool Gone(long long tickNow, long long tickStamp, double frameMs) const;
	// Whether a scene cut was found on the picture, once known and before its Present:
	// takes the slip the plan left to a cut (bSlipIfCut, bDropIfCut).
	void ApplyCut(Plan& plan, bool bCut);
	// The plan of a picture made between the last one shown and `next`, for the refresh
	// a forced slip adds (bSlipMade); not valid when there is none, or no time left for it.
	// t: where that refresh falls between the two pictures' own times, 0 to 1.
	Plan MadePlan(long long tickNow, const Plan& next, double& t) const;

	// Frame generation: every refresh -- or every `every`-th, a rate the screen's divides --
	// shows the film as it is at that refresh's own moment, a delay after it, and no refresh
	// repeats the one before. The delay is set where the film has settled, the last picture's
	// own refresh against its time, and brought back to where the cadence keeps a film if it
	// started late.
	//
	// A film and a screen that nearly fit -- a whole number of refreshes a frame, the 3:2
	// cadence's 2.5, 30 fps at 50 Hz's 5/3... (kFgNear) -- are held to the fit, so that the drawn
	// pictures keep refreshes of their own: one refresh in five at 24 fps on 60 Hz. What the
	// two rates are apart then moves the film against its clock a little every picture, 0.1% for
	// 23.976 fps on 60 or 120 Hz: the refresh owed for it is the cadence's hiccup, and it is
	// interpolated. Once the delay is past half a notch (kFgSlip) from where it was set -- a
	// notch: from one delay that fits to the next, a refresh, half one in a 3:2 cadence -- it
	// glides one notch back, the film shown kFgGlide slower or faster meanwhile, every refresh
	// of that stretch a picture made between two drawn ones. Half a second of it every 8.3 s
	// for 23.976 fps on 60 Hz, and the film never further from its time than that half notch.
	//
	// The frames between two pictures need the second drawn, from the moment the render thread has
	// presented the next to last frame of the interval before: the queue's depth and some
	// kFgLeadRefreshes to the last moment the first of them can be ready, 39.5 ms at 60 Hz and
	// half that at 120. In that time the GPU has the last picture of the interval before to make,
	// this one to draw and the first to make from it: the whole of a 24 fps film's interval, with a
	// GPU that keeps up and no more. At 120 Hz a chain that takes 15 ms to draw had no time left
	// for that first one, shown a refresh late every interval or two in MPC-HC with the GPU idle a
	// quarter of the time; at 60 Hz, 16 ms of drawing and VFG's medium model at 12 had none for one
	// in four, 0.1 to 0.5 ms short each time. So the frames are presented earlier, where there is
	// one for every refresh: FrameQueue() of them wait in the swap chain, each for the refresh
	// after the one before it (Plan::interval, which counts a refresh left without one), and the
	// render thread is that much ahead.
	//
	// With frames waiting, or each Present waiting for the one before, nothing says any more how
	// deep the queue is on its own (Pending::bSafe): the depth stays what the first pictures showed,
	// 1 where a player goes full screen as the film starts and the desktop composed them, and a
	// refresh too much from then on. Every Present then waits, the film on time: kFgWaits of them
	// more than not, and the depth is taken one down; put back should a frame come late after that
	// (m_bFgDepthLowered).
	//
	// A frame shown on another refresh than its own -- the GPU came late with it, the desktop
	// missed one, the film started on a burst -- moves every one after it by as much, for as long
	// as the film plays: they follow one another, and no step is left to call them later. Seen so
	// for kFgOff frames in a row, as many are left out, or the next held that much longer. Should
	// they be off again soon, a GPU that cannot do them or a film whose start is not over, twice
	// as many before the next correction, up to kFgOffMost, until kFgOnTime in a row were right; at once where
	// the lateness costs every picture a frame (FramesBehind), and by the frames left out for it in any case.
	// It keeps being tried: late, the render thread waits in Present for the frames before to go,
	// and has that much less time for the picture that made them late. 2 and 3 refreshes late was
	// as stable as on time, at 120 Hz, for the GPU that kept up once it was put right.
	//
	// 0: off, the schedule is Choose's alone. Kept across Reset and Flush.
	static constexpr double kFgNear = 0.0015;
	static constexpr double kFgSlip = 0.6;     // notch
	static constexpr double kFgGlide = 0.02;
	static constexpr double kFgLeadMs = 56.0;
	static constexpr double kFgLeadRefreshes = 2.37;
	static constexpr double kFgLeadLeastMs = 40.0;
	static constexpr int kFrameQueueMost = 4;
	static constexpr int kFgWaits = 24;
	static constexpr int kFgOff = 12;
	static constexpr int kFgOffMost = 600;
	static constexpr int kFgOnTime = 150;
	// times: 2, 3 or 4 frames a picture of the film instead, on whatever screen there is: the
	// drawn pictures all shown, each on the refresh nearest its moment, and one, two or three made
	// between two of them, spread evenly and on the nearest refresh too. A made one is of that
	// refresh's own moment, as ever, and not of the even one, half a refresh away at most: the
	// film's motion on the screen strays a fifth to a half less from its time for it. They are held
	// unevenly where the screen is no multiple of them, 48 a second on 180 Hz for 4, 4, 4 and 3
	// refreshes. Where it is, they are every k-th refresh, as for a target; where the screen has
	// not as many refreshes, every one has its frame, as with neither.
	//
	// With every refresh given a frame the frames are kept waiting by what a refresh lasts; these
	// are further apart, and the time the first of an interval has is two of them and a third of a
	// refresh: 45 ms of a 24 fps film twice over, no less than a picture lasts, and 24 of it four
	// times over. As many are kept waiting as give it kFgLeadLeastMs: none, one and two. DXGI keeps
	// a frame on the screen for the sync interval it was itself presented with, and what lies
	// between two frames is therefore the first one's (Plan::interval): given to the second, the
	// frames were held 2, 1 and 2 refreshes where 1, 2 and 2 were meant, one in three of them a
	// refresh from its own (MPC-HC at 120 Hz, a 24 fps film three times over). The last frame of an
	// interval waits for the next picture to be told how long: HeldInterval.
	void SetFrameGeneration(int every, int times = 0);
	// How many frames may wait in the swap chain beyond the one, which its buffers bound, and how
	// many do (SetMaximumFrameLatency: one more).
	void SetFrameQueueMost(int most) { m_fgQueueMost = most < 0 ? 0 : most > kFrameQueueMost ? kFrameQueueMost : most; }
	int FrameQueue() const;
	// How long before a picture's own refresh, a film's picture's time apart, the render thread is
	// free to draw it: what its sample has to come earlier by.
	double FrameAheadMs(double refreshMs) const;
	// The sync interval of the frame held back from the picture before, as the last ChooseFrames
	// found it; 0, the one its plan has.
	int HeldInterval() const { return m_fgHeldInterval; }
	// For the picture with this stamp, once the film has settled: the plans of every refresh
	// from the last one shown up to it, in order, each with its t (Plan::t) -- 1, this picture
	// itself; 0, the one before as it was drawn; between, a picture to make. At most max.
	// 0 when frame generation has nothing to do here (off, not settled, a film at the
	// screen's rate or faster, a refresh time DXGI has not given): Choose then, for this
	// picture. A frame whose refresh can no longer be had is left out, and one for frames that are
	// shown off their refreshes (FramesLate). tickDrawn: when the GPU is reckoned to be done with this
	// picture, drawn or being drawn; no frame of its interval is presented before. 0, not known.
	int ChooseFrames(long long tickNow, long long tickStamp, double frameMs, Plan* out, int max, long long tickDrawn = 0);
	double FrameDelayMs() const;   // that delay; 0 until it is set
	// The pictures come short of a frame one after the other (CCatchUp). Where the frames are shown late of
	// their refreshes, that is why, and the next interval puts them right: true. False, they are on time, and
	// it is the film that is behind.
	bool FramesBehind() { m_bFgOffNow = m_fgOffBy > 0; return m_bFgOffNow; }
	unsigned FrameSlips() const { return m_counts.fgSlips; }   // hiccups interpolated, a notch each
	// The film and the screen fit closely enough for hiccups to be owed, and often enough to be
	// seen (kSlipsOften): what the statistics say of them.
	bool FrameSlipsOwed() const { return m_bFgSlipsOwed; }
	unsigned FramesMade() const { return m_counts.fgMade; }    // shown, made between two
	unsigned FramesLate() const { return m_counts.fgLate; }    // left out: their refresh passed, or to be on it again
	// A frame planned as made was shown as the drawn picture nearest it instead: a cut lies there,
	// or there was no time to make it.
	void FrameNotMade(bool bCut) { if (m_sinceFlush >= kSettling) (bCut ? m_counts.fgAtCut : m_counts.fgNotMade)++; }
	unsigned FramesNotMade() const { return m_counts.fgNotMade; }
	unsigned FramesAtCut() const { return m_counts.fgAtCut; }
	// The last moment the GPU can finish a picture planned for plan.refresh and still have
	// it shown there, less the guard: that refresh, where the picture is flipped to the
	// screen itself (depth 0), and the refresh before where the desktop composes it (depth 1,
	// a window): the desktop takes what is finished when it starts. A frame after others seen
	// late on the screen goes as late as they do, and has that much longer.
	long long ReadyBy(const Plan& plan) const;
	// A sample was left out before it was drawn, as a Plan asked.
	void LeftOut();
	// A made picture was not finished by its refresh and was left out: the slip it was for
	// showed as a plain one.
	void MadeLate();
	// msInside: how long Present took to return. bReady: the GPU had finished the picture
	// by then. bReplaceable: presented so that the next one takes its place if its refresh is
	// missed (a sync interval of 0), which DXGI then says nothing of: the next is on time, and the
	// count has gone past this one.
	void Presented(unsigned presentId, const Plan& plan, long long tickCalled, double msInside, bool bReady, bool bReplaceable = false);
	// The flips have begun to be held back (kStuckRun): once, and the count starts again.
	bool FlipsStuck();
	// The refreshes between two of the held-back flips: the display mode's rate over its
	// part above a whole number of hertz. 0 for a mode of a whole number, or none known.
	double StuckSpacing() const;

	// All of the counts from nothing: the film starts, or starts again from a pause or another place.
	// The count of the pictures received has always started over there, and 11 hiccups were said of 85
	// pictures. Another swap chain or display mode is no such moment, and changes none of them.
	void ClearCounts() { m_counts = Counts(); }
	// For the statistics. What happened while the film played: the pictures it loses
	// in the first moments after a start or a seek are not counted.
	int Depth() const { return m_depth; }
	unsigned RepeatedCount() const { return m_counts.repeated; }
	unsigned DroppedCount() const { return m_counts.dropped; }
	unsigned LateCount() const { return m_counts.late; }      // shown later than the refresh chosen
	// Cadence slips (SetCadenceSlips): taken on a cut, forced for want of one, and of those
	// forced, how many showed a made picture on the refresh they added, and how many had one
	// made that came too late to be shown.
	unsigned SlipsOnCut() const { return m_counts.slipsOnCut; }
	unsigned SlipsForced() const { return m_counts.slipsForced; }
	unsigned MadeShown() const { return m_counts.madeShown; }
	unsigned MadeLateCount() const { return m_counts.madeLate; }
	// The step is being kept past the nearest refresh, waiting for a cut.
	bool SlipWaiting() const { return m_bSlipWaiting; }
	// The film is in a cadence whose slips are placed and come often enough to be watched for
	// (kSlipsOften, kSlipsSure): what the renderer copies pictures out and looks for cuts for.
	bool SlipsPlaced() const { return m_bSlipCadence; }
	// How long drawing a picture and making the one before it may take together, at most, for the made
	// one to be there for its refresh: from the Present of the picture before the slip, a 3 made a 4
	// where the cadence has one (SetMadeMs). 0, not known.
	double MadeRoomMs(double frameMs) const;
	bool ShownKnown() const { return m_bShownKnown; }
	double ShownOffsetMs() const { return m_shownOffsetMs; } // the last one DXGI reported: its refresh, less its time
	double PeriodMs() const;

private:
	long long RefreshTime(long long index) const;
	double RefreshIndex(long long tick) const;   // fractional
	long long SmoothDue(long long tickStamp, double frameMs);

	// The refreshes: the last one DXGI timed, and how long one lasts.
	bool m_bClock = false;
	long long m_anchorIndex = 0;
	long long m_anchorTick = 0;
	long long m_baseIndex = 0;     // an older one, to measure the period over,
	long long m_baseTick = 0;
	long long m_midIndex = 0;      // and the one that takes its place when it has grown too old
	long long m_midTick = 0;
	double m_period = 0;           // ticks
	double m_nominalMs = 0;
	unsigned m_lastSync = 0;
	// Seen: a count that disagreed with a time on the grid, by this many refreshes, once;
	// a second time alike and the count is the one astray.
	bool m_bCountDoubt = false;
	long long m_countDoubtBy = 0;
	// Seen: times off the grid in a row, and how far off the first of them was (refreshes).
	int m_offGridRun = 0;
	double m_offGridPhase = 0;
	unsigned m_timesOffGrid = 0;   // all of them, for the trace (kept across Reset)

	// What was presented and is not yet known to be on the screen.
	struct Pending {
		unsigned id = 0;
		long long refresh = 0;     // the one chosen
		long long firstAfter = 0;  // the first refresh after the call
		long long tickDue = 0;
		bool bSafe = false;        // called far enough from both refreshes to tell the depth by
		bool bCounted = false;     // presented once the film had settled: late counts if it is
		bool bReady = false;       // the GPU had finished it when Present was called
		bool bFrame = false;       // the frame generation's
		bool bReplaceable = false; // the next takes its place if it misses its refresh
		bool bMissed = false;      // DXGI still named the one before when its refresh had come
	};
	// Room for every frame the frame generation presents between two drawn pictures, a few
	// pictures' worth, while DXGI catches up with what reached the screen.
	static constexpr int kPending = 32;
	Pending m_pending[kPending] = {};
	int m_nPending = 0;

	int m_depth = 1;
	int m_observed[3] = { 1, 1, 1 };
	int m_nObserved = 0;

	// The pictures that were ready and still shown late, in groups (kStuckGroup): the
	// refresh the last group began on and the last one late in it, and how many groups in a
	// row have begun the beat's spacing apart (kStuckRun).
	void LateReady(long long refresh);
	bool m_bLateGroup = false;
	long long m_lateStart = 0;
	long long m_lateLast = 0;
	int m_stuckRun = 0;

	bool m_bLast = false;          // a picture has been given a refresh since the last flush
	long long m_lastRefresh = 0;
	long long m_lastGap = 0;       // refreshes between the last two pictures shown (0: not known)
	long long m_lastDue = 0;       // the last picture's own time, as the schedule went by it

	int m_cadenceSlips = CadenceSlipsWhereTheyFall;
	double m_madeMs = 0.0;         // SetMadeMs
	bool m_bSlipWaiting = false;
	bool m_bSlipCadence = false;
	int m_slipRun = 0;             // pictures in a row that say otherwise (kSlipsSure, kSlipsGone)
	bool m_bSlipNext = false;      // the last picture opened a shot on a 3: this one takes the slip

	// Frame generation (SetFrameGeneration, ChooseFrames).
	int m_fgEvery = 0;             // the refreshes a frame is held, 1 where they are not even (m_bFgUneven)
	int m_fgAsked = 0, m_fgTimes = 0;   // what was asked for: SetFrameGeneration
	bool m_bFgUneven = false;      // m_fgTimes frames a picture, on refreshes that are not evenly apart
	double m_fgStep = 0;           // ticks between two frames, once known
	bool m_bFgLocked = false;      // its delay set since the last flush
	double m_fgDelta = 0;          // ticks: a refresh shows the film as it was this long before it
	double m_fgHome = 0;           // what it was set to, which it stays within kFgSlip of
	double m_fgGlide = 0;          // ticks it still has to move: a hiccup being interpolated
	long long m_fgPhase = 0;       // the refreshes the delay fits on, and with every > 1 is presented on
	bool m_bFgSlipsOwed = false;
	int m_fgQueueMost = 0;
	long long m_fgPrev = 0;        // the refresh of the frame planned last, or of the picture before them
	long long m_fgRecent[kFrameQueueMost + 1] = {};   // and those of the frames before it, itself first
	int m_fgHeldInterval = 0;
	bool m_bFgFirst = false;       // no frame of its own yet since the delay was set
	// Frames seen on another refresh than their own (FrameSeen): by how many, from which Present
	// on, and how many of them have it put right; the Presents before m_fgSeenFrom went in before
	// the last time it was.
	void FrameSeen(unsigned id, int by);
	int m_fgOffBy = 0;
	int m_fgOffRecent[3] = {};
	unsigned m_fgOffSeen = 0;
	unsigned m_fgOffFirst = 0, m_fgOffLast = 0;
	int m_fgOffNeeded = kFgOff;
	bool m_bFgOffNow = false;                 // put right at the next interval, however few were seen off (FramesBehind)
	bool m_bFgOnTime = false;
	unsigned m_fgOnTimeFirst = 0;
	unsigned m_fgSeenFrom = 0;
	unsigned m_lastPresentId = 0;
	int m_fgWaits = 0;             // Presents of frames that waited, of the last ones, while all was on time
	bool m_bFgDepthLowered = false;// the depth was taken down for that (Presented)

	// The pictures' times as the schedule goes by them (kDueGain).
	bool m_bDue = false;
	double m_dueSmooth = 0;        // ticks
	long long m_dueStamp = 0;      // the last stamp's own time, ticks
	int m_sinceFlush = 0;          // how many, up to kSettling
	int m_dropRun = 0;             // pictures left out since the last one presented

	// What the statistics count, all of it from the same moment (ClearCounts).
	struct Counts {
		unsigned repeated = 0, dropped = 0, late = 0;
		unsigned slipsOnCut = 0, slipsForced = 0, madeShown = 0, madeLate = 0;
		unsigned fgMade = 0, fgLate = 0, fgNotMade = 0, fgAtCut = 0, fgSlips = 0;
	} m_counts;
	bool m_bShownKnown = false;
	double m_shownOffsetMs = 0;
};

// CPacingTrace
//
// What became of each picture on its way to the screen, one line apiece, for a program
// to read afterwards: when the picture was taken, drawn and presented, what the
// reference clock said at that moment, and what DXGI says of the pictures already
// shown. The statistics drawn on the picture are an average of the last second seen by
// whoever is looking; whether every picture got a refresh of its own, and which one,
// is only in a list of them all.
//
// Off unless the environment variable MPCVR_PACING_TRACE names a file when the
// renderer is made. The lines are kept in memory and written when the stream is
// flushed or the renderer goes: a file written on the thread that presents would be
// measuring itself.

class CPacingTrace
{
public:
	enum : unsigned {
		Held        = 1,    // render ahead held it for its time
		VBlankWait  = 2,    // "wait for VBlank before Present" was done
		SecondField = 4,
		NotPresented = 8,   // left out to catch up a refresh
		HardwareVP  = 16,   // the video processor converted it, not the shaders
		RtxVideoHDR = 32,
		HdrOutput   = 64,
		Exclusive   = 128,
		Scheduled   = 256,  // presented for a refresh chosen in advance
		Repeated    = 512,  // the scheduler gave it a second refresh's worth of wait
		Dropped     = 1024, // the scheduler left it out
		DlssNR      = 2048, // DLSS 5 NR ran on it
		NRFlow      = 4096, // and was steadied with Optical Flow
		NRDetector  = 8192, // or with the shader detector, which is gone: no longer set
		NRVectors   = 16384, // the network was given the vectors as well
		DlssSR      = 32768, // DLSS Super Resolution enlarged it
		Skipped     = 65536, // left out before it was drawn, as the scheduler asked
		VPAfterNR   = 131072, // the video processor enlarged what DLSS 5 NR left
		SceneCut    = 262144, // cs_dlss_scene_cut.hlsl called it a cut: DLSS SR's history was dropped
		// How the last picture shown went on the screen (IDXGISwapChainMedia): put
		// together with the desktop by the compositor, scanned out from a plane of its
		// own, or flipped straight to the screen. None of the three: DXGI did not say.
		Composed    = 524288,
		Overlay     = 1048576,
		DirectFlip  = 2097152,
		// A picture made between two drawn ones (the frame generation branch gives the same
		// value to its own), here for the refresh a forced cadence slip adds.
		Generated   = 4194304,
		// Cadence slips (CPresentSchedule::SetCadenceSlips): this picture opened a scene cut
		// the slip was taken on, or no cut came in time and the slip was taken here.
		SlipOnCut   = 16777216,
		SlipForced  = 33554432,
		CadenceCut  = 67108864, // the cadence slips' own detector (CSceneCut) called it a cut
	};

	// DXGI's account of the swap chain at one moment.
	struct Shown {
		unsigned lastPresent = 0;     // the number of the last Present call
		unsigned presentCount = 0;    // the last one that reached the screen...
		unsigned presentRefresh = 0;  // ...and the refresh it reached it on
		unsigned syncRefresh = 0;     // a refresh DXGI has timed...
		long long syncQpc = 0;        // ...and when it was
	};

	struct Picture {
		long long rtStart = 0;            // the picture's time, 100 ns
		long long rtClockAtCall = 0;      // the reference clock as Present was called
		long long rtClockAtReturn = 0;    // and as it returned
		long long tickSample = 0;         // performance counter: the sample arrived
		long long tickDrawn = 0;          // its last command was issued
		long long tickAfterVBlank = 0;    // the wait for a vertical blank ended (0: none)
		long long tickPresentCall = 0;
		long long tickPresentReturn = 0;
		long long tickTarget = 0;         // the refresh it was meant for (0: none chosen)
		Shown before, after;              // around the Present call
		int renderAhead = 0;              // how early the sample was asked for, 100 ns
		unsigned flags = 0;
		// DLSS 5 NR's own account of the picture, microseconds: waiting for Direct3D 11
		// to finish its input, recording the network's work, waiting for the GPU to run it.
		int nrWaitUs = 0, nrRecordUs = 0, nrGpuUs = 0;
		// What cs_dlss_scene_cut.hlsl measured on it for DLSS SR, read back later
		// (CCutReadback): the histogram distance in thousandths, the residual's ratio to
		// the pictures before in tenths, the residual in millionths, the median correlation
		// in thousandths. -1: not measured.
		int cutHist = -1, cutRatio = -1, cutResid = -1, cutCorr = -1;
		// When the GPU was seen done with it, waiting for its Present; 0 when it was not
		// done by then, or nothing waited.
		long long tickGpuDone = 0;
		long long tickStamp = 0;          // its stamp on the performance counter, as scheduled
		long long tickDue = 0;            // and the time the schedule went by (kDueGain)
		// GPU time, microseconds, while the statistics show (CGpuStageTimes): the video
		// processor's turn, and every stage timed. -1: not measured.
		int gpuVpUs = -1, gpuAllUs = -1;
		// The HDR peak measurement (cs_hdr_resolve.hlsl), read back later: the picture's own
		// peak and the peak the curve was given, nits, and how many pictures the window held,
		// which falls back to one where it starts over at a cut. -1: not measured.
		int hdrPeak = -1, hdrUsed = -1, hdrFrames = -1;
	};

	CPacingTrace();
	~CPacingTrace() { Write(); }

	bool Enabled() const { return m_bEnabled; }
	// A line of text ahead of the pictures that follow: the display, the swap chain.
	void Note(const std::wstring& text);
	void Add(const Picture& picture);
	// The cut measures of a picture already added, found by its time.
	void SetCut(long long rtStart, const float* state);
	// Those measures (cs_dlss_scene_cut.hlsl's state) into a picture, without the flag.
	static void TakeCut(Picture& p, const float* state);
	// Its GPU times (CGpuStageTimes::Take), likewise.
	void SetGpu(long long rtStart, float vpMs, float allMs);
	// Its HDR peak measurement, the head of cs_hdr_resolve.hlsl's state, likewise.
	void SetHdr(long long rtStart, const float* state);
	// Out to the file, all but the last `keep` pictures, which SetCut and SetGpu may still fill.
	void Write(size_t keep = 0);

private:
	bool m_bEnabled = false;
	std::wstring m_path;
	std::vector<std::wstring> m_notes;
	std::vector<Picture> m_pictures;
	unsigned long long m_written = 0;
};

// CCutReadback
//
// What cs_dlss_scene_cut.hlsl said of each picture, for the pacing trace: its state
// (CDlssStabilizer::GetCutState) copied once the picture's motion is measured and read
// back a few pictures later, never waited for. A picture whose copy finds every slot
// still with the GPU goes without.

class CCutReadback
{
public:
	void Release();
	// bytes: how much of pState, from its start; 0 for all of it.
	void Copy(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, ID3D11Buffer* pState, long long rtStart,
		UINT bytes = 0);

	// What the GPU has finished, oldest first: found(rtStart, state), state as
	// GetCutState describes it, or the head of whatever buffer was copied (kFloats at most,
	// zeros past what was).
	static constexpr int kFloats = 24;
	template<class F> void Collect(ID3D11DeviceContext* pContext, F&& found)
	{
		for (;;) {
			Slot* pOldest = nullptr;
			for (Slot& slot : m_slots) {
				if (slot.bPending && (!pOldest || slot.order < pOldest->order)) {
					pOldest = &slot;
				}
			}
			D3D11_MAPPED_SUBRESOURCE mr = {};
			if (!pOldest || pContext->Map(pOldest->pStaging, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mr) != S_OK) {
				return;
			}
			float state[kFloats] = {};
			memcpy(state, mr.pData, std::min<size_t>(pOldest->bytes, sizeof(state)));
			pContext->Unmap(pOldest->pStaging, 0);
			pOldest->bPending = false;
			found(pOldest->rtStart, state);
		}
	}

private:
	static constexpr int kSlots = 8;
	struct Slot {
		CComPtr<ID3D11Buffer> pStaging;
		long long rtStart = 0;
		uint64_t order = 0;
		UINT bytes = 0;
		bool bPending = false;
	};
	Slot m_slots[kSlots];
	uint64_t m_copies = 0;
};

// CGpuStageTimes
//
// GPU time of each step a picture goes through, for the statistics: timestamp
// queries read back a few pictures later, never waited for. A picture for which
// every query set is still with the GPU goes untimed. DLSS 5 NR runs on a Direct3D
// 12 device of its own and is timed there, on its queue (CDlssNR::LastTiming).

class CGpuStageTimes
{
public:
	// NRReduce and NRCompose: DLSS 5 NR at a working size below the picture's.
	// VP: the video processor's first turn. ShaderConvert: the conversion shader.
	// Prepass: the chroma rebuilt for the video processor, a prescaler's included.
	// Resize: the resize shader. Finish: everything after it, dither included.
	// Deblock, Deband: the artifact removal on the decoded planes, as the sample is
	// copied; the write back into the processor's input is the last one's. Cadence: the
	// picture copied out for the cadence slips and measured for a scene cut. SRDownscale:
	// the Downscaling method shrinking the picture for DLSS SR's DLAA at the screen's size.
	// Motion: the shared measurement (CMotionStage), once a picture whoever wants it. Grain:
	// how much of it each place is to be given; laying it is part of Finish.
	enum Stage { Motion, NRStabilize, SR, MpvLuma, MpvChroma, VPScale, NRReduce, NRCompose,
		VP, ShaderConvert, Prepass, Resize, Finish, Deblock, Deband, Logo, Cadence, SRDownscale, Grain, StageCount };

	void Release();

	// tag: the picture's time, which the pacing trace finds the picture by (Take).
	void BeginFrame(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, long long tag = 0);
	// A picture is being timed: a query set is open.
	bool IsRecording() const { return m_iRecording >= 0; }
	void Begin(ID3D11DeviceContext* pContext, Stage stage);
	void End(ID3D11DeviceContext* pContext, Stage stage);
	void EndFrame(ID3D11DeviceContext* pContext);

	// Reads back what the GPU has finished.
	void Collect(ID3D11DeviceContext* pContext);

	// Mean time of a stage over its recent pictures; negative when it has not run lately.
	double MeanMs(Stage stage) const;

	// For the pacing trace: each picture read back since the last call, oldest first --
	// its tag, the video processor's time and that of every stage together, in ms
	// (negative: did not run).
	struct Measured { long long tag; float vpMs; float allMs; };
	template<class F> void Take(F&& found)
	{
		for (int i = 0; i < m_nMeasured; i++) {
			found(m_measured[i]);
		}
		m_nMeasured = 0;
	}

private:
	static constexpr int kSets = 8;
	static constexpr uint64_t kStalePictures = 48;

	struct QuerySet {
		CComPtr<ID3D11Query> pDisjoint;
		CComPtr<ID3D11Query> pBegin[StageCount];
		CComPtr<ID3D11Query> pEnd[StageCount];
		bool bOpen[StageCount] = {};
		bool bUsed[StageCount] = {};
		bool bPending = false;
		uint64_t picture = 0;
		long long tag = 0;
	};

	QuerySet m_sets[kSets];
	int m_iRecording = -1;
	uint64_t m_pictures = 0;
	bool m_bFailed = false;

	CRollingMs m_times[StageCount];
	static constexpr int kMeasured = 16;
	Measured m_measured[kMeasured] = {};
	int m_nMeasured = 0;
	uint64_t m_lastSeen[StageCount] = {};
};
