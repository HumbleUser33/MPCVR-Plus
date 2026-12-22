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
#include <d3d11.h>
#include <cstdint>
#include <string>
#include "../echo/EchoSynth11.h"

// COccSynth11: OccFG, a frame generator of its own beside EchoFG, to be measured against it.
// It runs EchoFG's analysis as CEchoSynth11 does -- EchoStorm's passes, the very shaders EchoFG
// loads, in the same order with the same constants -- on buffers of its own, and draws the
// picture with a pass of its own (Shaders/d3d11/cs_occ_synth.hlsl says what it does): a point
// one frame does not show is taken from the frame that does, where EchoFG blends the two.
// Nothing of EchoFG is changed or shared but its compiled shaders.
//
// The passes that depend on the pair alone are kept from one picture made to the next of the
// same pair (a pair key the caller gives): the passes for each picture never write what they
// leave, so a picture made from them is the same to the bit.
//
// Measured on the bench (tools/dlssnr_probe/FG_BENCH.md, 8 December 2026), it does no better than
// EchoFG on film, with any source or Edge Aegis. It was in the frame generation's list for a while,
// to be judged by eye, and left it when the eye said the same (FRAMEGEN_OccFGRetired): it is the
// bench's alone.
//
// The shaders bind fourteen UAVs, which takes feature level 11_1; Init says no below it.
class COccSynth11
{
public:
	// What the drawing pass does (the flags of cs_occ_synth.hlsl). None: EchoFG's Synth.
	enum : uint32_t {
		kOutside = 1,    // a sample outside its frame: the other frame's
		kSide = 2,       // a point seen from one frame only where that costs less
		kBackward = 4,   // the frame before's motion from the field given the other way, else from the splats
		kWide = 8,       // the two samples' disagreement over five, 1.5 px apart
		kMore = 16,      // more candidates than the cells' vectors
		kFlip = 32,      // (a check of the rule) the other frame than the one the rule takes
		kNext = 64,      // what the frame now shows and the frame before does not: its motion from the picture after
		kPrev = 128,     // what the frame before shows and the frame now does not: its motion from the picture before
		kSideCheck = 256,   // and only where the picture either side shows the point too, by its own field
		kLayer = 512,       // the background a subject uncovers laid over the picture, from the frame now, with its motion:
		kLayerCam = 1024,   //   the camera's (pCamera),
		kLayerFar = 2048,   //   or the background's beyond the trail, else the picture after's (pNext)
		kShow = 4096,       // (a look, not a rule) the decisions as colours
		kSure = 8192,       // one frame alone only where the picture either side says the point is hidden in the other
	};
	struct Rule {
		uint32_t flags = kOutside | kSide | kBackward;
		float tau = 60.0f;    // the price of a point seen from one frame (EchoFG's disagreement, 0-765 a sample)
		float kappa = 8.0f;   // a pixel of a field's disagreement, in the same units
		float ramp = 20.0f;   // from both frames to one over this much of the margin between the two costs; 0 at once
		float cap = 1.0f;     // at most this much of one frame where both have the point (1: the frame whole)
	};

	~COccSynth11() { Release(); }
	bool Init(ID3D11Device* pDevice);
	void Release();
	bool IsReady() const { return m_pDraw != nullptr; }

	// The analysis cells, as CEchoSynth11's: 1, 2 or 4 pixels; taken at the next Ensure.
	void SetAnalysisScale(uint32_t scale) { m_wantScale = scale <= 1 ? 1 : scale >= 4 ? 4 : 2; }
	uint32_t AnalysisScale() const { return m_scale; }

	bool Ensure(ID3D11Device* pDevice, uint32_t w, uint32_t h);

	// The picture at time t between pBefore (0) and pNow (1), into pOut, as CEchoSynth11::Make,
	// and: pBackward, the motion the other way round (RG16F pixel vectors from pBefore to pNow:
	// before(x) ~ now(x + w)), null where there is none -- kBackward is then dropped and the
	// splats stand for it; pairKey, the same for every picture made of one pair and its motion,
	// 0 to keep nothing. For kNext, pNext: pNow's motion to the picture after the pair (now(x) ~
	// next(x + n)); for kPrev, pPrev: pBefore's since the picture before it (before(x) ~ prev(x + p));
	// each flag dropped where its field is null. For kSideCheck, the same two measurements' fields the
	// other way round: pNextBack, next(x) ~ now(x + m), and pPrevBack, prev(x) ~ before(x + r); the flag
	// dropped where one the other flags want is null. For kLayerCam, pCamera: the camera's motion, as
	// pMotion; kLayer is dropped where the motion it is to take is not given, and without pBackward.
	bool Make(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pBefore, ID3D11ShaderResourceView* pNow,
		ID3D11ShaderResourceView* pMotion, ID3D11ShaderResourceView* pBackward, ID3D11UnorderedAccessView* pOut, float t,
		uint32_t encoding, float whiteNits, float soften, float grain, const Rule& rule, uint64_t pairKey,
		ID3D11ShaderResourceView* pNext = nullptr, ID3D11ShaderResourceView* pPrev = nullptr,
		ID3D11ShaderResourceView* pNextBack = nullptr, ID3D11ShaderResourceView* pPrevBack = nullptr,
		ID3D11ShaderResourceView* pCamera = nullptr);
	// The pair's passes are made again at the next Make, whatever its key.
	void Forget() { m_pairKey = 0; }

	const std::wstring& Status() const { return m_status; }

	// For the harness's profile, as CEchoSynth11's: the entry is EchoFG's for its passes (CEchoSynth11::Entry),
	// kDrawEntry for the drawing pass.
	static constexpr int kDrawEntry = 50;
	static void (*s_passHook)(ID3D11DeviceContext* pContext, int entry, bool bEnd);

private:
	static constexpr int kBuffers = 13;
	enum Pass { Clear, Err0, Box5, ErrA, Splat, Hyp1, Hyp2, Holes, GrainStat, PassCount };

	void ReleaseBuffers();

	CComPtr<ID3D11ComputeShader> m_pCS[PassCount];
	CComPtr<ID3D11ComputeShader> m_pDraw;
	CComPtr<ID3D11Buffer> m_pConstants, m_pRule;
	CComPtr<ID3D11SamplerState> m_pLinear;
	CEchoViews m_views;
	CComPtr<ID3D11Buffer> m_pBuf[kBuffers];
	CComPtr<ID3D11UnorderedAccessView> m_pBufUav[kBuffers];
	uint32_t m_seed = 0;
	uint32_t m_wantScale = 2, m_scale = 2;
	uint32_t m_w = 0, m_h = 0, m_aw = 0, m_ah = 0;
	// what the pair's passes were last made for
	uint64_t m_pairKey = 0;
	ID3D11ShaderResourceView* m_pairBefore = nullptr;
	ID3D11ShaderResourceView* m_pairNow = nullptr;
	ID3D11ShaderResourceView* m_pairMotion = nullptr;
	uint32_t m_pairEncoding = 0;
	float m_pairWhite = 0;
	bool m_bPairGrain = false;
	std::wstring m_status;
};
