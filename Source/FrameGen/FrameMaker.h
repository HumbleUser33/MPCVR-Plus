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
#include <string>
#include "DX11Helper.h"
#include "Motion/MotionStage.h"
#include "FrameGen/echo/EchoFlow.h"
#include "FrameGen/echo/EchoSynth11.h"

// CFrameMaker: the pictures made between two drawn ones, whatever they are made for -- a
// cadence slip no scene cut came in time for, now; the frame generation, next.
//
// It keeps the video area of the last two finished pictures, copied out of the back buffer
// before anything is drawn over them (the back buffer is not a texture a shader may read),
// and makes the picture at any instant t between them: EchoFG (CEchoSynth11, the frame
// generation branch's port of EchoStorm's OwnSynth). Its motion is the renderer's motion
// stage's when that measured the picture (CMotionStage, the raw vectors, which a picture
// made half way wants: the cleaning DLSS SR is given cost it 0.9 dB, FG_BENCH.md); or it is
// measured here on the pair, once whatever the number of pictures made from it: NVIDIA
// Optical Flow, or where it does not run EchoStorm's own estimate and its FlowFix
// (CEchoFlow), 0.15 dB below it on a film.
//
// When to make one, and to present it, is the renderer's (DX11VideoProcessorCadence.cpp,
// CPresentSchedule): it is told what one costs the GPU now (MadeMs), which decides whether
// one can be made in time.

class CFrameMaker
{
public:
	static constexpr int kMaxMade = 8;       // pictures made between two drawn ones, at most
	static constexpr float kWhiteNits = 203.0f;   // the SDR white an HDR picture is compared and made under
	enum class Motion { None, Stage, OpticalFlow, EchoStorm };

	~CFrameMaker() { Release(); }
	void Release();
	// The next picture follows nothing: a seek, another place, the slips back after a while.
	void Reset();

	// The video area of the picture just drawn, rect of pBackBuffer, before anything goes over
	// it: the newer of the two pictures are made between. Another size or format starts over,
	// with nothing before it (bStartedOver). False when the copies could not be made.
	bool Take(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, ID3D11Texture2D* pBackBuffer, const CRect& rect, bool& bStartedOver);
	bool HaveLast() const { return m_bHaveLast; }
	bool HaveBefore() const { return m_bHaveBefore; }
	bool HavePair() const { return m_bHaveLast && m_bHaveBefore; }
	ID3D11ShaderResourceView* Last() const { return m_pictures[m_last].pShaderResource; }
	ID3D11ShaderResourceView* Before() const { return m_pictures[1 - m_last].pShaderResource; }
	ID3D11Texture2D* LastTexture() const { return m_pictures[m_last].pTexture; }
	ID3D11Texture2D* BeforeTexture() const { return m_pictures[1 - m_last].pTexture; }
	const CRect& Rect() const { return m_rect; }
	UINT Width() const { return (UINT)m_rect.Width(); }
	UINT Height() const { return (UINT)m_rect.Height(); }

	// What making takes, made while the film plays: creating it takes longer than the refresh
	// a made picture is for. False when this device cannot (feature level 11_0, memory), and
	// Failed() until Release.
	bool Prepare(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, ID3D11InputLayout* pInputLayout, ID3D11VertexShader* pVertexShader,
		ID3D11SamplerState* pSamplerPoint, ID3D11SamplerState* pSamplerLinear);
	bool Ready() const { return m_bReady; }
	bool Failed() const { return m_bFailed; }
	std::wstring Status() const;

	// The picture at t between Before (0) and Last (1) into Made(index). pMotion: the motion
	// from Last to Before at the pictures' size (RG16F, pixels, current -> previous) when the
	// caller has it; null, it is measured here on the pair, once. encoding: 0 SDR, 2 PQ.
	// bTime: the GPU time of it measured, when no measurement is waiting to be read.
	bool Make(ID3D11DeviceContext* pContext, float t, int index, ID3D11ShaderResourceView* pMotion, UINT encoding, bool bTime);
	Tex2D_t& Made(int index) { return m_made[index]; }
	Motion LastMotion() const { return m_motion; }

	// What a made picture costs the GPU now: the last five timed, each brought to the GPU's
	// pace of the moment, and their median; until one has been timed, guessed from the size.
	double MadeMs() const;
	int TimedCount() const { return m_madeCount; }
	bool TimingPending() const { return m_bTimingPending; }
	// The GPU's pace: around work every picture has (the copy and the cut test), timed while
	// made pictures may be wanted.
	void BeginProbe(ID3D11Device* pDevice, ID3D11DeviceContext* pContext);
	void EndProbe(ID3D11DeviceContext* pContext);
	double ProbeMs() const;
	// What the GPU has finished timing; a made picture's time when one was just read, else -1.
	double ReadTimes(ID3D11DeviceContext* pContext);

private:
	bool MeasurePair(ID3D11DeviceContext* pContext, UINT encoding);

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
	CEchoSynth11 m_Synth;
	CMotionStage m_PairFlow;     // Optical Flow on the pair, where the renderer's stage did not measure it
	CEchoFlow m_EchoFlow;        // and where Optical Flow does not run
	bool m_bReady = false;
	bool m_bFailed = false;
	Motion m_motion = Motion::None;

	CComPtr<ID3D11Query> m_pTiming[3];   // disjoint, before the making, after it
	bool m_bTimingPending = false;
	float m_madeMs[5] = {};
	float m_madeProbe[5] = {};           // the probe when m_madeMs[i] was timed; 0, none
	int m_madeCount = 0, m_madeNext = 0;
	CComPtr<ID3D11Query> m_pProbe[3];    // disjoint, before the copy, after the cut test
	bool m_bProbePending = false;
	bool m_bProbeOpen = false;
	float m_probeMs[5] = {};
	int m_probeCount = 0, m_probeNext = 0;
};
