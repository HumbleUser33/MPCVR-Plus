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

#include <d3d11.h>
#include <atlcomcli.h>

// The grain given back where the cleaning took the codec's patches out (Shaders/d3d11/
// cs_grain_dose.hlsl, ps_grain.hlsl): measured on the film's luma as it is cleaned, laid on the
// picture as it leaves for the screen. The renderer and the measurement tools both run this.

class CCleanGrain
{
public:
	HRESULT Create(ID3D11Device* pDevice);
	void Release();
	bool IsReady() const { return m_pConstants != nullptr; }

	// What this picture calls for: its luma as decoded and as cleaned, width x height. level is the
	// fine texture a repaired place is brought to, rms in codes of 8 bits (Clean::kGrain); scale, how
	// many times larger than the film the picture is shown.
	bool Measure(ID3D11DeviceContext* pContext, ID3D11ShaderResourceView* pDecoded, ID3D11ShaderResourceView* pCleaned,
		UINT width, UINT height, float level, float scale);
	// A picture nothing was measured on: it gets none.
	void Nothing() { m_bDose = false; }
	bool HasDose() const { return m_bDose; }
	ID3D11ShaderResourceView* Dose() const { return m_pDoseSrv; }

	// One drawing of the picture. src, of the film's luma, is what dst of the target shows, turned
	// and flipped as the renderer does it.
	struct Draw {
		RECT src = {}, dst = {};
		int rotation = 0;
		bool bFlip = false;
		uint32_t seed = 0;                              // the picture's own
		bool bPQ = false;                               // it leaves in PQ
		bool b10 = false;                               // for a swap chain of 10 bits
		ID3D11ShaderResourceView* pDither = nullptr;    // the 32 x 32 matrix; none: rounded
		float cellX = 0, cellY = 0;                     // where it starts, in cells
	};
	// Binds what ps_grain.hlsl reads beside the picture, slots 1 and 2, and gives the shader and its
	// constants; End lets go of them once it is drawn. Null when it cannot.
	ID3D11PixelShader* Begin(ID3D11DeviceContext* pContext, const Draw& draw, ID3D11Buffer** ppConstants);
	void End(ID3D11DeviceContext* pContext);

private:
	HRESULT CreateDose(UINT width, UINT height);

	CComPtr<ID3D11Device> m_pDevice;
	CComPtr<ID3D11ComputeShader> m_pCS[2];
	CComPtr<ID3D11PixelShader> m_pPS[2];       // 8 bits, 10
	CComPtr<ID3D11SamplerState> m_pLinear;
	CComPtr<ID3D11Buffer> m_pDoseConstants, m_pConstants;
	CComPtr<ID3D11Texture2D> m_pSums, m_pDose;
	CComPtr<ID3D11ShaderResourceView> m_pSumsSrv, m_pDoseSrv;
	CComPtr<ID3D11UnorderedAccessView> m_pSumsUav, m_pDoseUav;
	UINT m_width = 0, m_height = 0;
	bool m_bDose = false;
};
