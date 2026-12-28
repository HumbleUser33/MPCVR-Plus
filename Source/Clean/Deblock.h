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
#include <vector>

// The two deblockings that begin by looking for the codec's own grid in the picture
// (Shaders/d3d11/cs_deblock_grid.hlsl): the filter on that grid, and the network that is told
// where it runs (cs_deblock_net.hlsl). The renderer and the measurement tools both run these.

namespace Clean {

// A decoded plane and where it is written. Luma first; then Cb and Cr together, or a plane each.
struct PlaneViews {
	ID3D11ShaderResourceView* pSrc = nullptr;
	ID3D11UnorderedAccessView* pDst = nullptr;
	UINT width = 0;
	UINT height = 0;
	int channels = 1;
};

// What the measure said of a picture's luma, read back a few pictures later.
struct GridReading {
	float limit = 0;       // how far a pixel may move, in codes of 8 bits; 0: left as it is
	float sure = 0;        // whether there is a grid, 0 to 1
	float ratio = 0;       // its steps over the others', both ways multiplied
	unsigned phaseX = 0;
	unsigned phaseY = 0;
};

} // namespace Clean

class CGridDeblock
{
public:
	HRESULT Create(ID3D11Device* pDevice);
	void Release();
	bool IsReady() const { return m_pState != nullptr; }

	// Measures the planes and decides, all of it on the GPU: what Filter and the network then
	// read is this picture's. strength is how many times the excess of the grid's steps a pixel
	// may move; the same picture again (bNewPicture false) teaches nothing about the grid's
	// place. bRead has the decision copied out for Read.
	void Measure(ID3D11DeviceContext* pContext, const Clean::PlaneViews* planes, int count,
		float strength, bool bNewPicture, bool bRead);
	// The filter, on the planes just measured. quantStep as Clean::Constants has it.
	void Filter(ID3D11DeviceContext* pContext, const Clean::PlaneViews* planes, int count, float quantStep);

	// Another film: the grid starts at the corner again until it is seen elsewhere.
	void Forget() { m_bForget = true; }

	ID3D11ShaderResourceView* State() const { return m_pStateSrv; }
	// The latest decision the GPU is done with, without waiting; false while there is none new.
	bool Read(ID3D11DeviceContext* pContext, Clean::GridReading& reading);

private:
	struct Constants {
		UINT  planeSize[2];
		UINT  stride;
		UINT  plane;
		UINT  tileCount[3];
		UINT  planes;
		UINT  newPicture;
		float strength;
		float quantStep;
		UINT  pad;
	};
	bool Set(ID3D11DeviceContext* pContext, const Constants& c);

	CComPtr<ID3D11ComputeShader> m_pCSMeasure[2];     // one channel, two
	CComPtr<ID3D11ComputeShader> m_pCSDecide;
	CComPtr<ID3D11ComputeShader> m_pCSFilter[2];
	CComPtr<ID3D11Buffer> m_pConstants;
	CComPtr<ID3D11Buffer> m_pSums;
	CComPtr<ID3D11UnorderedAccessView> m_pSumsUav;
	CComPtr<ID3D11ShaderResourceView> m_pSumsSrv;
	CComPtr<ID3D11Buffer> m_pState;
	CComPtr<ID3D11UnorderedAccessView> m_pStateUav;
	CComPtr<ID3D11ShaderResourceView> m_pStateSrv;
	bool m_bForget = true;

	static constexpr int kSlots = 4;
	CComPtr<ID3D11Buffer> m_pReadback[kSlots];
	unsigned m_written = 0;   // copies asked for, and read
	unsigned m_read = 0;
};

// The network. Its weights come with the filter, written in its shaders, and its biases beside them
// (IDR_DEBLOCK_NET); or both from a file, for the bench, by slower shaders that read them from a buffer.
class CNetDeblock
{
public:
	HRESULT Create(ID3D11Device* pDevice, const void* pNet = nullptr, size_t size = 0);
	void Release();
	bool IsReady() const { return !m_layers.empty(); }

	// 4:2:0 only: a cell is two luma pixels each way and one chroma sample.
	static bool Takes(const Clean::PlaneViews* planes, int count);
	// level: how damaged the film is taken to be, 0 hardly to 1 ruined (Clean::kDeblockNet).
	bool Run(ID3D11DeviceContext* pContext, const Clean::PlaneViews* planes, int count,
		ID3D11ShaderResourceView* pGridState, float level, float quantStep);

	// The long faint lines the network takes out, a fold or a crease, found again and given back. On; the
	// bench alone has the network by itself.
	void SetLines(bool bLines) { m_bLines = bLines; }

private:
	struct Layer {
		CComPtr<ID3D11ComputeShader> pCS[2];  // as m_pCS: First and Last alone have a second
		CComPtr<ID3D11Buffer> pWeights;       // null where they are written in the shader
		std::vector<float> biases;            // and what the level adds to them, after them
		int dilation = 1;
		UINT group = 8;                       // cells a side of a group
		UINT stride = 1;                      // so many groups a side share a square, a cell in so many each
	};
	struct Features {
		CComPtr<ID3D11Texture2D> pTexture;
		CComPtr<ID3D11ShaderResourceView> pSrv;
		CComPtr<ID3D11UnorderedAccessView> pUav;
	};
	HRESULT CreateFeatures(UINT width, UINT height);

	CComPtr<ID3D11Device> m_pDevice;
	enum { Means, Halve, Lines, Bends, Store, PassCount };
	CComPtr<ID3D11ComputeShader> m_pCS[PassCount][2]; // Cb and Cr together, a plane each: Means and Store alone differ
	CComPtr<ID3D11Buffer> m_pConstants;
	CComPtr<ID3D11SamplerState> m_pNearest, m_pLinear;
	std::vector<Layer> m_layers;                      // First, Down, the middle ones, Up, Join, Last, then the third floor's
	size_t m_middles = 0;
	size_t m_thirds = 0;                              // the third floor's after Deep; 0 for a network of two
	Features m_means[5];                              // of 4, 8, 16, 32 and 64 cells a side
	Features m_upper[2];                              // First's, Join's
	Features m_lower[3];                              // Down's, and two in turn
	Features m_third[3];                              // Deep's, and two in turn
	Features m_up;
	Features m_cells[2];                              // the picture in cells, read and made
	Features m_halves[2];                             // the same at half of it, for the lines of a large picture
	Features m_lines[3];                              // a direction's means
	Features m_bends[2];                              // the deepest line so far and what it is given back, in turn
	bool m_bLines = true;
	UINT m_width = 0;
	UINT m_height = 0;
};

// Both, as the filter runs them for the network (DEBLOCK_Net): the codec's grid filtered first, into
// `between`, and the network on what that leaves. It knows blocks of every size, and leaves more of
// the 8 x 8 ones than the filter made for them; where there is no grid the picture comes to it to the
// bit. The grid has been measured. False, and nothing written, where the network takes no such
// picture (Takes): the grid's filter alone is then the caller's to run.
bool DeblockByNet(ID3D11DeviceContext* pContext, CGridDeblock& grid, CNetDeblock& net, const Clean::PlaneViews* planes,
	const Clean::PlaneViews* between, int count, float level, float quantStep);
