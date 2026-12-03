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
#include "DlssStabilizer.h"
#include <cmath>

namespace {

// Measured in tools/dlssnr_probe --tstab.
constexpr float kTolerance    = 0.02f;   // how far the history may stray from the current 3x3 neighbourhood
constexpr float kReprojection = 0.03f;   // input luma error where trust in a vector starts to fall

} // namespace

CDlssStabilizer::FlowSettings CDlssStabilizer::ForDlssSR()
{
	FlowSettings flow;
	flow.bidirectional     = true;
	flow.cost              = true;
	flow.flowBlur          = 1;
	flow.snap              = true;
	flow.snapLow           = 0.75f;
	flow.snapHigh          = 1.5f;
	flow.snapGate          = 2;
	flow.snapDeadZone      = 0.0f;
	flow.globalRefine      = 2;
	flow.globalRobust      = 2.5f;
	flow.cutDetect         = true;
	flow.vectorRadius      = 3;
	flow.vectorSigma       = 1.0f;
	flow.vectorShift       = 3;
	flow.vectorSupportLow  = 0.1f;
	flow.vectorSupportHigh = 0.3f;
	flow.vectorEvidence    = 4.0f;
	flow.vectorTemporal    = 0.3f;
	flow.vectorRefine      = 3;
	flow.vectorReach       = 4.0f;
	flow.vectorTexture     = 0.02f;
	return flow;
}

CDlssStabilizer::FlowSettings CDlssStabilizer::ForDlssCamera()
{
	FlowSettings flow = ForDlssSR();
	// Refined on blurred frames, and as a camera: a translation, a zoom and a rotation. The
	// refinement read the last frame between its pixels, and on grain and fine detail the
	// match came out 0.04 source pixel nearer a half pixel on every picture of a slow pan,
	// which DLSS's history piled up; and a translation is right at the centre of a zoom
	// only. With both, the DLAA on grained film over every scene of --tdlaa: 44.8 -> 49.4 dB
	// against 49.8 with the exact motion (a slow pan 40.5 -> 49.2, a zoom 36.4 -> 48.5),
	// DLSS SR enlarging twice up to 1.3 dB better on pans (--tsrstill), the real grained
	// passages of --tsrclip within 0.04 of the wobble left before, for 0.12 ms more at 720p.
	flow.globalBlur        = 2.5f;
	flow.globalModel       = 1;
	return flow;
}

CDlssStabilizer::FlowSettings CDlssStabilizer::ForDlaaCleaner()
{
	FlowSettings flow = ForDlssCamera();
	flow.vectorProof = 2.0f;
	return flow;
}

CDlssStabilizer::FlowSettings CDlssStabilizer::ForDlssNR(float factor)
{
	FlowSettings flow = ForDlssSR();
	flow.flowFactor = factor;
	flow.flowBlur   = 0;
	flow.cutDetect  = false;   // the network leaves no trail at a cut (--tsrcut --tsrcutnr)
	return flow;
}

bool CDlssStabilizer::Matches(UINT width, UINT height, bool bMotionOnly, const FlowSettings& flow) const
{
	return !m_bSteadyingOnly && m_width == width && m_height == height && m_bMotionOnly == bMotionOnly
		&& m_FlowSettings == flow && m_pPSStabilize;
}

HRESULT CDlssStabilizer::CreateSteadyingResources(ID3D11Device* pDevice, UINT width, UINT height)
{
	LPVOID data = nullptr;
	DWORD size = 0;
	HRESULT hr = GetDataFromResource(data, size, IDF_PS_11_DLSS_STAB_STABILIZE);
	if (SUCCEEDED(hr)) {
		hr = pDevice->CreatePixelShader(data, size, nullptr, &m_pPSStabilize);
	}
	if (FAILED(hr)) {
		DLog(L"CDlssStabilizer::Create() : shader {} failed with error {}", IDF_PS_11_DLSS_STAB_STABILIZE, HR2Str(hr));
		return hr;
	}
	hr = m_Pass.Create(pDevice, 32);
	for (int i = 0; i < 2 && SUCCEEDED(hr); i++) {
		hr = CPassTarget::Create(pDevice, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT, m_History[i]);
		if (SUCCEEDED(hr)) {
			hr = CPassTarget::Create(pDevice, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT, m_Input[i]);
		}
	}
	if (SUCCEEDED(hr)) {
		hr = m_TexResult.CheckCreate(pDevice, DXGI_FORMAT_R16G16B16A16_FLOAT, width, height, Tex2D_DefaultShaderRTarget);
	}
	if (SUCCEEDED(hr)) {
		hr = pDevice->CreateRenderTargetView(m_TexResult.pTexture, nullptr, &m_pResultTarget);
	}
	return hr;
}

HRESULT CDlssStabilizer::Create(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, UINT width, UINT height,
	ID3D11InputLayout* pInputLayout, ID3D11VertexShader* pVertexShader,
	ID3D11SamplerState* pSamplerPoint, ID3D11SamplerState* pSamplerLinear, bool bMotionOnly, const FlowSettings& flow)
{
	CheckPointer(pDevice, E_POINTER);
	CheckPointer(pContext, E_POINTER);
	if (Matches(width, height, bMotionOnly, flow)) {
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

	// Its motion, and its two slots: PASS 1's raw motion that the history is warped with,
	// and with snap the vectors the network is given (PASS 3), sent out of the picture on
	// a cut as flow.cutDetect says; motion only, the one DLSS takes.
	HRESULT hr = m_Stage.Create(pDevice, pContext, width, height, pInputLayout, pVertexShader, pSamplerPoint, pSamplerLinear, flow);
	if (SUCCEEDED(hr)) {
		CMotionStage::Output raw;
		raw.kind = CMotionStage::Kind::Raw;
		raw.width = width;
		raw.height = height;
		CMotionStage::Output cleaned = raw;
		cleaned.kind = CMotionStage::Kind::Cleaned;
		cleaned.bCut = flow.cutDetect;
		if (!bMotionOnly || !flow.snap) {
			hr = m_Stage.Want(kRawSlot, raw);
		}
		if (SUCCEEDED(hr) && flow.snap) {
			hr = m_Stage.Want(kVectorsSlot, cleaned);
		}
	}
	if (SUCCEEDED(hr)) {
		// The stabilizing pass is made motion only too: Matches has always asked for it.
		hr = bMotionOnly ? S_OK : CreateSteadyingResources(pDevice, width, height);
		if (SUCCEEDED(hr) && bMotionOnly) {
			LPVOID data = nullptr;
			DWORD size = 0;
			hr = GetDataFromResource(data, size, IDF_PS_11_DLSS_STAB_STABILIZE);
			if (SUCCEEDED(hr)) {
				hr = pDevice->CreatePixelShader(data, size, nullptr, &m_pPSStabilize);
			}
		}
	}
	if (FAILED(hr)) {
		DLog(L"CDlssStabilizer::Create() : {}x{} failed with error {}", width, height, HR2Str(hr));
		Release();
		m_failedWidth  = width;
		m_failedHeight = height;
		return hr;
	}

	m_pInputLayout   = pInputLayout;
	m_pVertexShader  = pVertexShader;
	m_pSamplerPoint  = pSamplerPoint;
	m_pSamplerLinear = pSamplerLinear;
	m_width          = width;
	m_height         = height;
	m_bMotionOnly    = bMotionOnly;
	m_FlowSettings   = flow;

	if (m_Stage.HasFlow()) {
		m_status = m_Stage.GetStatusLine();
	} else {
		// Without motion the history cannot be trusted anywhere: every picture goes
		// through as the network left it.
		m_status = std::format(L"{} (Optical Flow: {})", bMotionOnly ? L"no motion vectors" : L"nothing steadied",
			m_Stage.GetStatusLine());
	}
	Reset();
	return S_OK;
}

HRESULT CDlssStabilizer::CreateSteadying(ID3D11Device* pDevice, UINT width, UINT height,
	ID3D11InputLayout* pInputLayout, ID3D11VertexShader* pVertexShader,
	ID3D11SamplerState* pSamplerPoint, ID3D11SamplerState* pSamplerLinear)
{
	CheckPointer(pDevice, E_POINTER);
	if (MatchesSteadying(width, height)) {
		return S_OK;
	}
	if (width == m_failedWidth && height == m_failedHeight) {
		return E_FAIL;
	}
	Release();
	if (width < 16 || height < 16) {
		return E_INVALIDARG;
	}
	const HRESULT hr = CreateSteadyingResources(pDevice, width, height);
	if (FAILED(hr)) {
		DLog(L"CDlssStabilizer::CreateSteadying() : {}x{} failed with error {}", width, height, HR2Str(hr));
		Release();
		m_failedWidth  = width;
		m_failedHeight = height;
		return hr;
	}
	m_pInputLayout   = pInputLayout;
	m_pVertexShader  = pVertexShader;
	m_pSamplerPoint  = pSamplerPoint;
	m_pSamplerLinear = pSamplerLinear;
	m_width          = width;
	m_height         = height;
	m_bSteadyingOnly = true;
	m_status = L"on the shared motion";
	Reset();
	return S_OK;
}

void CDlssStabilizer::Release()
{
	m_Stage.Release();
	m_pPSStabilize.Release();
	m_Pass.Release();
	m_History[0] = Target{};
	m_History[1] = Target{};
	m_Input[0] = Target{};
	m_Input[1] = Target{};
	m_pResultTarget.Release();
	m_TexResult.Release();
	m_pInputLayout   = nullptr;
	m_pVertexShader  = nullptr;
	m_pSamplerPoint  = nullptr;
	m_pSamplerLinear = nullptr;
	m_width  = 0;
	m_height = 0;
	m_bMotionOnly    = false;
	m_bSteadyingOnly = false;
	m_FlowSettings  = FlowSettings();
	m_iHistory      = 0;
	m_iInput        = 0;
	m_bHistoryValid = false;
	m_bHaveResult   = false;
	m_bLastReset    = true;
	m_failedWidth   = 0;
	m_failedHeight  = 0;
	m_status.clear();
}

void CDlssStabilizer::Reset()
{
	m_Stage.Reset();
	m_bHistoryValid = false;
	m_bHaveResult   = false;
}

ID3D11Texture2D* CDlssStabilizer::GetMotionVectors() const
{
	if (!m_width || m_bSteadyingOnly) {
		return nullptr;
	}
	return m_Stage.SlotTexture(m_FlowSettings.snap ? kVectorsSlot : kRawSlot);
}

void CDlssStabilizer::Draw(ID3D11DeviceContext* pContext, ID3D11PixelShader* pShader,
	std::initializer_list<ID3D11RenderTargetView*> targets, UINT width, UINT height,
	std::initializer_list<ID3D11ShaderResourceView*> inputs, const float* constants, size_t count)
{
	m_Pass.Draw(pContext, m_pInputLayout, m_pVertexShader, pShader, targets, width, height, inputs,
		{ m_pSamplerPoint, m_pSamplerLinear }, constants, count);
}

void CDlssStabilizer::PrepareMotion(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pInput)
{
	if (!m_width || m_bSteadyingOnly || !pContext || !pInput) {
		return;
	}
	CMotionStage::Work work;
	work.bClean = m_FlowSettings.snap;
	work.bCut = m_FlowSettings.cutDetect;
	m_Stage.Measure(pContext, pInput, work);

	// Its slots drawn now, as they always were: the measuring tools read them at once.
	CMotionStage::Output raw;
	raw.kind = CMotionStage::Kind::Raw;
	raw.width = m_width;
	raw.height = m_height;
	CMotionStage::Output cleaned = raw;
	cleaned.kind = CMotionStage::Kind::Cleaned;
	cleaned.bCut = m_FlowSettings.cutDetect;
	if (!m_bMotionOnly || !m_FlowSettings.snap) {
		m_Stage.Vectors(pContext, kRawSlot, raw);
	}
	if (m_FlowSettings.snap) {
		m_Stage.Vectors(pContext, kVectorsSlot, cleaned);
	}
}

void CDlssStabilizer::Stabilize(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pInput,
	ID3D11ShaderResourceView* pNetwork, float strength, bool bNewPicture)
{
	if (m_bSteadyingOnly || m_bMotionOnly) {
		return;
	}
	Stabilize(pContext, pInput, pNetwork, strength, bNewPicture,
		m_Stage.VectorsView(kRawSlot), m_Stage.SlotConfidence(kRawSlot), m_Stage.HaveMotion());
}

void CDlssStabilizer::Stabilize(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pInput,
	ID3D11ShaderResourceView* pNetwork, float strength, bool bNewPicture,
	ID3D11ShaderResourceView* pMotion, ID3D11ShaderResourceView* pConfidence, bool bHaveMotion)
{
	if (!m_width || !pContext || !pInput || !pNetwork || m_bMotionOnly || !m_pPSStabilize) {
		return;
	}

	// A new picture reads the last history and input and writes the other slots.
	// A redraw reads what its picture read and rewrites that picture's slots, so
	// both move on with the pictures only.
	const bool bAdvance = bNewPicture || !m_bHaveResult;
	if (bAdvance) {
		m_bLastReset = !m_bHistoryValid || !bHaveMotion || !pMotion;
	}
	const int iRead     = bAdvance ? m_iHistory : 1 - m_iHistory;
	const int iPrevious = bAdvance ? m_iInput : 1 - m_iInput;

	const float constants[8] = {
		1.0f - 0.75f * std::clamp(strength, 0.0f, 1.0f),     // weight of the current frame where trusted
		kTolerance,
		0.0f,
		kReprojection,
		m_bLastReset ? 1.0f : 0.0f,                           // no history for this picture
		0.0f,                                                 // EFFECT: only out - in is steadied
		0.0f,
		0.0f
	};

	Draw(pContext, m_pPSStabilize, { m_History[1 - iRead].pRenderTarget, m_pResultTarget }, m_width, m_height,
		{ pInput, pNetwork, m_History[iRead].pShaderResource, pMotion, m_Input[iPrevious].pShaderResource,
		  pConfidence },
		constants, std::size(constants));

	// This input is the previous one for the next picture's reprojection check.
	const int iStore = 1 - iPrevious;
	CComPtr<ID3D11Resource> pInputResource;
	pInput->GetResource(&pInputResource);
	if (pInputResource) {
		pContext->CopyResource(m_Input[iStore].pTexture, pInputResource);
	}

	m_iHistory = 1 - iRead;
	m_iInput = iStore;
	m_bHistoryValid = true;
	m_bHaveResult = true;
}
