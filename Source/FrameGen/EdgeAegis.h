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
#include <initializer_list>
#include <string>

// CEdgeAegis: Veyra's Edge Aegis, its FlowRefine and FlowFill (Shaders/d3d11/cs_motion_edge.hlsl
// says what they do), on the vectors EchoFG is given: refined along the edges by matching the two
// pictures again, checked against the vectors of the other direction, and filled from their
// neighbours where they still do not hold.
//
// It is offered on EchoStorm's vectors (MOTION_MADE_EchoStormAegis), with the backward field
// EchoStorm measures on the pair turned round. What it is worth there (tools/dlssnr_probe/
// FG_BENCH.md, --tfgmotion, RTX 4060): EchoStorm's error on scenes whose motion is known, 2.07
// pixels to 1.86; EchoFG on a film, 38.18 dB to 38.12 at 1080p and 38.35 to 38.20 at 4K, for 1.5
// and 6.1 ms besides EchoStorm backward. At half resolution on a 4K picture (bHalf), 38.36 dB for
// 2.1 ms: on that picture's 3840 pixels a vector a 4x4 block is finer than a film needs. On Optical
// Flow's raw vectors EchoFG made 0.14 dB less with it.

class CEdgeAegis
{
public:
	// The two passes, from the filter's resources; false, and Status() says why, without them.
	bool Init(ID3D11Device* pDevice);
	void Release();
	bool IsReady() const { return m_pRefine != nullptr; }

	// Textures for fields of width x height; nothing is done when they already are.
	bool Ensure(ID3D11Device* pDevice, UINT width, UINT height);

	// pForward (pCur -> pPrev) refined and filled, with pBackward (pPrev -> pCur) to check it
	// against, or null for none: RG16F, the pictures' size, pixels. encoding: 0 SDR, 2 PQ;
	// whiteNits: the SDR white an HDR picture is compared under. bHalf: the two passes on the
	// pictures and the fields at half their size, and the vectors brought back.
	void Run(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pCur, ID3D11ShaderResourceView* pPrev,
		ID3D11ShaderResourceView* pForward, ID3D11ShaderResourceView* pBackward, UINT encoding, float whiteNits,
		bool bHalf = false);
	// The same on a field taken first from two, a pixel at a time (Merge): pFirst's vector, unless
	// none or pSecond's makes the 3x3 luma around the pixel match pPrev better by 0.004. pFirst the
	// camera model's cleaned field and pSecond Optical Flow's raw one, EchoFG's Camera + raw
	// (Settings_t::iMotionMade): the camera for the background and the raw measure where something
	// moves on its own. The merge at the pictures' size, with bHalf too.
	void RunMerged(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pCur, ID3D11ShaderResourceView* pPrev,
		ID3D11ShaderResourceView* pFirst, ID3D11ShaderResourceView* pSecond, ID3D11ShaderResourceView* pBackward,
		UINT encoding, float whiteNits, bool bHalf = false);

	// RG16F at the pictures' size, pixels, current -> previous.
	ID3D11Texture2D* Motion() const { return m_out.pTex; }
	ID3D11ShaderResourceView* MotionView() const { return m_out.pSrv; }
	const std::wstring& Status() const { return m_status; }

private:
	struct Tex {
		CComPtr<ID3D11Texture2D> pTex;
		CComPtr<ID3D11ShaderResourceView> pSrv;
		CComPtr<ID3D11UnorderedAccessView> pUav;
		HRESULT Create(ID3D11Device* pDevice, UINT width, UINT height, DXGI_FORMAT format);
		void Release() { pUav.Release(); pSrv.Release(); pTex.Release(); }
	};

	void ReleaseTextures();
	bool EnsureHalf(UINT width, UINT height);
	void Passes(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pCur, ID3D11ShaderResourceView* pForward,
		ID3D11ShaderResourceView* pBackward, ID3D11ShaderResourceView* pLumaCur, ID3D11ShaderResourceView* pLumaPrev,
		Tex& refined, Tex& out, UINT w, UINT h, UINT encoding, float whiteNits);
	void Dispatch(ID3D11DeviceContext* pContext, ID3D11ComputeShader* pShader, std::initializer_list<ID3D11ShaderResourceView*> srvs,
		UINT slot, ID3D11UnorderedAccessView* pOut, ID3D11UnorderedAccessView* pOut2, UINT w, UINT h, UINT srcW, UINT srcH,
		UINT encoding, float whiteNits, UINT mode);

	CComPtr<ID3D11ComputeShader> m_pLuma, m_pRefine, m_pFill, m_pDown, m_pVecDown, m_pUp, m_pMerge;
	CComPtr<ID3D11Buffer> m_pConstants;
	CComPtr<ID3D11SamplerState> m_pLinear;
	CComPtr<ID3D11Device> m_pDevice;
	UINT m_width = 0, m_height = 0;
	Tex m_lumaCur, m_lumaPrev;   // R32F: the two pictures' luma, as Refine compares them
	Tex m_refined;   // RGBA16F: the vector chosen, how well it matches, how far it flows back
	Tex m_out;       // RG16F
	Tex m_merged;    // RG16F: Merge's, RunMerged
	Tex m_mergeLumaCur, m_mergeLumaPrev;   // R16F: the two pictures' luma as Merge compares them
	// At half resolution: the picture now and both lumas, the two fields, Refine's and Fill's.
	UINT m_halfW = 0, m_halfH = 0;
	Tex m_halfPicture, m_halfLumaCur, m_halfLumaPrev, m_halfForward, m_halfBackward, m_halfRefined, m_halfOut;
	std::wstring m_status;
};
