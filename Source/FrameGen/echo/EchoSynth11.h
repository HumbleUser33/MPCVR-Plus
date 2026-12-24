// SPDX-License-Identifier: MIT
// From Echo-Storm/ls-addon-manager, revision 8d3eac351d42480326290b0f8965127a630b44f2
// (engine/own_synth.*), Copyright (c) 2026 Echo-Storm and andreiday; the licence is
// EchoStorm-LICENSE.txt beside this file.
//
// CEchoSynth11: EchoStorm's frame synthesis, OwnSynth, on the Direct3D 11 device -- the
// shaders CEchoSynth runs on a Direct3D 12 queue for frame generation
// (Shaders/d3d11/cs_echo_synth.hlsl), driven here in the same order and with the same
// constants, one picture at a time. It makes the picture a cadence slip adds
// (Source/DX11VideoProcessorCadence.cpp): the film at the moment of a refresh that falls
// between two of its pictures.
//
// The marks EchoStorm accumulates from pair to pair, to keep a channel's logo where it is,
// are left out: a slip makes one picture every few seconds, and a count of marks wants
// every pair. Its grain matching, which needs no history, is kept for SDR pictures.
//
// The passes that depend on the pair alone -- its errors, the vectors onto a's cells, the
// grain's floor -- are kept from one picture made to the next of the same pair, where the
// caller names the pair (Make's pairKey): the passes for each picture never write what they
// leave, so a picture made from them is the one made from nothing, to the bit. The frame
// generation makes one to nine pictures a pair; what each after the first saves is in
// tools/dlssnr_probe/FG_BENCH.md.
//
// False, the default, is EchoFG, EchoStorm's picture to the byte. SetJudged(true) is OccFGv2, a
// generator of its own in the list since December 2026: the same synthesis with the
// vectors put right on the pair first, and each point of the picture given to the frame that shows
// it, by the passes of Shaders/d3d11/cs_echo_judge.hlsl run between EchoStorm's. Those are the
// filter's own, under its licence.
//
// The shaders bind fourteen UAVs, which takes feature level 11_1; Init says no below it.

#pragma once

#include <atlbase.h>
#include <d3d11.h>
#include <cstdint>
#include <string>
#include "../../GpuPass.h"

// The two pictures of a pair as EchoFG's matching sees them: themselves in SDR, and of an HDR
// picture its SDR view, drawn once a picture, R10G10B10A2 at its size. The picture before is the
// last pair's picture now, whose view is kept.
class CEchoViews
{
public:
	bool Init(ID3D11Device* pDevice);
	void Release();
	void ReleaseViews();
	// pictures and views: before, then now, w x h. ids: names for what the two hold, never given to
	// another picture; 0, not known: the view is drawn again. False when a view cannot be made. It
	// leaves nothing bound.
	bool Get(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* const pictures[2], const uint64_t ids[2],
		uint32_t w, uint32_t h, uint32_t encoding, float white, ID3D11ShaderResourceView* views[2]);

private:
	CComPtr<ID3D11Device> m_pDevice;
	CComPtr<ID3D11ComputeShader> m_pCS;
	CComPtr<ID3D11Buffer> m_pConstants;
	struct View {
		CComputeTex tex;
		uint64_t id = 0;
	} m_view[2];
	uint32_t m_w = 0, m_h = 0, m_encoding = 0;   // what the views are of
	float m_white = 0;
};

class CEchoSynth11
{
public:
	~CEchoSynth11() { Release(); }
	bool Init(ID3D11Device* pDevice);
	void Release();
	bool IsReady() const { return m_pCS[0] != nullptr; }

	// The analysis cells, as OwnSynth::SetAnalysisScale: 1 pixel, 2 (EchoStorm's default) or
	// 4; taken at the next Ensure.
	// Its cells, a size of vectors Make takes as well as the pictures'.
	uint32_t CellsWide() const { return m_aw; }
	uint32_t CellsHigh() const { return m_ah; }
	void SetAnalysisScale(uint32_t scale) { m_wantScale = scale <= 1 ? 1 : scale >= 4 ? 4 : 2; }
	uint32_t AnalysisScale() const { return m_scale; }
	// OccFGv2 (above), in cells of 4 pixels, and of 8 on a picture more than 2560 wide,
	// whatever SetAnalysisScale asks; taken at the next Ensure.
	void SetJudged(bool bJudged) { m_bWantJudged = bJudged; }
	bool Judged() const { return m_bJudged; }

	// Buffers for frames of this size; nothing is done when they already are.
	bool Ensure(ID3D11Device* pDevice, uint32_t w, uint32_t h);

	// The picture at time t in (0, 1) between pBefore (0) and pNow (1), into pOut.
	// pBefore, pNow: any format a shader reads as colour, w x h; pMotion: RG16F pixel
	// vectors from pNow to pBefore (CEchoFlow::Motion); pOut: a w x h texture that takes
	// typed stores. Or pMotion at the cells' size (the pictures' divided by AnalysisScale, rounded
	// up), in cells, a vector each: what the passes make of a field at the pictures' size, the mean
	// of a cell's pixels, five times a pair. encoding, whiteNits: 0 SDR, 2 HDR10, and the SDR white an HDR frame is
	// compared under; soften and grain as OwnSynth::Record. pairKey: a name the caller gives
	// the two pictures and their motion together, the same for every picture made of them and
	// never again once any of them changes, what they are or what the views hold; the pair's
	// passes are then run for its first picture only (as long as the three views, the encoding,
	// the white and whether there is grain stay the same too). 0: every pass, every picture.
	// pBackward, for OccFGv2: the motion the other way round, from pBefore to pNow, as
	// pMotion's; without it the passes begin from pMotion turned round, which costs little.
	// beforeId, nowId: names for what the two pictures hold (CEchoViews::Get), for an HDR
	// picture's view to be drawn once; 0 where the caller has none.
	bool Make(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pBefore, ID3D11ShaderResourceView* pNow,
		ID3D11ShaderResourceView* pMotion, ID3D11UnorderedAccessView* pOut, float t,
		uint32_t encoding, float whiteNits, float soften, float grain, uint64_t pairKey = 0,
		uint64_t beforeId = 0, uint64_t nowId = 0, ID3D11ShaderResourceView* pBackward = nullptr, ID3D11ShaderResourceView* pLearned = nullptr);
	// The pair's passes are run again at the next Make, whatever its key.
	void Forget() { m_pairKey = 0; }

	const std::wstring& Status() const { return m_status; }

	enum Entry { Clear, Err0, Box5, ErrA, Splat, Hyp1, Hyp2, Holes, Synth, GrainStat, EntryCount,
		MakeView = EntryCount,     // CEchoViews'
		JudgeFirst };              // and the passes of cs_echo_judge.hlsl, from Half on
	enum JudgeEntry { Half, Field, Refine, Median, FromA, Own, Keep, Judge, Weigh, Draw, Grain, JudgeCount };
	// For the harness's profile: called around each pass's dispatch, with its entry point; null
	// in the filter.
	static void (*s_passHook)(ID3D11DeviceContext* pContext, int entry, bool bEnd);

private:
	static constexpr int kBuffers = 13;   // u0 to u12, the picture after them
	static constexpr int kKept = 11;      // EchoStorm's marks, which nothing here reads; the judge's hypotheses

	void ReleaseBuffers();
	HRESULT InitJudge(ID3D11Device* pDevice);

	// What OccFGv2 keeps of a pair, and Weigh of a picture.
	struct {
		CComputeTex half[2];         // the picture before, this one
		CComputeTex field[2][2];     // this one's vectors, the other's; two in turn
		CComputeTex own[2];
		CComputeTex moves, parts;
		UINT hw = 0, hh = 0;         // half's and own's size
	} m_judge;
	CComPtr<ID3D11ComputeShader> m_pCSJudge[JudgeCount];
	CComPtr<ID3D11ComputeShader> m_pCSLearned[2];   // Judge and Weigh with RIFE's motion among the others
	bool m_bWantJudged = false, m_bJudged = false;
	int m_field = 0;                 // of the two in turn, where the vectors are

	CComPtr<ID3D11ComputeShader> m_pCS[EntryCount];
	CComPtr<ID3D11Buffer> m_pConstants;
	CComPtr<ID3D11SamplerState> m_pLinear;
	CEchoViews m_views;
	CComPtr<ID3D11Buffer> m_pBuf[kBuffers];
	CComPtr<ID3D11UnorderedAccessView> m_pBufUav[kBuffers];
	uint32_t m_seed = 0;
	uint32_t m_wantScale = 2, m_scale = 2;   // the analysis cells: 2 x 2 pixels unless asked otherwise
	uint32_t m_w = 0, m_h = 0, m_aw = 0, m_ah = 0;
	// what the pair's passes were last run for
	uint64_t m_pairKey = 0;
	ID3D11ShaderResourceView* m_pairBefore = nullptr;
	ID3D11ShaderResourceView* m_pairNow = nullptr;
	ID3D11ShaderResourceView* m_pairMotion = nullptr;
	ID3D11ShaderResourceView* m_pairBackward = nullptr;
	uint32_t m_pairEncoding = 0;
	float m_pairWhite = 0;
	bool m_bPairGrain = false;
	std::wstring m_status;
};
