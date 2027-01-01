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

// CDX11VideoProcessor: DLSS 5 NR, DLSS Super Resolution and the video processor's second turn.
// All of it is this fork's, and kept out of DX11VideoProcessor.cpp so that a merge of
// upstream's file meets as little of ours as possible (MERGING-UPSTREAM.md).

#include "stdafx.h"
#include "Helper.h"
#include "Times.h"
#include "resource.h"
#include "VideoRenderer.h"
#include "DX11VideoProcessor.h"
#include "DX11VideoProcessorShared.h"
#include "Shaders.h"

std::wstring CDX11VideoProcessor::GetDlssStatus()
{
	if (!m_bDlssNR) {
		return {};
	}
	if (!DlssNRSupportedHere()) {
		return L"not available on this adapter";
	}
	// The page cannot show the statistics, so it says which motion the stabilizer
	// really uses: Optical Flow may have given way to the detector.
	std::wstring status = m_DlssNR.GetStatusLine();
	if (m_iDlssNRStabilizer > 0 && m_DlssStabilizer.IsCreated()) {
		status += L"; stabilizer: " + (m_MotionStage.IsCreated() ? m_MotionStage.GetStatusLine() : m_DlssStabilizer.GetStatusLine());
	}
	return status;
}

bool CDX11VideoProcessor::DlssNRSupportedHere() const
{
#ifndef _WIN64
	return false; // the snippet is x64 only
#else
	return m_pDevice
		&& m_VendorId == PCIV_NVIDIA
		&& m_FeatureLevel >= D3D_FEATURE_LEVEL_11_0
		&& m_bDlssNRUavOk;
#endif
}

// Load or unload the NGX session to match the current setting. Cheap to call:
// it returns immediately when nothing needs to change.
void CDX11VideoProcessor::UpdateDlssNR()
{
	const bool bWanted = m_bDlssNR && DlssNRSupportedHere();

	if (!bWanted) {
		// Only drop the feature and its half-gigabyte of allocations. Unloading
		// the 165 MB snippet and rebuilding the D3D12 session on every toggle is
		// what stalled the picture for seconds; the session is torn down when
		// the device goes away or the DLL path changes, not here.
		m_DlssNR.ReleaseFeature();
		m_bDlssNRActive = false;
		return;
	}

	// A removed device leaves the session unusable; drop it so this rebuilds
	// rather than failing for the rest of the run.
	if (m_DlssNR.GetState() == CDlssNR::State::DeviceLost) {
		m_DlssNR.Shutdown();
	}
	if (!m_DlssNR.IsInitialised()) {
		// The architecture override is what lets a pre-Blackwell card past the
		// snippet's own adapter check; without it Init refuses outright.
		m_DlssNR.Init(m_pDevice, m_strDlssNRDllPath.c_str(), true);
	}
	m_bDlssNRActive = m_DlssNR.IsInitialised();
}

// A session that failed while the film played, started again from nothing once its
// time has come: the libraries, the device, the feature. Called between two pictures.
// What the session works on has not changed -- the video processor was never told
// DLSS had stopped, and its second turn went on resizing -- so there is nothing else
// to rebuild.
void CDX11VideoProcessor::RecoverDlssNR()
{
	if (!m_tickDlssNRRecover || GetPreciseTick() < m_tickDlssNRRecover) {
		return;
	}
	m_tickDlssNRRecover = 0;
	if (!m_bDlssNR || m_bDlssNRActive) {
		return;
	}
	DLog(L"CDX11VideoProcessor::RecoverDlssNR() : attempt {} of {}", m_nDlssNRRecoveries, kDlssNRRecoveries);
	ReleaseDlssNRTextures(true);
	m_DlssNR.Shutdown();
	UpdateDlssNR();
	// Back or not, the textures follow: with the network back they are its own again,
	// and with it gone the processor's first turn takes the resizing its second had.
	UpdateTexures();
	if (m_bDlssNRActive) {
		m_bDlssNewPicture = true;
	}
	UpdateStatsStatic();
}

static_assert(CNRWorkingSize::kMin == DLSSNR_SCALE_MIN && CNRWorkingSize::kMax == DLSSNR_SCALE_MAX && CNRWorkingSize::kStep == DLSSNR_SCALE_STEP);

double CDX11VideoProcessor::NRFrameMs() const
{
	const REFERENCE_TIME rtFrame = m_rtAvgTimePerFrame > 0 ? m_rtAvgTimePerFrame : m_pFilter->m_FrameStats.GetAverageFrameDuration();
	return m_bDlssRenderAhead ? rtFrame / 10000.0 / (m_bDoubleFrames ? 2 : 1) : 0.0;
}

// The working size at Auto, a new picture having been drawn: its times as far as they are known, and
// what the film has lost, left out undrawn or drawn and not shown, by the renderer and by its base class.
void CDX11VideoProcessor::WatchNRWorkingSize()
{
	if (!NRSizeWatched() || !(m_tracePasses & CPacingTrace::DlssNR) || m_pFilter->m_filterState != State_Running) {
		return;
	}
	const double frameMs = NRFrameMs();
	double madeMs = 0;
	if (FgEvery() > 0 && m_dRefreshPeriodMs > 0) {
		// The pictures made are the GPU's too, once what one takes is known and a generator too slow
		// for the screen has been left (FgJudge).
		const bool bTimed = m_FrameMaker.TimedCount() >= (m_FrameMaker.MakesVfg() ? 9 : 3);
		// Not waited for where none has the time to be made, a second of the film on end: the size of the
		// network was then never looked at, and the film went on at 22 pictures a second with no frame between
		// them (DLSS 5 NR at 1920x800 with Neural Deblock and FSRCNNX 16, the RTX 4060 held to 1100 MHz).
		if (!bTimed && m_fgShortRun < 24) {
			return;
		}
		madeMs = FgMadeAPicture(frameMs) * (bTimed ? m_FrameMaker.MadeMs() : std::min(m_FrameMaker.MadeMs(), m_dRefreshPeriodMs / 2));
	}
	const unsigned lost = m_PresentSchedule.DroppedCount() + (unsigned)m_pFilter->m_DrawStats.m_dropped;
	if (m_NRWorkingSize.SetFilm((UINT)m_DlssNRPictureSize.cx, (UINT)m_DlssNRPictureSize.cy, frameMs, true)
			|| m_NRWorkingSize.Add(m_dNRSpanMs, m_DlssNR.LastTiming().gpuMs, madeMs, lost, m_fgShortPictures)) {
		m_bNRResize = true;
		FgCountAgain();   // what came short did behind a larger network
		m_fgCatchUp.Reset();
	}
}

// Between two pictures: the network made again at the size Auto has chosen. Nothing else in the
// chain moves, the pass taking and giving the picture at its own size.
void CDX11VideoProcessor::ResizeDlssNR()
{
	if (!m_bNRResize) {
		return;
	}
	m_bNRResize = false;
	if (m_iDlssNRWorkingScale != DLSSNR_SCALE_AUTO || !m_bDlssNRActive) {
		return;
	}
	m_DlssNR.SetGuides(CDlssNR::Guides{});   // of the size before: the next pass gives its own
	m_pDlssNRVectorsGiven = nullptr;
	m_DlssNR.ReleaseFeature();
	m_DlssNRTimes.Reset();
	m_dNRSpanMs = -1;
	if (!UpdateDlssNRTextures() || !m_bDlssNRActive) {
		// The size before worked: as after a pass that failed, the session is started again shortly.
		if (m_nDlssNRRecoveries < kDlssNRRecoveries) {
			m_nDlssNRRecoveries++;
			m_tickDlssNRRecover = GetPreciseTick() + 2 * GetPreciseTicksPerSecondI();
		}
	}
	m_bDlssNewPicture = true;
	if (m_PacingTrace.Enabled()) {
		m_PacingTrace.Note(std::format(L"DLSS 5 NR's working size: Auto takes {} %", NRWorkingScale()));
	}
	UpdateStatsStatic();
}

// One neural-rendering pass at source resolution. On any failure the caller's
// input texture is left untouched and the chain runs exactly as before.
HRESULT CDX11VideoProcessor::DlssNRPass(Tex2D_t* pInputTexture, const CRect& rSrc, Tex2D_t** ppResult)
{
	if (!pInputTexture || !ppResult || !m_TexDlssIn.pTexture || !m_TexDlssOut.pTexture
			|| !m_DlssNR.IsFeatureReady()) {
		return E_FAIL;
	}

	// The network's working size, and the picture's: the same unless the working
	// size is set below 100.
	const UINT w = m_TexDlssOut.desc.Width;
	const UINT h = m_TexDlssOut.desc.Height;
	const UINT pw = (UINT)m_DlssNRPictureSize.cx;
	const UINT ph = (UINT)m_DlssNRPictureSize.cy;
	const bool bReduce = m_DlssCompose.IsCreated();

	// The pass must never change the geometry. If the region we were handed is
	// not exactly the picture's size, blitting it would rescale the picture; skip
	// instead and let UpdateTexures catch up on the next frame.
	if ((UINT)rSrc.Width() != pw || (UINT)rSrc.Height() != ph) {
		DLogIf(m_bDlssNRActive, L"CDX11VideoProcessor::DlssNRPass() : {}x{} source into {}x{} textures, skipping",
			rSrc.Width(), rSrc.Height(), pw, ph);
		return E_FAIL;
	}

	// Into the shared RGBA16F input. This blit is unconditional: the snippet
	// reads the texture from a separate D3D12 device, and m_TexConvertOutput
	// carries no share handle whatever its format.
	//
	// At a working size below the picture's, the reduction writes it instead. The
	// reduction and the composition read the picture as a whole texture, which it
	// is not when it is a part of a larger one -- after the resize, a letterboxed
	// film -- so it is copied out first.
	HRESULT hr = S_OK;
	const Tex2D_t* pPicture = pInputTexture;
	if (bReduce) {
		m_DlssStageTimes.Begin(m_pDeviceContext, CGpuStageTimes::NRReduce);
		if (rSrc.left || rSrc.top || pInputTexture->desc.Width != pw || pInputTexture->desc.Height != ph) {
			hr = m_TexDlssPicture.CheckCreate(m_pDevice, DXGI_FORMAT_R16G16B16A16_FLOAT, pw, ph, Tex2D_DefaultShaderRTarget);
			if (SUCCEEDED(hr)) {
				hr = TextureCopyRect(*pInputTexture, m_TexDlssPicture.pTexture, rSrc, CRect(0, 0, pw, ph), m_pPS_Simple, nullptr, 0, false);
			}
			pPicture = &m_TexDlssPicture;
		}
		if (SUCCEEDED(hr)) {
			m_DlssCompose.Reduce(m_pDeviceContext, pPicture->pShaderResource, m_pDlssInTarget);
		}
		m_DlssStageTimes.End(m_pDeviceContext, CGpuStageTimes::NRReduce);
	} else {
		hr = TextureCopyRect(*pInputTexture, m_TexDlssIn.pTexture, rSrc, CRect(0, 0, w, h), m_pPS_Simple, nullptr, 0, false);
	}
	if (FAILED(hr)) {
		return hr;
	}

	// Whether the network has seen this picture already, asked before a new stabilizer says it
	// has not.
	const bool bNetworkRedraw = !m_bDlssNewPicture;

	// The stabilizer steadies the network's effect after it runs; DLSSNR.ControlMask
	// strips the effect instead (tools/dlssnr_probe --teffect). Its motion is the shared
	// stage's, measured on new pictures only (MeasureMotion), and a redraw is steadied
	// against the same history again.
	bool bStabilize = false;
	if (m_iDlssNRStabilizer > 0) {
		// At a working size below the picture's, the composition takes the steadied change by
		// itself, and the stabilizer makes no picture.
		if (!m_DlssStabilizer.MatchesSteadying(w, h, !bReduce)) {
			const bool bWasCreated = m_DlssStabilizer.IsCreated();
			const HRESULT hrStab = m_DlssStabilizer.CreateSteadying(m_pDevice, w, h,
				m_pVSimpleInputLayout, m_pVS_Simple, m_pSamplerPoint, m_pSamplerLinear, !bReduce);
			if (SUCCEEDED(hrStab)) {
				m_bDlssNewPicture = true; // a new stabilizer has to see this picture
			}
			if (SUCCEEDED(hrStab) || bWasCreated) {
				UpdateStatsStatic();
			}
		}
		bStabilize = m_DlssStabilizer.IsCreated() && m_MotionStage.IsCreated();
	} else if (m_DlssStabilizer.IsCreated()) {
		ReleaseDlssNRTextures(false);
		UpdateStatsStatic();
	}

	const bool bNewPicture = m_bDlssNewPicture;
	m_bDlssNewPicture = false;

	// What it steadies with, at the working size: the raw motion it warps its history by
	// and the trust in it, as it was measured with. And the network's vectors, whatever the
	// stabilizer does: the camera model's cleaned ones unless raw ones are asked for
	// (Settings_t::iMotionNR), and not sent out of the picture on a cut,
	// where it leaves no trail: steadier than without them, and nothing lost behind what
	// moves (--tstab). They used to take a box on the page, then to come and go with the
	// stabilizer.
	ID3D11ShaderResourceView* pMotion = nullptr;
	ID3D11ShaderResourceView* pConfidence = nullptr;
	ID3D11Texture2D* pVectors = nullptr;
	CMotionStage::Output raw;
	bool bRawStilled = false;
	if (m_MotionStage.IsCreated()) {
		raw.kind = CMotionStage::Kind::Raw;
		raw.width = w;
		raw.height = h;
		raw.place = m_motionPlaceNR;
		CMotionStage::Output cleaned = raw;
		raw.bConfidence = bStabilize;
		cleaned.kind = CMotionStage::Kind::Cleaned;
		cleaned.bCut = false;
		const bool bRawVectors = m_iMotionNR == MOTION_VEC_Raw;
		const int slot = bRawVectors ? kMotionNRRaw : kMotionNRVectors;
		// The network holds the vectors it was given: taken from it before they are made anew
		// or another slot's are given.
		if (m_pDlssNRVectorsGiven && (m_MotionStage.SlotTexture(slot) != m_pDlssNRVectorsGiven
				|| !(m_MotionStage.SlotOutput(slot) == (bRawVectors ? raw : cleaned)))) {
			m_DlssNR.SetGuides(CDlssNR::Guides{});
			m_pDlssNRVectorsGiven = nullptr;
		}
		if (bRawVectors) {
			m_MotionStage.ReleaseSlot(kMotionNRVectors);
		} else if (!bStabilize) {
			m_MotionStage.ReleaseSlot(kMotionNRRaw);
		}
		if (bStabilize || bRawVectors) {
			if (m_MotionStage.Vectors(m_pDeviceContext, kMotionNRRaw, raw, &pConfidence) && bStabilize) {
				pMotion = m_MotionStage.VectorsView(kMotionNRRaw);
			}
		}
		pVectors = bRawVectors ? m_MotionStage.SlotTexture(kMotionNRRaw) : m_MotionStage.Vectors(m_pDeviceContext, kMotionNRVectors, cleaned);
		if (!bStabilize) {
			pConfidence = nullptr;
		}
		// A redraw: the network's own history is this picture, and the vectors that brought it
		// the picture before would have it fetched from one motion too far. Zero rather than
		// none: without any the network gives less of its effect, and the picture would change
		// on a pause (--tstabport measures both).
		if (bNetworkRedraw && pVectors) {
			m_MotionStage.Still(m_pDeviceContext, slot);
			bRawStilled = bRawVectors && bStabilize;
		}
	}
	if (pVectors != m_pDlssNRVectorsGiven) {
		CDlssNR::Guides guides;
		guides.pMVec = pVectors;
		m_DlssNR.SetGuides(guides);
		m_pDlssNRVectorsGiven = pVectors;
	}

	// Unbind before handing the textures to the other device.
	ID3D11ShaderResourceView* nullSRVs[4] = {};
	m_pDeviceContext->PSSetShaderResources(0, std::size(nullSRVs), nullSRVs);
	m_pDeviceContext->OMSetRenderTargets(0, nullptr, nullptr);

	if (!m_DlssNR.Evaluate(m_DlssParams)) {
		// Off rather than failing on every picture, and given another go a moment
		// later (RecoverDlssNR): one evaluation the GPU did not answer in time used to
		// leave the rest of the film without it.
		m_bDlssNRActive = false;
		if (m_nDlssNRRecoveries < kDlssNRRecoveries) {
			m_nDlssNRRecoveries++;
			m_tickDlssNRRecover = GetPreciseTick() + 2 * GetPreciseTicksPerSecondI();
		}
		UpdateStatsStatic();
		return E_FAIL;
	}
	// The network's own GPU time, on its queue: the picture before's, which the queue is
	// done with by now. Nothing here waits for it.
	const CDlssNR::Timing& timing = m_DlssNR.LastTiming();
	if (timing.gpuMs >= 0 && timing.gpuSerial != m_uDlssNRTimed) {
		m_uDlssNRTimed = timing.gpuSerial;
		m_DlssNRTimes.Add(timing.gpuMs);
	}
	m_traceNRTiming = timing;
	m_tracePasses |= CPacingTrace::DlssNR | (m_DlssNR.HasMotionVectors() ? CPacingTrace::NRVectors : 0)
		| ((bStabilize && m_MotionStage.HasFlow()) ? CPacingTrace::NRFlow : 0);

	if (bRawStilled) {
		// The stabilizer's too, which warps the history of the picture before: drawn again.
		m_MotionStage.Vectors(m_pDeviceContext, kMotionNRRaw, raw, &pConfidence);
	}
	if (bStabilize) {
		m_DlssStageTimes.Begin(m_pDeviceContext, CGpuStageTimes::NRStabilize);
		m_DlssStabilizer.Stabilize(m_pDeviceContext, m_TexDlssIn.pShaderResource, m_TexDlssOut.pShaderResource,
			(float)m_iDlssNRStabilizer / DLSSNR_STAB_MAX, bNewPicture, pMotion, pConfidence, m_MotionStage.HaveMotion());
		m_DlssStageTimes.End(m_pDeviceContext, CGpuStageTimes::NRStabilize);
		*ppResult = m_DlssStabilizer.GetResult();
	} else {
		*ppResult = &m_TexDlssOut;
	}

	// What the network and the stabilizer changed, carried back onto the picture at
	// its own size: it keeps its own detail and grain (tools/dlssnr_probe --tnrscale).
	if (bReduce) {
		m_DlssStageTimes.Begin(m_pDeviceContext, CGpuStageTimes::NRCompose);
		if (bStabilize) {
			m_DlssCompose.ComposeEffect(m_pDeviceContext, pPicture->pShaderResource, m_DlssStabilizer.GetEffect());
		} else {
			m_DlssCompose.Compose(m_pDeviceContext, pPicture->pShaderResource, m_TexDlssIn.pShaderResource, m_TexDlssOut.pShaderResource);
		}
		m_DlssStageTimes.End(m_pDeviceContext, CGpuStageTimes::NRCompose);
		*ppResult = m_DlssCompose.GetResult();
	}
	return S_OK;
}

// Everything DLSS 5 NR holds that is the size of the picture: the feature and its
// guides first, which are open on the other device, then what they were made of.
// bFeature false leaves the feature for a stabilizer that alone is being replaced.
void CDX11VideoProcessor::ReleaseDlssNRTextures(const bool bFeature)
{
	m_DlssNR.SetGuides(CDlssNR::Guides{}); // before the shared motion vectors go away
	m_pDlssNRVectorsGiven = nullptr;
	m_DlssStabilizer.Release();
	m_MotionStage.ReleaseSlot(kMotionNRRaw);
	m_MotionStage.ReleaseSlot(kMotionNRVectors);
	if (bFeature) {
		ReleaseVPScale();   // it enlarges what the network leaves
		m_DlssNR.ReleaseFeature();
		m_DlssCompose.Release();
		m_pDlssInTarget.Release();
		m_TexDlssPicture.Release();
		m_TexDlssIn.Release();
		m_TexDlssOut.Release();
		m_DlssNRPictureSize = {};
	}
}

std::wstring CDX11VideoProcessor::GetDlssSRStatus()
{
	if (!m_bDlssSR && !m_bDlaaAfterScaling) {
		return {};
	}
	if (!DlssSRSupportedHere()) {
		return L"not available on this adapter";
	}
	return m_DlssSR.GetStatusLine();
}

bool CDX11VideoProcessor::DlssSRSupportedHere() const
{
#ifndef _WIN64
	return false; // the NGX runtime is x64 only
#else
	// NGX writes the upscaled picture through a typed UAV, as for DLSS 5 NR.
	return m_pDevice
		&& m_VendorId == PCIV_NVIDIA
		&& m_FeatureLevel >= D3D_FEATURE_LEVEL_11_0
		&& m_bDlssNRUavOk;
#endif
}

// Load or drop the DLSS Super Resolution session to match the settings: DLSS Super
// Resolution, or the DLAA Picture cleaner, which uses the same session and gives way to
// it. Toggling only drops the feature; the session goes with the device or another DLL.
void CDX11VideoProcessor::UpdateDlssSR()
{
	if (!(m_bDlssSR || m_bDlaaAfterScaling) || !DlssSRSupportedHere()) {
		m_DlssSR.ReleaseFeature();
		m_MotionStage.ReleaseSlot(kMotionSR);
		m_strDlssSRMotion.clear();
		m_bDlssSRActive = false;
		m_bDlaaAfterActive = false;
		return;
	}
	if (!m_DlssSR.IsInitialised()) {
		m_DlssSR.Init(m_pDevice, m_strDlssSRDllPath.c_str());
	}
	const bool bReady = m_DlssSR.IsInitialised();
	m_bDlssSRActive = m_bDlssSR && bReady;
	m_bDlaaAfterActive = !m_bDlssSR && m_bDlaaAfterScaling && bReady;
}

// The DLAA Picture cleaner after the resizing is one of the steps after it, counted whenever
// it is asked for where it can run, so that the post-scale textures do not change with
// whether a picture got through: a step that does not run copies the picture through.
bool CDX11VideoProcessor::DlaaAfterStepCounted() const
{
	return m_bDlaaAfterScaling && m_iDlaaPlace != DLAA_PLACE_Before && !m_bDlssSR && DlssSRSupportedHere();
}

// And before it, on the film at its own size: counted the same way, since it decides who
// resizes (VPResizesFirst), which must not change with whether a picture got through.
bool CDX11VideoProcessor::DlaaBeforeCounted() const
{
	return m_bDlaaAfterScaling && m_iDlaaPlace == DLAA_PLACE_Before && !m_bDlssSR && DlssSRSupportedHere();
}

// The flow's coarseness, picture pixels a flow pixel, for a stage picture height pixels high.
// Set (Settings_t::iDlssNRFlowDivider), the film's picture divided by it, for everyone. Auto:
// the finest the consumers that run ask for, each about as fine as it was measured with on a
// picture of its own. DLSS SR took about 540 lines of its input, which is this picture, and so
// does the DLAA Picture cleaner before the resizing (bSR); after it, about 540 of the screen's
// (bDlaa); DLSS 5 NR about 540 of its working picture; EchoFG about 540 of this one. Finer
// measured no better for DLSS SR (--tsrq, --tsrclip), and for EchoFG at most 0.1 dB on a
// film, for up to six times the cost (--tfgmotion --fgvariants).
float CDX11VideoProcessor::MotionFlowFactor(const UINT height, const bool bNR, const bool bSR, const bool bDlaa, const CRect& dstRect) const
{
	const auto Lines = [](const double h) { return h / (h >= 1440 ? 4 : (h >= 720 ? 2 : 1)); };
	double lines = 0;
	if (const float divider = MotionDivider(); divider > 0) {
		lines = height / divider;
	} else {
		if (bSR) {
			lines = std::max(lines, Lines(height));
		}
		if (bDlaa && dstRect.Height() > 0) {
			lines = std::max(lines, Lines(dstRect.Height()));
		}
		if (bNR && m_TexDlssOut.pTexture) {
			lines = std::max(lines, Lines(m_TexDlssOut.desc.Height));
		}
	}
	if (lines <= 0) {
		lines = Lines(height);
	}
	double f = std::clamp((double)height / lines, 1.0, 4.0);
	if (std::abs(f - std::round(f)) < 1e-4) {
		f = std::round(f);   // a whole factor: PASS 0's plain box, as each measured with
	}
	return (float)f;
}

void CDX11VideoProcessor::ReleaseMotion()
{
	// The network holds the stage's vectors as its guide: they are taken from it first.
	if (m_pDlssNRVectorsGiven || m_DlssNR.HasMotionVectors()) {
		m_DlssNR.SetGuides(CDlssNR::Guides{});
		m_pDlssNRVectorsGiven = nullptr;
	}
	m_MotionStage.Release();
	m_TexMotionPicture.Release();
	m_bMotionMeasured = false;
	m_strMotion.clear();
}

// The motion of the picture at hand, rect of pInput, once for everyone after that wants it:
// DLSS 5 NR's network and its stabilizer, DLSS SR, the DLAA Picture cleaner, the pictures EchoFG
// makes, and the cadence slips' scene cut while one of them runs. rotation and the flip are
// what still turns the picture on its way to the screen, for those on the screen's side of
// the resizing. Each takes the vectors in the shape its own list says: DLSS SR as it enlarges,
// DLSS 5 NR's network and the DLAA (Settings_t::iMotionSR, iMotionNR, iMotionDlaa), EchoFG
// (iMotionMade); the stabilizer raw always, as it was made for.
void CDX11VideoProcessor::MeasureMotion(Tex2D_t* pInput, const CRect& rect, const int rotation, const CRect& dstRect)
{
	const bool bNew = m_bMotionNewPicture;
	m_bMotionNewPicture = false;
	m_bMotionMeasured = false;
	m_bMotionForMade = false;
	m_bMotionCutTraced = false;

	// DLSS 5 NR's network is given its vectors whatever its stabilizer does.
	const bool bNR = m_bDlssNRActive;
	const bool bSR = m_bDlssSRActive && DlssSRWillRun(rect, dstRect, rotation);
	const bool bDlaaAfter = m_bDlaaAfterActive && DlaaAfterStepCounted();
	const bool bDlaaBefore = m_bDlaaAfterActive && DlaaBeforeCounted();
	const bool bDlaa = bDlaaAfter || bDlaaBefore;
	// The frame generation: EchoFG's vectors. NVIDIA VFG measures its own and takes none, EchoStorm's
	// are measured by the frame maker on its pair, and the cut nothing is made across is tested
	// without any (CadenceTakePicture): Optical Flow was measured for that test alone, 2.3 ms a
	// picture on the whole of one at 1080p, and named in the statistics beside EchoStorm. RIFE's
	// network finds its own motion, but EchoFG makes what it has no time for, half the pictures on
	// the RTX 4060 and all of them once it is left, and the page offers EchoFG's motion list with
	// it: without the stage EchoFG took Optical Flow on the pair, and the cut test went without the
	// global motion, 24 to 26 cuts in 40 s of the film where EchoFG alone found 12.
	const auto EchoFGMotion = [](const CFrameMaker::Generator g) {
		return g != CFrameMaker::Generator::Vfg;
	};
	const bool bEchoFG = m_bMadeGeneratorSet ? EchoFGMotion(m_FrameMaker.Wanted()) || m_FrameMaker.VfgFailed()
		: EchoFGMotion(FgGenerator());
	const bool bFG = FgEvery() > 0 && m_VendorId == PCIV_NVIDIA && bEchoFG && !MadeOnEchoStorm();
	if (!bNR && !bSR && !bDlaa && !bFG) {
		if (m_MotionStage.IsCreated()) {
			ReleaseMotion();
			UpdateStatsStatic();
		}
		return;
	}

	// What each consumer takes, its own list's: DLSS SR as it enlarges, DLSS 5 NR's network and
	// the DLAA -- the Picture cleaner, and DLSS SR where it enlarges nothing -- the camera model's
	// vectors or the raw ones, the DLAA's Auto the camera model's proved; the stabilizer raw;
	// EchoFG raw, or Camera + raw. EchoStorm is measured by the frame maker on its pair, not here.
	const bool bSRDlaa = bSR && DlssSRAsDlaa(rect, dstRect, rotation);
	const bool bNRCamera = bNR && m_iMotionNR != MOTION_VEC_Raw;
	const bool bSRCamera = bSR && !bSRDlaa && m_iMotionSR != MOTION_VEC_Raw;
	const bool bDlaaStep = bDlaa || bSRDlaa;
	const bool bDlaaCamera = bDlaaStep && m_iMotionDlaa == MOTION_VEC_Camera;
	const bool bDlaaStrict = bDlaaStep && m_iMotionDlaa == MOTION_VEC_Auto;
	// The hiccups' interpolated frame likewise: nothing where VFG makes it, and EchoFG in its place
	// for a hiccup VFG has no time for measures the pair itself, as it was timed (CadenceMake).
	const bool bMadeStage = bFG || (CadenceSlips() == CADENCE_SLIPS_OnCutOrMade && CadenceActive() && bEchoFG && !MadeOnEchoStorm());
	// Camera + raw: the camera model's cleaned vectors, the raw ones and the raw ones backward
	// (CadenceMake), on the strict ones as well where they are all there is: the same pictures
	// once the raw vectors are given back (--tfgmotion --fgcombine).
	const bool bMadeMerged = bMadeStage && m_iMotionMade == MOTION_MADE_Merged;
	const bool bCamera = bNRCamera || bSRCamera || bDlaaCamera;

	const UINT w = (UINT)rect.Width(), h = (UINT)rect.Height();
	// One measurement, the camera model's: its kept vectors proved for everyone where the DLAA's
	// strict ones are all the cleaned ones asked for, proved a second time for the DLAA alone
	// where another step takes them unproved (CMotionStage::Work::strictProof). DLSS SR's flow
	// frame, its box reaching a pixel past its own, when DLSS SR or the DLAA runs; the
	// stabilizer's, unblurred, when DLSS 5 NR alone does.
	CMotionStage::FlowSettings flow = bDlaaStrict && !bCamera ? CDlssStabilizer::ForDlaaCleaner() : CDlssStabilizer::ForDlssCamera();
	flow.flowBlur = (bSR || bDlaa) ? 1 : 0;
	flow.flowFactor = MotionFlowFactor(h, bNR, bSR || bDlaaBefore, bDlaaAfter, dstRect);
	if (!m_MotionStage.Matches(w, h, flow)) {
		ReleaseMotion();
		m_MotionStage.Create(m_pDevice, m_pDeviceContext, w, h, m_pVSimpleInputLayout, m_pVS_Simple,
			m_pSamplerPoint, m_pSamplerLinear, flow);
		UpdateStatsStatic();
	}
	m_motionRotation = rotation;
	m_bMotionFlip = m_bFlip;
	// For the statistics' Motion step, who takes them how.
	{
		std::wstring camera, strict, raw;
		const auto add = [](std::wstring& to, const wchar_t* what) {
			to += to.empty() ? L"" : L", ";
			to += what;
		};
		if (bNR) {
			add(bNRCamera ? camera : raw, L"DLSS 5 NR");
		}
		if (bNR && m_iDlssNRStabilizer > 0) {
			add(raw, L"the stabilizer");
		}
		const auto addDlaa = [&](const wchar_t* who) {
			add(bDlaaStrict ? strict : bDlaaCamera ? camera : raw, who);
		};
		if (bSRDlaa) {
			addDlaa(L"DLSS SR's DLAA");
		} else if (bSR) {
			add(bSRCamera ? camera : raw, L"DLSS SR");
		}
		if (bDlaa) {
			addDlaa(L"the DLAA cleaner");
		}
		if (bMadeStage && !bMadeMerged) {
			add(raw, m_FrameMaker.OwnName());
		}
		std::wstring text = m_MotionStage.GetStatusLine();
		bool bFirst = true;
		const auto say = [&](const std::wstring& who, const wchar_t* how) {
			if (!who.empty()) {
				text += (bFirst ? L": " : L"; ") + std::wstring(how) + L" for " + who;
				bFirst = false;
			}
		};
		say(camera, L"camera");
		say(strict, L"camera, strict,");
		say(raw, L"raw");
		say(bMadeMerged ? m_FrameMaker.OwnName() : L"", L"camera and raw");
		if (text != m_strMotion) {
			m_strMotion = text;
			UpdateStatsStatic();
		}
	}
	if (!bNew || !m_MotionStage.IsCreated()) {
		return;   // a redraw: every consumer keeps the vectors of its picture
	}

	// The picture as a whole texture: the flow frame reads it so.
	ID3D11ShaderResourceView* pView = pInput->pShaderResource;
	if (rect.left || rect.top || pInput->desc.Width != w || pInput->desc.Height != h) {
		if (FAILED(m_TexMotionPicture.CheckCreate(m_pDevice, DXGI_FORMAT_R16G16B16A16_FLOAT, w, h, Tex2D_DefaultShaderRTarget))
				|| FAILED(TextureCopyRect(*pInput, m_TexMotionPicture.pTexture, rect, CRect(0, 0, w, h), m_pPS_Simple, nullptr, 0, false))) {
			return;
		}
		pView = m_TexMotionPicture.pShaderResource;
	}

	CMotionStage::Work work;
	work.bClean = bCamera || bDlaaStrict || bMadeMerged;   // the global motion and the blocks, for whoever takes them
	work.strictProof = bDlaaStrict && bCamera ? CDlssStabilizer::ForDlaaCleaner().vectorProof : 0.0f;
	work.bCut = bSR || bDlaa || FgEvery() > 0 || CadenceActive();
	m_DlssStageTimes.Begin(m_pDeviceContext, CGpuStageTimes::Motion);
	m_MotionStage.Measure(m_pDeviceContext, pView, work, ++m_cutCounter);
	m_DlssStageTimes.End(m_pDeviceContext, CGpuStageTimes::Motion);
	m_motionId = m_cutCounter;
	m_bMotionMeasured = true;
	m_bMotionForMade = bMadeStage;
	if (m_PacingTrace.Enabled() && m_MotionStage.CutMeasured()) {
		m_SRCutReadback.Copy(m_pDevice, m_pDeviceContext, m_MotionStage.GetCutState(), m_rtStart);
		m_bMotionCutTraced = true;
	}
}

bool CDX11VideoProcessor::DlssSRAsDlaa(const CRect& rSrc, const CRect& dstRect, const int rotation) const
{
	const bool bTurned = (rotation == 90 || rotation == 270);
	const UINT outW = bTurned ? dstRect.Height() : dstRect.Width();
	const UINT outH = bTurned ? dstRect.Width() : dstRect.Height();
	return m_bDlssSRDlaa && outW <= (UINT)rSrc.Width() && outH <= (UINT)rSrc.Height();
}

bool CDX11VideoProcessor::DlssSRWillRun(const CRect& rSrc, const CRect& dstRect, const int rotation) const
{
	const bool bTurned = (rotation == 90 || rotation == 270);
	const UINT inW = rSrc.Width(), inH = rSrc.Height();
	const UINT outW = bTurned ? dstRect.Height() : dstRect.Width();
	const UINT outH = bTurned ? dstRect.Width() : dstRect.Height();
	// DLAA: the picture is already the size it will be shown at, and DLSS runs on it
	// anyway -- same network, same cost, nothing enlarged. CDlssSR::QualityModeFor
	// already asks NGX for NGX_PERFQUALITY_DLAA at a ratio of one; what was missing
	// was letting the pass get that far.
	const bool bDlaa = m_bDlssSRDlaa && outW == inW && outH == inH;
	// And DLAA after the downscalers: a picture that shrinks -- a 4K film on a 1440p screen --
	// is first brought to the screen's size by the Downscaling method, which resizes it as it
	// did, and DLSS runs on that at a ratio of one. DLSS only cleans here; it resizes nothing.
	// A picture that grows one way and shrinks the other is left as it was.
	const bool bDlaaDown = m_bDlssSRDlaa && !bDlaa && outW <= inW && outH <= inH;
	return inW && inH && (bDlaa || bDlaaDown || (outW > inW && outH > inH));
}

HRESULT CDX11VideoProcessor::DlssSRPass(Tex2D_t* pInputTexture, const CRect& rSrc, const CRect& dstRect, const int rotation, Tex2D_t** ppResult)
{
	if (!pInputTexture || !ppResult) {
		return E_POINTER;
	}

	// Sizes before rotation: ResizeShaderPass turns the picture afterwards.
	const bool bTurned = (rotation == 90 || rotation == 270);
	const UINT inW = rSrc.Width(), inH = rSrc.Height();
	UINT outW = bTurned ? dstRect.Height() : dstRect.Width();
	UINT outH = bTurned ? dstRect.Width() : dstRect.Height();
	if (!DlssSRWillRun(rSrc, dstRect, rotation)) {
		return S_FALSE;   // DLSS enlarges, or holds the size; the downscalers do the rest
	}
	const bool bDlaa = m_bDlssSRDlaa && outW == inW && outH == inH;
	const bool bDlaaDown = m_bDlssSRDlaa && !bDlaa && outW <= inW && outH <= inH;
	m_motionPlaceSR = CMotionStage::Place{};   // the stage's own picture, at the size DLSS takes it
	// The size DLSS takes: the source's, or the screen's once the downscalers have run.
	const UINT featW = bDlaaDown ? outW : inW;
	const UINT featH = bDlaaDown ? outH : inH;

	if (!bDlaa && !bDlaaDown) {
		// Past four times the source the output stops there, and the resize shaders
		// cover what is left (measured: 4.5x still runs, but nothing films need).
		const double reach = std::min({ 4.0 * inW / outW, 4.0 * inH / outH, 7680.0 / outW, 4320.0 / outH, 1.0 });
		outW = std::max<UINT>(inW + 1, (UINT)std::lround(outW * reach));
		outH = std::max<UINT>(inH + 1, (UINT)std::lround(outH * reach));
	}

	const unsigned preset = (unsigned)m_iDlssSRPreset;
	if (!m_DlssSR.MatchesFeature(featW, featH, outW, outH, preset)) {
		if (m_DlssSR.IsRefused(featW, featH, outW, outH, preset)) {
			return S_FALSE;   // failed before for these sizes: the resize shaders do the job
		}
		if (!m_DlssSR.CreateFeature(featW, featH, outW, outH, preset)) {
			UpdateStatsStatic();
			return S_FALSE;
		}
		m_bDlssSRNewPicture = true;   // a new feature starts its history on this picture
		UpdateScalingStrings();
		UpdateStatsStatic();
	}

	Tex2D_t* pInput = m_DlssSR.GetInput();
	HRESULT hr = S_OK;
	if (bDlaaDown) {
		// Into DLSS's input at the screen's size, turned and flipped by nothing: the
		// ResizeShaderPass after DLSS does both, at a ratio of one.
		const bool bFlip = m_bFlip;
		m_bFlip = false;
		m_DlssStageTimes.Begin(m_pDeviceContext, CGpuStageTimes::SRDownscale);
		hr = ResizeShaderPass(*pInputTexture, pInput->pTexture, rSrc, CRect(0, 0, featW, featH), 0);
		m_DlssStageTimes.End(m_pDeviceContext, CGpuStageTimes::SRDownscale);
		m_bFlip = bFlip;
	} else {
		hr = TextureCopyRect(*pInputTexture, pInput->pTexture, rSrc, CRect(0, 0, inW, inH), m_pPS_Simple, nullptr, 0, false);
	}
	if (FAILED(hr)) {
		return hr;
	}
	return DlssSRRun(featW, featH, bDlaa || bDlaaDown, ppResult);
}

// The DLAA Picture cleaner: rect of pInputTexture run through DLSS at a ratio of one -- after
// the resizing, whoever resized, the picture at the size it is shown at in a post-scale
// texture; before it, the film at its own size. DLSS Super Resolution is off for this to run
// (DlaaAfterStepCounted, DlaaBeforeCounted), so the two share its session, its feature and its
// motion; the preset is the cleaner's own.
HRESULT CDX11VideoProcessor::DlaaCleanerPass(Tex2D_t* pInputTexture, const CRect& rect, Tex2D_t** ppResult)
{
	if (!pInputTexture || !ppResult) {
		return E_POINTER;
	}
	const UINT w = rect.Width(), h = rect.Height();
	if (!w || !h) {
		return S_FALSE;
	}

	const unsigned preset = (unsigned)m_iDlaaPreset;
	if (!m_DlssSR.MatchesFeature(w, h, w, h, preset)) {
		if (m_DlssSR.IsRefused(w, h, w, h, preset)) {
			return S_FALSE;   // failed before for this size: the picture goes on as it is
		}
		if (!m_DlssSR.CreateFeature(w, h, w, h, preset)) {
			UpdateStatsStatic();
			return S_FALSE;
		}
		m_bDlssSRNewPicture = true;   // a new feature starts its history on this picture
		UpdateStatsStatic();
	}

	Tex2D_t* pInput = m_DlssSR.GetInput();
	const HRESULT hr = TextureCopyRect(*pInputTexture, pInput->pTexture, rect, CRect(0, 0, w, h), m_pPS_Simple, nullptr, 0, false);
	if (FAILED(hr)) {
		return hr;
	}
	return DlssSRRun(w, h, true, ppResult);
}

// What DLSS Super Resolution and the Picture cleaner share, once the picture is in
// the feature's input at w x h: its motion, and the network. bDlaa: nothing is enlarged,
// the Picture cleaner or DLSS Super Resolution at a ratio of one, which take the DLAA's vectors.
HRESULT CDX11VideoProcessor::DlssSRRun(const UINT featW, const UINT featH, const bool bDlaa, Tex2D_t** ppResult)
{
	// Motion only for a new picture: a redraw shows the same one, which has not
	// moved. The shared stage's (MeasureMotion), about 540 lines, each block drawn to
	// the picture's global motion where it lies within the noise of it
	// (CDlssStabilizer::ForDlssCamera, that global motion found as a camera moves, its kept
	// vectors proved as well for the DLAA, ForDlaaCleaner): a still background gets the motion
	// of the whole picture, none or the film's own weave, and a pan the pan; sent out of the
	// picture on a cut, so that DLSS drops the history of the shot before. Raw vectors, which
	// may be asked for (Settings_t::iMotionSR, iMotionDlaa) and leave the picture on a cut as
	// well, made
	// still backgrounds shimmer and left the grain along the frame's edges (--tsrstill). Finer
	// flow -- the source size, a vector per pixel, the slowest search -- measured no
	// better, on still pictures (--tsrq) as on films (--tsrclip), for 3 ms more. It used
	// to be measured on DLSS's own input, after DLSS 5 NR when that ran: the vectors
	// measured before the network were found as good (0.43 px either way).
	// For the statistics, only when it has none: the Motion step says what it is given.
	std::wstring motion = L"no vectors";
	ID3D11Texture2D* pMotion = nullptr;
	const bool bNewPicture = m_bDlssSRNewPicture;
	m_bDlssSRNewPicture = false;
	if (bNewPicture) {
		if (m_MotionStage.IsCreated()) {
			// Enlarging, DLSS SR's own list; at a ratio of one, the DLAA's, whose Auto is the
			// camera model's vectors proved (MeasureMotion).
			const int vectors = bDlaa ? m_iMotionDlaa : m_iMotionSR;
			CMotionStage::Output o;
			o.kind = vectors == MOTION_VEC_Raw ? CMotionStage::Kind::Raw
				: bDlaa && vectors == MOTION_VEC_Auto ? CMotionStage::Kind::Strict : CMotionStage::Kind::Cleaned;
			o.width = featW;
			o.height = featH;
			o.bCut = true;
			o.place = m_motionPlaceSR;
			pMotion = m_MotionStage.Vectors(m_pDeviceContext, kMotionSR, o);
			motion = pMotion ? std::wstring() : L"no vectors: " + m_MotionStage.GetStatusLine();
		}
		if (motion != m_strDlssSRMotion) {
			m_strDlssSRMotion = motion;
			UpdateStatsStatic();
		}
	}

	// NGX binds the textures on its own pipeline state; nothing of the renderer's
	// may still hold them.
	ID3D11ShaderResourceView* nullSRVs[4] = {};
	m_pDeviceContext->PSSetShaderResources(0, std::size(nullSRVs), nullSRVs);
	m_pDeviceContext->OMSetRenderTargets(0, nullptr, nullptr);

	const float frameMs = (m_rtAvgTimePerFrame > 0) ? (float)(m_rtAvgTimePerFrame / 10000.0) : 41.7f;
	m_DlssStageTimes.Begin(m_pDeviceContext, CGpuStageTimes::SR);
	const bool bEvaluated = m_DlssSR.Evaluate(pMotion, frameMs);
	m_DlssStageTimes.End(m_pDeviceContext, CGpuStageTimes::SR);
	if (!bEvaluated) {
		// Latch off rather than failing on every picture. The Picture cleaner keeps its
		// step, which then copies the picture through as it is.
		m_bDlssSRActive = false;
		m_bDlaaAfterActive = false;
		UpdateScalingStrings();
		UpdateStatsStatic();
		return E_FAIL;
	}

	m_tracePasses |= CPacingTrace::DlssSR;
	*ppResult = m_DlssSR.GetOutput();
	return S_OK;
}

void CDX11VideoProcessor::ReleaseVPScale()
{
	m_VPScalePlanes.clear();
	m_D3D11VPScale.ReleaseVideoProcessor();
	m_TexVPScaleOut.Release();
	m_pPSRgbToLuma.Release();
	m_pPSRgbToChroma.Release();
	m_pCSRgbToPacked.Release();
	m_VPScaleKey = {};
	m_VPScaleInputFmt = DXGI_FORMAT_UNKNOWN;
	m_bVPScaleSuperRes = false;
	m_bVPScaleFailed = false;
	m_bVPScaled = false;
}

// The video processor's second turn, made for the picture DLSS 5 NR leaves.
//
// "Use the video processor for resizing" says the processor resizes, and with DLSS 5 NR
// on it did not: the network needs the picture at the source's size, the processor
// comes before it, and the shaders enlarged afterwards whatever the box said. So the
// processor is given a second turn. The network's R'G'B' is written back as the
// Y'CbCr a processor takes (GetShaderRgbToVideo) and enlarged by it, in the space the
// first turn left it in -- PQ BT.2020 or SDR -- so that nothing is converted but the
// matrix, there and back.
//
// As P010 when Super Resolution is asked for, since the driver only acts on 4:2:0;
// as Y410 otherwise, and whenever the chroma was asked to be kept from the processor.
// Measured on film frames (vp444_probe --after): the second trip costs 0.6 to 2.1 dB
// in P010, which is 4:2:0 met twice, and under half a decibel in Y410.
//
// The DLAA Picture cleaner before the resizing has the same second turn, on the picture the
// first turn left at the source's size, when DLSS 5 NR does not run before the resizing too.
void CDX11VideoProcessor::UpdateVPScale()
{
	UINT w = 0, h = 0;
	if (m_bDlssNRActive && !m_bDlssNRAfterUpscale) {
		if (m_TexDlssOut.pTexture && m_DlssNR.IsFeatureReady()) {
			w = (UINT)m_DlssNRPictureSize.cx;
			h = (UINT)m_DlssNRPictureSize.cy;
		}
	} else if (DlaaBeforeCounted() && m_TexConvertOutput.pTexture) {
		w = m_TexConvertOutput.desc.Width;
		h = m_TexConvertOutput.desc.Height;
	}
	const UINT outW = m_videoRect.Width(), outH = m_videoRect.Height();
	// A picture already the size it is shown at is left alone: there is nothing to
	// resize, and a second turn would only take it through Y'CbCr and back.
	if (!VPResizesAfterNR() || !m_D3D11VP.IsReady() || !m_D3D11VPScale.IsVideoDeviceOk()
			|| !w || !h || !outW || !outH || (w == outW && h == outH)) {
		ReleaseVPScale();
		return;
	}

	VPScaleKey key;
	key.w = w;
	key.h = h;
	// Asked with what this turn takes -- ten bits, P010 or Y410 -- not with the source's
	// depth (VPSuperResAllowed).
	key.superRes = VPSuperResAllowed(10) ? m_iVPSuperRes : SUPERRES_Disable;
	key.bPq = m_D3D11VP.IsPqSupported() != FALSE;
	key.bKeepChroma = m_bVPReplaceChroma;
	key.outFmt = m_D3D11OutputFmt;
	if (key == m_VPScaleKey) {
		if (!m_bVPScaleFailed
				&& FAILED(m_TexVPScaleOut.CheckCreate(m_pDevice, m_TexVPScaleOut.desc.Format, outW, outH, Tex2D_DefaultShaderRTarget))) {
			DLog(L"CDX11VideoProcessor::UpdateVPScale() : no {}x{} texture to enlarge into", outW, outH);
			m_bVPScaleFailed = true;
		}
		return;   // made for this already, or refused for it: not tried again on every resize
	}

	ReleaseVPScale();
	m_VPScaleKey = key;
	m_bVPScaleFailed = true;   // until everything below has been made

	// What the first turn leaves, said as the Y'CbCr it is written back in.
	DXVA2_ExtendedFormat exFmt = {};
	exFmt.SampleFormat           = DXVA2_SampleProgressiveFrame;
	exFmt.VideoChromaSubsampling = DXVA2_VideoChromaSubsampling_MPEG2;
	exFmt.NominalRange           = DXVA2_NominalRange_16_235;
	exFmt.VideoLighting          = DXVA2_VideoLighting_dim;
	if (key.bPq) {
		exFmt.VideoTransferMatrix   = (DXVA2_VideoTransferMatrix)MFVideoTransferMatrix_BT2020_10;
		exFmt.VideoPrimaries        = (DXVA2_VideoPrimaries)MFVideoPrimaries_BT2020;
		exFmt.VideoTransferFunction = (DXVA2_VideoTransferFunction)MFVideoTransFunc_2084;
	} else {
		exFmt.VideoTransferMatrix   = DXVA2_VideoTransferMatrix_BT709;
		exFmt.VideoPrimaries        = DXVA2_VideoPrimaries_BT709;
		exFmt.VideoTransferFunction = DXVA2_VideoTransFunc_709;
	}
	// Where this driver reads the studio range: from the full scale for an SDR picture
	// whatever its depth, from 64..940 for a PQ one (vp444_probe --after: 0.65 of a
	// level either way, 1.1 with the other).
	const double scale10 = key.bPq ? 4.0 : 1023.0 / 255.0;

	// P010 first when Super Resolution is wanted; if the driver will not have it on
	// this picture after all, Y410, which keeps the chroma whole.
	const bool bWantSuperRes = key.superRes != SUPERRES_Disable && !key.bKeepChroma;
	for (const DXGI_FORMAT fmt : { DXGI_FORMAT_P010, DXGI_FORMAT_Y410 }) {
		const bool bPlanar = (fmt == DXGI_FORMAT_P010);
		if (bPlanar && !bWantSuperRes) {
			continue;
		}
		// A 4:2:0 texture has even sides; a picture a pixel short of it is written with
		// its last column or row repeated, and only the picture is taken from it.
		const UINT texW = bPlanar ? (w + 1) & ~1u : w;
		const UINT texH = bPlanar ? (h + 1) & ~1u : h;
		// Ten bits out whatever the first turn gave, since the picture comes in ten:
		// the processor chooses, and outFmt says what it chose.
		DXGI_FORMAT outFmt = m_D3D11OutputFmt;
		HRESULT hr = m_D3D11VPScale.InitVideoProcessor(fmt, texW, texH, exFmt, DEINT_Disable, key.bPq, outFmt);
		if (SUCCEEDED(hr) && key.bPq && !m_D3D11VPScale.IsPqSupported()) {
			hr = E_FAIL;   // it would not give back the PQ the first turn gave
		}
		if (SUCCEEDED(hr)) {
			hr = m_D3D11VPScale.InitInputTextures(m_pDevice, true);
		}
		if (FAILED(hr)) {
			DLog(L"CDX11VideoProcessor::UpdateVPScale() : no second turn in {} ({})", DXGIFormatToString(fmt), HR2Str(hr));
			continue;
		}
		m_D3D11VPScale.SetRTXVideoHDR(false);   // the first turn's, if anyone's
		m_bVPScaleSuperRes = bPlanar && (m_D3D11VPScale.SetSuperRes(key.superRes) == S_OK);
		if (bPlanar && !m_bVPScaleSuperRes) {
			continue;   // 4:2:0 for nothing
		}

		CComPtr<ID3DBlob> pLuma, pChroma, pPacked;
		if (bPlanar) {
			hr = GetShaderRgbToVideo(RGBTOVIDEO_Luma, key.bPq, w, h, scale10, &pLuma);
			if (SUCCEEDED(hr)) {
				// Where this driver shows a chroma sample, which is not where it is told to.
				VPChroma::Place place = VPChroma::Sited(exFmt);
				if (VPChromaLeftAlone() || !m_VPChromaPlace.Find(m_pDevice, m_pDeviceContext, m_VendorId, fmt, exFmt, DEINT_Disable, key.bPq, place)) {
					place = VPChroma::Sited(exFmt);
				}
				hr = GetShaderRgbToVideo(RGBTOVIDEO_Chroma, key.bPq, w, h, scale10, &pChroma, place.x, place.y);
			}
			if (SUCCEEDED(hr)) {
				hr = m_pDevice->CreatePixelShader(pLuma->GetBufferPointer(), pLuma->GetBufferSize(), nullptr, &m_pPSRgbToLuma);
			}
			if (SUCCEEDED(hr)) {
				hr = m_pDevice->CreatePixelShader(pChroma->GetBufferPointer(), pChroma->GetBufferSize(), nullptr, &m_pPSRgbToChroma);
			}
		} else {
			hr = GetShaderRgbToVideo(RGBTOVIDEO_Packed, key.bPq, w, h, scale10, &pPacked);
			if (SUCCEEDED(hr)) {
				hr = m_pDevice->CreateComputeShader(pPacked->GetBufferPointer(), pPacked->GetBufferSize(), nullptr, &m_pCSRgbToPacked);
			}
		}
		if (SUCCEEDED(hr)) {
			hr = m_TexVPScaleOut.CheckCreate(m_pDevice, outFmt, outW, outH, Tex2D_DefaultShaderRTarget);
		}
		if (FAILED(hr)) {
			DLog(L"CDX11VideoProcessor::UpdateVPScale() : {} could not be set up ({})", DXGIFormatToString(fmt), HR2Str(hr));
			continue;
		}
		m_VPScaleInputFmt = fmt;
		m_bVPScaleFailed = false;
		DLog(L"CDX11VideoProcessor::UpdateVPScale() : {}x{} in {} to {}x{}{}", w, h, DXGIFormatToString(fmt), outW, outH,
			m_bVPScaleSuperRes ? L", Super Resolution" : L"");
		return;
	}

	// The shaders enlarge, as they did, and the statistics say so.
	m_D3D11VPScale.ReleaseVideoProcessor();
	m_pPSRgbToLuma.Release();
	m_pPSRgbToChroma.Release();
	m_pCSRgbToPacked.Release();
	m_bVPScaleSuperRes = false;
}

// The second turn itself: DLSS 5 NR's picture in, the picture at the size it is shown
// at out. Anything that goes wrong leaves the caller's texture as it was, for the
// shaders to enlarge.
HRESULT CDX11VideoProcessor::VPScalePass(Tex2D_t* pInputTexture, const CRect& rSrc, Tex2D_t** ppResult)
{
	if (!pInputTexture || !ppResult || m_bVPScaleFailed || !m_D3D11VPScale.IsReady() || !m_TexVPScaleOut.pTexture
			|| (UINT)rSrc.Width() != m_VPScaleKey.w || (UINT)rSrc.Height() != m_VPScaleKey.h || rSrc.left || rSrc.top) {
		return E_FAIL;
	}
	const UINT w = m_VPScaleKey.w, h = m_VPScaleKey.h;
	ID3D11Texture2D* pInput = m_D3D11VPScale.GetNextInputTexture(D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
	if (!pInput) {
		return E_FAIL;
	}
	HRESULT hr = S_OK;

	if (m_VPScaleInputFmt == DXGI_FORMAT_P010) {
		// A plane at a time, each through the view that makes it a render target.
		auto planes = std::find_if(m_VPScalePlanes.begin(), m_VPScalePlanes.end(),
			[&](const VPScalePlanes& p) { return p.pTexture == pInput; });
		if (planes == m_VPScalePlanes.end()) {
			VPScalePlanes made;
			made.pTexture = pInput;
			D3D11_RENDER_TARGET_VIEW_DESC desc = {};
			desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
			desc.Format = DXGI_FORMAT_R16_UNORM;
			hr = m_pDevice->CreateRenderTargetView(pInput, &desc, &made.pLuma);
			if (SUCCEEDED(hr)) {
				desc.Format = DXGI_FORMAT_R16G16_UNORM;
				hr = m_pDevice->CreateRenderTargetView(pInput, &desc, &made.pChroma);
			}
			if (FAILED(hr)) {
				DLog(L"CDX11VideoProcessor::VPScalePass() : no render target on a plane ({})", HR2Str(hr));
				m_bVPScaleFailed = true;
				UpdateStatsStatic();
				return hr;
			}
			m_VPScalePlanes.push_back(made);
			planes = m_VPScalePlanes.end() - 1;
		}
		D3D11_TEXTURE2D_DESC texdesc = {};
		pInput->GetDesc(&texdesc);
		hr = FillVertexBuffer(m_pDeviceContext, m_pVertexBuffer, pInputTexture->desc.Width, pInputTexture->desc.Height, rSrc, 0, false);
		if (FAILED(hr)) {
			return hr;
		}
		D3D11_VIEWPORT viewport = { 0, 0, (FLOAT)texdesc.Width, (FLOAT)texdesc.Height, 0, 1 };
		TextureBlt11(m_pDeviceContext, planes->pLuma, viewport, m_pVSimpleInputLayout, m_pVS_Simple, m_pPSRgbToLuma,
			pInputTexture->pShaderResource, m_pSamplerPoint, nullptr, m_pVertexBuffer);
		viewport.Width /= 2;
		viewport.Height /= 2;
		TextureBlt11(m_pDeviceContext, planes->pChroma, viewport, m_pVSimpleInputLayout, m_pVS_Simple, m_pPSRgbToChroma,
			pInputTexture->pShaderResource, m_pSamplerPoint, nullptr, m_pVertexBuffer);
		// The processor reads what was just drawn into.
		m_pDeviceContext->OMSetRenderTargets(0, nullptr, nullptr);
	} else {
		ID3D11UnorderedAccessView* pUav = m_D3D11VPScale.GetInputUav();
		if (!pUav) {
			m_bVPScaleFailed = true;
			UpdateStatsStatic();
			return E_FAIL;
		}
		// A dispatch sets no render target of its own, and the network's picture may
		// still be one: Direct3D would answer the read with zeros.
		m_pDeviceContext->OMSetRenderTargets(0, nullptr, nullptr);
		ID3D11ShaderResourceView* srvs[1] = { pInputTexture->pShaderResource };
		ID3D11UnorderedAccessView* uavs[1] = { pUav };
		m_pDeviceContext->CSSetShader(m_pCSRgbToPacked, nullptr, 0);
		m_pDeviceContext->CSSetShaderResources(0, 1, srvs);
		m_pDeviceContext->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
		m_pDeviceContext->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
		ID3D11ShaderResourceView* none[1] = {};
		ID3D11UnorderedAccessView* noUav[1] = {};
		m_pDeviceContext->CSSetShaderResources(0, 1, none);
		m_pDeviceContext->CSSetUnorderedAccessViews(0, 1, noUav, nullptr);
		m_pDeviceContext->CSSetShader(nullptr, nullptr, 0);
	}

	const RECT src = { 0, 0, (LONG)w, (LONG)h };
	const RECT dst = { 0, 0, (LONG)m_TexVPScaleOut.desc.Width, (LONG)m_TexVPScaleOut.desc.Height };
	m_D3D11VPScale.SetRectangles(&src, &dst);
	hr = m_D3D11VPScale.Process(m_TexVPScaleOut.pTexture, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE, false);
	if (FAILED(hr)) {
		DLog(L"CDX11VideoProcessor::VPScalePass() : the processor refused the picture ({})", HR2Str(hr));
		m_bVPScaleFailed = true;
		UpdateStatsStatic();
		return hr;
	}

	*ppResult = &m_TexVPScaleOut;
	return S_OK;
}

// Upstream's test for the driver's Super Resolution, as 0.10.9 has it (7ba4618, bc509ba):
// refused only with Windows' automatic colour management on, an 8-bit source, a target
// wider than 8 bits and no RTX Video HDR. Before, upstream also refused it for any
// picture bound for a target wider than 8 bits, every real HDR film among them, which
// the driver does take: on a PQ BT.2020 source in P010 the extension changes the
// picture by 3.928, against 3.903 on the same frame in SDR (tools/dlssnr_probe
// vp444_probe).
//
// Upstream's reason holds: under automatic colour management the driver does what it does
// on an HDR desktop (VPSuperResOutputsEightBits), and an 8-bit source written in more than
// eight bits comes out as HDR10 read as SDR -- on an 8-bit H.264 film, mean 0.026 against
// 0.039 without Super Resolution, colour 0.007 against 0.019 (playback_test --vpturns, a
// half-float chain). So the first turn writes eight bits there too, and the test refuses
// only a picture still written wider.
//
// Each turn asks it with the depth it takes. The first takes the source's; the second,
// after DLSS 5 NR, always takes ten bits (UpdateVPScale). Asked with the source's depth
// there, an 8-bit film under automatic colour management lost Super Resolution from 2.4
// on: the network keeps the chain in half floats, which the test read as an 8-bit
// picture written wider. Given ten bits in, the driver writes it right: within 0.26 of a
// level of the shaders' enlargement on each channel (playback_test --afternr).
bool CDX11VideoProcessor::VPSuperResAllowed(const int depth) const
{
	return !(m_bACMEnabled && !m_bVPUseRTXVideoHDR && depth == 8 && m_InternalTexFmt != DXGI_FORMAT_B8G8R8A8_UNORM
		&& !m_bVPOutEightBitsAsked);
}

// The size the processor's first turn writes where it does not resize: the source's, or
// for RTX Video HDR (kRtxHdrMinPixels) the source enlarged, keeping its shape, just past
// 640x360 pixels -- 640x270 to 740x312 -- for the shaders to enlarge the rest. A small
// picture the shaders enlarged was otherwise shown without RTX Video HDR. It costs some
// of the shaders' enlargement: a film reduced to 640x266 and enlarged back to 1920x800
// by FSRCNNX 16 AR came to 35.70 dB of luma PSNR against the original with it, 37.32
// without, and the processor enlarging alone to 35.40. Not for DLSS 5 NR before the
// resizing, nor DLSS SR: both start from the source's own size.
CSize CDX11VideoProcessor::VPConvertTexSize() const
{
	CSize size = VPOutputSourceSize();
	const UINT64 pixels = (UINT64)m_srcRectWidth * m_srcRectHeight;
	const bool bShadersResize = !m_bVPScaling && !m_bDlssSRActive && !(m_bDlssNRActive && !m_bDlssNRAfterUpscale);
	if (m_bVPUseRTXVideoHDR && bShadersResize && pixels && pixels < kRtxHdrMinPixels) {
		const double scale = std::sqrt((double)kRtxHdrMinPixels / (double)pixels);
		size.cx = (int)std::ceil(size.cx * scale);
		size.cy = (int)std::ceil(size.cy * scale);
	}
	return size;
}

// The driver's Super Resolution, on an 8-bit source the processor writes in ten bits on an
// HDR desktop, writes HDR10 there -- PQ, BT.2020 -- whatever output colour space it was
// given, and without RTX Video HDR the swap chain is SDR and shows it as such: a picture
// under 115 nits with a tenth of its colour (playback_test --vpturns, an XviD 640x270 and
// a 10-bit film re-encoded in 8 bits, at every size tried; the original was right).
// Given eight bits to write, it writes what it was asked: mean, peak and colour within
// 0.001 of the processor's without Super Resolution, and its detail kept (0.0168 against
// 0.0119). Eight bits lose nothing of an 8-bit source. Seen on an HDR desktop, and on an
// SDR one under Windows' automatic colour management, where upstream refuses Super
// Resolution instead (VPSuperResAllowed): given eight bits there, mean, peak and colour
// within 0.0005 of the processor's without it, and its detail kept (0.0024 against 0.0014).
bool CDX11VideoProcessor::VPSuperResOutputsEightBits(const int depth)
{
	// The same question as the rtxHDR of InitializeD3D11VP, local tone mapping included.
	const bool bRtxAsked = m_bVPRTXVideoHDR && m_bHdrPassthroughSupport && (m_bHdrPassthrough || m_bHdrLocalToneMapping)
		&& m_iTexFormat != TEXFMT_8INT && !SourceIsHDR();
	return (m_bHdrDisplayModeEnabled || m_bACMEnabled) && !bRtxAsked && depth == 8
		&& VPResizesFirst() && m_iVPSuperRes != SUPERRES_Disable;
}

// The driver's Super Resolution on the processor's first turn, asked for in one place.
// It belongs to the resizing and to nothing else, so it is asked for on the turn that
// resizes. While a DLSS pass held the first turn at the source's size it stayed asked
// for there, and the driver ran it on every picture with nothing to enlarge: 2.29
// levels of change on a 960x540 picture (vp444_probe) and 16 ms a picture at 1080p on
// an RTX 4060, before the network, which never asked for it. With DLSS 5 NR it is now
// the second turn that has it (UpdateVPScale). Without DLSS nothing is changed here:
// the question is upstream's.
void CDX11VideoProcessor::UpdateVPSuperRes(const int depth)
{
	const int superRes = (VPResizesFirst() && VPSuperResAllowed(depth)) ? m_iVPSuperRes : SUPERRES_Disable;
	m_bVPUseSuperRes = (m_D3D11VP.SetSuperRes(superRes) == S_OK);
}

// What DLSS 5 NR is told of the settings.
CDlssNR::Params DlssParamsFromSettings(const Settings_t& config)
{
	CDlssNR::Params p;
	p.iStyle          = config.iDlssNRStyle;
	p.iPreset         = config.iDlssNRPreset;
	p.fIntensity      = (float)config.iDlssNRIntensity      / DLSSNR_STR_SCALE;
	p.fLocalTone      = (float)config.iDlssNRLocalTone      / DLSSNR_STR_SCALE;
	p.fLocalStructure = (float)config.iDlssNRLocalStructure / DLSSNR_STR_SCALE;
	p.fSkinStructure  = (float)config.iDlssNRSkinStructure  / DLSSNR_STR_SCALE;
	p.bUseAutoMask    = config.bDlssNRAutoMask;
	// The network keeps its own history: forcing DLSSNR.Reset on every picture
	// measured the same (--temporal), and the box that asked for it is gone.
	p.bNoHistory      = false;
	return p;
}

// The settings read afresh with each picture, which nothing has to be made again for: the renderer
// made for a film and the one told of a change take them here, so that none is forgotten in one.
void CDX11VideoProcessor::TakePlainSettings(const Settings_t& config)
{
	m_iSharpenLevel        = config.iSharpenLevel;
	m_bDitherMoving        = config.bDitherMoving;
	m_bSwapChainRenew      = config.bSwapChainRenew;   // at the next stuck flip
	// The stabilizer is made, changed or dropped by DlssNRPass on the next picture; MeasureMotion
	// makes Optical Flow anew at another size, and every consumer asks its vectors in the shape it
	// is told.
	m_iDlssNRStabilizer    = config.iDlssNRStabilizer;
	m_iDlssNRFlowDivider   = config.iDlssNRFlowDivider;
	m_iMotionSR            = config.iMotionSR;
	m_iMotionNR            = config.iMotionNR;
	m_iMotionDlaa          = config.iMotionDlaa;
	m_iMotionMade          = config.iMotionMade;
	m_bMotionEdgeAegisHalf = config.bMotionEdgeAegisHalf;
	m_iDlssSRPreset        = config.iDlssSRPreset;     // a new feature on the next picture, each
	m_iDlaaPreset          = config.iDlaaPreset;
	m_bDlaaAfterNR         = config.bDlaaAfterNR;
}

// The settings of DLSS 5 NR, DLSS Super Resolution and the DLAA Picture cleaner. True when the
// textures and the processor have to be made again for them.
bool CDX11VideoProcessor::ConfigureDlss(const Settings_t& config)
{
	bool changeTextures = false;
	bool changeDlssSession = false;
	bool changeDlssReload = false;
	bool changeDlssFeature = false;
	const bool bDlssNRActiveBefore = m_bDlssNRActive;
	const bool bDlssSRActiveBefore = m_bDlssSRActive;
	const bool bDlaaActiveBefore = m_bDlaaAfterActive;

	{
		// Style and the four strengths are pushed on every Evaluate, so they
		// need no rebuild; the snippet resets its own temporal history when the
		// style changes. The preset is baked into the feature.
		const CDlssNR::Params newParams = DlssParamsFromSettings(config);
		if (newParams.iPreset != m_DlssParams.iPreset) {
			changeDlssFeature = true;
		}
		m_DlssParams = newParams;

		// Only a different DLL justifies tearing the whole session down.
		if (m_strDlssNRDllPath != config.szDlssNRDllPath) {
			m_strDlssNRDllPath = config.szDlssNRDllPath;
			changeDlssReload = true;
		}
		if (config.bDlssNR != m_bDlssNR) {
			m_bDlssNR = config.bDlssNR;
			changeDlssSession = true;
			// The hardware video processor has to be rebuilt: toggling DLSS
			// changes the size it renders into, and a VP still configured for
			// the old size leaves the bottom rows of the new texture unwritten
			// -- which shows up as a band of repeated lines. The picture on
			// screen is carried across that rebuild in the changeTextures block.
			changeTextures = true;
		}
		if (config.bDlssNRAfterUpscale != m_bDlssNRAfterUpscale) {
			m_bDlssNRAfterUpscale = config.bDlssNRAfterUpscale;
			changeDlssFeature = true;   // the working resolution changes
			changeTextures = true;
		}
		if (config.iDlssNRWorkingScale != m_iDlssNRWorkingScale) {
			m_iDlssNRWorkingScale = config.iDlssNRWorkingScale;
			changeDlssFeature = true;   // so does this
			changeTextures = true;
		}
	}

	{
		// DLSS Super Resolution. The preset is baked into the feature, and
		// DlssSRPass makes a new one on the next picture; only another DLL ends
		// the session.
		bool bUpdateSR = false;
		// The DLAA Picture cleaner after the resizing is a step of its own after it: when it
		// comes or goes, the post-scale textures are counted again. Before the resizing it
		// decides who resizes (VPResizesFirst), and the processor's textures follow.
		const bool bDlaaStepBefore = DlaaAfterStepCounted();
		const bool bDlaaHereBefore = DlaaBeforeCounted();
		if (config.bDlaaAfterScaling != m_bDlaaAfterScaling) {
			m_bDlaaAfterScaling = config.bDlaaAfterScaling;
			m_DlssSR.ReleaseFeature();   // its size is the picture's as shown, not DLSS SR's
			bUpdateSR = true;
		}
		if (config.iDlaaPlace != m_iDlaaPlace) {
			m_iDlaaPlace = config.iDlaaPlace;
			m_DlssSR.ReleaseFeature();   // the film's size one side, the screen's the other
			bUpdateSR = true;
		}
		if (m_strDlssSRDllPath != config.szDlssSRDllPath) {
			m_strDlssSRDllPath = config.szDlssSRDllPath;
			m_DlssSR.Shutdown();
			m_bDlssSRActive = false;
			bUpdateSR = true;
		}
		if (config.bDlssSR != m_bDlssSR) {
			m_bDlssSR = config.bDlssSR;
			m_DlssSR.ReleaseFeature();   // the Picture cleaner's, or DLSS SR's own, goes
			bUpdateSR = true;
		}
		if (DlaaAfterStepCounted() != bDlaaStepBefore || DlaaBeforeCounted() != bDlaaHereBefore) {
			changeTextures = true;
		}
		if (config.bDlssSRDlaa != m_bDlssSRDlaa) {
			// The feature was made for one pair of sizes, and DLAA is another pair.
			m_bDlssSRDlaa = config.bDlssSRDlaa;
			m_DlssSR.ReleaseFeature();
			bUpdateSR = true;
		}
		if (bUpdateSR && m_pDevice) {
			const bool bWasActive = m_bDlssSRActive;
			UpdateDlssSR();
			if (m_bDlssSRActive != bWasActive) {
				// The hardware video processor stops or starts scaling: the same
				// rebuild as a DLSS 5 NR toggle.
				changeTextures = true;
			}
			UpdateScalingStrings();
		}
	}

	if (changeDlssReload) {
		m_DlssNR.Shutdown();
		m_bDlssNRActive = false;
	}
	if (changeDlssReload || changeDlssSession) {
		m_nDlssNRRecoveries = 0;   // asked for again, by hand
		m_tickDlssNRRecover = 0;
		UpdateDlssNR();
		changeTextures = true;     // its own, and the step it is after the upscaling
	} else if (changeDlssFeature) {
		m_DlssNR.ReleaseFeature();
		changeTextures = true;
	}

	if (config.bDlssRenderAhead != m_bDlssRenderAhead || m_bDlssNRActive != bDlssNRActiveBefore
			|| m_bDlssSRActive != bDlssSRActiveBefore || m_bDlaaAfterActive != bDlaaActiveBefore || changeDlssFeature) {
		// What render ahead measures has changed: it starts over.
		m_RenderAhead.Reset();
		m_DlssNRTimes.Reset();
	}
	return changeTextures;
}

// DLSS 5 NR's textures and its feature, at the size it works at, or none of them. False when the
// textures are already settled otherwise, or cannot be yet: UpdateTexures has nothing to add.
bool CDX11VideoProcessor::UpdateDlssNRTextures()
{
	if (m_bDlssNRActive && m_TexConvertOutput.pTexture) {
		// After upscaling the network works on the displayed image, so the
		// textures follow the window; before it, they follow the cropped source.
		//
		// Taken from m_srcRect rather than m_TexConvertOutput: depending on when
		// this runs relative to the feature coming up, that texture can still be
		// sized to m_videoRect, and the pass would then rescale the picture on
		// its way through -- which is what clipped rows off AV1 frames and bent
		// the aspect ratio.
		// After upscaling the pass is a post-scale step, and those work on
		// dstRect clipped to the window -- m_renderRect, not the whole window.
		// Sizing from the window made the guard below reject every frame
		// whenever the video did not fill it exactly, which read as "ticking
		// the box turns DLSS off".
		// The processor has turned the picture by then, the shaders turn it as they resize it.
		const CSize source = m_D3D11VP.IsReady() ? VPOutputSourceSize() : CSize(m_srcRectWidth, m_srcRectHeight);
		const UINT w = m_bDlssNRAfterUpscale ? (UINT)m_renderRect.Width()  : (UINT)source.cx;
		const UINT h = m_bDlssNRAfterUpscale ? (UINT)m_renderRect.Height() : (UINT)source.cy;
		if (!w || !h) {
			ReleaseDlssNRTextures(true);
			return false;
		}

		// The network may work smaller than the picture: it costs in proportion to
		// the pixels it is given.
		UINT ww = w, wh = h;
		if (m_iDlssNRWorkingScale == DLSSNR_SCALE_AUTO) {
			m_NRWorkingSize.SetFilm(w, h, NRFrameMs(), false);
		}
		CDlssCompose::WorkingSize(w, h, NRWorkingScale(), ww, wh);
		const bool bReduce = (ww != w || wh != h);

		// The stabilizer follows the working size, and motion vectors of another
		// size must not sit in the parameter block when the feature is created.
		// DlssNRPass makes a new one.
		if (m_DlssStabilizer.IsCreated() && !m_DlssStabilizer.MatchesSteadying(ww, wh, !bReduce)) {
			ReleaseDlssNRTextures(false);
		}

		// Both textures are shared with the private D3D12 device, so the input
		// copy is always needed -- m_TexConvertOutput carries no share handle
		// even when its format already matches.
		HRESULT hr = m_TexDlssIn.CheckCreate(m_pDevice, DXGI_FORMAT_R16G16B16A16_FLOAT, ww, wh, Tex2D_DefaultShaderRTargetUAVShared);
		if (SUCCEEDED(hr)) {
			hr = m_TexDlssOut.CheckCreate(m_pDevice, DXGI_FORMAT_R16G16B16A16_FLOAT, ww, wh, Tex2D_DefaultShaderRTargetUAVShared);
		}
		m_pDlssInTarget.Release();
		if (SUCCEEDED(hr) && bReduce) {
			hr = m_DlssCompose.Create(m_pDevice, w, h, ww, wh, CDlssCompose::Method::Difference,
				m_pVSimpleInputLayout, m_pVS_Simple);
			if (SUCCEEDED(hr)) {
				hr = m_pDevice->CreateRenderTargetView(m_TexDlssIn.pTexture, nullptr, &m_pDlssInTarget);
			}
		} else {
			m_DlssCompose.Release();
			m_TexDlssPicture.Release();
		}
		m_DlssNRPictureSize.SetSize(w, h);

		if (FAILED(hr) || !m_TexDlssIn.pTexture || !m_TexDlssOut.pTexture) {
			DLog(L"CDX11VideoProcessor::UpdateDlssNRTextures() : failed to create DLSS textures");
			m_bDlssNRActive = false;
		} else if (!m_DlssNR.CreateFeature(m_TexDlssIn.pTexture, m_TexDlssOut.pTexture, ww, wh, m_DlssParams)) {
			m_bDlssNRActive = false;
		} else {
			// Until the first Evaluate lands these hold whatever was in memory;
			// sampling that is what turned the paused frame green.
			for (ID3D11Texture2D* pTex : { m_TexDlssIn.pTexture.p, m_TexDlssOut.pTexture.p }) {
				CComPtr<ID3D11RenderTargetView> pRTV;
				if (S_OK == m_pDevice->CreateRenderTargetView(pTex, nullptr, &pRTV)) {
					const FLOAT black[4] = { 0, 0, 0, 1 };
					m_pDeviceContext->ClearRenderTargetView(pRTV, black);
				}
			}
		}

		if (!m_bDlssNRActive) {
			ReleaseDlssNRTextures(true);
			// The network was counted on to take the picture at the source's size, and
			// it is not there: the processor's first turn has the resizing back.
			UpdateTexures();
			return false;
		}
	} else {
		ReleaseDlssNRTextures(true);
	}
	return true;
}

// What happens to the film's picture before it is enlarged, and by whom it is: the motion measured,
// the DLAA cleaner and DLSS 5 NR where they run on it, the processor's second turn, DLSS Super
// Resolution. Not for a snapshot the player asks for, which is not the film. pInputTexture and rSrc
// are the picture from one step to the next; bEnlarged, whether one of them resized it.
void CDX11VideoProcessor::ProcessBeforeResize(Tex2D_t*& pInputTexture, CRect& rSrc, const CRect& dstRect, const int rotation, bool& bEnlarged)
{
	// The motion of this picture, once, for everything after that wants it, on the first
	// picture of the chain in RGB (CMotionStage).
	MeasureMotion(pInputTexture, rSrc, rotation, dstRect);

	// The DLAA Picture cleaner before the resizing, on the film at its own size, so that
	// whatever enlarges it enlarges a clean picture. Before DLSS 5 NR when that runs here too,
	// unless it is asked to come after the network. A picture it cannot run on goes on as it
	// is, and the processor's second turn below resizes it all the same.
	const bool bDlssHere = m_bDlssNRActive && !m_bDlssNRAfterUpscale;
	const bool bDlaaHere = DlaaBeforeCounted();
	const auto DlaaHere = [&]() {
		m_motionPlaceSR = CMotionStage::Place{};   // the stage's own picture
		Tex2D_t* pDlaa = nullptr;
		if (m_bDlaaAfterActive && S_OK == DlaaCleanerPass(pInputTexture, rSrc, &pDlaa) && pDlaa) {
			pInputTexture = pDlaa;
			rSrc.SetRect(0, 0, pDlaa->desc.Width, pDlaa->desc.Height);
			m_bDlaaAfterRan = true;
		} else {
			m_bDlaaAfterRan = false;
		}
	};
	if (bDlaaHere && !(m_bDlaaAfterNR && bDlssHere)) {
		DlaaHere();
	}
	if (bDlssHere) {
		m_motionPlaceNR = CMotionStage::Place{};   // the stage's own picture
		Tex2D_t* pDlssResult = nullptr;
		if (S_OK == DlssNRPass(pInputTexture, rSrc, &pDlssResult) && pDlssResult) {
			pInputTexture = pDlssResult;
			rSrc.SetRect(0, 0, pDlssResult->desc.Width, pDlssResult->desc.Height);
		}
	}
	if (bDlaaHere && m_bDlaaAfterNR && bDlssHere) {
		DlaaHere();
	}

	// "Use the video processor for resizing" with DLSS 5 NR before the resizing: the
	// processor's second turn, on what the network left. It is made while the network is
	// counted on (UpdateVPScale) and resizes for as long as it is there: a picture the
	// network gave up, and the two seconds a session takes to come back, go through it
	// all the same, so that who resizes does not change from one picture to the next.
	bool bVPScaled = false;
	if (m_D3D11VPScale.IsReady() && !m_bVPScaleFailed) {
		Tex2D_t* pScaled = nullptr;
		BeginVPForTiming(CGpuStageTimes::VPScale);
		const HRESULT hrScale = VPScalePass(pInputTexture, rSrc, &pScaled);
		if (S_OK == hrScale && pScaled) {
			WaitForVPForTiming(pScaled->pTexture);
		}
		m_DlssStageTimes.End(m_pDeviceContext, CGpuStageTimes::VPScale);
		if (S_OK == hrScale && pScaled) {
			pInputTexture = pScaled;
			rSrc.SetRect(0, 0, pScaled->desc.Width, pScaled->desc.Height);
			bEnlarged = true;
			bVPScaled = true;
			m_tracePasses |= CPacingTrace::VPAfterNR;
		}
	}
	m_bVPScaled = bVPScaled;

	// DLSS Super Resolution in place of the resize shaders. ResizeShaderPass below
	// is then left with rotating, flipping and placing the picture, and with any
	// scale DLSS does not cover.
	if (m_bDlssSRActive) {
		Tex2D_t* pSRResult = nullptr;
		if (S_OK == DlssSRPass(pInputTexture, rSrc, dstRect, rotation, &pSRResult) && pSRResult) {
			pInputTexture = pSRResult;
			rSrc.SetRect(0, 0, pSRResult->desc.Width, pSRResult->desc.Height);
			bEnlarged = true;
		}
	}
}
