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

// COccSynth3: OccFGv3, the picture between two of a film's, made on motions of its own (December 2026).
//
// Its forerunner, OccFGv2 (3.6 to 3.8.1), stood on NVIDIA Optical Flow's vectors and put right those it could.
// Before a facade of windows all alike Optical Flow takes the wrong storey, over patches of a hundred pixels and more, both ways
// round and as sure of itself as elsewhere: nothing after it could tell, and the patches' edges tore the
// picture. Here every block tries the motions found far round it as well, each put right to the pixel
// first, and settles with its neighbours (Shaders/d3d11/cs_occ3_motion.hlsl); a small network then weighs
// 26 motions a cell of 8 pixels, by the same rule for each, and keeps two; and a point in four weighs those
// of the four cells round it (cs_occ3_net.hlsl). The network's layers are shaders
// generated from its weights (Shaders/d3d11/occ3_net), by tools/dlssnr_probe/occ_flow, which trained it.
//
// All of it works on the two pictures at half the size of a 1080p one, whatever is shown, but the drawing:
// a 4K picture costs little more.
//
// OccFGv3 + RIFE is this with RIFE's motion (CRifeGenerator, SetMotion) given to Make: one motion more among those
// weighed, by two rules that were taught it, the network and the contest as they are. It is found at half the size of a
// 1080p picture, which is where the points are weighed. A picture it does not come in time for is OccFGv3's.
//
// Direct3D 11 compute, for feature level 11_0. Make leaves nothing bound.

#pragma once

#include <atlbase.h>
#include <d3d11.h>
#include <cstdint>
#include <string>
#include "../../GpuPass.h"
#include "../../DLSS/DlssOpticalFlow.h"
#include "../echo/EchoSynth11.h"   // CEchoViews
#include "Occ3Layers.h"

class COccSynth3
{
public:
	~COccSynth3() { Release(); }
	bool Init(ID3D11Device* pDevice);
	void Release();
	bool IsReady() const { return m_pCS[0] != nullptr; }
	// Textures for pictures of this size; nothing is done when they already are.
	bool Ensure(ID3D11Device* pDevice, ID3D11DeviceContext* pContext, uint32_t w, uint32_t h);
	// The size it wants its vectors at: one for 8 x 8 pixels of a 1080p picture.
	uint32_t CellsWide() const { return m_fieldW; }
	uint32_t CellsHigh() const { return m_fieldH; }

	// As CEchoSynth11::Make, which says what each of them is; pBackward is wanted here -- without it the
	// other way round is pMotion turned about. No pOut: the pair's own work alone, for the pictures
	// asked for after it. pRife: RIFE's motion for this very t, as cs_rife_unpack.hlsl's MOTION writes it.
	bool Make(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pBefore, ID3D11ShaderResourceView* pNow,
		ID3D11ShaderResourceView* pMotion, ID3D11ShaderResourceView* pBackward, ID3D11UnorderedAccessView* pOut, float t,
		uint32_t encoding, float whiteNits, float grain, uint64_t pairKey, uint64_t beforeId, uint64_t nowId,
		ID3D11ShaderResourceView* pRife = nullptr);
	void Forget() { m_pairKey = 0; }

	const std::wstring& Status() const { return m_status; }

	enum Pass {
		HalfPicture, Quarter, Small, Fields, Coarse, CoarseMean, GrainFloor,
		Blocks, Try32, Settle32, Take32, Try16, Settle16, Take16, Carry,
		Own, Way, Tries, Gather, Score, Weigh, Smooth, Draw,
		Layers, TriesRife = Layers + kOcc3Layers, ScoreRife, WeighRife, PassCount
	};
	// For the harness's profile, as CEchoSynth11's.
	static void (*s_passHook)(ID3D11DeviceContext* pContext, int pass, bool bEnd);

private:
	typedef CComputeTex Tex;
	struct Buf { CComPtr<ID3D11Buffer> pBuf; CComPtr<ID3D11ShaderResourceView> pSrv; CComPtr<ID3D11UnorderedAccessView> pUav; };
	static HRESULT Array(ID3D11Device* pDevice, UINT w, UINT h, UINT layers, DXGI_FORMAT format, Tex& tex);
	static HRESULT Buffer(ID3D11Device* pDevice, UINT count, UINT stride, Buf& buf);
	void ReleaseTextures();
	bool Run(ID3D11DeviceContext* pContext, int pass, std::initializer_list<ID3D11ShaderResourceView*> srvs,
		std::initializer_list<ID3D11UnorderedAccessView*> uavs, UINT w, UINT h, UINT deep = 1);
	bool Picture(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pView, uint64_t id, int& at, int taken);

	// What a picture is worked into once, for the two pairs it is of.
	struct PictureWork {
		Tex half, luma, quarter, sketch[2];
		uint64_t id = 0;
	} m_picture[2];
	int m_at[2] = {};                // where the picture before, and this one, are

	CDlssOpticalFlow m_CoarseFlow;   // on the pictures at a quarter of a 1080p one's size
	Tex m_small;                     // its frame, before it is copied to it
	uint64_t m_coarseId = 0;         // the picture it was given last
	bool m_bCoarse = false;          // and the pair's vectors are its own
	Tex m_fields[2], m_coarse[2];    // before -> now, now -> before
	Tex m_own[2], m_grainFloor;      // each picture's own motion for 4 x 4 pixels, and how well it holds
	Tex m_carried;                   // the contest's motions at the moment of the picture made
	Tex m_blocks[3];                 // a motion for a block of 32: Optical Flow's, the contest's; and of 16
	Buf m_tried[2], m_said[2][2];
	Tex m_way, m_miss, m_seen, m_two, m_weigh, m_still, m_moves[2], m_parts[2];   // the last two as judged, and smoothed
	Tex m_layer[kOcc3Layers];

	CComPtr<ID3D11ComputeShader> m_pCS[PassCount];
	CComPtr<ID3D11Buffer> m_pConstants;
	CComPtr<ID3D11SamplerState> m_pLinear;
	CEchoViews m_views;
	struct Constants {
		int32_t cells[2];
		float size[2];
		float t;
		float shown;
		uint32_t made[2];
		int32_t last[2];
		uint32_t blocks[2];
		uint32_t first;
		uint32_t down;
		float grain;
		uint32_t seed;
	} m_c = {};
	static_assert(sizeof(Constants) == 64);

	uint32_t m_w = 0, m_h = 0, m_down = 2;          // the pictures; pixels of them for one of the half-size ones
	uint32_t m_hw = 0, m_hh = 0, m_fieldW = 0, m_fieldH = 0;
	uint32_t m_seed = 0;
	uint64_t m_named = 0;                            // for pictures the caller has no name for
	uint64_t m_pairKey = 0;
	ID3D11ShaderResourceView* m_pairMotion = nullptr;
	ID3D11ShaderResourceView* m_pairBackward = nullptr;
	uint32_t m_pairEncoding = 0;
	float m_pairWhite = 0;
	bool m_bPairGrain = false;
	std::wstring m_status;
};
