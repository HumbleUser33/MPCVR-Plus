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

#include <atlbase.h>
#include <atltypes.h>
#include <d3d11.h>
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "DX11Helper.h"
#include "Motion/MotionStage.h"
#include "FrameGen/EdgeAegis.h"
#include "FrameGen/echo/EchoFlow.h"
#include "FrameGen/echo/EchoSynth11.h"
#include "FrameGen/occ/OccSynth3.h"
#include "FrameGen/vfg/VfgGenerator.h"
#include "FrameGen/rife/RifeGenerator.h"

// CFrameMaker: the pictures made between two drawn ones, whatever they are made for -- a
// cadence slip no scene cut came in time for, now; the frame generation, next.
//
// It keeps the video area of the last two finished pictures, copied out of the back buffer
// before anything is drawn over them (the back buffer is not a texture a shader may read),
// and makes the picture at any instant t between them: NVIDIA's VFG where it is asked for and
// its runtime loads (CVfgGenerator, its own motion, the best pictures measured), or EchoFG
// (CEchoSynth11, the frame generation branch's port of EchoStorm's OwnSynth) -- on any card,
// and while VFG's model is still loading, which takes some 220 ms and is done on a thread of
// its own so that the film does not stop for it. EchoFG's motion is the renderer's motion
// stage's when that measured the picture (CMotionStage, the raw vectors unless told otherwise,
// which a picture made half way wants: the cleaning DLSS SR is given cost it 0.9 dB,
// FG_BENCH.md); or it is measured here on the pair, once whatever the number of pictures made
// from it: NVIDIA Optical Flow, or where it does not run, or where it is asked for (SetMotion),
// EchoStorm's own estimate and its FlowFix (CEchoFlow), 0.15 to 0.4 dB below it on a film.
//
// When to make one, and to present it, is the renderer's (DX11VideoProcessorCadence.cpp,
// CPresentSchedule): it is told what one costs the GPU now (MadeMs), which decides whether
// one can be made in time.
//
// RIFE (CRifeGenerator), where it is asked for, is not one of those: far slower than EchoFG, on a
// Direct3D 12 queue of its own, it is asked for the pictures of an interval as soon as the pair is
// there (RifePair, RifeAsk), and each is taken when its refresh comes only if it is done (TakeRife);
// EchoFG makes the others, and everything else -- the hiccups, the budget, MadeMs -- is EchoFG's.
//
// OccFGv3 is a synthesis of the filter's own (COccSynth3) in EchoFG's place, on the same raw motion, both ways
// round, and timed the same way: what is said of EchoFG's times here holds for it. Asked for, or standing in for
// VFG (SetGenerator), it steps down to EchoFG where the GPU has no time for it (StepDownOwn). It takes RIFE's
// motion where it is asked for with it (RifeIsMotion), and goes on without.

class CFrameMaker
{
public:
	static constexpr int kMaxMade = 10;      // pictures made between two drawn ones, at most: 24 fps on 240Hz, and a hiccup's
	static constexpr float kWhiteNits = 203.0f;   // the SDR white an HDR picture is compared and made under
	// StageMerged: the stage's two fields made one here, and Edge Aegis on it.
	enum class Motion { None, Stage, OpticalFlow, EchoStorm, Vfg, StageMerged };
	// Occ3Rife: OccFGv3 with RIFE's motion among those it weighs.
	enum class Generator { EchoFG, Vfg, Rife, OccFGv3, Occ3Rife };
	// Who makes the pictures that are neither VFG's nor RIFE's.
	enum class Own { EchoFG, OccFGv3 };
	// What EchoFG's pictures stand on (Settings_t::iMotionMade): Optical Flow as it comes, where
	// it runs, EchoStorm's estimate where not; Optical Flow cleaned as DLSS SR has it; EchoStorm's
	// estimate always; or Merged, Optical Flow cleaned with the camera model and given its raw vector
	// a pixel at a time where that matches the picture before better, then Edge Aegis on it
	// (CEdgeAegis::RunMerged).
	enum class Source { OpticalFlow, Cleaned, EchoStorm, Merged };

	~CFrameMaker() { Release(); }

	// The source, and how Optical Flow runs when it is measured here on the pair (its size, the
	// cleaning), and EchoStorm (CEchoFlow::SetAnalysisScale: 1, 2 or 4; 0, half size on a picture
	// more than 2560 wide): taken at the next pair. The renderer's stage, when it gives the
	// motion, was told the same.
	void SetMotion(Source source, const CMotionStage::FlowSettings& pairFlow, UINT echoScale = 0);
	Source MotionSource() const { return m_source; }
	uint32_t SynthCells() const { return m_own == Own::OccFGv3 ? 8 : m_Synth.AnalysisScale(); }   // EchoFG's, pixels
	// Edge Aegis (CEdgeAegis) on EchoStorm's vectors, where EchoStorm is the source asked for: the
	// pair measured backward as well, and the forward vectors refined and filled against it; with
	// bHalf, at half resolution on pictures more than 2560 wide, there and on Source::Merged's
	// field, which always has it.
	void SetEdgeAegis(bool bOn, bool bHalf);
	// What the last picture made stood on, for the statistics' Motion step, where it is not the
	// renderer's stage: VFG's own, or what was measured on the pair. Empty for the stage's.
	std::wstring MotionText() const;
	// The lines VFG measures its motion on: those asked for, or its own 540, the picture's at most.
	UINT VfgMotionLines() const;

	// Which makes the pictures, and with VFG which of its models (CVfgGenerator::Mode): VFG is
	// loaded at the next Prepare, and EchoFG makes them until it is ready, and for good where it
	// cannot be (VfgStatus says why). standIn: who makes them in EchoFG's place then. Asked again,
	// it takes back the model asked for after a step down, and that one.
	void SetGenerator(Generator generator, unsigned vfgMode, Own standIn = Own::EchoFG);
	Generator Wanted() const { return m_wanted; }
	// The lines VFG measures its motion on, 0 for its own: its model is loaded again for others,
	// as another model is.
	void SetVfgFlow(UINT lines);
	// One step cheaper, when the GPU has no room for what is made: VFG's model one lower, high
	// to medium to low, then who was asked for in its place. False when
	// nothing is cheaper. Not while a picture made is yet to be composed: EchoFG's turn lets go of
	// VFG's.
	bool StepDown();
	// VFG left at once for who was asked for in its place, whatever its model, and why, for the
	// statistics (VfgWhyNot). When StepDown may be asked for.
	void LeaveVfg(const std::wstring& why);
	// OccFGv3 to EchoFG, which takes half the time and less, until the pictures' size changes
	// (Take). False where EchoFG it is already.
	bool StepDownOwn();
	Own Maker() const { return m_own; }
	// The raw motion the other way round is of use to it, as well as the one it is given.
	bool WantsBackward() const { return m_own == Own::OccFGv3; }
	static const wchar_t* NameOf(Own own) { return own == Own::OccFGv3 ? L"OccFGv3" : L"EchoFG"; }
	const wchar_t* OwnName() const { return NameOf(m_own); }
	// EchoFG makes them because the GPU had no time for the one asked for, OwnWanted.
	bool SteppedOffOwn() const { return m_ownWanted != Own::EchoFG && m_own == Own::EchoFG; }
	Own OwnWanted() const { return m_ownWanted; }
	// What EchoFG takes forgotten, a timing the GPU has not said yet with it: a picture is made and
	// timed again before one is wanted. The first kCold made from there on do not count.
	void TimeEchoAgain();
	unsigned VfgMode() const { return m_vfgMode; }
	// The pictures VFG was asked for and failed to make since its model was loaded, OccFGv3 or EchoFG
	// making them on the spot, and how many of those are its last ones. Until 3.9.3 nothing told: the
	// statistics named VFG over pictures that were all OccFGv3's (issue 10, an RTX 30).
	unsigned VfgMissed() const { return m_vfgMissed; }
	unsigned VfgMissedInARow() const { return m_vfgMissedInARow; }
	std::wstring VfgError() const { return m_Vfg.Error().empty() ? std::wstring(L"unknown error") : m_Vfg.Error(); }
	// Another makes the pictures because VFG's low model had no time either, or VFG kept failing.
	bool SteppedOffVfg() const { return m_bSteppedOffVfg; }
	// How far down from what was asked for, for want of time and nothing else; 0, not at all. And what was
	// left so is asked for again with the next SetGenerator.
	int LeftForTime() const
	{
		return (m_bSteppedOffVfg ? (m_vfgLeftWhy == kVfgTooSlow ? 8 : 0) : (int)(m_vfgAsked - m_vfgMode)) + (SteppedOffOwn() ? 16 : 0)
			+ (m_bRifeTooSlow ? 32 : 0);
	}
	void ForgetTooSlow() { if (m_bRifeTooSlow) { m_bRifeFailed = m_bRifeTooSlow = false; } }
	static constexpr const wchar_t* kVfgTooSlow = L"VFG too slow";
	// Who makes the pictures now: VFG once its model is loaded, EchoFG before that, where it
	// cannot be, and where it was asked for.
	bool MakesVfg() const { return m_wanted == Generator::Vfg && VfgReady(); }
	static const wchar_t* ModeName(unsigned mode);
	bool VfgReady() const { return m_vfgState.load() == kVfgReady; }
	bool VfgLoading() const { return m_vfgState.load() == kVfgLoading; }
	bool VfgFailed() const { return m_vfgState.load() == kVfgFailed; }
	std::wstring VfgStatus() const;
	// Why VFG does not make the pictures though it was asked to: no GPU for it, no runtime, its model
	// loading, too slow, failing. Empty where it does or was not asked for; and what failed, for the trace.
	std::wstring VfgWhyNot() const;
	const std::wstring& VfgDetail() const { return m_Vfg.Detail(); }

	// RIFE: started at the next Prepare, on a thread of its own, EchoFG making the pictures
	// meanwhile, and for good where it cannot run (RifeStatus says why).
	bool RifeReady() const { return m_pRife && m_pRife->GetState() == CRifeGenerator::Ready; }
	bool RifeLoading() const { return m_pRife && m_pRife->GetState() == CRifeGenerator::Loading; }
	bool RifeFailed() const { return m_bRifeFailed || (m_pRife && m_pRife->GetState() == CRifeGenerator::Failed); }
	bool WantsRife() const { return m_wanted == Generator::Rife || RifeIsMotion(); }
	bool MakesRife() const { return WantsRife() && RifeReady(); }
	// What RIFE makes is its motion, for OccFGv3 to weigh (GiveRife), and not the pictures (TakeRife).
	bool RifeIsMotion() const { return m_wanted == Generator::Occ3Rife; }
	std::wstring RifeStatus() const;
	// The same in the few words the statistics have room for: why RIFE makes none though it was asked
	// to, empty where it does; and what it runs on.
	std::wstring RifeWhyNot() const;
	std::wstring RifeEngine() const;
	// RIFE stopped, EchoFG making every picture, until the pictures' size changes (Take) or the
	// generator is asked for again: why, for RifeStatus.
	void GiveUpRife(const std::wstring& why);
	// The pair, once an interval: the jobs of the pair before that have not begun are dropped. Then
	// each picture at t into RIFE's picture k (0 to CRifeGenerator::kOutputs - 1). False where it
	// cannot be asked for.
	bool RifePair(ID3D11DeviceContext* pContext);
	bool RifeAsk(float t, int k);
	bool RifeDone(int k) const;
	// The GPU has done every picture RIFE was asked for.
	bool RifeIdle() const { return !m_pRife || !m_rifeLastJob || m_pRife->Done(m_rifeLastJob); }
	// RIFE's picture k as Made(index), the caller's context waiting for it: false where it failed.
	bool TakeRife(ID3D11DeviceContext* pContext, int k, int index);
	// Its motion k, where that is what it makes, to the picture at t of this pair, the next one made, and
	// to no other: where that one is not made after all, for want of time, it goes with it.
	bool GiveRife(ID3D11DeviceContext* pContext, int k, float t);
	// What one of its pictures costs the GPU from its pair copied to the picture made, on its own
	// queue: the median of the last nine, from its warming up on; -1 until then (ReadTimes reads
	// them).
	double RifeMs() const { return m_pRife ? m_pRife->MadeMs() : -1.0; }
	// The pictures to make while RIFE makes them (RifeFrame), those it was asked for, and those it
	// made in time, since it was last started.
	void RifeFrame() { m_rifeFrames++; }
	uint64_t RifeFrames() const { return m_rifeFrames; }
	uint64_t RifeAsked() const { return m_rifeAsked; }
	uint64_t RifeTaken() const { return m_rifeTaken; }
	// bWait false: RIFE's session, if it is being made, is let go of by Reap. bAskVfgAgain false: a VFG
	// that could not run is not tried again for that.
	void Release(bool bWait = true, bool bAskVfgAgain = true);
	bool Holds() const { return m_pictures[0].pTexture != nullptr; }   // anything: Take has been called
	void Reap() { if (!m_rifeStopping.empty()) ReapRife(false); }
	// The next picture follows nothing: a seek, another place, the slips back after a while.
	void Reset();

	// The video area of the picture just drawn, rect of pBackBuffer, before anything goes over
	// it: the newer of the two pictures are made between. Another size or format starts over,
	// with nothing before it (bStartedOver). False when the copies could not be made.
	bool Take(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, ID3D11Texture2D* pBackBuffer, const CRect& rect, bool& bStartedOver);
	bool HavePair() const { return m_bHaveLast && m_bHaveBefore; }
	ID3D11ShaderResourceView* Last() const { return m_pictures[m_last].pShaderResource; }
	ID3D11ShaderResourceView* Before() const { return m_pictures[1 - m_last].pShaderResource; }
	ID3D11Texture2D* LastTexture() const { return m_pictures[m_last].pTexture; }
	ID3D11Texture2D* BeforeTexture() const { return m_pictures[1 - m_last].pTexture; }
	Tex2D_t& BeforePicture() { return m_pictures[1 - m_last]; }
	const CRect& Rect() const { return m_rect; }
	UINT Width() const { return (UINT)m_rect.Width(); }
	UINT Height() const { return (UINT)m_rect.Height(); }
	// The size EchoFG wants its vectors at: a vector a cell, which is all it makes of a field at
	// the pictures' size. Edge Aegis checks them a pixel at a time and wants that size (Merged).
	UINT MotionWidth() const { const UINT w = CellsWide(); return m_source == Source::Merged || !w ? Width() : w; }
	UINT MotionHeight() const { const UINT h = CellsHigh(); return m_source == Source::Merged || !h ? Height() : h; }

	// What making takes, made while the film plays: creating it takes longer than the refresh
	// a made picture is for. False when this device cannot (feature level 11_0, memory), and
	// Failed() until Release.
	bool Prepare(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, ID3D11InputLayout* pInputLayout, ID3D11VertexShader* pVertexShader,
		ID3D11SamplerState* pSamplerPoint, ID3D11SamplerState* pSamplerLinear);
	bool Ready() const { return m_bReady; }
	bool Failed() const { return m_bFailed; }
	std::wstring Status() const;

	// The picture at t between Before (0) and Last (1) into Made(index). pMotion: the motion
	// from Last to Before at the pictures' size or at MotionWidth x MotionHeight (RG16F, in
	// its own pixels, current -> previous) when the
	// caller has it; null, it is measured here on the pair, once. encoding: 0 SDR, 2 PQ.
	// bTime: the GPU time of it measured, when no measurement is waiting to be read.
	// With Source::Merged, pMotion is the camera field and pRaw the raw one, made one here once
	// a pair, pBackward (Last's pixels from Before's) checking it where given; without pRaw,
	// pMotion is taken as it is. OccFGv3 weighs pBackward's vectors too.
	// bEchoFG: EchoFG's even where VFG makes the pictures, for a hiccup VFG has no time for
	// (EchoMs). motionName: the caller's name for what pMotion holds,
	// the same while it holds the same vectors and never again after: EchoFG then keeps the
	// pair's passes from one picture of the pair to the next (CEchoSynth11::Make's pairKey),
	// as it does on the motion measured or made one here. 0: pMotion is analysed every picture.
	bool Make(ID3D11DeviceContext* pContext, float t, int index, ID3D11ShaderResourceView* pMotion, UINT encoding, bool bTime,
		ID3D11ShaderResourceView* pRaw = nullptr, ID3D11ShaderResourceView* pBackward = nullptr, bool bEchoFG = false,
		uint64_t motionName = 0);
	// The pair's own work, for all the pictures EchoFG makes of it, asked for ahead of the first: its
	// motion, and what EchoFG analyses of the pair. The same arguments as Make's, which finds it
	// done; timed apart (PairMs).
	bool PreparePair(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pMotion, UINT encoding,
		ID3D11ShaderResourceView* pRaw, ID3D11ShaderResourceView* pBackward, uint64_t motionName);
	Tex2D_t& Made(int index) { return m_rifeMade[index] ? *m_rifeMade[index] : m_madeByVfg[index] ? m_vfgOut[index] : m_made[index]; }
	Motion LastMotion() const { return m_motion; }

	// What a made picture costs the GPU now, whoever makes them now. EchoFG's: the last nine
	// timed, each brought to the GPU's pace of the moment, and their median; until one has been
	// timed, guessed from the size. VFG's: a low one of the last nine, from its model's own
	// warming up on (CVfgGenerator::WarmUp).
	double MadeMs() const;
	// EchoFG's own, whoever makes the pictures now: a hiccup VFG has no time for is made by EchoFG
	// where this fits (CDX11VideoProcessor::CadencePresentMade).
	double EchoMs() const;
	// Timed as often as its median takes to be one: before that the statistics have nothing to say,
	// and the renderer times it again (CDX11VideoProcessor::CadenceTimeUnseen).
	bool OwnTimesKnown() const { return m_echoTimes.count >= 3; }
	bool OwnTimesFull() const { return m_echoTimes.count >= kEchoTimes; }
	// A hiccup's whole frame: VFG's, or OccFGv3's or EchoFG's with its pair's work, which is asked for
	// ahead of it (PreparePair) and timed apart. HiccupSynthMs: without the motion, for the statistics.
	double HiccupMs(const bool bVfg) const { return MadeMsOf(bVfg) + (bVfg ? 0.0 : PairMs()); }
	double HiccupSynthMs() const { return SynthMs() + (MakesVfg() ? 0.0 : std::max(PairMs() - std::max(PairMotionMs(), 0.0), 0.0)); }
	double LastPairMs() const { return m_lastPairMs; }   // the last one timed, 0 until then
	// The last whole one timed at this size, those that do not count among them, which took longer than
	// the next will; 0 until then.
	double LastHiccupMs() const { return m_lastMadeMs + m_lastPairMs; }
	// Of VFG's times, those of pictures made, its warming up left out: none yet, and the renderer
	// makes one on the pair at hand, not shown (CDX11VideoProcessor::CadenceTimeUnseen). And what
	// the model took as it was loaded, -1 until then.
	int VfgTimedCount() const { return m_vfgTimedOnPictures; }
	double VfgWarmMs() const { return m_vfgWarmMs; }
	// The same, of its two parts, for the statistics: the motion measured here on the pair, which
	// the first picture made of a pair has (-1 where the motion is not measured here: the stage's,
	// VFG's own), and the picture made from it.
	double PairMotionMs() const;
	// The pair's work when it is asked for ahead (PreparePair), its motion in it; 0, never yet.
	double PairMs() const { return std::max(Median(Part::All, m_pairTimes, false), 0.0); }
	double SynthMs() const;
	int TimedCount() const { return Times().count; }
	bool TimingPending() const { return m_bTimingPending || m_bVfgTimed; }
	bool LastReadVfg() const { return m_bLastReadVfg; }   // whose time ReadTimes returned last
	// The GPU's pace: around work every picture has (the copy and the cut test), timed while
	// made pictures may be wanted.
	void BeginProbe(ID3D11Device* pDevice, ID3D11DeviceContext* pContext);
	void EndProbe(ID3D11DeviceContext* pContext);
	double ProbeMs() const;
	// Known at this size, from as many pictures as its median is of: what is timed before is
	// brought to a pace that is not the GPU's yet.
	bool PaceKnown() const { return m_probeCount >= (int)std::size(m_probeMs); }
	// What the GPU has finished timing; a made picture's time when one was just read, else -1.
	double ReadTimes(ID3D11DeviceContext* pContext);

private:
	bool EnsurePairMotion(ID3D11DeviceContext* pContext);
	bool EnsureSynth();
	void SetOwn(Own own);
	UINT CellsWide() const { return m_own == Own::OccFGv3 ? m_Third.CellsWide() : m_Synth.CellsWide(); }
	UINT CellsHigh() const { return m_own == Own::OccFGv3 ? m_Third.CellsHigh() : m_Synth.CellsHigh(); }
	bool MeasurePair(ID3D11DeviceContext* pContext, UINT encoding);
	// The motion the pair's pictures stand on, measured or made one here where it has to be, and
	// EchoFG's name for the pair with it (pairKey).
	bool MotionMeasuredHere() const { return m_motion == Motion::OpticalFlow || m_motion == Motion::EchoStorm || m_motion == Motion::StageMerged; }
	struct PairWork { ID3D11ShaderResourceView* pMotion = nullptr; uint64_t key = 0; bool bMeasured = false; ID3D11ShaderResourceView* pBackward = nullptr; };
	PairWork PairFor(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pMotion, UINT encoding,
		ID3D11ShaderResourceView* pRaw, ID3D11ShaderResourceView* pBackward, uint64_t motionName);
	void ForgetMotionTimes();
	void ReleaseUnusedMotion();
	void StartVfg();
	void StopVfgModel();
	void StopVfg();
	bool MakeVfg(ID3D11DeviceContext* pContext, float t, int index);
	void StartRife();
	// bWait: its thread joined, which may be making the session (seconds); else asked to stop and
	// let go of once it has (ReapRife).
	void StopRife(bool bWait);
	void ReapRife(bool bWait);

	static constexpr int kVfgNone = 0, kVfgLoading = 1, kVfgReady = 2, kVfgFailed = 3;
	Generator m_wanted = Generator::EchoFG;
	unsigned m_vfgAsked = CVfgGenerator::Medium;   // the model the settings ask for
	unsigned m_vfgMode = CVfgGenerator::Medium;    // the one loaded, lower after a step down
	bool m_bSteppedOffVfg = false;
	std::wstring m_vfgLeftWhy;
	unsigned m_vfgMissed = 0;
	unsigned m_vfgMissedInARow = 0;
	Own m_ownWanted = Own::EchoFG;       // who was asked for in EchoFG's place, and who it is now (StepDownOwn)
	Own m_own = Own::EchoFG;
	UINT m_vfgFlow = 0;
	CVfgGenerator m_Vfg;
	std::thread m_vfgThread;
	std::atomic<int> m_vfgState = kVfgNone;
	double m_vfgWarmMs = -1;            // what the model took as it was loaded, set before it is ready
	Tex2D_t m_vfgOut[kMaxMade];         // its pictures, in the format of the two (no typed store asked)
	bool m_madeByVfg[kMaxMade] = {};
	uint64_t m_vfgPair = 0;             // the pair its buffers hold
	bool m_bVfgTimed = false;           // the time waiting to be read is VFG's, from CUDA
	bool m_bLastReadVfg = false;
	int m_vfgTimedOnPictures = 0;       // of m_vfgTimes, those of pictures made

	std::unique_ptr<CRifeGenerator> m_pRife;
	std::vector<std::unique_ptr<CRifeGenerator>> m_rifeStopping;   // asked to stop, their threads not ended yet
	bool m_bRifeFailed = false;         // before it could start: no folder, no picture
	std::wstring m_rifeWhy;
	bool m_bRifeTooSlow = false;        // given up (GiveUpRife)
	uint64_t m_rifeJob[CRifeGenerator::kOutputs] = {};   // the interval's jobs, 0 where none
	uint64_t m_rifeLastJob = 0;
	ID3D11ShaderResourceView* m_pRifeMotion = nullptr;   // GiveRife's, one of m_pRife's, and what it is of
	float m_rifeMotionT = 0;
	uint64_t m_rifeMotionPair = 0;
	Tex2D_t* m_rifeMade[kMaxMade] = {};  // RIFE's picture each made picture is, where it is one
	uint64_t m_rifeFrames = 0, m_rifeAsked = 0, m_rifeTaken = 0;

	CRect m_rect;
	DXGI_FORMAT m_format = DXGI_FORMAT_UNKNOWN;
	Tex2D_t m_pictures[2];
	int m_last = 0;
	bool m_bHaveLast = false;
	bool m_bHaveBefore = false;
	uint64_t m_pair = 0;         // the pair the pictures are, counted as they come
	uint64_t m_measuredPair = 0; // the pair the motion measured here is of

	Tex2D_t m_made[kMaxMade];
	CComPtr<ID3D11UnorderedAccessView> m_madeUav[kMaxMade];
	CComPtr<ID3D11Device> m_pDevice;
	CEchoSynth11 m_Synth;        // EchoFG's
	COccSynth3 m_Third;          // OccFGv3's
	bool Synthesize(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pMotion, ID3D11ShaderResourceView* pBackward,
		ID3D11UnorderedAccessView* pOut, float t, UINT encoding, uint64_t key, ID3D11ShaderResourceView* pLearned = nullptr);
	CMotionStage m_PairFlow;     // Optical Flow on the pair, where the renderer's stage did not measure it
	CEchoFlow m_EchoFlow;        // and where Optical Flow does not run, or EchoStorm is asked for
	CEchoFlow m_EchoBack;        // with Edge Aegis, EchoStorm on the pair the other way round
	CEdgeAegis m_Aegis;
	bool m_bEdgeAegis = false;   // asked for
	bool m_bEdgeAegisHalf = true;
	bool m_bPairAegis = false;   // and run on the pair measured here
	bool m_bPairBack = false;    // Optical Flow's raw vectors the other way, of that pair (m_PairFlow's slot 2)
	uint64_t m_mergedPair = 0;   // the pair the stage's two fields were made one for (Source::Merged)
	// EchoFG's name for the pair and the motion its pictures stand on (CEchoSynth11::Make's
	// pairKey): a new one at another pair, whenever a motion is measured or made one here (any:
	// two of them write the same view), when the caller names its vectors otherwise, and when
	// the settings change.
	uint64_t m_synthName = 0;
	uint64_t m_synthPair = 0;    // the pair it was given for, 0 for none
	uint64_t m_synthGiven = 0;   // the caller's name for the vectors given, 0 for those made here
	Motion m_synthMotion = Motion::None;
	Source m_source = Source::OpticalFlow;
	CMotionStage::FlowSettings m_pairFlow;
	UINT m_echoScale = 0;
	bool m_bMotionSet = false;   // since EchoFG's cells were last chosen (EnsureSynth)
	bool m_bReady = false;
	bool m_bFailed = false;
	Motion m_motion = Motion::None;      // what the last picture made stood on
	// The same for the statistics, kept across a Reset: a hiccup's frame is made once in a while,
	// and a seek left the Motion step empty until the next. Forgotten when the motion asked for
	// changes, and its times with it.
	Motion m_shownMotion = Motion::None;
	Motion m_pairMotion = Motion::None;  // what was measured here on the pair
	// The renderer's objects, for Optical Flow on the pair made anew; they outlive this one's.
	ID3D11InputLayout*  m_pInputLayout   = nullptr;
	ID3D11VertexShader* m_pVertexShader  = nullptr;
	ID3D11SamplerState* m_pSamplerPoint  = nullptr;
	ID3D11SamplerState* m_pSamplerLinear = nullptr;

	CComPtr<ID3D11Query> m_pTiming[3];   // disjoint, before the making, after it
	CComPtr<ID3D11Query> m_pTimingPair;  // between the motion measured on the pair and the picture
	bool m_bTimingPending = false;
	bool m_bTimedPair = false;           // the picture timed measured the pair's motion
	CComPtr<ID3D11Query> m_pPairTiming[3];   // PreparePair's, and between its two parts
	CComPtr<ID3D11Query> m_pPairTimingMid;
	bool m_bPairTimingPending = false;
	bool m_bPairTimedMotion = false;
	// Made cold, a frame takes up to three times what the ones after it do, and the second is still
	// slow on its motion: neither counts.
	static constexpr int kCold = 2;
	int m_madeCold = kCold, m_pairCold = kCold;   // left to time since the times were forgotten
	double m_lastMadeMs = 0.0;
	double m_lastPairMs = 0.0;
	// The last times of one generator.
	struct MadeTimes {
		static constexpr int kMost = 9;
		float ms[kMost] = {};
		float motion[kMost] = {};        // the motion measured on the pair, in ms[i]; -1, none
		float probe[kMost] = {};         // the probe when ms[i] was timed; 0, none
		int count = 0, next = 0;
		void Add(double time, double probeMs, int most, double motionMs = -1.0);
		void Clear() { count = next = 0; }
	};
	static constexpr int kEchoTimes = MadeTimes::kMost;
	MadeTimes m_echoTimes, m_vfgTimes, m_pairTimes;
	const MadeTimes& Times() const { return MakesVfg() ? m_vfgTimes : m_echoTimes; }
	enum class Part { All, Motion, Synthesis };
	// A part of VFG's or EchoFG's last times, each brought to the GPU's pace now; -1 with none.
	double Median(Part part, bool bVfg) const { return Median(part, bVfg ? m_vfgTimes : m_echoTimes, bVfg); }
	double Median(Part part, const MadeTimes& times, bool bVfg) const;
	double MadeMsOf(bool bVfg) const;
	CComPtr<ID3D11Query> m_pProbe[3];    // disjoint, before the copy, after the cut test
	bool m_bProbePending = false;
	bool m_bProbeOpen = false;
	float m_probeMs[5] = {};
	int m_probeCount = 0, m_probeNext = 0;
	bool m_bProbeCold = false;           // the one to be read is another size's, or this size's first
};
