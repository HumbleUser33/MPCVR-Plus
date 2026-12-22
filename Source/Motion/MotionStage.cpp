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
#include "resource.h"
#include "Helper.h"
#include "MotionStage.h"
#include <cmath>

namespace {

// Measured in tools/dlssnr_probe --tstab.
constexpr float kConsistency  = 1.0f;    // forward/backward mismatch, flow pixels, where trust starts to fall
constexpr float kCostLow      = 48.0f;   // matching cost where trust starts to fall
constexpr float kCostHigh     = 160.0f;  // and where it is gone
constexpr float kTrustedShare = 0.05f;   // fewer trusted blocks than this share: no global motion (--tsrstill)

// A cut, for cs_dlss_scene_cut.hlsl: a residual and a histogram that move, and either the
// light at once or the picture's structure. Chosen on 48 minutes of six films (--tcutscan),
// where ffmpeg's scene score passed 0.3 on 296 pictures: every one called, 571 in all. The light alone missed the cuts out of a chase or a
// car under trees, whose residual was already high (ratio x4 to x29, correlation 0.1 at most);
// the correlation alone missed the flashes, which DLSS dims as it darkens a bright shot after
// a dark one. What came closest without being called: dust and blur in a chase.
constexpr float kCutHistogram   = 0.20f; // L1 distance of the two flow frames' luma histograms
constexpr float kCutResidual    = 0.001f;// the residual after the global motion, mean squared luma
constexpr float kCutLightHist   = 0.25f; // the light at once: the histogram past this
constexpr float kCutLightRatio  = 30.0f; // and the residual this many times the 8 pictures' before
constexpr float kCutCorrelation = 0.25f; // or the picture: the median group's normalized correlation under this
constexpr float kCutRatio       = 3.0f;  // and the residual this many times

// About 540 lines of flow whatever the video: 1.6 ms on an RTX 3050 (--tflow).
UINT FlowFactor(UINT height)
{
	return height >= 1440 ? 4 : (height >= 720 ? 2 : 1);
}

} // namespace

CMotionStage::Place CMotionStage::Place::Of(const UINT stageW, const UINT stageH, const RECT& dst, const RECT& clip,
	const UINT w, const UINT h, const int rotation, const bool bFlip)
{
	Place place;
	const double dstW = (double)dst.right - dst.left, dstH = (double)dst.bottom - dst.top;
	const double clipW = (double)clip.right - clip.left, clipH = (double)clip.bottom - clip.top;
	const bool bWhole = clip.left == dst.left && clip.top == dst.top && clip.right == dst.right && clip.bottom == dst.bottom;
	if ((bWhole && rotation == 0 && !bFlip) || dstW <= 0 || dstH <= 0 || !w || !h) {
		return place;   // the stage's picture at another size
	}
	// A consumer's pixel, from the corner, to the stage's: into the screen, into the part of
	// it the stage's picture covers, then back through the turn and the flip FillVertices
	// gives the drawing (DX11VideoProcessor.cpp): at 90 degrees a column of the source is
	// drawn as a row of the screen.
	const auto toStage = [&](double x, double y, double& sx, double& sy) {
		const double X = clip.left + x * clipW / w;
		const double Y = clip.top + y * clipH / h;
		const double a = (X - dst.left) / dstW, b = (Y - dst.top) / dstH;
		double u, v;
		switch (rotation) {
		case 90:  u = b;       v = 1.0 - a; break;
		case 180: u = 1.0 - a; v = 1.0 - b; break;
		case 270: u = 1.0 - b; v = a;       break;
		default:  u = a;       v = b;
		}
		if (bFlip) {
			u = 1.0 - u;
		}
		sx = u * stageW;
		sy = v * stageH;
	};
	double x0, y0, x1, y1, x2, y2;
	toStage(0, 0, x0, y0);
	toStage(1, 0, x1, y1);
	toStage(0, 1, x2, y2);
	place.bMapped = true;
	place.m[0] = (float)(x1 - x0);
	place.m[1] = (float)(x2 - x0);
	place.m[2] = (float)x0;
	place.m[3] = (float)(y1 - y0);
	place.m[4] = (float)(y2 - y0);
	place.m[5] = (float)y0;
	return place;
}

bool CMotionStage::Matches(UINT width, UINT height, const FlowSettings& flow) const
{
	return m_width == width && m_height == height && m_FlowSettings == flow && m_pPSFlowMotion;
}

HRESULT CMotionStage::CreateResources(ID3D11Device* pDevice, const FlowSettings& flow)
{
	HRESULT hr = S_OK;
	const struct { UINT resid; ID3D11PixelShader** ppShader; } shaders[] = {
		{ IDF_PS_11_DLSS_STAB_FLOWFRAME,  &m_pPSFlowFrame  },
		{ IDF_PS_11_DLSS_STAB_FLOWMOTION, &m_pPSFlowMotion },
	};
	for (const auto& s : shaders) {
		hr = GpuPass::LoadShader(pDevice, s.resid, s.ppShader);
		if (FAILED(hr)) {
			DLog(L"CMotionStage::Create() : shader {} failed with error {}", s.resid, HR2Str(hr));
			return hr;
		}
	}

	hr = m_Pass.Create(pDevice, 32);

	if (SUCCEEDED(hr) && flow.snap) {
		// The global motion, measured on the GPU and read there: nothing waits for it.
		hr = GpuPass::LoadShader(pDevice, IDF_CS_11_DLSS_GLOBAL_MOTION, &m_pCSGlobalMotion);
		if (SUCCEEDED(hr)) {
			hr = GpuPass::LoadShader(pDevice, IDF_PS_11_DLSS_STAB_SNAPMOTION, &m_pPSSnapMotion);
		}
		if (SUCCEEDED(hr)) {
			hr = GpuPass::LoadShader(pDevice, IDF_PS_11_DLSS_STAB_BLOCKMOTION, &m_pPSBlockMotion);
		}
		if (SUCCEEDED(hr)) {
			const float zero[8] = {};
			const D3D11_SUBRESOURCE_DATA data = { zero, sizeof(zero), 0 };
			hr = m_GlobalMotion.Create(pDevice, 2, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, &data);
		}
		if (SUCCEEDED(hr) && flow.globalRefine > 0) {
			hr = GpuPass::LoadShader(pDevice, IDF_CS_11_DLSS_GLOBAL_STEP, &m_pCSRefineStep);
			if (SUCCEEDED(hr)) {
				hr = GpuPass::LoadShader(pDevice, IDF_CS_11_DLSS_GLOBAL_SOLVE, &m_pCSRefineSolve);
			}
			if (SUCCEEDED(hr) && flow.globalBlur > 0) {
				hr = GpuPass::LoadShader(pDevice, IDF_CS_11_DLSS_GLOBAL_BLUR, &m_pCSRefineBlur);
			}
		}
		if (SUCCEEDED(hr) && flow.cutDetect) {
			hr = GpuPass::LoadShader(pDevice, IDF_CS_11_DLSS_SCENE_SUMS, &m_pCSSceneSums);
			if (SUCCEEDED(hr)) {
				hr = GpuPass::LoadShader(pDevice, IDF_CS_11_DLSS_SCENE_CUT, &m_pCSSceneCut);
			}
			if (SUCCEEDED(hr)) {
				D3D11_BUFFER_DESC desc = {};
				desc.ByteWidth = 16 * sizeof(float);
				desc.Usage     = D3D11_USAGE_DEFAULT;
				desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
				hr = pDevice->CreateBuffer(&desc, nullptr, &m_pCutState);
			}
			if (SUCCEEDED(hr)) {
				D3D11_SHADER_RESOURCE_VIEW_DESC view = {};
				view.Format              = DXGI_FORMAT_R32_FLOAT;
				view.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
				view.Buffer.NumElements  = 16;
				hr = pDevice->CreateShaderResourceView(m_pCutState, &view, &m_pCutStateView);
			}
			if (SUCCEEDED(hr)) {
				D3D11_UNORDERED_ACCESS_VIEW_DESC target = {};
				target.Format             = DXGI_FORMAT_R32_FLOAT;
				target.ViewDimension      = D3D11_UAV_DIMENSION_BUFFER;
				target.Buffer.NumElements = 16;
				hr = pDevice->CreateUnorderedAccessView(m_pCutState, &target, &m_pCutStateTarget);
			}
		}
		DLogIf(FAILED(hr), L"CMotionStage::Create() : the global motion failed with error {}", HR2Str(hr));
	}
	return hr;
}

HRESULT CMotionStage::Create(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, UINT width, UINT height,
	ID3D11InputLayout* pInputLayout, ID3D11VertexShader* pVertexShader,
	ID3D11SamplerState* pSamplerPoint, ID3D11SamplerState* pSamplerLinear, const FlowSettings& flow)
{
	CheckPointer(pDevice, E_POINTER);
	CheckPointer(pContext, E_POINTER);
	if (Matches(width, height, flow)) {
		return S_OK;
	}
	// What failed once fails again: no new attempt on every picture until the size
	// changes, or the owner calls Release.
	if (width == m_failedWidth && height == m_failedHeight) {
		return E_FAIL;
	}
	Release();
	if (width < 16 || height < 16) {
		return E_INVALIDARG;
	}

	HRESULT hr = CreateResources(pDevice, flow);
	if (FAILED(hr)) {
		DLog(L"CMotionStage::Create() : {}x{} failed with error {}", width, height, HR2Str(hr));
		Release();
		m_failedWidth  = width;
		m_failedHeight = height;
		return hr;
	}

	m_pDevice        = pDevice;
	m_pInputLayout   = pInputLayout;
	m_pVertexShader  = pVertexShader;
	m_pSamplerPoint  = pSamplerPoint;
	m_pSamplerLinear = pSamplerLinear;
	m_width          = width;
	m_height         = height;
	m_FlowSettings   = flow;

	m_flowFactor = flow.flowFactor > 0 ? std::clamp(flow.flowFactor, 1.0f, 4.0f) : (float)FlowFactor(height);
	CDlssOpticalFlow::Options options;
	options.gridSize      = flow.gridSize;
	options.perfLevel     = flow.perfLevel;
	options.bidirectional = flow.bidirectional;
	options.cost          = flow.cost;
	options.temporalHints = flow.temporalHints;
	// Rounded down, as the whole divisions it replaces were; exact for every working size
	// in double, two thirds included.
	const UINT flowW = (UINT)std::floor((double)width / m_flowFactor);
	const UINT flowH = (UINT)std::floor((double)height / m_flowFactor);
	m_bFlow = m_Flow.Init(pDevice, pContext, flowW, flowH, options);
	if (m_bFlow && m_pPSBlockMotion) {
		// PASS 4's blocks, one pixel per vector, known once the engine has its grid.
		for (int i = 0; i < 2 && SUCCEEDED(hr); i++) {
			hr = CPassTarget::Create(pDevice, m_Flow.OutputWidth(), m_Flow.OutputHeight(), DXGI_FORMAT_R32G32B32A32_FLOAT, m_BlockField[i]);
		}
		// The refinement's sums, a pixel per 16 x 16 group of the flow frame, and the cut
		// detection's after them.
		const int partials = flow.globalModel > 0 ? 4 : 2;
		for (int i = 0; i < partials && SUCCEEDED(hr) && (m_pCSRefineStep || m_pCSSceneSums); i++) {
			hr = m_RefinePartial[i].Create(pDevice, (m_Flow.Width() + 15) / 16, (m_Flow.Height() + 15) / 16, DXGI_FORMAT_R32G32B32A32_FLOAT);
		}
		// The refinement's frames, blurred (FlowSettings::globalBlur).
		for (int i = 0; i < 3 && SUCCEEDED(hr) && m_pCSRefineBlur; i++) {
			hr = m_RefineFrame[i].Create(pDevice, m_Flow.Width(), m_Flow.Height(), DXGI_FORMAT_R32_FLOAT);
		}
		// The cut test's answers, for a reader on the CPU (ReadCut).
		if (SUCCEEDED(hr) && m_pCutState) {
			hr = m_CutRead.Create(pDevice);
		}
		if (FAILED(hr)) {
			Release();
			m_failedWidth  = width;
			m_failedHeight = height;
			return hr;
		}
	}

	m_status = m_bFlow ? std::format(L"Optical Flow {}x{}", m_Flow.Width(), m_Flow.Height()) : m_Flow.GetStatusLine();
	Reset();
	return S_OK;
}

void CMotionStage::Release()
{
	m_Flow.Release();
	m_bFlow = false;
	m_pPSFlowFrame.Release();
	m_pPSFlowMotion.Release();
	m_pPSSnapMotion.Release();
	m_pPSBlockMotion.Release();
	m_pPSView.Release();
	m_BlockField[0] = Target{};
	m_BlockField[1] = Target{};
	m_iBlockField = 0;
	m_bBlockHistory = false;
	m_StrictField[0] = Target{};
	m_StrictField[1] = Target{};
	m_iStrictField = 0;
	m_bStrictHistory = false;
	m_bStrictDrawn = false;
	m_pCSGlobalMotion.Release();
	m_pCSRefineStep.Release();
	m_pCSRefineSolve.Release();
	m_pCSRefineBlur.Release();
	m_iBlurred = 0;
	m_blurredFor = 0;
	for (CComputeTex& t : m_RefineFrame) {
		t.Release();
	}
	m_pCSSceneSums.Release();
	m_pCSSceneCut.Release();
	m_pCutStateTarget.Release();
	m_pCutStateView.Release();
	m_pCutState.Release();
	m_bCutStateStale = true;
	m_bCutMeasured = false;
	m_bCleaned = false;
	m_CutRead.Release();
	for (CComputeTex& t : m_RefinePartial) {
		t.Release();
	}
	m_GlobalMotion.Release();
	m_bGlobalStale = true;
	m_Pass.Release();
	for (int i = 0; i < kSlots; i++) {
		ReleaseSlot(i);
	}
	m_BaseRaw = Target{};
	m_BaseRawConfidence = Target{};
	m_BaseCleaned[0] = Target{};
	m_BaseCleaned[1] = Target{};
	m_BaseRawBack = Target{};
	m_BaseRawBackConfidence = Target{};
	m_BaseStrict[0] = Target{};
	m_BaseStrict[1] = Target{};
	std::fill(std::begin(m_baseDrawnFor), std::end(m_baseDrawnFor), 0);
	m_pDevice.Release();
	m_pInputLayout   = nullptr;
	m_pVertexShader  = nullptr;
	m_pSamplerPoint  = nullptr;
	m_pSamplerLinear = nullptr;
	m_width  = 0;
	m_height = 0;
	m_FlowSettings  = FlowSettings();
	m_bHaveMotion   = false;
	m_pictures      = 0;
	m_measuredOnLast = 0;
	m_failedWidth   = 0;
	m_failedHeight  = 0;
	m_status.clear();
}

void CMotionStage::ReleaseSlot(const int slot)
{
	if (slot < 0 || slot >= kSlots) {
		return;
	}
	Slot& s = m_slots[slot];
	s.pTarget.Release();
	s.tex.Release();
	s.confidence = Target{};
	s.output = Output{};
	s.drawnFor = 0;
}

void CMotionStage::Reset()
{
	m_Flow.Reset();
	m_bBlockHistory = false;
	m_bStrictHistory = false;
	m_bCutStateStale = true;   // no cut across a seek: the residuals before it are not this shot's
	m_bGlobalStale  = true;    // nor a zoom
	m_bHaveMotion   = false;
	m_CutOnly.Reset();
}

void CMotionStage::Draw(ID3D11DeviceContext* pContext, ID3D11PixelShader* pShader,
	std::initializer_list<ID3D11RenderTargetView*> targets, UINT width, UINT height,
	std::initializer_list<ID3D11ShaderResourceView*> inputs, const float* constants, size_t count)
{
	m_Pass.Draw(pContext, m_pInputLayout, m_pVertexShader, pShader, targets, width, height, inputs,
		{ m_pSamplerPoint, m_pSamplerLinear }, constants, count);
}

void CMotionStage::MeasureGlobalMotion(ID3D11DeviceContext* pContext, const bool bCut)
{
	// Only the blocks PASS 1 would trust count, by the same measures.
	{
		const float constants[] = {
			(float)m_Flow.GridSize(), kConsistency, kCostLow, kCostHigh,
			(float)m_Flow.Width(), (float)m_Flow.Height(), m_Flow.Bidirectional() ? 1.0f : 0.0f, m_Flow.HasCost() ? 1.0f : 0.0f,
			kTrustedShare
		};
		m_Pass.SetConstants(pContext, constants, std::size(constants));
	}
	if (m_bGlobalStale) {
		const FLOAT zero[4] = { 0, 0, 0, 0 };
		pContext->ClearUnorderedAccessViewFloat(m_GlobalMotion.pUav, zero);
		m_bGlobalStale = false;
	}
	// One buffer for every pass below, written again before those that read other constants.
	ID3D11Buffer* pConstants = m_Pass.Constants();
	pContext->CSSetConstantBuffers(0, 1, &pConstants);
	pContext->CSSetSamplers(0, 1, &m_pSamplerPoint);   // for the texels gathered: it clamps
	GpuPass::Dispatch(pContext, m_pCSGlobalMotion, { m_Flow.ForwardFlow(), m_Flow.BackwardFlow(), m_Flow.ForwardCost() },
		{ m_GlobalMotion.pUav }, 1, 1);

	// Then refined on the flow frames themselves (cs_dlss_global_refine.hlsl).
	const UINT groupsX = (m_Flow.Width() + 15) / 16, groupsY = (m_Flow.Height() + 15) / 16;
	if (m_pCSRefineStep && m_pCSRefineSolve && m_RefinePartial[1].pTex) {
		const bool bModel = m_FlowSettings.globalModel > 0 && m_RefinePartial[3].pTex;
		// Both frames blurred first, a direction at a time: what an interpolation cannot move
		// by a fraction of a pixel taken out (cs_dlss_global_refine.hlsl). The last frame
		// was blurred when it was the picture's own, and is again only where that picture was
		// not refined: a seek, a flow that failed, a picture measured for less.
		ID3D11ShaderResourceView* pNow = m_Flow.CurrentFrame();
		ID3D11ShaderResourceView* pLast = m_Flow.PreviousFrame();
		if (m_pCSRefineBlur && m_RefineFrame[2].pTex) {
			const int now = 1 - m_iBlurred, last = m_iBlurred;
			ID3D11ShaderResourceView* sources[2] = {};
			sources[now] = pNow;
			sources[last] = m_blurredFor == m_pictures - 1 ? nullptr : pLast;
			for (int f = 0; f < 2; f++) {
				for (int d = 0; d < 2 && sources[f]; d++) {
					const float constants[] = { d ? 0.0f : 1.0f, d ? 1.0f : 0.0f, m_FlowSettings.globalBlur, 0.0f };
					m_Pass.SetConstants(pContext, constants, std::size(constants));
					GpuPass::Dispatch(pContext, m_pCSRefineBlur, { d ? m_RefineFrame[2].pSrv.p : sources[f] },
						{ m_RefineFrame[d ? f : 2].pUav }, groupsX, groupsY);
				}
			}
			pNow = m_RefineFrame[now].pSrv;
			pLast = m_RefineFrame[last].pSrv;
			m_iBlurred = now;
			m_blurredFor = m_pictures;
		}
		{
			const float constants[] = { (float)m_Flow.GridSize(), m_FlowSettings.globalNear, 2000.0f, 0.5f, m_FlowSettings.globalRobust,
				bModel ? 1.0f : 0.0f, 0.0f, 0.0f };
			m_Pass.SetConstants(pContext, constants, std::size(constants));
		}
		const auto& partial = m_RefinePartial;   // the last two made and used with the model alone, null without
		for (int step = 0; step < m_FlowSettings.globalRefine; step++) {
			GpuPass::Dispatch(pContext, m_pCSRefineStep, { pNow, pLast, m_GlobalMotion.pSrv, m_Flow.ForwardFlow() },
				{ partial[0].pUav, partial[1].pUav, partial[2].pUav, partial[3].pUav }, groupsX, groupsY);
			GpuPass::Dispatch(pContext, m_pCSRefineSolve, { partial[0].pSrv, partial[1].pSrv, partial[2].pSrv, partial[3].pSrv },
				{ m_GlobalMotion.pUav }, 1, 1);
		}
	}
	// Then whether this picture is a cut (cs_dlss_scene_cut.hlsl), from the two flow
	// frames, the last moved by the final global motion: its sums over every pixel, the
	// refinement's having left out those whose block vector strays from it, which on a
	// cut is nearly all of them; then the decision.
	if (bCut && m_pCSSceneCut && m_pCSSceneSums && m_pCutStateTarget && m_RefinePartial[1].pTex) {
		if (m_bCutStateStale) {
			const FLOAT zero[4] = { 0, 0, 0, 0 };
			pContext->ClearUnorderedAccessViewFloat(m_pCutStateTarget, zero);
			m_bCutStateStale = false;
		}
		GpuPass::Dispatch(pContext, m_pCSSceneSums, { m_Flow.CurrentFrame(), m_Flow.PreviousFrame(), m_GlobalMotion.pSrv },
			{ m_RefinePartial[0].pUav, m_RefinePartial[1].pUav }, groupsX, groupsY);
		{
			const float constants[] = { kCutHistogram, kCutRatio, kCutResidual, kCutCorrelation, kCutLightHist, kCutLightRatio };
			m_Pass.SetConstants(pContext, constants, std::size(constants));
		}
		GpuPass::Dispatch(pContext, m_pCSSceneCut, { m_Flow.CurrentFrame(), m_Flow.PreviousFrame(), m_RefinePartial[0].pSrv, m_RefinePartial[1].pSrv },
			{ m_pCutStateTarget }, 1, 1);
		m_bCutMeasured = true;
	}
	ID3D11Buffer* noConstants = nullptr;
	pContext->CSSetConstantBuffers(0, 1, &noConstants);
	pContext->CSSetShader(nullptr, nullptr, 0);
}

void CMotionStage::Measure(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pInput, const Work& work, const uint64_t id)
{
	m_bCutMeasured = false;
	m_bCleaned = false;
	m_bStrictDrawn = false;
	m_measuredOnLast = 0;
	if (!m_width || !pContext || !pInput) {
		return;
	}
	m_pictures++;   // every slot's vectors are drawn again for this picture

	if (!m_bFlow) {
		// Without Optical Flow there is no motion at all: every consumer gets zeros or
		// nothing, and the stabilizer starts its history over on every picture.
		return;
	}
	const float frameConstants[4] = { (float)m_flowFactor, (float)m_FlowSettings.flowBlur, 0, 0 };
	Draw(pContext, m_pPSFlowFrame, { m_Flow.FrameTarget() }, m_Flow.Width(), m_Flow.Height(),
		{ pInput }, frameConstants, std::size(frameConstants));

	m_bHaveMotion = m_Flow.Execute();
	m_measuredOnLast = 1;
	const bool bClean = work.bClean && m_pPSSnapMotion && m_BlockField[0].pTexture;
	const bool bCut = work.bCut && m_pCSSceneCut;
	if (m_bHaveMotion && (bClean || bCut) && m_pCSGlobalMotion) {
		MeasureGlobalMotion(pContext, bCut);
	}
	if (m_bHaveMotion && bClean) {
		// The global motion, the blocks drawn to it and steadied (PASS 4); each consumer
		// then blends them into its own size (PASS 3, DrawCleaned).
		const float scaleX = (float)m_width / m_Flow.Width(), scaleY = (float)m_height / m_Flow.Height();
		const int write = 1 - m_iBlockField;
		float blockConstants[28] = {
			scaleX, scaleY, (float)m_Flow.GridSize(), kConsistency,
			(float)m_Flow.Width(), (float)m_Flow.Height(), kCostLow, kCostHigh,
			m_Flow.Bidirectional() ? 1.0f : 0.0f, m_Flow.HasCost() ? 1.0f : 0.0f, m_FlowSettings.snapLow, m_FlowSettings.snapHigh,
			(float)m_FlowSettings.snapGate, m_FlowSettings.snapDeadZone, (float)m_FlowSettings.vectorRadius, m_FlowSettings.vectorSigma,
			m_FlowSettings.vectorTemporal, m_bBlockHistory ? 1.0f : 0.0f, (float)m_FlowSettings.vectorShift, m_FlowSettings.vectorSupportLow,
			m_FlowSettings.vectorSupportHigh, (float)m_FlowSettings.vectorRefine, m_FlowSettings.vectorReach, m_FlowSettings.vectorTexture,
			m_FlowSettings.vectorEvidence, m_FlowSettings.vectorProof, 0, 0
		};
		Draw(pContext, m_pPSBlockMotion, { m_BlockField[write].pRenderTarget }, m_Flow.OutputWidth(), m_Flow.OutputHeight(),
			{ m_Flow.ForwardFlow(), m_Flow.BackwardFlow(), m_Flow.ForwardCost(), m_GlobalMotion.pSrv.p, m_BlockField[m_iBlockField].pShaderResource,
			  m_Flow.CurrentFrame(), m_Flow.PreviousFrame(), bCut ? m_pCutStateView.p : nullptr },
			blockConstants, std::size(blockConstants));
		m_iBlockField = write;
		m_bBlockHistory = true;
		m_bCleaned = true;

		// The strict blocks, where a consumer wants them and the settings do not prove them
		// already: the same pass on the same flow and global motion, each kept vector proved,
		// steadied against its own last picture, a pixel per block.
		if (work.strictProof > 0 && m_FlowSettings.vectorProof <= 0) {
			HRESULT hr = S_OK;
			for (int i = 0; i < 2 && SUCCEEDED(hr) && !m_StrictField[1].pTexture; i++) {
				hr = CPassTarget::Create(m_pDevice, m_Flow.OutputWidth(), m_Flow.OutputHeight(), DXGI_FORMAT_R32G32B32A32_FLOAT, m_StrictField[i]);
			}
			if (SUCCEEDED(hr)) {
				const int writeStrict = 1 - m_iStrictField;
				blockConstants[17] = m_bStrictHistory ? 1.0f : 0.0f;
				blockConstants[25] = work.strictProof;
				Draw(pContext, m_pPSBlockMotion, { m_StrictField[writeStrict].pRenderTarget }, m_Flow.OutputWidth(), m_Flow.OutputHeight(),
					{ m_Flow.ForwardFlow(), m_Flow.BackwardFlow(), m_Flow.ForwardCost(), m_GlobalMotion.pSrv.p,
					  m_StrictField[m_iStrictField].pShaderResource, m_Flow.CurrentFrame(), m_Flow.PreviousFrame(),
					  bCut ? m_pCutStateView.p : nullptr },
					blockConstants, std::size(blockConstants));
				m_iStrictField = writeStrict;
				m_bStrictDrawn = true;
			} else {
				m_StrictField[0] = Target{};
				m_StrictField[1] = Target{};
			}
		}
	}
	// Strict blocks not drawn for this picture are no history for the next.
	m_bStrictHistory = m_bStrictDrawn;
	if (m_bCutMeasured && id) {
		m_CutRead.Copy(pContext, m_pCutState, id);
	}
	if (!m_bHaveMotion) {
		// No flow for this picture: no motion for anybody, no trust in a history.
		m_bBlockHistory = false;
	}
}

bool CMotionStage::MeasureCutOnly(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pPicture,
	UINT w, UINT h, UINT encoding, float whiteNits, uint64_t id)
{
	if (!m_CutOnly.IsReady() && !m_CutOnly.Init(pDevice)) {
		return false;
	}
	return m_CutOnly.Measure(pDevice, pContext, pPicture, w, h, encoding, whiteNits, id);
}

int CMotionStage::ReadCut(ID3D11DeviceContext* pContext, const uint64_t id, float* state)
{
	if (m_CutRead.Holds(id)) {
		return m_CutRead.Read(pContext, id, state);
	}
	return m_CutOnly.IsReady() ? m_CutOnly.Read(pContext, id, state) : -1;
}

HRESULT CMotionStage::EnsureSlot(Slot& slot, const Output& output)
{
	if (slot.output == output && slot.tex.pTexture) {
		return S_OK;
	}
	slot.pTarget.Release();
	slot.tex.Release();
	slot.confidence = Target{};
	slot.drawnFor = 0;
	slot.output = Output{};
	if (!m_pDevice || output.width < 1 || output.height < 1) {
		return E_INVALIDARG;
	}
	HRESULT hr = slot.tex.CheckCreate(m_pDevice, DXGI_FORMAT_R16G16_FLOAT, output.width, output.height,
		output.bShared ? Tex2D_DefaultShaderRTargetUAVShared : Tex2D_DefaultShaderRTarget);
	if (SUCCEEDED(hr)) {
		hr = m_pDevice->CreateRenderTargetView(slot.tex.pTexture, nullptr, &slot.pTarget);
	}
	if (SUCCEEDED(hr) && output.bConfidence && (output.kind == Kind::Raw || output.kind == Kind::RawBack)) {
		hr = CPassTarget::Create(m_pDevice, output.width, output.height, DXGI_FORMAT_R8_UNORM, slot.confidence);
	}
	if (FAILED(hr)) {
		DLog(L"CMotionStage::EnsureSlot() : {}x{} failed with error {}", output.width, output.height, HR2Str(hr));
		slot.pTarget.Release();
		slot.tex.Release();
		slot.confidence = Target{};
		return hr;
	}
	slot.output = output;
	// Zero until a flow comes.
	CComPtr<ID3D11DeviceContext> pContext;
	m_pDevice->GetImmediateContext(&pContext);
	const FLOAT zero[4] = { 0, 0, 0, 0 };
	pContext->ClearRenderTargetView(slot.pTarget, zero);
	if (slot.confidence.pRenderTarget) {
		pContext->ClearRenderTargetView(slot.confidence.pRenderTarget, zero);
	}
	return S_OK;
}

HRESULT CMotionStage::EnsureBase(const Kind kind, const bool bCut)
{
	HRESULT hr = S_OK;
	if (kind == Kind::Raw) {
		if (!m_BaseRaw.pTexture) {
			hr = CPassTarget::Create(m_pDevice, m_width, m_height, DXGI_FORMAT_R16G16_FLOAT, m_BaseRaw);
			if (SUCCEEDED(hr)) {
				hr = CPassTarget::Create(m_pDevice, m_width, m_height, DXGI_FORMAT_R8_UNORM, m_BaseRawConfidence);
			}
		}
	} else if (kind == Kind::RawBack) {
		if (!m_BaseRawBack.pTexture) {
			hr = CPassTarget::Create(m_pDevice, m_width, m_height, DXGI_FORMAT_R16G16_FLOAT, m_BaseRawBack);
			if (SUCCEEDED(hr)) {
				hr = CPassTarget::Create(m_pDevice, m_width, m_height, DXGI_FORMAT_R8_UNORM, m_BaseRawBackConfidence);
			}
		}
	} else if (kind == Kind::Strict) {
		if (!m_BaseStrict[bCut ? 1 : 0].pTexture) {
			hr = CPassTarget::Create(m_pDevice, m_width, m_height, DXGI_FORMAT_R16G16_FLOAT, m_BaseStrict[bCut ? 1 : 0]);
		}
	} else if (!m_BaseCleaned[bCut ? 1 : 0].pTexture) {
		hr = CPassTarget::Create(m_pDevice, m_width, m_height, DXGI_FORMAT_R16G16_FLOAT, m_BaseCleaned[bCut ? 1 : 0]);
	}
	if (SUCCEEDED(hr) && !m_pPSView) {
		hr = GpuPass::LoadShader(m_pDevice, IDF_PS_11_MOTION_VIEW, &m_pPSView);
	}
	return hr;
}

void CMotionStage::DrawRaw(ID3D11DeviceContext* pContext, ID3D11RenderTargetView* pMotion, ID3D11RenderTargetView* pConfidence,
	const UINT w, const UINT h, const bool bBackward)
{
	// The raw motion and the trust in it (PASS 1); backward, the same pass on the engine's two
	// flows the other way round, each checked against the other as before.
	const float motionConstants[12] = {
		(float)w / m_Flow.Width(), (float)h / m_Flow.Height(), (float)m_Flow.GridSize(), kConsistency,
		(float)m_Flow.Width(), (float)m_Flow.Height(), kCostLow, kCostHigh,
		m_Flow.Bidirectional() ? 1.0f : 0.0f, m_Flow.HasCost() ? 1.0f : 0.0f, 0, 0
	};
	if (bBackward) {
		Draw(pContext, m_pPSFlowMotion, { pMotion, pConfidence }, w, h,
			{ m_Flow.BackwardFlow(), m_Flow.ForwardFlow(), m_Flow.BackwardCost() }, motionConstants, std::size(motionConstants));
	} else {
		Draw(pContext, m_pPSFlowMotion, { pMotion, pConfidence }, w, h,
			{ m_Flow.ForwardFlow(), m_Flow.BackwardFlow(), m_Flow.ForwardCost() }, motionConstants, std::size(motionConstants));
	}
}

ID3D11ShaderResourceView* CMotionStage::StrictBlocks() const
{
	return m_bStrictDrawn ? m_StrictField[m_iStrictField].pShaderResource.p : m_BlockField[m_iBlockField].pShaderResource.p;
}

void CMotionStage::DrawCleaned(ID3D11DeviceContext* pContext, ID3D11RenderTargetView* pMotion, const UINT w, const UINT h, const bool bCut,
	const bool bStrict)
{
	// PASS 4's blocks blended into the consumer's size (PASS 3); out of the picture on a
	// cut, twice its size away, wherever a pixel is.
	const float scaleX = (float)w / m_Flow.Width(), scaleY = (float)h / m_Flow.Height();
	const float snapConstants[8] = { scaleX, scaleY, (float)m_Flow.GridSize(), m_FlowSettings.snapDeadZone,
		2.0f * w, 2.0f * h, (float)m_Flow.Width(), (float)m_Flow.Height() };
	Draw(pContext, m_pPSSnapMotion, { pMotion }, w, h,
		{ bStrict ? StrictBlocks() : m_BlockField[m_iBlockField].pShaderResource.p, m_GlobalMotion.pSrv.p, bCut ? m_pCutStateView.p : nullptr },
		snapConstants, std::size(snapConstants));
}

void CMotionStage::DrawView(ID3D11DeviceContext* pContext, Slot& slot)
{
	const Output& o = slot.output;
	const bool bBack = o.kind == Kind::RawBack;
	const bool bRaw = o.kind == Kind::Raw || bBack;
	const bool bStrict = o.kind == Kind::Strict;
	const int base = bBack ? 3 : bRaw ? 0 : bStrict ? (o.bCut ? 5 : 4) : (o.bCut ? 2 : 1);
	if (FAILED(EnsureBase(o.kind, o.bCut))) {
		return;
	}
	Target& cleaned = bStrict ? m_BaseStrict[o.bCut ? 1 : 0] : m_BaseCleaned[o.bCut ? 1 : 0];
	Target& raw = bBack ? m_BaseRawBack : m_BaseRaw;
	Target& rawConfidence = bBack ? m_BaseRawBackConfidence : m_BaseRawConfidence;
	// The stage's own size first, once a picture whoever asks for it.
	if (m_baseDrawnFor[base] != m_pictures) {
		if (bRaw) {
			DrawRaw(pContext, raw.pRenderTarget, rawConfidence.pRenderTarget, m_width, m_height, bBack);
		} else {
			DrawCleaned(pContext, cleaned.pRenderTarget, m_width, m_height, o.bCut, bStrict);
		}
		m_baseDrawnFor[base] = m_pictures;
	}
	// The consumer's pixel to the stage's, and the stage's vector to the consumer's: the
	// inverse of the mapping's linear part. Not mapped -- raw vectors sent out on a cut, the
	// stage's whole picture at another size -- it is only the scale.
	Place place = o.place;
	if (!place.bMapped) {
		place.m[0] = (float)m_width / o.width;
		place.m[4] = (float)m_height / o.height;
	}
	const float* m = place.m;
	const float det = m[0] * m[4] - m[1] * m[3];
	if (std::abs(det) < 1e-12f) {
		return;
	}
	// On a cut, out of the picture, twice its size away, wherever a pixel is.
	const bool bCut = o.bCut && !bBack && m_pCutStateView;
	const float constants[16] = {
		m[0], m[1], m[2], 0,
		m[3], m[4], m[5], bRaw ? 1.0f : 0.0f,
		m[4] / det, -m[1] / det, -m[3] / det, m[0] / det,
		(float)m_width, (float)m_height, 2.0f * o.width, 2.0f * o.height
	};
	ID3D11ShaderResourceView* pCut = bCut ? m_pCutStateView.p : nullptr;
	if (bRaw) {
		Draw(pContext, m_pPSView, { slot.pTarget, slot.confidence.pRenderTarget }, o.width, o.height,
			{ raw.pShaderResource, rawConfidence.pShaderResource, pCut }, constants, std::size(constants));
	} else {
		Draw(pContext, m_pPSView, { slot.pTarget }, o.width, o.height,
			{ cleaned.pShaderResource, nullptr, pCut }, constants, std::size(constants));
	}
}

ID3D11Texture2D* CMotionStage::Vectors(ID3D11DeviceContext* pContext, const int slot, const Output& output,
	ID3D11ShaderResourceView** ppConfidence)
{
	if (ppConfidence) {
		*ppConfidence = nullptr;
	}
	if (!m_width || slot < 0 || slot >= kSlots) {
		return nullptr;
	}
	Slot& s = m_slots[slot];
	if (FAILED(EnsureSlot(s, output))) {
		return nullptr;
	}
	if (!m_bFlow) {
		return nullptr;
	}
	if (s.drawnFor != m_pictures && m_pictures) {
		// Strict blocks come with the cleaned ones, drawn again or the same when proved already.
		const bool bBack = output.kind == Kind::RawBack;
		const bool bStrict = output.kind == Kind::Strict;
		const bool bCleanable = output.kind == Kind::Raw ? true : bBack ? m_Flow.Bidirectional()
			: m_bCleaned && (!bStrict || m_bStrictDrawn || m_FlowSettings.vectorProof > 0);
		if (m_bHaveMotion && bCleanable) {
			if (output.place.bMapped || (output.kind == Kind::Raw && output.bCut)) {
				DrawView(pContext, s);
			} else if (output.kind == Kind::Raw || bBack) {
				DrawRaw(pContext, s.pTarget, s.confidence.pRenderTarget, output.width, output.height, bBack);
			} else {
				DrawCleaned(pContext, s.pTarget, output.width, output.height, output.bCut, bStrict);
			}
		} else {
			// No flow for this picture, or no blocks to clean: no motion, no trust.
			const FLOAT zero[4] = { 0, 0, 0, 0 };
			pContext->ClearRenderTargetView(s.pTarget, zero);
			if (s.confidence.pRenderTarget) {
				pContext->ClearRenderTargetView(s.confidence.pRenderTarget, zero);
			}
		}
		s.drawnFor = m_pictures;
	}
	if (ppConfidence) {
		*ppConfidence = s.confidence.pShaderResource;
	}
	return s.tex.pTexture;
}

void CMotionStage::Still(ID3D11DeviceContext* pContext, const int slot)
{
	if (slot < 0 || slot >= kSlots || !m_slots[slot].pTarget) {
		return;
	}
	const FLOAT zero[4] = { 0, 0, 0, 0 };
	pContext->ClearRenderTargetView(m_slots[slot].pTarget, zero);
	m_slots[slot].drawnFor = 0;
}

ID3D11ShaderResourceView* CMotionStage::VectorsView(const int slot) const
{
	return (slot >= 0 && slot < kSlots) ? m_slots[slot].tex.pShaderResource.p : nullptr;
}
