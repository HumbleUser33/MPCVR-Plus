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

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <d3d11.h>
#include <atlbase.h>
#include "Utils/Util.h"   // GetDataFromResource

// What this fork's GPU passes are made of, once: a shader out of the resources, constants, a
// texture a compute pass writes and the next one reads, a pass dispatched and unbound, the
// answer of a test read back without waiting; and what the pixel passes round DLSS draw with.
// The motion stage, the scene cut detector, EchoStorm, EchoFG and Edge Aegis each had a copy.
//
// A compute pass sets no render target: whoever has just drawn into a texture a pass reads
// unbinds the targets before the first of its passes (OMSetRenderTargets), or Direct3D drops
// that texture's view and the pass reads zeros. It is not done here, where it would run once a
// pass and not once a chain.

namespace GpuPass
{

inline HRESULT LoadShader(ID3D11Device* pDevice, const UINT resid, ID3D11ComputeShader** ppShader)
{
	LPVOID data = nullptr;
	DWORD size = 0;
	const HRESULT hr = GetDataFromResource(data, size, resid);
	return SUCCEEDED(hr) ? pDevice->CreateComputeShader(data, size, nullptr, ppShader) : hr;
}

inline HRESULT LoadShader(ID3D11Device* pDevice, const UINT resid, ID3D11PixelShader** ppShader)
{
	LPVOID data = nullptr;
	DWORD size = 0;
	const HRESULT hr = GetDataFromResource(data, size, resid);
	return SUCCEEDED(hr) ? pDevice->CreatePixelShader(data, size, nullptr, ppShader) : hr;
}

// Constants written before every pass (WriteConstants); bytes a multiple of 16.
inline HRESULT CreateConstants(ID3D11Device* pDevice, const UINT bytes, ID3D11Buffer** ppBuffer)
{
	const D3D11_BUFFER_DESC desc = { bytes, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
	return pDevice->CreateBuffer(&desc, nullptr, ppBuffer);
}

inline bool WriteConstants(ID3D11DeviceContext* pContext, ID3D11Buffer* pBuffer, const void* constants, const size_t bytes)
{
	D3D11_MAPPED_SUBRESOURCE mapped = {};
	if (FAILED(pContext->Map(pBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
		return false;
	}
	memcpy(mapped.pData, constants, bytes);
	pContext->Unmap(pBuffer, 0);
	return true;
}

inline HRESULT CreateLinearClamp(ID3D11Device* pDevice, ID3D11SamplerState** ppSampler)
{
	D3D11_SAMPLER_DESC desc = {};
	desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	desc.MaxLOD = D3D11_FLOAT32_MAX;
	return pDevice->CreateSamplerState(&desc, ppSampler);
}

// One compute pass on what t0 and u0 on are given, and those unbound after it, so that the next
// can read what this one wrote. The constants and the samplers are the caller's, once a chain.
inline void Dispatch(ID3D11DeviceContext* pContext, ID3D11ComputeShader* pShader, std::initializer_list<ID3D11ShaderResourceView*> srvs,
	std::initializer_list<ID3D11UnorderedAccessView*> uavs, const UINT groupsX, const UINT groupsY)
{
	ID3D11ShaderResourceView* const noSrvs[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT] = {};
	ID3D11UnorderedAccessView* const noUavs[D3D11_PS_CS_UAV_REGISTER_COUNT] = {};
	const UINT numSrvs = (UINT)srvs.size(), numUavs = (UINT)uavs.size();
	pContext->CSSetShader(pShader, nullptr, 0);
	if (numSrvs) {
		pContext->CSSetShaderResources(0, numSrvs, srvs.begin());
	}
	pContext->CSSetUnorderedAccessViews(0, numUavs, uavs.begin(), nullptr);
	pContext->Dispatch(groupsX, groupsY, 1);
	pContext->CSSetUnorderedAccessViews(0, numUavs, noUavs, nullptr);
	if (numSrvs) {
		pContext->CSSetShaderResources(0, numSrvs, noSrvs);
	}
}

} // namespace GpuPass

// A texture one compute pass writes and another reads.
struct CComputeTex
{
	CComPtr<ID3D11Texture2D>           pTex;
	CComPtr<ID3D11ShaderResourceView>  pSrv;
	CComPtr<ID3D11UnorderedAccessView> pUav;

	HRESULT Create(ID3D11Device* pDevice, const UINT width, const UINT height, const DXGI_FORMAT format,
		const D3D11_SUBRESOURCE_DATA* pData = nullptr)
	{
		Release();
		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width            = width;
		desc.Height           = height;
		desc.MipLevels        = 1;
		desc.ArraySize        = 1;
		desc.Format           = format;
		desc.SampleDesc.Count = 1;
		desc.Usage            = D3D11_USAGE_DEFAULT;
		desc.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
		HRESULT hr = pDevice->CreateTexture2D(&desc, pData, &pTex);
		if (SUCCEEDED(hr)) {
			hr = pDevice->CreateShaderResourceView(pTex, nullptr, &pSrv);
		}
		if (SUCCEEDED(hr)) {
			hr = pDevice->CreateUnorderedAccessView(pTex, nullptr, &pUav);
		}
		if (FAILED(hr)) {
			Release();
		}
		return hr;
	}

	void Release()
	{
		pUav.Release();
		pSrv.Release();
		pTex.Release();
	}
};

// Sixteen floats a pass leaves in a buffer for each picture it tests, the first of them its
// answer, read by the CPU once the GPU has done with them and never waited for.
class CStateReadback
{
public:
	static constexpr UINT kFloats = 16;

	HRESULT Create(ID3D11Device* pDevice)
	{
		HRESULT hr = S_OK;
		for (int i = 0; i < kSlots && SUCCEEDED(hr); i++) {
			m_slots[i] = Slot{};
			const D3D11_BUFFER_DESC desc = { kFloats * sizeof(float), D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0 };
			hr = pDevice->CreateBuffer(&desc, nullptr, &m_slots[i].pStaging);
		}
		return hr;
	}

	void Release()
	{
		for (Slot& slot : m_slots) {
			slot = Slot{};
		}
		m_next = 0;
	}

	// What pState holds now, kept under the name of the picture it is of.
	void Copy(ID3D11DeviceContext* pContext, ID3D11Buffer* pState, const uint64_t id)
	{
		Slot& slot = m_slots[m_next];
		m_next = (m_next + 1) % kSlots;
		if (slot.pStaging) {
			pContext->CopyResource(slot.pStaging, pState);
			slot.id = id;
			slot.bPending = true;
		}
	}

	bool Holds(const uint64_t id) const
	{
		return std::any_of(std::begin(m_slots), std::end(m_slots), [id](const Slot& slot) { return slot.bPending && slot.id == id; });
	}

	// 1 when the first float says yes, 0 when it says no, -1 while the GPU has not said or when
	// nothing is held of that picture; told once. state, when given, gets the sixteen.
	int Read(ID3D11DeviceContext* pContext, const uint64_t id, float* state)
	{
		for (Slot& slot : m_slots) {
			if (!slot.bPending || slot.id != id) {
				continue;
			}
			D3D11_MAPPED_SUBRESOURCE mr = {};
			if (pContext->Map(slot.pStaging, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mr) != S_OK) {
				return -1;
			}
			float values[kFloats];
			memcpy(values, mr.pData, sizeof(values));
			pContext->Unmap(slot.pStaging, 0);
			slot.bPending = false;
			if (state) {
				memcpy(state, values, sizeof(values));
			}
			return values[0] > 0.5f ? 1 : 0;
		}
		return -1;
	}

private:
	static constexpr int kSlots = 3;
	struct Slot {
		CComPtr<ID3D11Buffer> pStaging;
		uint64_t id = 0;
		bool bPending = false;
	};
	Slot m_slots[kSlots];
	int m_next = 0;
};

// What the pixel passes around DLSS draw with: textures that are a render target and a
// shader resource at once, and one quad over the whole of a target, drawn with the
// renderer's input layout and vertex shader.

struct CPassTarget
{
	CComPtr<ID3D11Texture2D>          pTexture;
	CComPtr<ID3D11ShaderResourceView> pShaderResource;
	CComPtr<ID3D11RenderTargetView>   pRenderTarget;

	static HRESULT Create(ID3D11Device* pDevice, UINT width, UINT height, DXGI_FORMAT format, CPassTarget& target)
	{
		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width            = width;
		desc.Height           = height;
		desc.MipLevels        = 1;
		desc.ArraySize        = 1;
		desc.Format           = format;
		desc.SampleDesc.Count = 1;
		desc.Usage            = D3D11_USAGE_DEFAULT;
		desc.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;

		target = CPassTarget{};
		HRESULT hr = pDevice->CreateTexture2D(&desc, nullptr, &target.pTexture);
		if (SUCCEEDED(hr)) {
			hr = pDevice->CreateShaderResourceView(target.pTexture, nullptr, &target.pShaderResource);
		}
		if (SUCCEEDED(hr)) {
			hr = pDevice->CreateRenderTargetView(target.pTexture, nullptr, &target.pRenderTarget);
		}
		return hr;
	}
};

class CQuadPass
{
public:
	static constexpr UINT kMaxTargets = 4;
	static constexpr UINT kMaxInputs  = 8;

	// floats: how many the passes' constants hold, four at a time.
	HRESULT Create(ID3D11Device* pDevice, UINT floats)
	{
		Release();
		m_floats = (floats + 3) & ~3u;
		D3D11_BUFFER_DESC desc = { m_floats * (UINT)sizeof(float), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
		HRESULT hr = pDevice->CreateBuffer(&desc, nullptr, &m_pConstants);
		if (SUCCEEDED(hr)) {
			// FillVertices for an unrotated, unflipped blit of a whole texture: the
			// winding the renderer draws with, which survives back-face culling. The
			// layout of the renderer's VERTEX.
			static const float quad[4][5] = {
				{ -1, -1, 0,  0, 1 },
				{ -1, +1, 0,  0, 0 },
				{ +1, -1, 0,  1, 1 },
				{ +1, +1, 0,  1, 0 },
			};
			desc = { sizeof(quad), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
			const D3D11_SUBRESOURCE_DATA init = { quad, 0, 0 };
			hr = pDevice->CreateBuffer(&desc, &init, &m_pQuad);
		}
		if (FAILED(hr)) {
			Release();
		}
		return hr;
	}

	void Release()
	{
		m_pConstants.Release();
		m_pQuad.Release();
		m_floats = 0;
	}

	// The constants, for a compute pass that maps them itself.
	ID3D11Buffer* Constants() const { return m_pConstants; }

	// The constants written, the rest of the block zero.
	void SetConstants(ID3D11DeviceContext* pContext, const float* constants, size_t count)
	{
		D3D11_MAPPED_SUBRESOURCE mr = {};
		if (constants && count && SUCCEEDED(pContext->Map(m_pConstants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mr))) {
			float* block = (float*)mr.pData;
			std::fill_n(block, m_floats, 0.0f);
			std::copy_n(constants, std::min<size_t>(count, m_floats), block);
			pContext->Unmap(m_pConstants, 0);
		}
	}

	// Up to four targets, all width x height, and eight inputs; the samplers go to s0
	// and on, and none are set when none are given. What the pass writes may still be
	// bound for reading from the pass before, and is unbound first; everything is
	// unbound after, so the next pass can write what this one read.
	void Draw(ID3D11DeviceContext* pContext, ID3D11InputLayout* pInputLayout, ID3D11VertexShader* pVertexShader,
		ID3D11PixelShader* pShader, std::initializer_list<ID3D11RenderTargetView*> targets, UINT width, UINT height,
		std::initializer_list<ID3D11ShaderResourceView*> inputs, std::initializer_list<ID3D11SamplerState*> samplers,
		const float* constants, size_t count)
	{
		if (!pShader) {
			return;
		}
		ID3D11RenderTargetView* rtvs[kMaxTargets] = {};
		const UINT numTargets = (UINT)std::min<size_t>(targets.size(), kMaxTargets);
		std::copy_n(targets.begin(), numTargets, rtvs);
		ID3D11ShaderResourceView* srvs[kMaxInputs] = {};
		std::copy_n(inputs.begin(), std::min<size_t>(inputs.size(), kMaxInputs), srvs);

		SetConstants(pContext, constants, count);

		ID3D11ShaderResourceView* noViews[kMaxInputs] = {};
		pContext->PSSetShaderResources(0, kMaxInputs, noViews);

		const D3D11_VIEWPORT viewport = { 0, 0, (FLOAT)width, (FLOAT)height, 0, 1 };
		const UINT stride = 5 * sizeof(float);
		const UINT offset = 0;
		ID3D11Buffer* pConstants = m_pConstants;
		ID3D11Buffer* pQuad = m_pQuad;

		pContext->IASetInputLayout(pInputLayout);
		pContext->OMSetRenderTargets(numTargets, rtvs, nullptr);
		pContext->RSSetViewports(1, &viewport);
		pContext->OMSetBlendState(nullptr, nullptr, D3D11_DEFAULT_SAMPLE_MASK);
		pContext->VSSetShader(pVertexShader, nullptr, 0);
		pContext->PSSetShader(pShader, nullptr, 0);
		pContext->PSSetShaderResources(0, kMaxInputs, srvs);
		if (samplers.size()) {
			pContext->PSSetSamplers(0, (UINT)samplers.size(), samplers.begin());
		}
		pContext->PSSetConstantBuffers(0, 1, &pConstants);
		pContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
		pContext->IASetVertexBuffers(0, 1, &pQuad, &stride, &offset);
		pContext->Draw(4, 0);

		pContext->PSSetShaderResources(0, kMaxInputs, noViews);
		ID3D11RenderTargetView* noTargets[kMaxTargets] = {};
		pContext->OMSetRenderTargets(kMaxTargets, noTargets, nullptr);
	}

private:
	CComPtr<ID3D11Buffer> m_pConstants;
	CComPtr<ID3D11Buffer> m_pQuad;
	UINT m_floats = 0;
};
