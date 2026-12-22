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

#include <cstdint>
#include <initializer_list>
#include <string>
#include "DX11Helper.h"
#include "DLSS/DlssOpticalFlow.h"
#include "DLSS/DlssPass.h"
#include "Cadence/SceneCut.h"

// CMotionStage
//
// The motion of every picture, measured once, for everything that wants it: DLSS 5 NR and
// its stabilizer, DLSS Super Resolution, the DLAA Picture cleaner, and the pictures made for
// the cadence slips. Each of them used to run NVIDIA Optical Flow of its own -- two at once
// with DLSS 5 NR and DLSS SR together, each with its own global motion and the second with
// a scene cut detector of its own, and the cadence slips a third detector on the finished
// picture.
//
// The renderer measures the first picture of its chain that is in RGB, before DLSS 5 NR and
// before anything enlarges it: measured there and scaled up, the motion is as good as
// measured on the enlarged picture, for less (tools/dlssnr_probe/FG_BENCH.md). What one
// measurement gives:
//   - Optical Flow on a frame of the picture's luma (PASS 0 of ps_dlss_stabilize.hlsl);
//   - with Work::bClean, the picture's global motion, refined on the flow frames, and the
//     blocks drawn to it and steadied (PASS 4), as DLSS SR and DLSS 5 NR are given them;
//   - with Work::bCut, whether the picture opens a new shot (cs_dlss_scene_cut.hlsl).
// Each consumer then takes it in its own shape and at its own size (Vectors): the raw
// vectors and the trust in them (PASS 1), which the stabilizer and a picture made between
// two want; or the cleaned ones (PASS 3), which each DLSS step takes unless told otherwise
// (Settings_t::iMotionSR, iMotionNR, iMotionDlaa), the DLAA's proved a second time where another
// step takes them unproved (Work::strictProof), sent out of the picture on a cut for DLSS SR and
// the DLAA and not for DLSS 5 NR, whose network leaves no trail at one. A consumer whose picture is the stage's turned, flipped or
// cut by a window (Place) gets them through a view of its own (ps_motion_view.hlsl), and so do
// raw vectors sent out on a cut.
//
// Where Optical Flow cannot run, the cut is still had, without the global motion (CSceneCut,
// MeasureCutOnly), and the vectors are zero.
//
// CDlssStabilizer, on its own, keeps a stage of its own with one consumer: what the
// measuring tools build, and what they measured before the stage was shared.

class CMotionStage
{
public:
	// How Optical Flow runs, and how its vectors are cleaned. The defaults are what the
	// stabilizer was measured with; DLSS Super Resolution needs finer vectors (--tsrq).
	struct FlowSettings {
		float flowFactor = 0;                                 // working pixels per flow pixel, 1 to 4, 1.5 for two thirds; 0: about 540 lines
		UINT gridSize = 4;                                    // flow pixels per vector
		NV_OF_PERF_LEVEL perfLevel = NV_OF_PERF_LEVEL_MEDIUM;
		bool bidirectional = true;                            // backward flow and cost feed the confidence map
		bool cost = true;
		bool temporalHints = true;                            // the engine starts from the last picture's flow
		UINT flowBlur = 0;                                    // working pixels the flow frame's box reaches beyond its own
		// Motion only, for DLSS Super Resolution: each block drawn to the picture's
		// global motion where it lies within the noise of it (PASS 3 of
		// ps_dlss_stabilize.hlsl, after cs_dlss_global_motion.hlsl).
		bool  snap     = false;
		float snapLow  = 0.5f;                                // working pixels from the global motion where a block starts to keep its vector
		float snapHigh = 1.0f;                                // and where it keeps it whole
		int   snapGate = 0;                                   // 0: by distance; 1: by confidence; 2: only far and trusted blocks
		float snapDeadZone = 0.0f;                            // a global motion shorter than this, working pixels, is none
		int   globalRefine = 0;                               // with snap: Gauss-Newton steps refining the global motion on the
		                                                      // flow frames (cs_dlss_global_refine.hlsl); 0: none
		float globalNear   = 1.0f;                            // and the flow pixels a block's own vector may lie from it to take part
		float globalRobust = 0.0f;                            // and groups past this times the median residual left out; 0: none
		float globalBlur   = 0.0f;                            // and both frames blurred first by a Gaussian of this many flow pixels; 0: not
		int   globalModel  = 0;                               // and what it models: 0 a translation; 1 a translation, a zoom
		                                                      // and a rotation about the centre (GetGlobalMotion)
		bool  cutDetect    = false;                           // with snap: on a cut (cs_dlss_scene_cut.hlsl) every vector leaves the
		                                                      // picture, so that DLSS drops the history of the shot before
		// What keeps its own vector: the mean of the trusted blocks around it that move
		// alike, then a blend with the same content one picture earlier (PASS 4).
		int   vectorRadius   = 0;                             // blocks on each side; 0: none
		float vectorSigma    = 1.0f;                          // working pixels: how alike two vectors must be
		float vectorTemporal = 1.0f;                          // weight of this picture's vector; 1: the last one is not used
		int   vectorShift = 0;                                // mean shift steps toward the motion the window shares; 0: none
		float vectorSupportLow  = 0.1f;                       // with vectorShift: the share of the window that must agree to begin keeping
		float vectorSupportHigh = 0.3f;                       // and to keep whole
		int   vectorRefine  = 0;                              // halving search steps on the frames around a kept vector; 0: none
		float vectorReach   = 4.0f;                           // flow pixels on each side of the block centre the search compares
		float vectorTexture = 0.02f;                          // the least luma deviation of that window for a search
		float vectorEvidence = 2.0f;                          // with vectorShift: trusted blocks' worth that must share a motion
		float vectorProof   = 0.0f;                           // with vectorRefine: how many times worse the global motion must match
		                                                      // the frames than a kept vector for it to stay kept whole; 0: not asked
		bool operator==(const FlowSettings&) const = default;
	};

	// What a picture's measurement goes on to: the global motion and the blocks for the
	// cleaned vectors (needs FlowSettings::snap), and the cut test (needs cutDetect too).
	// strictProof, with bClean: the blocks drawn a second time, each kept vector proved as
	// FlowSettings::vectorProof proves it, for Kind::Strict -- unless the settings prove them
	// already, when the cleaned vectors are those.
	struct Work {
		bool bClean = false;
		bool bCut = false;
		float strictProof = 0.0f;
	};

	// RawBack: the raw vectors the other way, from a pixel of the picture before to where it is
	// now, out of the same measurement (PASS 1 on the engine's backward flow, which needs
	// FlowSettings::bidirectional), with the trust in them; never sent out of the picture. What
	// Edge Aegis checks EchoFG's Camera + raw against. Strict: the cleaned vectors with each
	// kept vector proved (Work::strictProof), as the DLAA has them, for a consumer that wants
	// them while another keeps the cleaned ones -- DLSS 5 NR's network beside the Picture cleaner.
	enum class Kind { Raw, Cleaned, RawBack, Strict };

	// Where a consumer's picture lies in the stage's: its pixel (x, y), from the corner, is
	// the stage's (m[0] x + m[1] y + m[2], m[3] x + m[4] y + m[5]). Not mapped: the stage's
	// whole picture at another size, nothing turned, flipped or cut, which PASS 1 and PASS 3
	// draw at once.
	struct Place {
		bool bMapped = false;
		float m[6] = { 1, 0, 0, 0, 1, 0 };
		bool operator==(const Place&) const = default;

		// The consumer's w x h pixels covering clip, a part of dst, where the stage's
		// stageW x stageH picture is drawn whole, turned by rotation (0, 90, 180, 270) and
		// flipped as the renderer's FillVertices does. Not mapped when that is only a scale.
		static Place Of(UINT stageW, UINT stageH, const RECT& dst, const RECT& clip, UINT w, UINT h, int rotation, bool bFlip);
	};

	// One consumer's vectors: RG16F, its own pixels, current -> previous.
	struct Output {
		Kind kind = Kind::Raw;
		UINT width = 0, height = 0;
		bool bCut = false;        // every vector leaves the picture on a cut (raw ones through a view)
		bool bShared = true;      // shared with the DLSS device
		Place place;
		bool bConfidence = false; // with the raw kinds, the trust in them beside them (Vectors' ppConfidence), which only
		                          // the stabilizer reads: a byte a pixel, and its write
		bool operator==(const Output&) const = default;
	};
	static constexpr int kSlots = 6;   // consumers at once, each in a slot of its own

	~CMotionStage() { Release(); m_CutOnly.Release(); }

	// Optical Flow for pictures of width x height and these settings; nothing if they
	// already match. Optical Flow that cannot start leaves the stage made, measuring
	// nothing, and GetStatusLine() says why. The renderer's input layout, vertex shader and
	// samplers are used for every pass and must outlive this object's resources.
	HRESULT Create(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, UINT width, UINT height,
		ID3D11InputLayout* pInputLayout, ID3D11VertexShader* pVertexShader,
		ID3D11SamplerState* pSamplerPoint, ID3D11SamplerState* pSamplerLinear, const FlowSettings& flow);
	void Release();
	bool Matches(UINT width, UINT height, const FlowSettings& flow) const;
	bool IsCreated() const { return m_width != 0; }
	UINT Width() const { return m_width; }
	UINT Height() const { return m_height; }

	// The next picture follows nothing: a seek, a new session.
	void Reset();

	// A new picture, width x height: its motion against the previous one, and what work
	// asks for after it. id names the picture for ReadCut.
	void Measure(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pInput, const Work& work, uint64_t id = 0);

	// Where Optical Flow does not run: only whether pPicture (w x h, encoding 0 SDR, 2 PQ)
	// opens a shot, against the picture given before, without the global motion.
	bool MeasureCutOnly(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pPicture,
		UINT w, UINT h, UINT encoding, float whiteNits, uint64_t id);
	// That test's own resources, which Release leaves: the cadence slips may still want it
	// while nothing else wants Optical Flow.
	void ResetCutOnly() { m_CutOnly.Reset(); }
	void ReleaseCutOnly() { m_CutOnly.Release(); }

	// 1 when picture id opens a shot, 0 when not, -1 when the GPU has not said yet or the
	// picture was not tested. state, when given, gets the detector's 16 values.
	int ReadCut(ID3D11DeviceContext* pContext, uint64_t id, float* state = nullptr);

	// The consumer in slot's vectors for the last new picture, drawn the first time they
	// are asked for after it and kept for its redraws; a slot asked with another Output
	// gets them made anew. Null while Optical Flow is not running. Zero where no flow
	// exists yet. ppConfidence: with Output::bConfidence, the trust in them (R8, its size).
	ID3D11Texture2D* Vectors(ID3D11DeviceContext* pContext, int slot, const Output& output,
		ID3D11ShaderResourceView** ppConfidence = nullptr);
	// The slot made for output now, its vectors zero, without drawing anything.
	HRESULT Want(int slot, const Output& output) { return (slot >= 0 && slot < kSlots) ? EnsureSlot(m_slots[slot], output) : E_INVALIDARG; }
	// The slot's vectors made zero, and drawn again for the same picture when Vectors is next
	// asked for them, the same to the bit: for a network that is run on its last picture once
	// more, whose own history is that picture already.
	void Still(ID3D11DeviceContext* pContext, int slot);
	// What the slot holds, as it is: null while Optical Flow is not running.
	ID3D11Texture2D* SlotTexture(int slot) const { return (m_bFlow && slot >= 0 && slot < kSlots) ? m_slots[slot].tex.pTexture.p : nullptr; }
	ID3D11ShaderResourceView* SlotConfidence(int slot) const { return (slot >= 0 && slot < kSlots) ? m_slots[slot].confidence.pShaderResource.p : nullptr; }
	// What the slot was made for; an Output of nothing when it holds nothing.
	Output SlotOutput(int slot) const { return (slot >= 0 && slot < kSlots && m_slots[slot].tex.pTexture) ? m_slots[slot].output : Output{}; }
	ID3D11ShaderResourceView* VectorsView(int slot) const;
	void ReleaseSlot(int slot);

	// With Work::bClean, the picture's global motion as the last new picture measured it:
	// RGBA32F 2x1, [0] x and y at the flow frame's centre and the median distance of the
	// blocks to it in flow pixels, w the number of blocks; [1] x and y the zoom and rotation
	// about the centre, flow pixels at half the frame's height, zero unless
	// FlowSettings::globalModel (cs_dlss_global_refine.hlsl). Null otherwise.
	ID3D11Texture2D* GetGlobalMotion() const { return m_pGlobalMotion; }
	// With Work::bCut, what cs_dlss_scene_cut.hlsl said of the last new picture: R32F, [0]
	// 1 on a cut, [1] the histogram distance, [2] the residual, [3] its ratio to the
	// pictures before, [14] the median correlation, [15] the share of groups it is over.
	ID3D11Buffer* GetCutState() const { return m_pCutState; }
	bool CutMeasured() const { return m_bCutMeasured; }   // the last Measure wrote it
	float GetFlowFactor() const { return m_flowFactor; }  // working pixels per flow pixel
	// With Work::bClean, PASS 4's blocks for the last new picture: RGBA32F, one pixel per
	// vector block, xy the block's own vector in flow pixels, z how much of it it keeps.
	ID3D11Texture2D* GetBlockField() const { return m_BlockField[m_iBlockField].pTexture; }
	const CDlssOpticalFlow& GetFlow() const { return m_Flow; }   // the engine's own output, for the harness

	bool HasFlow() const { return m_bFlow; }            // Optical Flow is running
	bool HaveMotion() const { return m_bHaveMotion; }   // and the last new picture got a flow
	const std::wstring& GetStatusLine() const { return m_status; }   // the engine's
	const FlowSettings& Settings() const { return m_FlowSettings; }

	// How many times Optical Flow ran on the last new picture: one, or none.
	unsigned MeasuredOnLast() const { return m_measuredOnLast; }
	uint64_t Pictures() const { return m_pictures; }    // new pictures measured since Create

private:
	using Target = CPassTarget;

	struct Slot {
		Output output;
		Tex2D_t tex;                                   // RG16F
		CComPtr<ID3D11RenderTargetView> pTarget;
		Target confidence;                             // R8, Kind::Raw and RawBack, where it was asked for
		uint64_t drawnFor = 0;                         // the picture they were drawn for; 0: none yet
	};

	HRESULT CreateResources(ID3D11Device* pDevice, const FlowSettings& flow);
	HRESULT EnsureSlot(Slot& slot, const Output& output);
	HRESULT EnsureBase(Kind kind, bool bCut);
	void MeasureGlobalMotion(ID3D11DeviceContext* pContext, bool bCut);
	void DrawRaw(ID3D11DeviceContext* pContext, ID3D11RenderTargetView* pMotion, ID3D11RenderTargetView* pConfidence, UINT w, UINT h,
		bool bBackward = false);
	void DrawCleaned(ID3D11DeviceContext* pContext, ID3D11RenderTargetView* pMotion, UINT w, UINT h, bool bCut, bool bStrict = false);
	// The blocks Kind::Strict is drawn from: the second PASS 4's, or the cleaned ones when the
	// settings prove them already.
	ID3D11ShaderResourceView* StrictBlocks() const;
	void DrawView(ID3D11DeviceContext* pContext, Slot& slot);
	void Draw(ID3D11DeviceContext* pContext, ID3D11PixelShader* pShader,
		std::initializer_list<ID3D11RenderTargetView*> targets, UINT width, UINT height,
		std::initializer_list<ID3D11ShaderResourceView*> inputs, const float* constants, size_t count);

	CComPtr<ID3D11Device>      m_pDevice;
	CComPtr<ID3D11PixelShader> m_pPSFlowFrame;
	CComPtr<ID3D11PixelShader> m_pPSFlowMotion;
	CComPtr<ID3D11PixelShader> m_pPSSnapMotion;
	CComPtr<ID3D11PixelShader> m_pPSBlockMotion;
	CComPtr<ID3D11PixelShader> m_pPSView;
	CComPtr<ID3D11ComputeShader>       m_pCSGlobalMotion;
	CComPtr<ID3D11Texture2D>           m_pGlobalMotion;       // RGBA32F 2x1, see GetGlobalMotion
	CComPtr<ID3D11ShaderResourceView>  m_pGlobalMotionView;
	CComPtr<ID3D11UnorderedAccessView> m_pGlobalMotionTarget;
	CComPtr<ID3D11ComputeShader>       m_pCSRefineStep;       // FlowSettings::globalRefine: its two passes
	CComPtr<ID3D11ComputeShader>       m_pCSRefineSolve;
	CComPtr<ID3D11ComputeShader>       m_pCSRefineBlur;       // FlowSettings::globalBlur
	CComPtr<ID3D11Texture2D>           m_pRefineFrame[3];     // R32F, flow size: the two frames blurred, by turns, and one direction of it
	CComPtr<ID3D11ShaderResourceView>  m_pRefineFrameView[3];
	CComPtr<ID3D11UnorderedAccessView> m_pRefineFrameTarget[3];
	int      m_iBlurred = 0;                                  // m_pRefineFrame's that was blurred last
	uint64_t m_blurredFor = 0;                                // and the picture it is, of m_pictures; 0: none
	CComPtr<ID3D11Texture2D>           m_pRefinePartial[4];   // RGBA32F, a pixel per 16 x 16 group of the flow frame;
	CComPtr<ID3D11ShaderResourceView>  m_pRefinePartialView[4];   // the last two for FlowSettings::globalModel
	CComPtr<ID3D11UnorderedAccessView> m_pRefinePartialTarget[4];
	CComPtr<ID3D11ComputeShader>       m_pCSSceneSums;        // the cut test: its two passes
	CComPtr<ID3D11ComputeShader>       m_pCSSceneCut;
	CComPtr<ID3D11Buffer>              m_pCutState;           // R32F x 16, see GetCutState
	CComPtr<ID3D11ShaderResourceView>  m_pCutStateView;
	CComPtr<ID3D11UnorderedAccessView> m_pCutStateTarget;
	bool m_bCutStateStale = true;                             // to clear before the next picture: a reset, a new session
	bool m_bGlobalStale = true;                               // the same for the global motion: its zoom is the next one's start
	bool m_bCutMeasured = false;
	bool m_bCleaned = false;                                  // the last new picture's blocks were drawn (PASS 4)
	struct CutSlot {
		CComPtr<ID3D11Buffer> pStaging;
		uint64_t id = 0;
		bool bPending = false;
	};
	static constexpr int kCutSlots = 3;
	CutSlot m_cutSlots[kCutSlots];
	int m_nextCutSlot = 0;
	CSceneCut m_CutOnly;                                      // where Optical Flow does not run
	CQuadPass                  m_Pass;   // the constants and the quad every pass draws with

	Target  m_BlockField[2];             // RGBA32F, a pixel per vector block: PASS 4, this picture and the last
	Target  m_StrictField[2];            // the same, PASS 4 again with Work::strictProof
	int     m_iStrictField = 0;
	bool    m_bStrictHistory = false;    // m_StrictField[m_iStrictField] is the picture just before this one
	bool    m_bStrictDrawn = false;      // the last new picture's strict blocks were drawn
	Slot    m_slots[kSlots];
	// What a mapped consumer's view is drawn from: the stage's own size.
	Target  m_BaseRaw, m_BaseRawConfidence;   // RG16F, R8
	Target  m_BaseCleaned[2];                 // RG16F: not sent out on a cut, sent out
	Target  m_BaseRawBack, m_BaseRawBackConfidence;   // RG16F, R8
	Target  m_BaseStrict[2];                  // RG16F: not sent out on a cut, sent out
	uint64_t m_baseDrawnFor[6] = {};          // raw, cleaned, cleaned with the cut, raw backward, strict, strict with the cut

	CDlssOpticalFlow m_Flow;

	// The renderer's objects.
	ID3D11InputLayout*  m_pInputLayout   = nullptr;
	ID3D11VertexShader* m_pVertexShader  = nullptr;
	ID3D11SamplerState* m_pSamplerPoint  = nullptr;
	ID3D11SamplerState* m_pSamplerLinear = nullptr;

	UINT   m_width  = 0;
	UINT   m_height = 0;
	UINT   m_failedWidth  = 0;   // the last size Create could not make
	UINT   m_failedHeight = 0;
	float  m_flowFactor = 1;
	bool   m_bFlow        = false;
	FlowSettings m_FlowSettings;

	int  m_iBlockField   = 0;       // m_BlockField slot the last new picture wrote
	bool m_bBlockHistory = false;   // and it is the picture just before this one
	bool m_bHaveMotion   = false;
	uint64_t m_pictures = 0;
	unsigned m_measuredOnLast = 0;

	std::wstring m_status;
};
