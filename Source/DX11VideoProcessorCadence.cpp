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

// CDX11VideoProcessor: the cadence slips, placed on a scene cut or covered by a picture
// made between two (CPresentSchedule::SetCadenceSlips says when a slip is owed and where
// it may go). All of it is this fork's, and kept out of DX11VideoProcessor.cpp so that a
// merge of upstream's file meets as little of ours as possible (MERGING-UPSTREAM.md).
//
// Every picture drawn while a slip may come is copied out of the back buffer before
// anything goes over it -- the back buffer is not a texture a shader may read -- and the
// copy is what the scene cut detector measures (CSceneCut) and what a made picture is made
// from. The detector's answer is the GPU's, read when the picture's turn to be presented
// comes. A slip that no cut came in time for, with "else a made picture", is the one place
// a picture is presented that was not drawn: EchoFG's (CEchoFlow, CEchoSynth11), between
// the last picture and this one at the moment of the refresh the slip adds, with whatever
// the player draws over a picture drawn over it again, and this one follows on the next
// refresh from a copy of its own back buffer.

#include "stdafx.h"
#include "Helper.h"
#include "Times.h"
#include "resource.h"
#include "VideoRenderer.h"
#include "DX11VideoProcessor.h"
#include "FrameGen/ScreenRate.h"

namespace {

constexpr float kWhiteNits = CFrameMaker::kWhiteNits;   // the SDR white an HDR picture is compared and made under

// Test aids, read once. MPCVR_CADENCE_NOCUT=1: what the detector says is traced and not acted
// on, so that every slip is forced and, with "else a made picture", covered by one -- the way
// to see made pictures on a film full of cuts. MPCVR_CADENCE_DUMP=<folder>: the first
// kDumpCount made pictures written there at half size with the two they were made between
// (BMP, 8 bits a channel, a PQ picture as its code values), a picture later.
constexpr unsigned kDumpCount = 6;

bool NoCutFromEnvironment()
{
	wchar_t value[8] = {};
	return GetEnvironmentVariableW(L"MPCVR_CADENCE_NOCUT", value, (DWORD)std::size(value)) && value[0] == L'1';
}

std::wstring DumpFolderFromEnvironment()
{
	wchar_t value[MAX_PATH] = {};
	const DWORD n = GetEnvironmentVariableW(L"MPCVR_CADENCE_DUMP", value, (DWORD)std::size(value));
	return n && n < std::size(value) ? std::wstring(value) : std::wstring();
}

// A mapped texture of B8G8R8A8, R8G8B8A8 or R10G10B10A2 to a 24-bit BMP at half its size.
void WriteBmpHalf(const std::wstring& path, const D3D11_MAPPED_SUBRESOURCE& mapped, UINT w, UINT h, DXGI_FORMAT format)
{
	const UINT ow = w / 2, oh = h / 2, stride = (ow * 3 + 3) & ~3u;
	std::vector<uint8_t> data((size_t)stride * oh);
	for (UINT y = 0; y < oh; y++) {
		const uint8_t* row = (const uint8_t*)mapped.pData + (size_t)mapped.RowPitch * (2 * y);
		uint8_t* out = &data[(size_t)stride * (oh - 1 - y)];
		for (UINT x = 0; x < ow; x++) {
			uint8_t r, g, b;
			if (format == DXGI_FORMAT_R10G10B10A2_UNORM) {
				const uint32_t v = ((const uint32_t*)row)[2 * x];
				r = (uint8_t)((v & 1023) >> 2);
				g = (uint8_t)(((v >> 10) & 1023) >> 2);
				b = (uint8_t)(((v >> 20) & 1023) >> 2);
			} else {
				const uint8_t* p = row + 8 * x;
				const bool bBgra = format == DXGI_FORMAT_B8G8R8A8_UNORM;
				r = bBgra ? p[2] : p[0];
				g = p[1];
				b = bBgra ? p[0] : p[2];
			}
			out[3 * x] = b;
			out[3 * x + 1] = g;
			out[3 * x + 2] = r;
		}
	}
	BITMAPFILEHEADER file = {};
	BITMAPINFOHEADER info = {};
	file.bfType = 0x4D42;
	file.bfOffBits = sizeof(file) + sizeof(info);
	file.bfSize = file.bfOffBits + (DWORD)data.size();
	info.biSize = sizeof(info);
	info.biWidth = (LONG)ow;
	info.biHeight = (LONG)oh;
	info.biPlanes = 1;
	info.biBitCount = 24;
	FILE* f = nullptr;
	if (_wfopen_s(&f, path.c_str(), L"wb") == 0 && f) {
		fwrite(&file, sizeof(file), 1, f);
		fwrite(&info, sizeof(info), 1, f);
		fwrite(data.data(), 1, data.size(), f);
		fclose(f);
	}
}

} // namespace

void CDX11VideoProcessor::CadenceWriteDump()
{
	m_bCadenceDumpPending = false;
	static const std::wstring s_folder = DumpFolderFromEnvironment();
	const wchar_t* names[3] = { L"a", L"made", L"c" };
	for (int i = 0; i < 3; i++) {
		Tex2D_t& t = m_TexCadenceDump[i];
		D3D11_MAPPED_SUBRESOURCE mapped = {};
		if (t.pTexture && SUCCEEDED(m_pDeviceContext->Map(t.pTexture, 0, D3D11_MAP_READ, 0, &mapped))) {
			WriteBmpHalf(std::format(L"{}\\cadence_{}_{}.bmp", s_folder, m_cadenceDumped, names[i]), mapped, t.desc.Width, t.desc.Height, t.desc.Format);
			m_pDeviceContext->Unmap(t.pTexture, 0);
		}
	}
	m_cadenceDumped++;
}

int CDX11VideoProcessor::CadenceSlips() const
{
	const int slips = FgAsked() <= 0 ? m_iCadenceSlips : FgEvery() > 0 ? CADENCE_SLIPS_Off : CADENCE_SLIPS_OnCutOrMade;
	return slips == CADENCE_SLIPS_OnCutOrMade && !CadenceMakes() ? CADENCE_SLIPS_OnCut : slips;
}

bool CDX11VideoProcessor::CadenceActive() const
{
	return CadenceSlips() != CADENCE_SLIPS_Off && m_bDlssRenderAhead && m_pDXGISwapChain1 && m_PresentSchedule.SlipsPlaced();
}

UINT CDX11VideoProcessor::CadenceEncoding() const
{
	return m_currentSwapChainColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ? 2u : 0u;
}

void CDX11VideoProcessor::CadenceReset()
{
	m_FrameMaker.Reset();
	m_bCadenceMeasured = false;
	m_MotionStage.ResetCutOnly();
	m_cadenceAhead.store(0, std::memory_order_relaxed);
	FgCountAgain();
	m_fgGpuFree = 0;
	m_fgRifeFree = 0;
	m_fgDrawMs = 0;
	m_fgHeldRife = -1;
	m_fgRifeJudgedFrames = m_fgRifeJudgedTaken = 0;
	m_fgRifeJudgedShort = 0;
	m_fgRifeShorts.Clear();
	m_fgRifeMissed.Clear();
	m_fgCatchUp.Reset();
	m_fgShortRun = 0;
	m_bFgHeld = false;
	m_cadenceShort = m_cadenceOwnShort = {};
	m_cadenceNoRoom = 0;
	m_bCadenceRetimeEcho = false;
	m_bCadenceWaited = false;
	m_bCadenceUnseen = m_bCadenceUnseenWanted = false;
}

void CDX11VideoProcessor::CadenceRelease(const bool bWait, const bool bAskVfgAgain)
{
	CadenceReset();
	m_MotionStage.ReleaseCutOnly();
	m_MotionStage.ReleaseSlot(kMotionMade);
	m_MotionStage.ReleaseSlot(kMotionMadeRaw);
	m_MotionStage.ReleaseSlot(kMotionMadeBack);
	m_FrameMaker.Release(bWait, bAskVfgAgain);
	m_bMadeGeneratorSet = false;
	m_bFgRetimed = false;
	m_cadenceRefusedRun = 0;
	m_TexCadenceKeep.Release();
	m_TexFgDraw.Release();
	m_TexFgHeld.Release();
	m_CadenceDone.Release();
	for (auto& t : m_TexCadenceDump) {
		t.Release();
	}
	m_bCadenceDumpPending = false;
}

// What the GPU has finished timing of the pictures made, and of its pace (CFrameMaker::MadeMs).
void CDX11VideoProcessor::CadenceReadTiming()
{
	double ms = m_FrameMaker.ReadTimes(m_pDeviceContext);
	if (ms < 0 || !m_PacingTrace.Enabled()) {
		return;
	}
	if (FgEvery() == 0 && !m_FrameMaker.LastReadVfg()) {
		ms += m_FrameMaker.LastPairMs();   // a hiccup's frame is timed in two parts
	}
	if (m_cadenceMadeRt) {
		m_PacingTrace.SetGpu(m_cadenceMadeRt, -1.0f, (float)ms);   // on the made picture's own line
		m_cadenceMadeRt = 0;   // the next one timed may be of a picture that is not shown
	} else if (FgEvery() == 0) {   // the frame generation makes pictures all along: no note for each
		m_PacingTrace.Note(std::format(L"cadence slips: {}'s interpolated frame of {}x{} takes {:.1f} ms of GPU",
			m_FrameMaker.LastReadVfg() ? std::format(L"VFG {}", CFrameMaker::ModeName(m_FrameMaker.VfgMode())) : std::wstring(m_FrameMaker.OwnName()),
			m_FrameMaker.Width(), m_FrameMaker.Height(), ms));
	}
}

// Only a millisecond was allowed for it until 3.8.1. On a slow GPU that was not enough: with the RTX 4060
// held to 550 MHz at 2160p, one interpolated frame in two was not done by its refresh, and its hiccup
// seen, where a slip on a picture of 3 had a refresh more to give (CPresentSchedule::SetMadeMs).
double CDX11VideoProcessor::CadenceMarginMs(const bool bVfg) const
{
	const Over& over = m_cadenceOver[bVfg];
	return 1.0 + (over.count ? *std::max_element(over.ms, over.ms + over.count)
		: 1.0 + 0.3 * m_FrameMaker.HiccupMs(bVfg));
}

void CDX11VideoProcessor::CadenceTook(const bool bVfg, const double overMs)
{
	Over& over = m_cadenceOver[bVfg];
	over.ms[over.next] = (float)std::clamp(overMs, 0.0, 30.0);
	over.next = (over.next + 1) % (int)std::size(over.ms);
	over.count = std::min(over.count + 1, (int)std::size(over.ms));
}

void CDX11VideoProcessor::CadenceRefused(const bool bVfg)
{
	for (float& ms : m_cadenceOver[bVfg].ms) {
		ms *= 0.7f;
	}
	CadenceShort(bVfg);
}

// The picture at t between the last two into the made picture index; with bTime, its GPU time
// measured around it. Its motion is the stage's when the stage measured this picture after the
// one before for EchoFG (MeasureMotion), the vectors brought to the video area on the screen --
// raw, or the camera model's with the raw ones for Camera + raw (Settings_t::iMotionMade) --
// which is one measurement for everything; otherwise, and for EchoStorm's, the frame maker
// measures the pair itself. Nothing is drawn for a picture VFG makes, which measures its own.
// bEchoFG: OccFGv3's or EchoFG's where VFG would make it, a hiccup VFG has no time for. bPairOnly: the pair's
// work alone, ahead of its pictures (CFrameMaker::PreparePair).
bool CDX11VideoProcessor::CadenceMake(const float t, const int index, const bool bTime, const bool bEchoFG, const bool bPairOnly)
{
	ID3D11ShaderResourceView* pMotion = nullptr;
	ID3D11ShaderResourceView* pRaw = nullptr;
	ID3D11ShaderResourceView* pBack = nullptr;
	uint64_t motionName = 0;
	const CFrameMaker::Source source = m_FrameMaker.MotionSource();
	const bool bVfgMakes = !bEchoFG && m_FrameMaker.MakesVfg();
	if (!bVfgMakes && source != CFrameMaker::Source::EchoStorm && m_bMotionMeasured && m_bMotionForMade
			&& m_MotionStage.HasFlow() && m_MotionStage.HaveMotion()) {
		const bool bMerged = source == CFrameMaker::Source::Merged;
		CMotionStage::Output o;
		o.kind = (bMerged || source == CFrameMaker::Source::Cleaned) ? CMotionStage::Kind::Cleaned : CMotionStage::Kind::Raw;
		o.width = m_FrameMaker.MotionWidth();
		o.height = m_FrameMaker.MotionHeight();
		o.bShared = false;
		o.place = CMotionStage::Place::Of(m_MotionStage.Width(), m_MotionStage.Height(), m_videoRect, m_FrameMaker.Rect(),
			o.width, o.height, m_motionRotation, m_bMotionFlip);
		if (m_MotionStage.Vectors(m_pDeviceContext, kMotionMade, o)) {
			pMotion = m_MotionStage.VectorsView(kMotionMade);
			// Named by the measurement and what is drawn of it: while the name stays, EchoFG keeps
			// what it analysed of the pair from one picture to the next.
			if (m_motionId != m_madeMotionFor || !(o == m_madeMotionOutput)) {
				m_madeMotionFor = m_motionId;
				m_madeMotionOutput = o;
				m_madeMotionName++;
			}
			motionName = m_madeMotionName;
		}
		// Camera + raw: the raw vectors as well, the frame maker making the two one. And the raw
		// ones the other way, for Edge Aegis to check that against, and for OccFGv3 to weigh what the picture
		// before says of itself.
		CMotionStage::Output raw = o;
		raw.kind = CMotionStage::Kind::Raw;
		if (bMerged && pMotion && m_MotionStage.Vectors(m_pDeviceContext, kMotionMadeRaw, raw)) {
			pRaw = m_MotionStage.VectorsView(kMotionMadeRaw);
		}
		raw.kind = CMotionStage::Kind::RawBack;
		if ((bMerged || m_FrameMaker.WantsBackward()) && pMotion && m_MotionStage.GetFlow().Bidirectional() && m_MotionStage.Vectors(m_pDeviceContext, kMotionMadeBack, raw)) {
			pBack = m_MotionStage.VectorsView(kMotionMadeBack);
		}
	}
	if (bPairOnly) {
		return m_FrameMaker.PreparePair(m_pDeviceContext, pMotion, CadenceEncoding(), pRaw, pBack, motionName);
	}
	const unsigned missed = m_FrameMaker.VfgMissed();
	const bool bMade = m_FrameMaker.Make(m_pDeviceContext, t, index, pMotion, CadenceEncoding(), bTime, pRaw, pBack, bEchoFG, motionName);
	if (m_FrameMaker.VfgMissed() != missed && m_PacingTrace.Enabled() && m_vfgMissNoted < 40) {
		m_vfgMissNoted++;
		m_PacingTrace.Note(std::format(L"VFG failed on a frame, {} in its place: {}", m_FrameMaker.OwnName(), m_FrameMaker.VfgDetail()));
	}
	return bMade;
}

void CDX11VideoProcessor::CadenceTakePicture(ID3D11Texture2D* pBackBuffer)
{
	CadenceReadTiming();
	if (m_bCadenceDumpPending) {
		CadenceWriteDump();   // the copies of the last made picture, which the GPU has had a picture's time for
	}
	D3D11_TEXTURE2D_DESC bb = {};
	pBackBuffer->GetDesc(&bb);
	CRect rect;
	if (!rect.IntersectRect(m_videoRect, CRect(0, 0, (int)bb.Width, (int)bb.Height)) || rect.Width() < 64 || rect.Height() < 64) {
		return;
	}
	const UINT w = (UINT)rect.Width(), h = (UINT)rect.Height();

	// The probe of the GPU's pace (CFrameMaker::MadeMs), while made pictures may be wanted.
	const bool bProbe = (CadenceSlips() == CADENCE_SLIPS_OnCutOrMade || FgEvery() > 0) && !m_FrameMaker.Failed();
	if (bProbe) {
		m_FrameMaker.BeginProbe(m_pDevice, m_pDeviceContext);
	}
	bool bStartedOver = false;
	if (!m_FrameMaker.Take(m_pDevice, m_pDeviceContext, pBackBuffer, rect, bStartedOver)) {
		CadenceRelease();
		return;
	}
	if (bStartedOver) {
		// Another size, another place: nothing before it to compare with.
		m_bCadenceMeasured = false;
		m_MotionStage.ResetCutOnly();
		m_MotionStage.ReleaseSlot(kMotionMade);
		m_MotionStage.ReleaseSlot(kMotionMadeRaw);
		m_MotionStage.ReleaseSlot(kMotionMadeBack);
		FgCountAgain();   // what came short at the size before says nothing of this one
		m_fgCatchUp.Reset();
		m_bFgRetimed = false;
		m_cadenceRefusedRun = 0;
		m_cadenceShort = m_cadenceOwnShort = {};
		m_cadenceNoRoom = 0;
		m_cadenceOver[0] = m_cadenceOver[1] = {};
	}
	// Whether it opens a shot: the shared motion stage said so already when it measured this
	// picture for DLSS (MeasureMotion), with the global motion; otherwise the same test is
	// made here without it, on this copy (CMotionStage::MeasureCutOnly), as it always was.
	if (m_bMotionMeasured && m_MotionStage.CutMeasured()) {
		m_cadenceId = m_motionId;
		m_bCadenceMeasured = true;
		m_MotionStage.ResetCutOnly();   // its last picture is no longer the one before
	} else {
		m_cadenceId = ++m_cutCounter;
		m_bCadenceMeasured = m_MotionStage.MeasureCutOnly(m_pDevice, m_pDeviceContext, m_FrameMaker.Last(),
			w, h, CadenceEncoding(), kWhiteNits, m_cadenceId);
	}
	if (bProbe) {
		m_FrameMaker.EndProbe(m_pDeviceContext);
	}

	// What a made picture needs, made while the film plays and not when a slip needs it:
	// creating it takes longer than the refresh the picture is for.
	// The generator and VFG's model asked for, once: a step down for want of time
	// (FgPresentFrames) holds until the setting, the film or the device changes.
	if (!m_bMadeGeneratorSet) {
		m_FrameMaker.SetGenerator(FgGenerator(), (unsigned)std::clamp(m_iFrameGenVfgQuality, 0, FRAMEGEN_VFG_COUNT - 1),
			m_iFrameGen == FRAMEGEN_EchoFG || m_iFrameGen == FRAMEGEN_Rife ? CFrameMaker::Own::EchoFG : CFrameMaker::Own::OccFGv3);   // what VFG has no time for
		m_bMadeGeneratorSet = true;
		FgCountAgain();
	}
	// What EchoFG's pictures stand on, and how Optical Flow runs when the frame maker measures
	// the pair itself: as the stage would, the film's picture's fraction brought to the pair.
	// EchoStorm's the same way, at the one of its sizes -- the pair's, half or a quarter of it --
	// that has at least the lines asked for. At Auto each keeps its own: Optical Flow about 540
	// lines of the pair, EchoStorm the pair's size up to 2560 wide and half of it above.
	// This is the cadence slips' interpolated frame's as much as the frame generation's.
	{
		// The list's entries; those it no longer offers (Optical Flow raw, cleaned, camera) are
		// its Auto, as the settings read them.
		const bool bMerged = m_iMotionMade == MOTION_MADE_Merged;
		const CFrameMaker::Source source = bMerged ? CFrameMaker::Source::Merged
			: MadeOnEchoStorm() ? CFrameMaker::Source::EchoStorm : CFrameMaker::Source::OpticalFlow;
		CMotionStage::FlowSettings flow = bMerged ? CDlssStabilizer::ForDlssCamera() : CMotionStage::FlowSettings();
		const float divider = MotionDivider();
		const int filmH = m_srcRect.Height();
		UINT echoScale = 0;
		if (divider > 0 && filmH > 0) {
			const float asked = (float)h * divider / (float)filmH;   // the pair's lines a line asked for
			float f = std::clamp(asked, 1.0f, 4.0f);
			if (std::abs(f - std::round(f)) < 1e-4f) {
				f = std::round(f);
			}
			flow.flowFactor = f;
			echoScale = asked >= 4.0f - 1e-4f ? 4 : asked >= 2.0f - 1e-4f ? 2 : 1;
		}
		m_FrameMaker.SetMotion(source, flow, echoScale);
		m_FrameMaker.SetEdgeAegis(m_iMotionMade == MOTION_MADE_EchoStormAegis, m_bMotionEdgeAegisHalf);
		// VFG's own, of the film's picture as well: its 540 lines at Auto.
		m_FrameMaker.SetVfgFlow(divider > 0 && filmH > 0 ? (UINT)std::lround((float)filmH / divider) : 0);
	}
	const bool bMake = CadenceSlips() == CADENCE_SLIPS_OnCutOrMade || FgEvery() > 0;
	if (bMake && m_FrameMaker.Ready()) {
		m_FrameMaker.Prepare(m_pDevice, m_pDeviceContext, m_pVSimpleInputLayout, m_pVS_Simple, m_pSamplerPoint, m_pSamplerLinear);   // VFG, once asked for
	} else if (bMake && !m_FrameMaker.Failed()) {
		if (m_FrameMaker.Prepare(m_pDevice, m_pDeviceContext, m_pVSimpleInputLayout, m_pVS_Simple, m_pSamplerPoint, m_pSamplerLinear)) {
			m_cadenceMadeRt = 0;
		} else {
			// No made picture on this device (feature level 11_0, memory): the slips that no
			// cut comes for are plain ones, as "On a scene cut" has them.
			DLog(L"CDX11VideoProcessor::CadenceTakePicture() : no made pictures: {}", m_FrameMaker.Status());
			if (m_PacingTrace.Enabled()) {
				m_PacingTrace.Note(L"cadence slips: no made pictures (" + m_FrameMaker.Status() + L")");
			}
			UpdateStatsPresent();
		}
	}
	// VFG's model for the hiccups, judged before one needs it.
	CadenceJudgeVfg();
	CadenceJudgeOwn();
	// RIFE's state in the trace as it changes: ready, its model and what a picture took it as it
	// was warmed up, or why it cannot run.
	if (m_PacingTrace.Enabled() && m_FrameMaker.WantsRife()) {
		const int state = m_FrameMaker.RifeReady() ? 2 : m_FrameMaker.RifeFailed() ? 3 : m_FrameMaker.RifeLoading() ? 1 : 0;
		if (state != m_fgRifeTraced) {
			m_fgRifeTraced = state;
			if (state == 2) {
				m_PacingTrace.Note(std::format(L"frame generation: RIFE ready, {}, {:.1f} ms a picture", m_FrameMaker.RifeStatus(), m_FrameMaker.RifeMs()));
			} else if (state == 3) {
				m_PacingTrace.Note(L"frame generation: RIFE cannot run: " + m_FrameMaker.RifeStatus());
			}
		}
	}
	// The frame generation's first time, on the pair at hand and not shown: guessed instead, a film the
	// GPU is busy with would never try a made picture, and never learn that it could.
	if (FgEvery() > 0 && m_FrameMaker.Ready() && m_FrameMaker.HavePair() && !m_FrameMaker.TimingPending() && m_FrameMaker.TimedCount() == 0) {
		CadenceMake(0.5f, 0, true);
	}
}

// What a hiccup's frame costs this GPU on pictures of this size, measured on the pair at hand and
// not shown. More than once: the first ones are made cold (CFrameMaker::kCold), and EchoFG's took
// 71.1 ms of GPU at 1280x720 on the first film of the process where the films after it took 0.8 to
// 2.2 (playback_test --cadence 2) -- alone, it refused every hiccup of the film, and no picture was
// made again to learn better. VFG's twice, its time a low one of its own; then OccFGv3's or EchoFG's
// three times, its median, which a hiccup VFG has no time for falls back on. A hiccup refused on
// that time has it timed once more, so that a time taken while the GPU was busy does not stay.
//
// Where the GPU has the time, six more, one a second, and one as the wait for a hiccup's scene change
// begins, some four seconds before the hiccup: a synthesis takes longer on one scene than on another (up
// to 1.7 times with OccFGv2, which stood here until 3.9), and three pictures in a row are of one. The same
// film opened three times said 2.5, 4.1 and 3.4 ms, by the second it was given the whole screen at, and a
// film whose hiccups all fell on scene changes kept to that.
//
// Asked for right behind the drawing, as a hiccup's is, where it is done with before the Present
// (tickCall): the GPU at rest by then takes up to half as long again for it. Where there is no time for that,
// once the picture is presented (tickCall 0). Until 3.8.1 they went before the picture's own mark whatever
// the time left, and it was held up by all they took: 5 ms at 2160p on an RTX 4060.
void CDX11VideoProcessor::CadenceTimeUnseen(const long long tickCall)
{
	const bool bVfg = m_FrameMaker.MakesVfg();
	if (tickCall) {
		m_bCadenceUnseen = m_bCadenceUnseenWanted = false;
		const bool bWaiting = m_PresentSchedule.SlipWaiting();
		const bool bWaitBegins = bWaiting && !m_bCadenceWaited;
		m_bCadenceWaited = bWaiting;
		m_cadenceSinceTimed = std::min(m_cadenceSinceTimed + 1, 2 * CPresentSchedule::kSlipsSure);
		if (!m_bCadenceWasActive || FgEvery() > 0 || CadenceSlips() != CADENCE_SLIPS_OnCutOrMade
				|| !m_FrameMaker.Ready() || !m_FrameMaker.HavePair() || m_FrameMaker.TimingPending()) {
			return;
		}
		const double frameMs = m_pFilter->m_FrameStats.GetAverageFrameDuration() / 10000.0 / (m_bDoubleFrames ? 2 : 1);
		const bool bRoom = !bVfg && m_RenderAhead.MaxLatencyMs() >= 0
			&& m_RenderAhead.MaxLatencyMs() + m_FrameMaker.LastHiccupMs() + 2.0 < frameMs;
		m_bCadenceUnseenWanted = (bVfg && (m_FrameMaker.TimedCount() == 0 || m_FrameMaker.VfgTimedCount() < 2))
			|| (m_FrameMaker.PaceKnown() && (!m_FrameMaker.OwnTimesKnown() || m_bCadenceRetimeEcho
				|| (bRoom && !m_FrameMaker.OwnTimesFull() && m_cadenceSinceTimed >= CPresentSchedule::kSlipsSure)
				|| (bRoom && bWaitBegins && m_cadenceSinceTimed >= 2 * CPresentSchedule::kSlipsSure)));
	}
	if (!m_bCadenceUnseenWanted) {
		return;
	}
	const bool bVfgTimed = bVfg && (m_FrameMaker.TimedCount() == 0 || m_FrameMaker.VfgTimedCount() < 2);
	if (tickCall) {
		const double takesMs = bVfgTimed ? m_FrameMaker.HiccupMs(true) : m_FrameMaker.LastHiccupMs();
		const double needMs = m_RenderAhead.MaxLatencyMs() + takesMs + 2.0;
		if (takesMs <= 0 || m_RenderAhead.MaxLatencyMs() < 0
				|| (double)(tickCall - (long long)GetPreciseTick()) * 1000.0 / GetPreciseTicksPerSecond() < needMs) {
			return;   // once it is presented
		}
	}
	m_bCadenceUnseenWanted = false;
	if (bVfgTimed) {
		CadenceMake(0.5f, 0, true);
	} else {
		m_bCadenceRetimeEcho = false;
		CadenceMake(0.5f, 0, false, true, true);   // in two parts, as a hiccup's is
		CadenceMake(0.5f, 0, true, true);
	}
	m_pDeviceContext->Flush();
	m_bCadenceUnseen = tickCall == 0;
	m_cadenceSinceTimed = 0;
}

int CDX11VideoProcessor::CadenceReadCut(CPacingTrace::Picture* pTraced)
{
	if (!m_bCadenceMeasured) {
		return -1;
	}
	float state[16] = {};
	const int cut = m_MotionStage.ReadCut(m_pDeviceContext, m_cadenceId, state);
	if (cut >= 0) {
		m_bCadenceMeasured = false;
		// The trace's cut columns are the motion stage's when it tested this picture
		// (CCutReadback).
		if (pTraced && !m_bMotionCutTraced && pTraced->cutHist < 0) {
			CPacingTrace::TakeCut(*pTraced, state);
		}
		if (pTraced && cut) {
			pTraced->flags |= CPacingTrace::CadenceCut;
		}
	}
	static const bool s_bNoCut = NoCutFromEnvironment();
	return s_bNoCut && cut > 0 ? 0 : cut;
}

void CDX11VideoProcessor::CadenceUpdateAhead()
{
	// While a slip waits for its cut and may end on a made picture, each sample is asked
	// for a refresh and a made picture earlier than render ahead would: the drawn picture
	// has to be ready, and the made one too, by the refresh before its own.
	int ahead = 0;
	if (CadenceSlips() == CADENCE_SLIPS_OnCutOrMade && m_FrameMaker.Ready() && m_PresentSchedule.SlipWaiting()) {
		ahead = (int)((m_dRefreshPeriodMs + m_FrameMaker.HiccupMs(m_FrameMaker.MakesVfg()) + CadenceMarginMs(m_FrameMaker.MakesVfg())) * 10000.0);
	}
	// With the frame generation the render thread takes each picture as soon as it has presented
	// the next to last frame of the interval before (FgPresentFrames), some two refreshes, the
	// queue's depth and the frames waiting in it before the first refresh after the picture before:
	// the sample a frame and as many refreshes earlier, and a made picture's time.
	if (FgEvery() > 0 && m_FrameMaker.Ready() && m_dRefreshPeriodMs > 0) {
		const double frameMs = m_pFilter->m_FrameStats.GetAverageFrameDuration() / 10000.0 / (m_bDoubleFrames ? 2 : 1);
		ahead = std::max(ahead, (int)((frameMs + m_PresentSchedule.FrameAheadMs(m_dRefreshPeriodMs) + m_FrameMaker.MadeMs()) * 10000.0));
	}
	m_cadenceAhead.store(ahead, std::memory_order_relaxed);
}

// The frame generation's settings: every refresh of the screen, which the target put in its rate
// (FgWantScreen); or every k-th, on a screen that has only k times the target. A target of so many
// times the film has the refreshes the schedule finds for it, of any screen. NVIDIA VFG alone,
// where it cannot run, is none. Render ahead and the flip model, which schedule the pictures.
int CDX11VideoProcessor::FgAsked() const
{
	if (m_iFrameGen == FRAMEGEN_Off || !m_bDlssRenderAhead || !m_pDXGISwapChain1 || m_dRefreshPeriodMs <= 0) {
		return 0;
	}
	if (m_iFrameGen == FRAMEGEN_Vfg && m_FrameMaker.VfgFailed()) {
		return 0;
	}
	return ScreenRate::Every(1000.0 / m_dRefreshPeriodMs, FrameGenRate(m_iFrameGenTarget));
}

// A screen no faster than the film at the rate held has no refresh between two pictures to make
// one for: the target 24 and a film at 23.976 fps, or a player that put the screen at the film's
// own rate with no target. Nothing then runs for the frame generation -- the motion it would
// stand on, the pictures it would keep, VFG's model, the earlier samples -- and the pictures go
// as with it off, the hiccups the two rates owe interpolated (CadenceSlips). The bound is the
// schedule's own (CPresentSchedule::ChooseFrames).
bool CDX11VideoProcessor::FgNothingBetween(const int every) const
{
	const double filmMs = m_pFilter->m_FrameStats.GetAverageFrameDuration() / 10000.0 / (m_bDoubleFrames ? 2 : 1);
	return filmMs > 0 && m_dRefreshPeriodMs > 0 && filmMs < m_dRefreshPeriodMs * ((double)every + 0.02);
}

int CDX11VideoProcessor::FgEvery() const
{
	const int every = FgAsked();
	return every > 0 && !FgStopped() && !FgNothingBetween(every) ? every : 0;
}

// As many as there are refreshes for them but one, or as the film's pictures are asked for so many
// times over, where the screen has the refreshes for that.
double CDX11VideoProcessor::FgMadeAPicture(const double frameMs) const
{
	const int every = FgEvery();
	if (every <= 0 || m_dRefreshPeriodMs <= 0 || frameMs <= 0) {
		return 0.0;
	}
	const double shown = frameMs / (m_dRefreshPeriodMs * every);
	const int times = FrameGenTimes(m_iFrameGenTarget);
	return std::max((times ? std::min(shown, (double)times) : shown) - 1.0, 0.0);
}

// The target as the screen's rate. A film faster than the target leaves the screen alone: a
// 50 fps one has no use for 24Hz. So does a target of so many times the film, always.
void CDX11VideoProcessor::FgWantScreen()
{
	const double filmFps = m_rtAvgTimePerFrame > 0 ? 10000000.0 / (double)m_rtAvgTimePerFrame : 0.0;
	const int target = FrameGenRate(m_iFrameGenTarget);
	const bool bOn = m_iFrameGen != FRAMEGEN_Off && m_bDlssRenderAhead && target > 0
		&& !(m_iFrameGen == FRAMEGEN_Vfg && m_FrameMaker.VfgFailed())
		&& filmFps <= target * 1.02;
	MONITORINFOEXW mi = {};
	mi.cbSize = sizeof(mi);
	GetMonitorInfoW(MonitorFromWindow(m_hWnd, MONITOR_DEFAULTTOPRIMARY), &mi);
	ScreenRate::Want(bOn ? target : 0, mi.szDevice, true);
}

void CDX11VideoProcessor::FilmStarts()
{
	FgWantScreen();
	ScreenRate::Settle();
}

// Auto and NVIDIA VFG ask for VFG, and so does the hiccups' interpolated frame with the frame
// generation off (CadenceJudgeVfg, CadencePresentMade). OccFGv3 makes the pictures while its model
// loads, where it does not run -- there NVIDIA VFG makes none, FgAsked -- and once its low model has
// no time; EchoFG once OccFGv3 has none either. OccFGv3 where it is asked for, down to EchoFG the
// same; EchoFG alone where it is; OccFGv3 + RIFE, OccFGv3 with RIFE's motion. RIFE where it
// is asked for, EchoFG making what it has no time for, in the little that is left then, and the hiccups.
CFrameMaker::Generator CDX11VideoProcessor::FgGenerator() const
{
	return m_iFrameGen == FRAMEGEN_EchoFG ? CFrameMaker::Generator::EchoFG
		: m_iFrameGen == FRAMEGEN_OccFGv3 ? CFrameMaker::Generator::OccFGv3
		: m_iFrameGen == FRAMEGEN_Occ3Rife ? CFrameMaker::Generator::Occ3Rife
		: m_iFrameGen == FRAMEGEN_Rife ? CFrameMaker::Generator::Rife : CFrameMaker::Generator::Vfg;
}

// The frame generation's presentation runs a frame behind the drawing: each picture's interval
// ends on a frame held back, which the next picture's Render puts in the back buffer before it
// draws that picture beside it (m_TexFgDraw), and presents on its refresh while the GPU draws.
// Presented whole, an interval held the render thread until its last frame went, and left the
// next picture 1.37 refreshes to be drawn and a picture made from it before the first refresh of
// its own interval: under DLSS 5 NR and DLSS SR one first frame in six had no time, by a few
// tenths of a millisecond. Held, it has 2.37.

void CDX11VideoProcessor::FgCompose(ID3D11Texture2D* pTarget, const CPresentSchedule::Plan& f, const int madeIndex,
	ID3D11Texture2D* pDrawn, const REFERENCE_TIME rt)
{
	if (f.t >= 1.0f || (f.t <= 0.0f && !m_FrameMaker.HavePair())) {
		m_pDeviceContext->CopyResource(pTarget, pDrawn);
		return;
	}
	CComPtr<ID3D11RenderTargetView> pRTV;
	if (SUCCEEDED(m_pDevice->CreateRenderTargetView(pTarget, nullptr, &pRTV))) {
		const FLOAT black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		m_pDeviceContext->ClearRenderTargetView(pRTV, black);
	}
	Tex2D_t& source = f.t <= 0.0f ? m_FrameMaker.BeforePicture() : m_FrameMaker.Made(madeIndex);
	TextureCopyRect(source, pTarget, CRect(0, 0, (int)m_FrameMaker.Width(), (int)m_FrameMaker.Height()), m_FrameMaker.Rect(),
		m_pPS_Simple, nullptr, 0, false);
	HRESULT hrOverlays = S_OK;
	DrawOverlays(pTarget, hrOverlays, rt);
}

bool CDX11VideoProcessor::FgPresent(const CPresentSchedule::Plan& f, CComPtr<ID3D11Texture2D>& pBackBuffer, const bool bTrace,
	CPacingTrace::Picture row)
{
	const double ticksPerMs = GetPreciseTicksPerSecond() / 1000.0;
	m_tickPictureDone = 0;
	MarkPictureSubmitted();
	const CPresentPriority raised;
	// Render ahead learns from the pictures Choose plans, not from these: a frame is not a
	// picture's time from its sample.
	WaitForScheduledPresent(f, false);
	if (bTrace) {
		row.flags |= CPacingTrace::Scheduled | (f.t > 0.0f && f.t < 1.0f ? CPacingTrace::Generated : 0);
		row.flags &= ~(CPacingTrace::Repeated | CPacingTrace::Dropped);
		row.tickTarget = f.tickRefresh;
		row.tickStamp = f.tickStamp;
		row.tickDue = f.tickDue;
		row.tickGpuDone = (long long)m_tickPictureDone;
		ReadShownForTrace(row.before);
		CRefTime rtClock;
		if (SUCCEEDED(m_pFilter->StreamTime(rtClock))) {
			row.rtClockAtCall = rtClock;   // what pacing_report puts the frame on the screen by
		}
	}
	uint64_t tickReturn = 0;
	const HRESULT hr = PresentFor(f, (UINT)f.interval, m_tickPictureDone != 0, tickReturn);
	MeasurePresentQueue();
	if (bTrace) {
		TracePresented(row, tickReturn, true);
	}
	m_bScheduled = true;
	m_bCadenceMadeQueued = true;
	pBackBuffer.Release();
	if (hr == DXGI_ERROR_INVALID_CALL && m_pFilter->m_bIsD3DFullscreen) {
		InitSwapChain(false);
		return false;
	}
	if (FAILED(m_pDXGISwapChain1->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer)))) {
		pBackBuffer.Release();
		return false;
	}
	return true;
}

void CDX11VideoProcessor::SetFrameLatency(const UINT frames)
{
	if (frames != m_frameLatency && m_pDevice) {
		if (CComQIPtr<IDXGIDevice1> pDXGIDevice1 = m_pDevice.p; pDXGIDevice1 && SUCCEEDED(pDXGIDevice1->SetMaximumFrameLatency(frames))) {
			m_frameLatency = frames;
		}
	}
}

// The frame held back, RIFE's where it was asked for it and is done now, as the next picture's
// Render puts the held frame in the back buffer: composed there in place of EchoFG's. False, the
// held frame is copied as it was composed.
bool CDX11VideoProcessor::FgHeldByRife(ID3D11Texture2D* pBackBuffer)
{
	const int k = m_fgHeldRife;
	m_fgHeldRife = -1;
	if (k < 0 || !(m_fgHeld.t > 0.0f && m_fgHeld.t < 1.0f)) {
		return false;
	}
	if (m_FrameMaker.RifeIsMotion()) {
		// Made again with it, where there is the time to: the pair is still the one it was made of.
		const long long tickMade = (long long)GetPreciseTick() + (long long)((m_FrameMaker.MadeMs() + 1.0) * GetPreciseTicksPerSecond() / 1000.0);
		if (tickMade > m_PresentSchedule.ReadyBy(m_fgHeld) || !m_FrameMaker.GiveRife(m_pDeviceContext, k, m_fgHeld.t)
				|| !CadenceMake(m_fgHeld.t, 0, false)) {
			return false;
		}
	} else if (!m_FrameMaker.TakeRife(m_pDeviceContext, k, 0)) {
		return false;
	}
	FgCompose(pBackBuffer, m_fgHeld, 0, nullptr, m_fgHeldRow.rtStart);
	return true;
}

bool CDX11VideoProcessor::FgPresentHeld(CComPtr<ID3D11Texture2D>& pBackBuffer, const bool bTrace)
{
	m_bFgHeld = false;
	return FgPresent(m_fgHeld, pBackBuffer, bTrace, m_fgHeldRow);
}

// One step cheaper (VFG's model below, down to its low one, then OccFGv3, then EchoFG) where the GPU cannot do
// what is asked: the pictures of an interval take longer than the interval lasts, the drawing not
// counted -- VFG's high model, 45 ms a picture on the RTX 4060 at 3840x1600, is asked for two of
// them every 41.7 ms by a 24 fps film at 60 Hz -- which its time says before any of them is late;
// or one picture in eight had no time, over some five seconds at 60 Hz. One in twenty, and the
// refresh short that the frames waiting now give (CPresentSchedule::FrameQueue), had the medium
// model given up for the low one where the GPU keeps up with it. Between two intervals, with every
// picture made composed already; what is stepped down to settles again before it is judged.
void CDX11VideoProcessor::FgJudge()
{
	// A change of the screen's mode -- the target changed while a film plays, the player's own
	// mode, HDR switched on -- holds the presentation for a moment, and the schedule then learns the
	// refreshes and the depth of the queue again: in the MPC-HC copy, VFG's low model with the
	// target changed from 60 to 120 had two seconds with a fifth of the frames and two fifths of the
	// pictures made missing, on a GPU that kept up with it at 120 before and after. What comes short
	// meanwhile is the screen's, not the GPU's: nothing is counted until kFgSettleMs after a mode
	// change, or after the refresh was seen to change by whatever changed it. A model's own time
	// still says at once that it is far too slow -- by half as much again until nine are in: the low
	// model's GPU time would have to be stretched 4.7 to 12.6 times for that at 120 to 60 Hz, and a
	// mode change holds the presentation, not the GPU's work. Asked for nine of its times first, the
	// high model made no picture for six seconds at 60 Hz before it was given up, timed once meanwhile.
	const ULONGLONG nowMs = GetTickCount64();
	if (m_fgJudgedPeriodMs > 0 && m_dRefreshPeriodMs != m_fgJudgedPeriodMs) {
		m_fgJudgeFromMs = nowMs + kFgSettleMs;
	}
	m_fgJudgedPeriodMs = m_dRefreshPeriodMs;
	if (ScreenRate::SinceChange() < kFgSettleMs || nowMs < m_fgJudgeFromMs) {
		if (!m_bFgJudgeHeld && m_PacingTrace.Enabled()) {
			m_PacingTrace.Note(std::format(L"frame generation: the screen's mode changes, nothing counted for {:.0f} s",
				kFgSettleMs / 1000.0));
		}
		m_bFgJudgeHeld = true;
		FgCountAgain();
	} else {
		m_bFgJudgeHeld = false;
	}
	// A frame whose refresh had gone by before it could be asked for is short of time as well: a GPU
	// kept so busy that each picture is drawn after the refreshes it had loses them all there, none is
	// planned, and the generator that keeps it busy was never left (VFG, then its stand-in, in MPC-HC with
	// the GPU loaded on purpose, MPCVR_GPU_STALL: none made for the half minute the film went on).
	const unsigned late = m_PresentSchedule.FramesLate();
	if (late > m_fgLateJudged && !m_bFgJudgeHeld && !m_FrameMaker.VfgLoading() && !m_FrameMaker.RifeLoading()) {
		const unsigned n = late - m_fgLateJudged, warm = std::min(n, kFgWarm - m_fgWarm);
		m_fgWarm += warm;
		m_fgShorts.Add(n - warm, n - warm, n - warm, nowMs);
	}
	m_fgLateJudged = late;
	// RIFE is left for EchoFG where, of the last pictures to make (CShortFrames), it makes fewer than one in
	// eight in time, or more than one in 24 has no time even for EchoFG or is left out: its queue takes the
	// GPU from the renderer's own work, which it does not see in its own time. A picture it was
	// asked for and has not done when its refresh comes still holds the GPU while EchoFG makes it in
	// its place. In a 2880x1620 window on the RTX 4060, RIFE at 48.8 ms a picture made 43 of 2596 in
	// time, and 5 frames were shown late and 2 left out in 40 s, where EchoFG alone had none; at
	// 1280x720 behind DLSS 5 NR and DLSS SR, it made 476 of 2100 in time at 22.0 ms, and 202
	// pictures had no time, 618 frames were left out and 415 shown late, where EchoFG alone had 1, 1
	// and 4. Until the pictures' size changes (CFrameMaker::Take). Not for what came short before it was
	// ready: chosen as a film plays, its session is made and warmed up on the GPU the film is drawn by, a
	// second in which 4 to 5 pictures had no time and as many came late, and those and one or two more left it
	// for good 3 times of 5 (until 3.9; playback_test --framegento 9).
	const unsigned nMissed = m_PresentSchedule.FramesNotMade() + m_PresentSchedule.FramesLate();
	const double filmMs = m_pFilter->m_FrameStats.GetAverageFrameDuration() / 10000.0 / (m_bDoubleFrames ? 2 : 1);
	const auto LeaveRife = [&](const std::wstring& why) {
		m_FrameMaker.GiveUpRife(why);
		m_fgRifeShorts.Clear();
		m_fgRifeMissed.Clear();
		m_fgRifeFree = 0;
		m_fgHeldRife = -1;
		FgCountAgain();   // RIFE's, and no fault of EchoFG's
		if (m_PacingTrace.Enabled()) {
			m_PacingTrace.Note(std::format(L"frame generation: RIFE left for {}, {}", m_FrameMaker.OwnName(), m_FrameMaker.RifeStatus()));
		}
		UpdateStatsPresent();
	};
	if (m_FrameMaker.MakesRife() && m_FrameMaker.RifeMs() > 1.5 * filmMs) {
		// One of its pictures takes longer than the film's last, warmed up beside the film or not: none would
		// be in time, and it was asked for 240 of them, up to thirteen seconds, before it was left.
		LeaveRife(std::format(L"too slow here: {:.1f} ms a picture, the film's last {:.1f}", m_FrameMaker.RifeMs(), filmMs));
	}
	if (!m_FrameMaker.MakesRife()) {
		m_fgRifeJudgedShort = nMissed;
	} else {
		const uint64_t frames = m_FrameMaker.RifeFrames(), taken = m_FrameMaker.RifeTaken();
		if (frames < m_fgRifeJudgedFrames || taken < m_fgRifeJudgedTaken || nMissed < m_fgRifeJudgedShort || m_bFgJudgeHeld) {
			m_fgRifeJudgedFrames = frames;   // started again, or the screen changing
			m_fgRifeJudgedTaken = taken;
			m_fgRifeJudgedShort = nMissed;
			m_fgRifeShorts.Clear();
			m_fgRifeMissed.Clear();
		} else {
			const unsigned n = (unsigned)(frames - m_fgRifeJudgedFrames), inTime = (unsigned)(taken - m_fgRifeJudgedTaken);
			m_fgRifeShorts.Add(n, nMissed - m_fgRifeJudgedShort, 0, nowMs);
			m_fgRifeMissed.Add(n, n - std::min(n, inTime), 0, nowMs);
			m_fgRifeJudgedFrames = frames;
			m_fgRifeJudgedTaken = taken;
			m_fgRifeJudgedShort = nMissed;
			if (m_fgRifeMissed.TooMany(7, 8) || m_fgRifeShorts.TooMany(1, 24) || m_fgRifeShorts.Hopeless(CShortFrames::kBad)) {
				LeaveRife(std::format(L"too slow here: {} of {} in time, {} frames short, {:.1f} ms a picture",
					m_fgRifeMissed.Planned() - m_fgRifeMissed.Missed(), m_fgRifeMissed.Planned(), m_fgRifeShorts.Missed(), m_FrameMaker.RifeMs()));
			}
		}
	}
	// More than half of them short, for three stretches, or for two where leaving pictures of the film out has
	// not brought it back either: the cheapest at once, and then none. One step at a time, a GPU that could not
	// draw the film alone in time went through four of them, half a minute of it.
	const bool bHopeless = m_fgShorts.Hopeless(CShortFrames::kBad) || (m_fgCatchUp.Spent() && m_fgShorts.Hopeless(2));
	if (VfgFails(kFgVfgFails) || !m_FrameMaker.MakesVfg()) {
		// OccFGv3 by the count alone: its time is that of a GPU its driver leaves at the clock the film
		// needs, and says little of what it would do faster.
		if ((m_fgShorts.TooMany(1, 8) || bHopeless) && !m_FrameMaker.MakesRife()) {
			const std::wstring why = std::format(L"frame generation: {} of {} pictures with no time", m_fgShorts.Missed(), m_fgShorts.Planned());
			if (OwnDown(why)) {
				m_bFgRetimed = false;
			} else if (!bHopeless && !m_bFgRetimed && (m_fgShorts.Missed() - m_fgShorts.Late()) * 8 > m_fgShorts.Planned()) {
				m_FrameMaker.TimeEchoAgain();   // one time out of the ordinary would keep it from ever making another
				m_bFgRetimed = true;
			} else {
				FgStop(why);
			}
			FgCountAgain();
			m_fgCatchUp.Reset();
		}
		return;
	}
	const double madeMs = m_FrameMaker.MadeMs();
	// As many as are made for one of the film's, at least. The warming up is timed with the film
	// playing, which stretches it: far past the interval alone counts until real ones are in.
	const double needMs = FgMadeAPicture(filmMs) * madeMs;
	const bool bTooSlow = m_FrameMaker.TimedCount() > 0 && needMs > filmMs * (m_FrameMaker.MakesVfg() && m_FrameMaker.TimedCount() >= 9 ? 0.9 : 1.5);
	if (bTooSlow || bHopeless || m_fgShorts.TooMany(1, 8)) {
		const unsigned nShort = m_fgShorts.Missed(), planned = m_fgShorts.Planned();
		m_fgCatchUp.Reset();
		if (bHopeless) {
			m_FrameMaker.LeaveVfg(CFrameMaker::kVfgTooSlow);
			m_FrameMaker.StepDownOwn();
		}
		if (bHopeless || m_FrameMaker.StepDown()) {
			m_fgWarm = 0;
			m_fgShortNoted = 0;   // the next generator's shortfalls noted too
			if (m_PacingTrace.Enabled()) {
				m_PacingTrace.Note(std::format(L"frame generation: {:.1f} ms a picture, {:.1f} an interval of {:.1f} and more, {} of {} with no time; one step cheaper: {}",
					madeMs, needMs, filmMs, nShort, planned, m_FrameMaker.Wanted() == CFrameMaker::Generator::Vfg
						? std::format(L"VFG {}", CFrameMaker::ModeName(m_FrameMaker.VfgMode())) : std::wstring(m_FrameMaker.OwnName())));
			}
		}
		m_fgShorts.Clear();
	}
}

// Whether this picture's interval came short of a frame, and something left out for the rest to be in time where
// three in a row did (CCatchUp). Not at a cut, where none are made.
void CDX11VideoProcessor::FgKeepUp()
{
	const unsigned missed = m_PresentSchedule.FramesNotMade() + m_PresentSchedule.FramesLate();
	const bool bShort = missed > m_fgMissedBefore;
	m_fgMissedBefore = missed;
	m_fgShortPictures += bShort ? 1 : 0;
	m_fgShortRun = bShort ? m_fgShortRun + 1 : 0;
	if (!m_fgCatchUp.Picture(bShort)) {
		return;
	}
	const bool bFrames = m_PresentSchedule.FramesBehind();
	m_bSkipNextSample = m_bSkipNextSample || (!bFrames && !m_bDoubleFrames);   // a second field belongs to its sample
	if (m_PacingTrace.Enabled()) {
		m_PacingTrace.Note(bFrames ? L"frame generation: behind, its frames late of their refreshes, as many left out"
			: L"frame generation: behind, the next picture of the film left out");
	}
}

// What had no time asked for again, the GPU having got faster: something else held it, and has let go. A
// generator left is left for the film, and one stopped for a download's unpacking or a game closing stayed so for
// two hours. By what a picture takes to draw, which the generators are no part of: under six tenths, ten
// seconds on end, of what it took once the last was left. Three times a film at most, as after a seek.
void CDX11VideoProcessor::FgAskAgain()
{
	const int left = (FgStopped() ? 64 : 0) + (CadenceMakes() ? 0 : 128) + m_FrameMaker.LeftForTime();
	if (!left || m_dDrawSpanMs <= 0 || m_fgAskedAgain >= kFgAskAgain || m_pFilter->m_filterState != State_Running) {
		m_fgLeft = left;
		m_fgLeftPictures = 0;
		return;
	}
	m_fgSpanMs = m_fgSpanMs > 0 ? m_fgSpanMs + (m_dDrawSpanMs - m_fgSpanMs) * 0.1 : m_dDrawSpanMs;
	const double frameMs = m_pFilter->m_FrameStats.GetAverageFrameDuration() / 10000.0;
	if (left != m_fgLeft) {
		m_fgLeft = left;
		m_fgLeftPictures = 0;
		m_fgLeftMs = m_fgSpanMs;
		m_fgFasterMs = 0;
	}
	// Taken again five seconds after: the generator left may have shared the GPU with the drawing and
	// stretched it. Not where it is twice as fast already.
	if (++m_fgLeftPictures * frameMs < 5000.0) {
		return;
	}
	if (!m_fgFasterMs && (m_fgLeftPictures - 1) * frameMs < 5000.0 && m_fgSpanMs > 0.5 * m_fgLeftMs) {
		m_fgLeftMs = m_fgSpanMs;
	}
	m_fgFasterMs = m_fgSpanMs < 0.6 * m_fgLeftMs ? m_fgFasterMs + frameMs : 0;
	if (m_fgFasterMs < 10000.0) {
		return;
	}
	if (m_PacingTrace.Enabled()) {
		m_PacingTrace.Note(std::format(L"frame generation: a picture drawn in {:.1f} ms of GPU where it took {:.1f}, what had no time asked for again",
			m_fgSpanMs, m_fgLeftMs));
	}
	m_fgAskedAgain++;
	m_bFgStopped = false;
	m_bFgRetimed = false;
	m_cadenceRefusedRun = 0;
	m_FrameMaker.ForgetTooSlow();
	m_bMadeGeneratorSet = false;   // told the frame maker at the next picture
	m_fgLeft = 0;
	FgCountAgain();
	m_fgCatchUp.Reset();
	UpdateStatsPresent();
}

void CDX11VideoProcessor::FgStop(const std::wstring& why)
{
	m_bFgStopped = true;
	m_fgStoppedSize = m_videoRect.Size();
	m_bFgRetimed = false;
	m_PresentSchedule.SetCadenceSlips(CadenceSlips());
	if (m_PacingTrace.Enabled()) {
		m_PacingTrace.Note(std::format(L"{}, {} taking {:.1f} ms each: none made from here", why, m_FrameMaker.OwnName(), m_FrameMaker.HiccupMs(false)));
	}
	UpdateStatsPresent();
}

// The first picture made of a pair had everything on it: it waited for the frame held from the
// interval before to be presented, for the GPU to be done with the drawn picture and for the CPU to
// record the pair's motion and analysis, with the GPU idle meanwhile. All of that is asked for as
// soon as the picture is drawn. On a cut it was for nothing: the work of one pair.
void CDX11VideoProcessor::FgAhead(const int n)
{
	std::fill(std::begin(m_fgRifeOf), std::end(m_fgRifeOf), -1);
	const CPresentSchedule::Plan* const frames = m_fgFrames;
	const bool bAny = std::any_of(frames, frames + n, [](const CPresentSchedule::Plan& f) { return f.t > 0.0f && f.t < 1.0f; });
	if (!bAny || !m_FrameMaker.Ready() || !m_FrameMaker.HavePair() || m_FrameMaker.MakesVfg()) {
		return;
	}
	if (!m_FrameMaker.MakesRife() || m_FrameMaker.RifeIsMotion()) {
		CadenceMake(0.5f, 0, false, false, true);
		m_pDeviceContext->Flush();
	}
	if (!m_FrameMaker.MakesRife()) {
		return;
	}
	// RIFE is asked for the interval's pictures at once, on a queue of its own: a picture takes it
	// several refreshes, and its queue waits for the pair's copies by itself. Only those it can make
	// in time, one after the other at what one costs it now, and before what EchoFG would need in
	// its place: what cannot be is not asked for, and leaves the GPU to the rest. Asked for and not
	// done when its refresh comes, a picture is EchoFG's (FgPresentFrames).
	const double ticksPerMs = GetPreciseTicksPerSecond() / 1000.0;
	const double madeMs = m_FrameMaker.MadeMs() + 1.0, rifeMs = m_FrameMaker.RifeMs();
	if (m_FrameMaker.RifeIdle()) {
		m_fgRifeFree = 0;
	}
	if (rifeMs <= 0 || !m_FrameMaker.RifePair(m_pDeviceContext)) {
		return;
	}
	const long long tickNow = (long long)GetPreciseTick();
	const long long tickDrawn = (long long)m_tickSampleStart + (long long)(m_fgDrawMs * ticksPerMs);
	long long tickFree = std::max({ tickNow, tickDrawn, m_fgRifeFree });
	int k = 0;
	for (int i = 0; i < n && i < (int)std::size(m_fgRifeOf) && k < CRifeGenerator::kOutputs; i++) {
		const CPresentSchedule::Plan& f = frames[i];
		if (!(f.t > 0.0f && f.t < 1.0f)) {
			continue;
		}
		const long long tickDone = tickFree + (long long)((rifeMs * 1.1 + 1.0) * ticksPerMs);
		if (tickDone <= m_PresentSchedule.ReadyBy(f) - (long long)(madeMs * ticksPerMs) && m_FrameMaker.RifeAsk(f.t, k)) {
			m_fgRifeOf[i] = k++;
			tickFree = tickDone;
		}
	}
	if (k) {
		m_pDeviceContext->Flush();   // the pair's copies on their way: RIFE's queue waits for them
		m_fgRifeFree = tickFree;
	}
}

bool CDX11VideoProcessor::FgPresentFrames(const int n, CComPtr<ID3D11Texture2D>& pBackBuffer, ID3D11Texture2D* pDrawn,
	const long long tickDue, const bool bTrace, const CPacingTrace::Picture& traced)
{
	CPresentSchedule::Plan* const frames = m_fgFrames;
	const double ticksPerMs = GetPreciseTicksPerSecond() / 1000.0;
	const auto RtOf = [&](const CPresentSchedule::Plan& f) {
		return m_rtStart - (REFERENCE_TIME)((double)(tickDue - f.tickDue) * 10000000.0 / GetPreciseTicksPerSecond());
	};

	// Whether a cut lies between the last picture and this one, once the GPU is done with this
	// one: nothing is made across a cut, and each refresh shows the drawn picture nearer it.
	const double madeMs = m_FrameMaker.MadeMs() + 1.0;
	long long tickFirstMade = 0;
	for (int i = 0; i < n && !tickFirstMade; i++) {
		if (frames[i].t > 0.0f && frames[i].t < 1.0f) {
			tickFirstMade = m_PresentSchedule.ReadyBy(frames[i]) - (long long)(madeMs * ticksPerMs);
		}
	}
	int cut = 0;
	long long tickGpuDone = 0;   // when the GPU was seen done with this picture; 0, not by then
	if (tickFirstMade) {
		m_CadenceDone.Mark(m_pDevice, m_pDeviceContext);
		tickGpuDone = (long long)m_CadenceDone.WaitUntil(m_pDeviceContext, m_PreciseSleep, tickFirstMade,
			[this] { return m_pFilter->m_filterState == State_Running; });
		cut = CadenceReadCut(nullptr);
	}

	// What each frame shows: a picture made at its t, or the drawn picture nearer it where a
	// cut, the time left or the pictures at hand do not allow one. Each is made once the one
	// before has been presented and no sooner: the GPU does them in the order they are asked
	// for, and with all of them made first the first waited for the last -- 17 ms of drawing
	// and five times 4 at 4K and 120 Hz, when it had 38 in all. And one takes its own time from
	// where the GPU is done with the one before: asked for while that one was still being made, a
	// 45 ms picture was thought to be 45 ms away and was 90.
	if (tickGpuDone) {
		m_fgGpuFree = std::min(m_fgGpuFree, tickGpuDone);
		const double drawMs = (double)(tickGpuDone - (long long)m_tickSampleStart) / ticksPerMs;
		m_fgDrawMs = m_fgDrawMs > 0 ? m_fgDrawMs + (drawMs - m_fgDrawMs) * 0.2 : drawMs;
	} else if (tickFirstMade) {
		// Not by then: that long at least.
		m_fgDrawMs = std::max(m_fgDrawMs, (double)((long long)GetPreciseTick() - (long long)m_tickSampleStart) / ticksPerMs);
	} else {
		m_fgDrawMs *= 0.95;   // nothing waited for, so nothing learnt: not held against the next ones for ever
	}
	m_fgHeldRife = -1;
	int made = 0;
	const bool bPair = m_FrameMaker.Ready() && m_FrameMaker.HavePair();

	// RIFE's pictures were asked for when the picture was drawn (FgAhead); one asked for and not done
	// when its refresh comes is EchoFG's.
	const int (&rifeOf)[CFrameMaker::kMaxMade + 1] = m_fgRifeOf;
	// A made picture is composed at once where it is shown from, and its texture is free for the
	// next: one serves them all, and two in turn where VFG writes them, since CUDA waits for the
	// last draw that read the one it is given.
	const auto Slot = [&]() { return m_FrameMaker.MakesVfg() ? made & 1 : 0; };
	const auto Make = [&](const int i) {
		CPresentSchedule::Plan& f = frames[i];
		if (!(f.t > 0.0f && f.t < 1.0f)) {
			return 0;
		}
		// Not told when the first frame was due, on a picture the GPU was late with: asked again
		// for each, or the ones after it, in time by then, are made between two shots.
		if (cut < 0) {
			cut = CadenceReadCut(nullptr);
		}
		// What comes short is counted once the generator has settled: its first pictures, while
		// its model loads and the film finds its pace, are not what it costs.
		const bool bCounted = m_fgWarm >= kFgWarm && !m_FrameMaker.VfgLoading() && !m_FrameMaker.RifeLoading();
		m_fgWarm += m_fgWarm < kFgWarm ? 1 : 0;
		if (bCounted) {
			m_fgShorts.Add(1, 0, 0, GetTickCount64());
		}
		if (m_FrameMaker.MakesRife() && cut != 1 && bPair) {
			m_FrameMaker.RifeFrame();
		}
		// RIFE's where it was asked for it: waited for until EchoFG has just the time left to make it in
		// its place, a millisecond at a time. Not the frame held back, which the render thread would wait
		// for before it draws the next picture: EchoFG's at once, and RIFE's in its place if it is done
		// when the next picture's Render puts it in the back buffer (FgHeldByRife).
		if (i < (int)std::size(rifeOf) && rifeOf[i] >= 0 && cut != 1 && made < CFrameMaker::kMaxMade) {
			const bool bHeld = i == n - 1;
			const long long tickLatest = m_PresentSchedule.ReadyBy(f) - (long long)((madeMs + 1.0) * ticksPerMs);
			for (;;) {
				const long long tickNow = (long long)GetPreciseTick();
				if (bHeld || m_FrameMaker.RifeDone(rifeOf[i]) || tickNow >= tickLatest || m_pFilter->m_filterState != State_Running) {
					break;
				}
				m_PreciseSleep.Sleep(std::min(1.0, (double)(tickLatest - tickNow) / ticksPerMs));
			}
			if (m_FrameMaker.TakeRife(m_pDeviceContext, rifeOf[i], 0)) {
				made++;
				return 0;
			}
			// Or its motion, for the picture made below.
			if (!m_FrameMaker.GiveRife(m_pDeviceContext, rifeOf[i], f.t) && bHeld) {
				m_fgHeldRife = rifeOf[i];
			}
		}
		const long long tickMade = std::max((long long)GetPreciseTick(), m_fgGpuFree) + (long long)(madeMs * ticksPerMs);
		const bool bInTime = tickMade <= m_PresentSchedule.ReadyBy(f);
		if (!bInTime && cut != 1 && m_PacingTrace.Enabled() && m_fgShortNoted < 40) {
			// How short, and how long before its refresh this picture was drawn: what render ahead
			// has to give the frame generation.
			m_fgShortNoted++;
			m_PacingTrace.Note(std::format(L"frame generation: frame {} of {} not made, {:.1f} ms short; the picture drawn {:.1f} ms before that refresh, {}, the made ones taking {:.1f} ms each, the queue {} deep",
				i + 1, n, (double)(tickMade - m_PresentSchedule.ReadyBy(f)) / ticksPerMs,
				(double)(f.tickRefresh - (long long)m_tickSampleStart) / ticksPerMs,
				tickGpuDone ? std::format(L"done {:.1f} ms after", (double)(tickGpuDone - (long long)m_tickSampleStart) / ticksPerMs)
					: std::wstring(L"not done in time"),
				madeMs, m_PresentSchedule.Depth() + m_PresentSchedule.FrameQueue()));
		}
		const int slot = Slot();
		if (cut == 1 || !bPair || !bInTime || made >= CFrameMaker::kMaxMade || !CadenceMake(f.t, slot, made == 0)) {
			if (!bInTime && cut != 1 && bCounted) {
				m_fgShorts.Add(0, 1, 0, GetTickCount64());
			}
			m_PresentSchedule.FrameNotMade(cut == 1);
			f.t = f.t < 0.5f ? 0.0f : 1.0f;
			return 0;
		}
		m_fgGpuFree = tickMade;
		made++;
		return slot;
	};

	// Every frame but the last on its own refresh; the last composed and held.
	for (int i = 0; i + 1 < n; i++) {
		const int index = Make(i);
		const CPresentSchedule::Plan& f = frames[i];
		FgCompose(pBackBuffer, f, index, pDrawn, RtOf(f));
		CPacingTrace::Picture row = traced;
		row.rtStart = RtOf(f);
		if (!FgPresent(f, pBackBuffer, bTrace, row)) {
			return false;
		}
	}
	const int indexLast = Make(n - 1);
	const CPresentSchedule::Plan& last = frames[n - 1];

	D3D11_TEXTURE2D_DESC bb = {};
	pBackBuffer->GetDesc(&bb);
	if (FAILED(m_TexFgHeld.CheckCreate(m_pDevice, bb.Format, bb.Width, bb.Height, Tex2D_DefaultShaderRTarget))) {
		// Nowhere to hold it: on its refresh now, as the interval used to end.
		FgCompose(pBackBuffer, last, indexLast, pDrawn, RtOf(last));
		CPacingTrace::Picture row = traced;
		row.rtStart = RtOf(last);
		return FgPresent(last, pBackBuffer, bTrace, row);
	}
	FgCompose(m_TexFgHeld.pTexture, last, indexLast, pDrawn, RtOf(last));
	m_fgHeld = last;
	m_fgHeldRow = traced;
	m_fgHeldRow.rtStart = RtOf(last);
	m_bFgHeld = true;
	return true;
}

// The hiccups' interpolated frame where the frame generation makes no pictures of its own -- with
// it off, or on a screen at the film's own rate: VFG's model holds if what it takes, and 1 ms
// more, fits in a refresh, the made picture taking a repeat's place. Judged before a hiccup needs
// it, never on one: on what the model took as it was loaded, where that is far past a refresh
// (the film playing stretches it), then on a picture made on the pair at hand and not shown
// (CadenceTimeUnseen). Too slow, the model below, then OccFGv3, then EchoFG.
void CDX11VideoProcessor::CadenceJudgeVfg()
{
	if (FgEvery() > 0 || CadenceSlips() != CADENCE_SLIPS_OnCutOrMade || !m_FrameMaker.MakesVfg() || m_dRefreshPeriodMs <= 0
			|| VfgFails(kSlipVfgFails)) {
		return;
	}
	const bool bOnPictures = m_FrameMaker.VfgTimedCount() >= 2;
	const double ms = bOnPictures ? m_FrameMaker.MadeMs() : m_FrameMaker.VfgWarmMs();
	if (ms > 0 && ms + 1.0 > m_dRefreshPeriodMs * (bOnPictures ? 1.0 : 1.5)) {
		CadenceVfgDown(std::format(L"takes {:.1f} ms{} against a refresh of {:.1f}", ms,
			bOnPictures ? L"" : L" as it was loaded", m_dRefreshPeriodMs));
	}
}

// OccFGv3's, once it has been timed: where drawing a picture and making the one before it take longer
// than a hiccup leaves (CPresentSchedule::MadeRoomMs), every one would be refused, and seen. By the
// very times the schedule goes by, two seconds of pictures in a row: longer than the longest of the
// last 32 is kept (CRenderAhead), so that one picture held up does not decide it. EchoFG then, in half
// the time, before hiccups are lost to find out: with the RTX 4060 held to 350 MHz at 2160p, 10 of 11 were
// interpolated in three runs of a minute, where three without this had two seen each.
void CDX11VideoProcessor::CadenceJudgeOwn()
{
	if (FgEvery() > 0 || CadenceSlips() != CADENCE_SLIPS_OnCutOrMade || m_FrameMaker.MakesVfg() || m_FrameMaker.VfgLoading()
			|| m_FrameMaker.Maker() == CFrameMaker::Own::EchoFG || !m_FrameMaker.OwnTimesKnown() || m_RenderAhead.MaxLatencyMs() < 0) {
		m_cadenceNoRoom = 0;
		return;
	}
	const double frameMs = m_pFilter->m_FrameStats.GetAverageFrameDuration() / 10000.0 / (m_bDoubleFrames ? 2 : 1);
	const double roomMs = m_PresentSchedule.MadeRoomMs(frameMs);
	const double needMs = m_RenderAhead.MaxLatencyMs() + m_FrameMaker.HiccupMs(false) + CadenceMarginMs(false);
	m_cadenceNoRoom = roomMs > 0 && needMs > roomMs ? m_cadenceNoRoom + 1 : 0;
	if (m_cadenceNoRoom >= 2 * CPresentSchedule::kSlipsSure) {
		m_cadenceNoRoom = 0;
		OwnDown(std::format(L"cadence slips: {:.1f} ms to draw a picture and make the one before it, {:.1f} to do it in", needMs, roomMs));
	}
}

// A hiccup VFG had no time for, or OccFGv3, whether it makes them or stands in for VFG on that
// one: two of the last four, VFG's model one step cheaper, or EchoFG in OccFGv3's place.
void CDX11VideoProcessor::CadenceShort(const bool bVfg)
{
	if ((bVfg ? m_cadenceShort : m_cadenceOwnShort).Short()) {
		if (bVfg) {
			CadenceVfgDown(L"had no time for two hiccups of the last four");
		} else {
			OwnDown(L"cadence slips: no time for two hiccups of the last four");
		}
	}
	if (!bVfg && m_FrameMaker.Maker() == CFrameMaker::Own::EchoFG && ++m_cadenceRefusedRun == kCadenceRefused) {
		m_PresentSchedule.SetCadenceSlips(CadenceSlips());
		if (m_PacingTrace.Enabled()) {
			m_PacingTrace.Note(std::format(L"cadence slips: no time for an interpolated frame {} times in a row, none asked for from here", kCadenceRefused));
		}
		UpdateStatsPresent();
	}
}

// VFG left for OccFGv3 where it failed on so many pictures in a row (CFrameMaker::VfgMissedInARow): it is
// loaded, says it runs, and OccFGv3 makes them all, at VFG's price in the schedule. One that fails now and
// then is kept: OccFGv3 makes that one, and the statistics count it. Until the setting, the film or the
// device changes.
bool CDX11VideoProcessor::VfgFails(const unsigned inARow)
{
	if (!m_FrameMaker.MakesVfg() || m_FrameMaker.VfgMissedInARow() < inARow) {
		return false;
	}
	const std::wstring detail = m_FrameMaker.VfgDetail();
	const unsigned missed = m_FrameMaker.VfgMissedInARow();
	m_FrameMaker.LeaveVfg(L"VFG " + m_FrameMaker.VfgError());
	m_cadenceShort = {};
	m_cadenceOver[1] = {};
	FgCountAgain();
	m_fgShortNoted = 0;
	if (m_PacingTrace.Enabled()) {
		m_PacingTrace.Note(std::format(L"VFG failed on {} frames in a row: {} from here ({})", missed, m_FrameMaker.OwnName(), detail));
	}
	UpdateStatsPresent();
	return true;
}

// OccFGv3 to EchoFG. False where EchoFG makes the pictures already.
bool CDX11VideoProcessor::OwnDown(const std::wstring& why)
{
	m_cadenceOwnShort = {};
	m_cadenceOver[0] = {};   // EchoFG's is another
	const double ms = m_FrameMaker.HiccupMs(false);
	const std::wstring who = m_FrameMaker.OwnName();
	if (!m_FrameMaker.StepDownOwn()) {
		return false;
	}
	if (m_PacingTrace.Enabled()) {
		m_PacingTrace.Note(std::format(L"{}, {} taking {:.1f} ms each: EchoFG from here", why, who, ms));
	}
	UpdateStatsPresent();
	return true;
}

// VFG's model one step cheaper for the hiccups (CFrameMaker::StepDown), why said in the trace. It
// holds until the setting, the film or the device changes.
void CDX11VideoProcessor::CadenceVfgDown(const std::wstring& why)
{
	const unsigned mode = m_FrameMaker.VfgMode();
	m_cadenceShort = {};
	m_cadenceOver[1] = {};
	if (!m_FrameMaker.StepDown()) {
		return;
	}
	if (m_PacingTrace.Enabled()) {
		m_PacingTrace.Note(std::format(L"cadence slips: VFG {} {}; one step cheaper: {}", CFrameMaker::ModeName(mode), why,
			m_FrameMaker.Wanted() == CFrameMaker::Generator::Vfg ? std::format(L"VFG {}", CFrameMaker::ModeName(m_FrameMaker.VfgMode()))
				: std::wstring(m_FrameMaker.OwnName())));
	}
	UpdateStatsPresent();
}

bool CDX11VideoProcessor::CadencePresentMade(const CPresentSchedule::Plan& plan, CComPtr<ID3D11Texture2D>& pBackBuffer,
	const bool bMeasure, const bool bTrace, const CPacingTrace::Picture& traced)
{
	if (!m_FrameMaker.Ready() || !m_FrameMaker.HavePair()) {
		m_cadenceMadeFailed++;
		return false;
	}
	const double ticksPerMs = GetPreciseTicksPerSecond() / 1000.0;
	// Who makes it, and what that takes with what it takes besides (CadenceMarginMs): VFG where its model is
	// loaded, and for a hiccup VFG has no time for OccFGv3 on its own time, or EchoFG once OccFGv3
	// has had none either (CadenceShort); the same without VFG otherwise.
	const bool bVfg = m_FrameMaker.MakesVfg();
	const double vfgMs = bVfg ? m_FrameMaker.HiccupMs(true) : 0.0;
	const double echoMs = m_FrameMaker.HiccupMs(false);
	const auto TicksFor = [&](const bool bEcho) { return (long long)(((bEcho ? echoMs : vfgMs) + CadenceMarginMs(!bEcho)) * ticksPerMs); };
	const auto Who = [&](const bool bEcho) {
		return bEcho ? std::format(L"{}'s {:.1f} ms", m_FrameMaker.OwnName(), echoMs)
			: std::format(L"VFG {}'s {:.1f} ms", CFrameMaker::ModeName(m_FrameMaker.VfgMode()), vfgMs);
	};
	const bool bEchoQuicker = !bVfg || TicksFor(true) < TicksFor(false);
	const long long waitTicks = TicksFor(bEchoQuicker);
	const auto NoneInTime = [&] {   // the quicker had no time, and so neither had
		if (bVfg) {
			CadenceRefused(true);
		}
		CadenceRefused(false);
	};
	// A made picture shown late holds the picture before it a refresh more and then shows
	// itself and this one a refresh each, which is worse than no made picture at all (a 4K film
	// drawn by the shaders, measured in MPC-HC). So it is made only once the GPU is done with
	// this picture, and only if its maker's own time still fits before the refresh it is for:
	// the GPU is waited for up to the last moment the quicker of the two allows. Not done by
	// then, and the slip is a plain one. A picture drawn early leaves room; one the GPU takes
	// long over may not, which a guess at its time from the pictures before only knows too late
	// or too soon.
	double t = 0.5;
	CPresentSchedule::Plan made = m_PresentSchedule.MadePlan((long long)GetPreciseTick() + waitTicks, plan, t);
	if (!made.bValid) {
		m_cadenceMadeFailed++;   // not in time for the refresh before this picture's: a plain slip
		if (m_PacingTrace.Enabled()) {
			m_PacingTrace.Note(std::format(L"cadence slips: no interpolated frame, no time left for {}", Who(bEchoQuicker)));
		}
		m_bCadenceRetimeEcho = m_bCadenceRetimeEcho || bEchoQuicker;
		NoneInTime();
		return false;
	}
	bool bEchoFG = !bVfg;   // OccFGv3 makes it, or EchoFG
	{
		const long long tickLatest = m_PresentSchedule.ReadyBy(made) - waitTicks;
		m_CadenceDone.Mark(m_pDevice, m_pDeviceContext);
		// The pair's work right behind the drawn picture's, as the frame generation asks for it (FgAhead):
		// the GPU waited for with nothing else to do had gone to rest, and the motion of a hiccup, 0.8 ms
		// at 2160p on an RTX 4060, took up to 3.0 for the time it needs to come back from there. Where there
		// is no time for the frame after all, it was for nothing: the work of one pair.
		if (!bVfg) {
			CadenceMake(0.5f, 0, false, true, true);
			m_pDeviceContext->Flush();
		}
		m_CadenceDone.WaitUntil(m_pDeviceContext, m_PreciseSleep, tickLatest,
			[this] { return m_pFilter->m_filterState == State_Running; });
		// Nothing that can say so: by the estimate alone.
		if (m_CadenceDone.Pending() || (long long)GetPreciseTick() > tickLatest) {
			m_cadenceMadeFailed++;   // this picture took the GPU too long: a plain slip
			if (m_PacingTrace.Enabled()) {
				m_PacingTrace.Note(std::format(L"cadence slips: no interpolated frame, the picture after it drawn too late for {}",
					Who(bEchoQuicker)));
			}
			NoneInTime();
			return false;
		}
		// From now: the made picture's time against its refresh, as MadePlan reckons it; VFG's
		// first, OccFGv3's or EchoFG's where VFG's does not fit.
		const long long tickNow = (long long)GetPreciseTick();
		double tNow = 0.5;
		if (bVfg) {
			made = m_PresentSchedule.MadePlan(tickNow + TicksFor(false), plan, tNow);
			if (!made.bValid) {
				bEchoFG = true;
				tNow = 0.5;
				if (m_PacingTrace.Enabled()) {
					m_PacingTrace.Note(std::format(L"cadence slips: no time left for {}, {} instead", Who(false), Who(true)));
				}
				CadenceRefused(true);
			}
		}
		if (bEchoFG) {
			made = m_PresentSchedule.MadePlan(tickNow + TicksFor(true), plan, tNow);
		}
		if (!made.bValid) {
			m_cadenceMadeFailed++;
			m_bCadenceRetimeEcho = true;
			if (m_PacingTrace.Enabled()) {
				m_PacingTrace.Note(std::format(L"cadence slips: no interpolated frame, no time left for {}", Who(true)));
			}
			CadenceRefused(false);
			return false;
		}
		t = tNow;
	}

	// The motion from the picture before to this one, and the picture between them.
	const UINT w = m_FrameMaker.Width(), h = m_FrameMaker.Height();
	const bool bTimed = !m_FrameMaker.TimingPending();
	const long long tickAsked = (long long)GetPreciseTick();
	m_bCadenceMadeQueued = true;
	if (bVfg && bEchoFG) {
		CadenceMake(0.5f, 0, false, true, true);   // not asked for above, VFG having been the one to make it
	}
	const bool bMade = CadenceMake((float)t, 0, true, bEchoFG);
	if (bTimed) {
		m_cadenceMadeRt = traced.rtStart - (long long)((double)(plan.tickDue - made.tickDue) * 10000000.0 / GetPreciseTicksPerSecond());
	}
	if (!bMade) {
		m_cadenceMadeFailed++;
		return false;
	}

	// This picture, with everything drawn over it, is kept for the refresh after; the made
	// one takes its place in the back buffer, and the same things are drawn over it.
	D3D11_TEXTURE2D_DESC bb = {};
	pBackBuffer->GetDesc(&bb);
	if (FAILED(m_TexCadenceKeep.CheckCreate(m_pDevice, bb.Format, bb.Width, bb.Height, Tex2D_Default))) {
		m_cadenceMadeFailed++;
		return false;
	}
	m_pDeviceContext->CopyResource(m_TexCadenceKeep.pTexture, pBackBuffer);
	{
		CComPtr<ID3D11RenderTargetView> pRTV;
		if (SUCCEEDED(m_pDevice->CreateRenderTargetView(pBackBuffer, nullptr, &pRTV))) {
			const FLOAT black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
			m_pDeviceContext->ClearRenderTargetView(pRTV, black);
		}
	}
	TextureCopyRect(m_FrameMaker.Made(0), pBackBuffer, CRect(0, 0, (int)w, (int)h), m_FrameMaker.Rect(), m_pPS_Simple, nullptr, 0, false);
	// The subtitles of its own time: it is shown before this picture.
	HRESULT hrOverlays = S_OK;
	DrawOverlays(pBackBuffer, hrOverlays, m_rtStart - (REFERENCE_TIME)((double)(plan.tickDue - made.tickDue) * 10000000.0 / GetPreciseTicksPerSecond()));

	// Presented on its own refresh as any picture. Render ahead learns nothing from it: the
	// time it measures is a drawn picture's, which the estimate above goes by.
	UNREFERENCED_PARAMETER(bMeasure);
	m_tickPictureDone = 0;
	MarkPictureSubmitted();
	const CPresentPriority raised;
	CPresentSchedule::Plan forWait = made;
	forWait.tickDue = plan.tickDue;
	WaitForScheduledPresent(forWait, false);
	uint64_t tickDone = m_tickPictureDone;
	if (!tickDone) {
		// Not done when its Present was due: still in time if done before the refresh (the one
		// before it in a window, which the desktop composes), by the schedule's own guard, and
		// presented at once then.
		tickDone = m_PictureDone.WaitUntil(m_pDeviceContext, m_PreciseSleep, m_PresentSchedule.ReadyBy(made),
			[this] { return m_pFilter->m_filterState == State_Running; });
	}
	// What it took besides its own time, for the next ones: not done, at least what it was given, and a
	// quarter as much again.
	const double tookMs = (double)((tickDone ? (long long)tickDone : m_PresentSchedule.ReadyBy(made)) - tickAsked) / ticksPerMs;
	CadenceTook(!bEchoFG, (tickDone ? tookMs : tookMs * 1.25) - (bEchoFG ? echoMs : vfgMs));
	if (!tickDone) {
		// Not done by its Present: EchoFG took longer than its median -- on a 4K film drawn by
		// the shaders in MPC-HC, up to three times what it took timed alone. Shown, it would
		// reach the screen a refresh late, holding the picture before it a refresh more and
		// then itself and this one a refresh each: it is left out, this picture goes back into
		// the back buffer, and the slip is a plain one. Its time still counts among the nine.
		m_PresentSchedule.MadeLate();
		m_pDeviceContext->CopyResource(pBackBuffer, m_TexCadenceKeep.pTexture);
		if (m_PacingTrace.Enabled()) {
			m_PacingTrace.Note(std::format(L"cadence slips: interpolated frame left out, not done in the {:.1f} ms it had ({} expected)",
				tookMs, Who(bEchoFG)));
		}
		CadenceShort(!bEchoFG);
		return false;
	}
	if (m_PacingTrace.Enabled()) {
		m_PacingTrace.Note(std::format(L"cadence slips: interpolated frame done {:.1f} ms after it was asked for, {} expected", tookMs, Who(bEchoFG)));
	}
	m_cadenceOwnShort.Made();
	m_cadenceRefusedRun = 0;
	if (!bEchoFG) {
		m_cadenceShort.Made();
	}
	// DXGI is next read after the drawn picture's Present, and may then name this one already: that
	// the one before was never named says nothing.
	m_PresentSchedule.UnjudgePending();

	CPacingTrace::Picture row = traced;
	if (bTrace) {
		row.flags |= CPacingTrace::Generated | CPacingTrace::Scheduled | CPacingTrace::SlipForced;
		row.flags &= ~(CPacingTrace::Repeated | CPacingTrace::Dropped);
		row.rtStart = traced.rtStart - (long long)((double)(plan.tickDue - made.tickDue) * 10000000.0 / GetPreciseTicksPerSecond());
		row.tickTarget = made.tickRefresh;
		row.tickStamp = made.tickStamp;
		row.tickDue = made.tickDue;
		row.tickGpuDone = (long long)tickDone;
		ReadShownForTrace(row.before);
	}

	uint64_t tickReturn = 0;
	const HRESULT hr = PresentFor(made, PresentInterval(made), tickDone != 0, tickReturn);
	if (FAILED(hr)) {
		m_cadenceMadeFailed++;
	}
	if (bTrace) {
		TracePresented(row, tickReturn, false);
	}

	// The pair and what was made from it, copied out for MPCVR_CADENCE_DUMP and written a
	// picture later, when the GPU has done the copies.
	static const bool s_bDump = !DumpFolderFromEnvironment().empty();
	if (s_bDump && m_cadenceDumped < kDumpCount && !m_bCadenceDumpPending) {
		ID3D11Texture2D* from[3] = { m_FrameMaker.BeforeTexture(), m_FrameMaker.Made(0).pTexture, m_FrameMaker.LastTexture() };
		bool bOk = true;
		for (int i = 0; i < 3 && bOk; i++) {
			D3D11_TEXTURE2D_DESC d = {};
			from[i]->GetDesc(&d);
			bOk = SUCCEEDED(m_TexCadenceDump[i].CheckCreate(m_pDevice, d.Format, d.Width, d.Height, Tex2D_StagingRead));
			if (bOk) {
				m_pDeviceContext->CopyResource(m_TexCadenceDump[i].pTexture, from[i]);
			}
		}
		m_bCadenceDumpPending = bOk;
	}

	// This picture into the next buffer, as it was drawn.
	pBackBuffer.Release();
	if (FAILED(m_pDXGISwapChain1->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer)))) {
		pBackBuffer.Release();
		return false;
	}
	m_pDeviceContext->CopyResource(pBackBuffer, m_TexCadenceKeep.pTexture);
	return SUCCEEDED(hr);
}

// What goes over the picture: the subtitles, the statistics, the notices, the player's own
// bitmap. Drawn again over a made picture, which takes the drawn one's place.
void CDX11VideoProcessor::DrawOverlays(ID3D11Texture2D* pBackBuffer, HRESULT& hr, const REFERENCE_TIME rtSubtitles)
{
	if (!m_pPSHalfOUtoInterlace) {
		// Upstream's DrawSubtitles draws those of m_rtStart.
		const REFERENCE_TIME rtStart = m_rtStart;
		if (rtSubtitles != INVALID_TIME) {
			m_rtStart = rtSubtitles;
		}
		DrawSubtitles(pBackBuffer);
		m_rtStart = rtStart;
	}

	if (m_bShowStats) {
		hr = DrawStats(pBackBuffer);
	}
	DrawNotice(pBackBuffer);

	if (m_bAlphaBitmapEnable) {
		D3D11_TEXTURE2D_DESC desc;
		pBackBuffer->GetDesc(&desc);
		D3D11_VIEWPORT VP = {
			m_AlphaBitmapNRectDest.left * desc.Width,
			m_AlphaBitmapNRectDest.top * desc.Height,
			(m_AlphaBitmapNRectDest.right - m_AlphaBitmapNRectDest.left) * desc.Width,
			(m_AlphaBitmapNRectDest.bottom - m_AlphaBitmapNRectDest.top) * desc.Height,
			0.0f,
			1.0f
		};
		hr = AlphaBlt(m_TexAlphaBitmap.pShaderResource, pBackBuffer,
			m_pAlphaBitmapVertex, &VP,
			m_pSamplerLinear);
	}
}

// Until a moment on the performance counter, as WaitForScheduledPresent waits: a slip
// taken on a cut moves the picture's Present a refresh later.
void CDX11VideoProcessor::WaitUntilTick(const long long tick)
{
	const double ticksPerMs = GetPreciseTicksPerSecond() / 1000.0;
	const uint64_t tickStart = GetPreciseTick();
	for (;;) {
		const uint64_t tickNow = GetPreciseTick();
		const double remainingMs = (double)(tick - (long long)tickNow) / ticksPerMs;
		if (remainingMs <= 0 || m_pFilter->m_filterState != State_Running || (double)(tickNow - tickStart) / ticksPerMs >= 100.0) {
			break;
		}
		m_PreciseSleep.Sleep(std::min(remainingMs, 10.0));
	}
	m_rtHeld += (REFERENCE_TIME)((GetPreciseTick() - tickStart) * 10000000.0 / GetPreciseTicksPerSecond());
}

// Render ahead, the cadence slips and the frame generation. True when the swap chain wants another
// number of buffers for them (InitSwapChain).
bool CDX11VideoProcessor::ConfigureFrames(const Settings_t& config)
{
	// Any setting applied may have made the chain lighter, and what had no time is asked again.
	m_bFgStopped = false;
	m_fgAskedAgain = 0;
	m_cadenceRefusedRun = 0;
	bool bScreenWanted = false;   // what the frame generation wants of the screen may have changed
	bool bFgStopped = false;
	bool changeBuffers = false;
	if (config.bDlssRenderAhead != m_bDlssRenderAhead) {
		m_bDlssRenderAhead = config.bDlssRenderAhead;
		// So does the step the pictures were keeping, and the line that says how they are timed.
		m_PresentSchedule.Flush();
		m_bScheduled = false;
		UpdateStatsPresent();
		bScreenWanted = true;
	}
	if (config.iCadenceSlips != m_iCadenceSlips) {
		// The pictures keep the cadence they have; only where its next slip goes changes.
		m_iCadenceSlips = config.iCadenceSlips;
		m_PresentSchedule.SetCadenceSlips(CadenceSlips());
		CadenceReset();
		UpdateStatsPresent();
	}
	if (config.iFrameGen != m_iFrameGen || config.iFrameGenTarget != m_iFrameGenTarget
			|| config.iFrameGenVfgQuality != m_iFrameGenVfgQuality) {
		// Another generator, or VFG's model, is told the frame maker at the next picture, and the
		// schedule takes the new rate from the picture shown next.
		if (config.iFrameGen != m_iFrameGen || config.iFrameGenVfgQuality != m_iFrameGenVfgQuality) {
			m_bMadeGeneratorSet = false;
		}
		changeBuffers = (m_iFrameGen == FRAMEGEN_Off) != (config.iFrameGen == FRAMEGEN_Off);
		bFgStopped = config.iFrameGen == FRAMEGEN_Off;
		m_iFrameGen = config.iFrameGen;
		m_iFrameGenTarget = config.iFrameGenTarget;
		m_iFrameGenVfgQuality = config.iFrameGenVfgQuality;
		m_PresentSchedule.SetCadenceSlips(CadenceSlips());
		CadenceReset();
		UpdateStatsPresent();
		bScreenWanted = true;
	}
	if (bFgStopped && CadenceSlips() != CADENCE_SLIPS_OnCutOrMade) {
		// Its generator and its pictures, hundreds of megabytes at 2160p, go with it; the hiccups'
		// interpolated ones would ask for them again.
		CadenceRelease(false);
	}
	if (bScreenWanted) {
		// The screen follows at once while a film is open, on a thread of its own: this one holds
		// the renderer's lock.
		FgWantScreen();
		if (m_pFilter->m_filterState != State_Stopped) {
			ScreenRate::SettleSoon(0);
		}
	}
	return changeBuffers;
}

// The frame generation draws the picture beside the back buffer, which holds the frame held
// back from the picture before (FgPresentFrames): put there first, before this picture's work
// on the GPU, it is ready by its refresh whatever this one costs. A redraw drops it.
ID3D11Texture2D* CDX11VideoProcessor::FgDrawTarget(ID3D11Texture2D* pBackBuffer, const bool bNewPicture)
{
	if (m_bFgHeld && !bNewPicture) {
		m_bFgHeld = false;
	}
	ID3D11Texture2D* pDrawTarget = pBackBuffer;
	if (m_bFgHeld || (bNewPicture && FgEvery() > 0)) {
		D3D11_TEXTURE2D_DESC bb = {};
		pBackBuffer->GetDesc(&bb);
		if (SUCCEEDED(m_TexFgDraw.CheckCreate(m_pDevice, bb.Format, bb.Width, bb.Height, Tex2D_DefaultShaderRTarget))) {
			pDrawTarget = m_TexFgDraw.pTexture;
		}
		if (m_bFgHeld) {
			if (pDrawTarget != pBackBuffer && m_TexFgHeld.desc.Width == bb.Width && m_TexFgHeld.desc.Height == bb.Height
					&& m_TexFgHeld.desc.Format == bb.Format) {
				if (!FgHeldByRife(pBackBuffer)) {
					m_pDeviceContext->CopyResource(pBackBuffer, m_TexFgHeld.pTexture);
				}
			} else {
				m_bFgHeld = false;   // another size, or nowhere to draw beside it
			}
		}
	}
	return pDrawTarget;
}

// The picture as drawn, before anything goes over it, for the cadence slips: whether
// it opens a shot, and what a picture made before it would be made from. Timed with
// the steps before it, while the statistics show.
void CDX11VideoProcessor::CadenceAfterDraw(ID3D11Texture2D* pDrawn, const bool bNewPicture)
{
	m_bCadenceMeasured = false;
	const bool bCadence = bNewPicture && (CadenceActive() || FgEvery() > 0) && !m_renderRect.IsRectEmpty();
	if (bCadence && !m_bCadenceWasActive) {
		CadenceReset();   // the last picture it kept may be from long before
	}
	m_bCadenceWasActive = bCadence;
	// Nothing wanted of the frame maker for ten seconds of film -- another cadence, a screen put at the
	// film's own rate as it starts -- and what it holds goes: hundreds of megabytes at 2160p, and VFG's
	// model. Not at once, a mode change or a new swap chain being followed by the same film again.
	if (bNewPicture) {
		m_cadenceIdle = bCadence ? 0 : m_cadenceIdle + 1;
		if (m_cadenceIdle == CPresentSchedule::kSlipsGone && m_FrameMaker.Holds()) {
			CadenceRelease(false, false);
		}
	}
	// Why VFG cannot run, once, by the name of what failed: the statistics have a few words of it. Asked for
	// alone, nothing is made once it has failed, and this is where that is still seen.
	if (m_FrameMaker.Wanted() == CFrameMaker::Generator::Vfg && m_FrameMaker.VfgFailed() != m_bFgVfgTraced) {
		m_bFgVfgTraced = !m_bFgVfgTraced;
		if (m_bFgVfgTraced && m_PacingTrace.Enabled()) {
			const std::wstring& detail = m_FrameMaker.VfgDetail();
			m_PacingTrace.Note(std::format(L"frame generation: {}{}{}", m_FrameMaker.VfgWhyNot(), detail.empty() ? L"" : L": ", detail));
		}
	}
	if (bCadence) {
		m_DlssStageTimes.Begin(m_pDeviceContext, CGpuStageTimes::Cadence);
		CadenceTakePicture(pDrawn);
		m_DlssStageTimes.End(m_pDeviceContext, CGpuStageTimes::Cadence);
	}
}

// The frame generation: the frame held from the picture before on its refresh, the GPU drawing
// this one meanwhile, then this picture's own frames, the last of them held in turn
// (FgPresentFrames).
bool CDX11VideoProcessor::FgPresentPicture(const int nFrames, CComPtr<ID3D11Texture2D>& pBackBuffer, ID3D11Texture2D* pDrawn,
	const long long tickDue, const bool bTrace, const CPacingTrace::Picture& traced)
{
	m_bCadenceMadeQueued = false;
	if (pDrawn == pBackBuffer.p) {
		// Nowhere to draw beside the back buffer: a copy of it, which the frames are taken from.
		D3D11_TEXTURE2D_DESC bb = {};
		pBackBuffer->GetDesc(&bb);
		if (FAILED(m_TexCadenceKeep.CheckCreate(m_pDevice, bb.Format, bb.Width, bb.Height, Tex2D_Default))) {
			return false;
		}
		m_pDeviceContext->CopyResource(m_TexCadenceKeep.pTexture, pBackBuffer);
		pDrawn = m_TexCadenceKeep.pTexture;
	}
	if (const int interval = m_PresentSchedule.HeldInterval()) {
		m_fgHeld.interval = interval;   // until this picture's first frame, known now
	}
	FgJudge();   // first: RIFE given up drops what it was asked
	FgAhead(nFrames);
	if ((m_bFgHeld && !FgPresentHeld(pBackBuffer, bTrace)) || !pBackBuffer
			|| !FgPresentFrames(nFrames, pBackBuffer, pDrawn, tickDue, bTrace, traced)) {
		return false;
	}
	FgKeepUp();
	return true;
}
