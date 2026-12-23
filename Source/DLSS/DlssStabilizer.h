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

#include <initializer_list>
#include <string>
#include "DX11Helper.h"
#include "DlssOpticalFlow.h"
#include "GpuPass.h"
#include "Motion/MotionStage.h"

// CDlssStabilizer
//
// Steadies DLSS 5 NR over time without touching the network. Only its change to
// the picture, output - input, is filtered over time and then added to the current
// frame, so the video itself is never delayed -- the EFFECT variant of
// Shaders/d3d11/ps_dlss_stabilize.hlsl. The history is clamped to the current
// neighbourhood, so a wrong motion estimate cannot drag old content far.
//
// Motion comes from NVIDIA Optical Flow, on the picture reduced by a whole factor:
// the history follows the picture, so moving areas are steadied too. Where Optical
// Flow cannot run, nothing is steadied and GetStatusLine() says why. The shader
// detector that used to stand in, and steadied only what stood still, is gone.
//
// Measured in tools/dlssnr_probe --tstab on real pictures with known motion: plain
// DLSS shows 1.14x to 1.33x the low-frequency flicker of its input, a moving object
// up to 2.18x its own; with Optical Flow 1.01x to 1.05x and 1.13x, with the whole
// effect kept (RTX 4060).
//
// Two ways to have it. On its own (Create), it measures its motion with a CMotionStage of
// its own -- the way the measuring tools build it, and the way the renderer did until the
// motion was shared. Or it only steadies (CreateSteadying), and is given its motion from
// the renderer's stage, measured once for every consumer.

class CDlssStabilizer
{
public:
	// How Optical Flow runs (CMotionStage::FlowSettings). The defaults are what the
	// stabilizer was measured with; DLSS Super Resolution needs finer vectors (--tsrq).
	using FlowSettings = CMotionStage::FlowSettings;

	// What DLSS Super Resolution runs with, measured in tools/dlssnr_probe
	// --tsrstill. Raw, the vectors made a still background shimmer half as much again
	// as exact ones, left the grain along the frame's edges, and made a moving subject
	// shimmer six times as much. Here each block climbs to the motion the
	// trusted blocks around it share, keeps it if enough of them do and it lies more
	// than 0.75 to 1.5 pixels from the global motion, has it searched again on the
	// frames themselves, and blends with where the same content was one picture
	// earlier; everything else takes the global motion. That is the median of the
	// trusted blocks, refined on the flow frames with what moves on its own left out,
	// and taken as it is however small: a film weaves, and a wall that moves half a
	// pixel and is told it did not shimmered more than the source itself (--tsrclip).
	// The vectors the Motion vectors group called Cleaned, the base of the two below; the
	// bench's.
	static FlowSettings ForDlssSR();

	// The same with the global motion refined on the flow frames blurred, and as a camera
	// that zooms and turns as well: the lists' Camera (MOTION_VEC_Camera, the Auto of DLSS SR's
	// and DLSS 5 NR's), and the field under EchoFG's Camera + raw (MOTION_MADE_Merged).
	static FlowSettings ForDlssCamera();

	// The DLAA's Auto, the Picture cleaner's and DLSS SR's at a ratio of one: the camera
	// model's, and a kept vector proved on the frames (FlowSettings::vectorProof), "camera,
	// strict" in the statistics. Grain made 5 to 9 %
	// of a background that only follows the camera keep a motion of its own, 2 pixels off,
	// and cost the cleaning 0.3 to 1.2 dB; proved, 0.3 to 0.6 % do (--tdlaa). Not DLSS SR's as
	// it enlarges: under heavy white grain the proof changes its mind from picture to picture,
	// and DLSS SR's still frames lost up to 1.5 dB enlarging twice (--tsrstill).
	static FlowSettings ForDlaaCleaner();

	// What DLSS 5 NR's stabilizer runs with: Optical Flow on the working picture
	// divided by factor (0: about 540 lines), its flow frame unblurred as the
	// stabilizer was measured with, and the vectors the network is given cleaned the
	// way DLSS SR's are. With them the network keeps 14 to 27 % more of its effect and
	// shimmers less than the source itself, a moving object included, leaving behind
	// one what exact vectors leave; the raw vectors steadied less, most on a film that
	// weaves (--tstab, --tsrclipnr).
	// The stabilizer itself still warps its history with PASS 1's raw motion, as it
	// was measured with.
	static FlowSettings ForDlssNR(float factor);

	// On its own: everything for a working size and these settings; nothing if they
	// already match. Optical Flow that cannot start leaves the object made, steadying
	// nothing, and GetStatusLine() says why. The renderer's input layout, vertex
	// shader and samplers are used for every pass and must outlive this object's
	// resources.
	//
	// bMotionOnly builds the Optical Flow vectors and nothing else, for DLSS Super
	// Resolution: no history, no result. Stabilize then does nothing, and
	// GetMotionVectors() is null while Optical Flow is down.
	HRESULT Create(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, UINT width, UINT height,
		ID3D11InputLayout* pInputLayout, ID3D11VertexShader* pVertexShader,
		ID3D11SamplerState* pSamplerPoint, ID3D11SamplerState* pSamplerLinear,
		bool bMotionOnly = false, const FlowSettings& flow = FlowSettings());
	void Release();

	bool Matches(UINT width, UINT height, bool bMotionOnly = false, const FlowSettings& flow = FlowSettings()) const;
	bool IsCreated() const { return m_width != 0; }

	// Steadying only, at a working size, its motion given to Stabilize from a stage
	// shared with others. bPicture false: the steadied change alone (GetEffect), for whoever
	// carries it onto another picture, and no GetResult.
	HRESULT CreateSteadying(ID3D11Device* pDevice, UINT width, UINT height,
		ID3D11InputLayout* pInputLayout, ID3D11VertexShader* pVertexShader,
		ID3D11SamplerState* pSamplerPoint, ID3D11SamplerState* pSamplerLinear, bool bPicture = true);
	bool MatchesSteadying(UINT width, UINT height, bool bPicture = true) const {
		return m_bSteadyingOnly && m_width == width && m_height == height && m_pPSStabilize && bPicture == (m_pResultTarget != nullptr);
	}

	// The next picture starts over: a seek, a new session.
	void Reset();
	// The history by Catmull-Rom, before Create: the bench's, which runs both in one process.
	void SetSharpHistory(bool bSharp) { m_bSharpHistory = bSharp; }

	// On its own, a new picture: its motion against the previous one. Call before DLSS,
	// so the vectors can reach the network as well.
	void PrepareMotion(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pInput);

	// On its own, the vectors DLSS is given, DLSSNR.MVec or DLSS SR's: RG16F,
	// working-size pixels, current -> previous, shared with the DLSS device. With
	// FlowSettings::snap, the blocks drawn to the global motion (PASS 4 and PASS 3);
	// without, PASS 1's raw motion. Null while Optical Flow is not running. Zero where no
	// flow exists yet.
	ID3D11Texture2D* GetMotionVectors() const;
	// On its own and not motion only, PASS 1's raw motion the history is warped with.
	ID3D11Texture2D* GetRawMotion() const { return m_bSteadyingOnly ? nullptr : m_Stage.SlotTexture(kRawSlot); }

	// On its own, what its stage measured (CMotionStage).
	ID3D11Texture2D* GetGlobalMotion() const { return m_Stage.GetGlobalMotion(); }
	ID3D11Buffer* GetCutState() const { return m_Stage.GetCutState(); }
	bool CutMeasured() const { return m_Stage.CutMeasured(); }
	float GetFlowFactor() const { return m_Stage.GetFlowFactor(); }
	ID3D11Texture2D* GetBlockField() const { return m_Stage.GetBlockField(); }
	const CDlssOpticalFlow& GetFlow() const { return m_Stage.GetFlow(); }   // the engine's own output, for the harness

	// After DLSS: the steadied picture into GetResult(). strength 0..1, 1 being the
	// measured setting. Only a new picture moves the history on. A redraw
	// (bNewPicture false) is steadied against the same history as its picture, so
	// it shows what changed meanwhile -- another setting, a zoom after upscaling --
	// without taking a second step.
	void Stabilize(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pInput,
		ID3D11ShaderResourceView* pNetwork, float strength, bool bNewPicture);
	// Steadying only: the same, with the raw motion and the trust in it at the working
	// size (CMotionStage::Kind::Raw), and whether the picture got a flow at all.
	void Stabilize(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pInput,
		ID3D11ShaderResourceView* pNetwork, float strength, bool bNewPicture,
		ID3D11ShaderResourceView* pMotion, ID3D11ShaderResourceView* pConfidence, bool bHaveMotion);

	Tex2D_t* GetResult() { return &m_TexResult; }
	// What it added to the network's input to make that picture: the change, steadied, as the
	// next picture's history holds it (RGBA16F, rgb). Until the next Stabilize.
	ID3D11ShaderResourceView* GetEffect() const { return m_bHaveResult ? m_History[m_iHistory].pShaderResource.p : nullptr; }

	bool HasFlow() const { return m_Stage.HasFlow(); }   // on its own, Optical Flow is running: something is steadied
	const std::wstring& GetStatusLine() const { return m_status; }

private:
	static bool SharpHistoryAsked();
	UINT SteadyingShader() const;
	bool m_bSharpHistory = SharpHistoryAsked();

	using Target = CPassTarget;
	static constexpr int kRawSlot = 0;       // PASS 1, the stabilizer's own motion
	static constexpr int kVectorsSlot = 1;   // PASS 3, the vectors the network is given

	HRESULT CreateSteadyingResources(ID3D11Device* pDevice, UINT width, UINT height, bool bPicture);
	void Draw(ID3D11DeviceContext* pContext, ID3D11PixelShader* pShader,
		std::initializer_list<ID3D11RenderTargetView*> targets, UINT width, UINT height,
		std::initializer_list<ID3D11ShaderResourceView*> inputs, const float* constants, size_t count);

	CMotionStage               m_Stage;  // on its own: what measures its motion
	CComPtr<ID3D11PixelShader> m_pPSStabilize;
	CQuadPass                  m_Pass;   // the constants and the quad every pass draws with

	Target  m_History[2];                      // RGBA16F: the steadied effect; a, its picture's luma, for the reprojection check
	Tex2D_t m_TexResult;                       // RGBA16F: what the renderer shows; none where only the change is wanted
	CComPtr<ID3D11RenderTargetView> m_pResultTarget;

	// The renderer's objects.
	ID3D11InputLayout*  m_pInputLayout   = nullptr;
	ID3D11VertexShader* m_pVertexShader  = nullptr;
	ID3D11SamplerState* m_pSamplerPoint  = nullptr;
	ID3D11SamplerState* m_pSamplerLinear = nullptr;

	UINT   m_width  = 0;
	UINT   m_height = 0;
	UINT   m_failedWidth  = 0;   // the last size Create could not make
	UINT   m_failedHeight = 0;
	bool   m_bMotionOnly    = false;
	bool   m_bSteadyingOnly = false;
	FlowSettings m_FlowSettings;

	int  m_iHistory      = 0;       // m_History slot the last new picture wrote
	bool m_bHistoryValid = false;
	bool m_bHaveResult   = false;   // a new picture was steadied since the reset
	bool m_bLastReset    = true;    // and it started the history over

	std::wstring m_status;
};
