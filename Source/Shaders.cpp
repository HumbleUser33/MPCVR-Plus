/*
* (C) 2019-2026 see Authors.txt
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

#include "stdafx.h"
#include <D3Dcompiler.h>
#include <cmath>
#include <deque>
#include <mutex>
#include <numbers>
#include "Helper.h"
#include "resource.h"
#include "IVideoRenderer.h"
#include "Shaders.h"


HRESULT CompileShader(const std::string& srcCode, const D3D_SHADER_MACRO* pDefines, LPCSTR pTarget, ID3DBlob** ppShaderBlob)
{
	//ASSERT(*ppShaderBlob == nullptr);

	static HMODULE s_hD3dcompilerDll = LoadLibraryW(L"d3dcompiler_47.dll");
	static pD3DCompile s_fnD3DCompile = nullptr;
	static decltype(&D3DCreateBlob) s_fnD3DCreateBlob = nullptr;

	if (s_hD3dcompilerDll && !s_fnD3DCompile) {
		s_fnD3DCompile = (pD3DCompile)GetProcAddress(s_hD3dcompilerDll, "D3DCompile");
		s_fnD3DCreateBlob = (decltype(&D3DCreateBlob))GetProcAddress(s_hD3dcompilerDll, "D3DCreateBlob");
	}

	if (!s_fnD3DCompile) {
		return E_FAIL;
	}

	// The last ones compiled, by their text. A preset recalled, most settings and every new media
	// type ask for the same conversion again, under the renderer's lock, and the compiler takes
	// tens of milliseconds over it. The bytes and not the blobs, which belong to the compiler's DLL.
	struct Compiled { std::string target, source; std::vector<BYTE> code; };
	static constexpr size_t kMostKept = 16;
	static std::mutex s_lock;
	static std::deque<Compiled> s_kept;
	if (!pDefines && s_fnD3DCreateBlob) {
		const std::lock_guard<std::mutex> lock(s_lock);
		for (const Compiled& c : s_kept) {
			if (c.source == srcCode && c.target == pTarget) {
				const HRESULT hr = s_fnD3DCreateBlob(c.code.size(), ppShaderBlob);
				if (SUCCEEDED(hr)) {
					memcpy((*ppShaderBlob)->GetBufferPointer(), c.code.data(), c.code.size());
				}
				return hr;
			}
		}
	}

	ID3DBlob* pErrorBlob = nullptr;
	HRESULT hr = s_fnD3DCompile(
		srcCode.c_str(), srcCode.size(), nullptr, pDefines, nullptr,
		"main", pTarget, 0, 0, ppShaderBlob, &pErrorBlob);

	if (FAILED(hr)) {
		ASSERT(0);
		SAFE_RELEASE(*ppShaderBlob);

		if (pErrorBlob) {
			std::string strErrorMsgs((char*)pErrorBlob->GetBufferPointer(), pErrorBlob->GetBufferSize());
			DLog(strErrorMsgs);
		} else {
			DLog(L"Unexpected compiler error");
		}
	} else if (!pDefines && *ppShaderBlob) {
		const BYTE* const code = (const BYTE*)(*ppShaderBlob)->GetBufferPointer();
		const std::lock_guard<std::mutex> lock(s_lock);
		if (s_kept.size() >= kMostKept) {
			s_kept.pop_front();
		}
		s_kept.push_back({ pTarget, srcCode, std::vector<BYTE>(code, code + (*ppShaderBlob)->GetBufferSize()) });
	}

	SAFE_RELEASE(pErrorBlob);

	return hr;
}

// Where the chroma sample stands after the place asked for, t is negative and the place is in the
// segment before: the four texels have to be the ones round it. Left out, the curve was drawn past
// its end on every other line of MPEG-2 chroma, and column of MPEG-1.
const char code_CatmullRom_segment[] =
	"const float2 seg = t < 0.0 ? 1.0 : 0.0;\n"
	"t += seg;\n"
	"input.Tex -= seg * dxdy2;\n";

const char code_CatmullRom_weights[] =
	"float2 t2 = t * t;\n"
	"float2 t3 = t * t2;\n"
	"float2 w0 = t2 - (t3 + t) / 2;\n"
	"float2 w1 = t3 * 1.5 + 1 - t2 * 2.5;\n"
	"float2 w2 = t2 * 2 + t / 2 - t3 * 1.5;\n"
	"float2 w3 = (t3 - t2) / 2;\n";

const char code_Bicubic_UV[] =
	"float2 Q0 = c00 * w0.x + c10 * w1.x + c20 * w2.x + c30 * w3.x;\n"
	"float2 Q1 = c01 * w0.x + c11 * w1.x + c21 * w2.x + c31 * w3.x;\n"
	"float2 Q2 = c02 * w0.x + c12 * w1.x + c22 * w2.x + c32 * w3.x;\n"
	"float2 Q3 = c03 * w0.x + c13 * w1.x + c23 * w2.x + c33 * w3.x;\n"
	"colorUV = Q0 * w0.y + Q1 * w1.y + Q2 * w2.y + Q3 * w3.y;\n";


// A compute shader has no implicit derivatives, so it cannot call Sample. The pictures
// carry a single level, so naming that level reads the same texels: Sample(s, uv)
// becomes SampleLevel(s, uv, 0), and the offset, where there is one, stays last.
static void SampleAtTopLevel(std::string& code)
{
	constexpr std::string_view call = ".Sample(";
	constexpr std::string_view level = ".SampleLevel(";

	for (size_t at = code.find(call); at != std::string::npos; at = code.find(call, at)) {
		code.replace(at, call.length(), level);

		size_t pos = at + level.length();
		unsigned depth = 1, commas = 0;
		while (pos < code.length()) {
			const char c = code[pos];
			if (c == '(') {
				depth++;
			}
			else if (c == ')' && !--depth) {
				break;
			}
			else if (c == ',' && depth == 1 && ++commas == 2) {
				break;   // the offset follows, and the level goes before it
			}
			pos++;
		}
		code.insert(pos, ", 0");
		at = pos;
	}
}

// The polar kernel madVR and mpv call Jinc: jinc(d), windowed by a jinc stretched
// to the radius, cut at 3.2383 -- the third zero of jinc, mpv's ewa_lanczos. It is
// not separable, so the weights are a disc around each point, not a row and a column.
static double JincWindowed(const double d)
{
	constexpr double kRadius = 3.2383;      // the third zero of jinc
	constexpr double kFirstZero = 1.2196699;
	if (d >= kRadius) {
		return 0.0;
	}
	const auto jinc = [](const double x) {
		if (x < 1e-8) {
			return 1.0;
		}
		const double t = std::numbers::pi * x;
		return 2.0 * std::cyl_bessel_j(1.0, t) / t;
	};
	return jinc(d) * jinc(d * kFirstZero / kRadius);
}

// libplacebo's polar kernels, as its filters.c defines them at 29a56f92 (the commit
// FrankyRenderer takes). Three are entries of the list (ChromaListKernel); the others are
// there for a test hook, not a setting: MPCVR_CHROMA_EWA=<name> in the player's environment
// has any of the polar entries use that kernel instead, so that playback_test --chroma --ewa
// can measure them through the filter. Unset or unknown, each entry is its own kernel.
struct EwaKernel {
	const wchar_t* name;
	double radius;     // before the blur
	double blur;       // 0: none
	bool bCubic;       // the kernel: a cubic of b and c, else jinc
	int window;        // 0 none, 1 jinc, 2 sinc, 3 hann
	double b, c;
	double antiring;   // 0: none
};

static const EwaKernel kEwaKernels[] = {
	{ L"ewa_lanczos",          3.2383154841662362, 0.0,                       false, 1, 0, 0, 0.0 },
	{ L"ewa_lanczossharp",     3.2383154841662362, 0.98125058372237073562493, false, 1, 0, 0, 0.0 },
	{ L"ewa_lanczos4sharpest", 4.2410628637960698, 0.88451209326050047745788, false, 1, 0, 0, 0.8 },
	{ L"ewa_jinc",             3.2383154841662362, 0.0,                       false, 0, 0, 0, 0.0 },
	{ L"ewa_ginseng",          3.2383154841662362, 0.0,                       false, 2, 0, 0, 0.0 },
	{ L"ewa_hann",             3.2383154841662362, 0.0,                       false, 3, 0, 0, 0.0 },
	{ L"ewa_robidoux",         2.0, 0.0, true, 0, 12 / (19 + 9 * std::numbers::sqrt2), 113 / (58 + 216 * std::numbers::sqrt2), 0.0 },
	{ L"ewa_robidouxsharp",    2.0, 0.0, true, 0, 6 / (13 + 7 * std::numbers::sqrt2), 7 / (2 + 12 * std::numbers::sqrt2), 0.0 },
};

// The kernel of a polar entry of the list; nullptr for the Jinc, which keeps its own
// JincWindowed (its constants are the ones it has always had).
static const EwaKernel* ChromaListKernel(const int chromaScaling)
{
	switch (chromaScaling) {
	case CHROMA_EwaLanczosSharp:     return &kEwaKernels[1];
	case CHROMA_EwaLanczos4Sharpest: return &kEwaKernels[2];
	case CHROMA_EwaGinseng:          return &kEwaKernels[4];
	}
	return nullptr;
}

static bool IsPolarChroma(const int chromaScaling)
{
	return chromaScaling == CHROMA_Jinc || chromaScaling == CHROMA_EwaLanczosSharp
		|| chromaScaling == CHROMA_EwaLanczos4Sharpest || chromaScaling == CHROMA_EwaGinseng;
}

static const EwaKernel* ChromaEwaKernel()
{
	wchar_t name[64] = {};
	if (!GetEnvironmentVariableW(L"MPCVR_CHROMA_EWA", name, (DWORD)std::size(name))) {
		return nullptr;
	}
	for (const auto& k : kEwaKernels) {
		if (!_wcsicmp(k.name, name)) {
			return &k;
		}
	}
	return nullptr;
}

// libplacebo's pl_filter_sample: the kernel at d / blur, its window stretched over the
// radius the blur leaves.
static double EwaWeight(const EwaKernel& k, const double d)
{
	const double bound = k.blur > 0.0 ? k.radius * k.blur : k.radius;
	if (d > bound) {
		return 0.0;
	}
	const double x = k.blur > 0.0 ? d / k.blur : d;
	const auto jinc = [](const double v) {
		if (v < 1e-8) {
			return 1.0;
		}
		const double t = std::numbers::pi * v;
		return 2.0 * std::cyl_bessel_j(1.0, t) / t;
	};
	double w;
	if (k.bCubic) {
		const double b = k.b, c = k.c;
		const double p0 = 6 - 2 * b, p2 = -18 + 12 * b + 6 * c, p3 = 12 - 9 * b - 6 * c;
		const double q0 = 8 * b + 24 * c, q1 = -12 * b - 48 * c, q2 = 6 * b + 30 * c, q3 = -b - 6 * c;
		w = x < 1.0 ? (p0 + x * x * (p2 + x * p3)) / p0 : (q0 + x * (q1 + x * (q2 + x * q3))) / p0;
	} else {
		w = jinc(x);
	}
	switch (k.window) {
	case 1: w *= jinc(d / bound * 1.2196698912665045); break;
	case 2: {
		const double t = std::numbers::pi * (d / bound);
		w *= t < 1e-8 ? 1.0 : std::sin(t) / t;
		break;
	}
	case 3: w *= 0.5 + 0.5 * std::cos(std::numbers::pi * (d / bound)); break;
	}
	return w;
}

// The same kernel on 4:2:0 chroma, written out. Chroma sits at a fixed place among
// the luma pixels, so a pixel's position inside its chroma texel depends only on the
// parity of its coordinates: four sets of weights, known here once and for all, and
// the shader then only adds texels up. `sample` is the texel at an offset, `{}` twice
// for the offset; `target` is what the sum goes into.
//
// The four sets go through one sum, each texel's weight picked by the parity. Every 2x2
// block of pixels holds one pixel of each parity, so a branch per parity had each
// group of pixels run all four of them, a quarter of its pixels at a time: 130 texture
// reads in the shader and 1.10 ms a picture at 1080p on an RTX 4060, against 43 reads
// and 0.36 ms now (RenderDoc). A weight a parity does not use is a zero there, and the
// sums run in the same order as before; the GPU's compiler still arranges them its own
// way, and the 8-bit picture differs in 15 of its 8.3 million values, by one level.
//
// With shader model 5 the texels are gathered instead, four a fetch and Cb and Cr apart
// (gatherU, gatherV: "texUV.GatherRed" and "texUV.GatherGreen", or each its plane's
// GatherRed): the 41 texels of the default kernel lie in 14 2x2s, which makes 28 fetches of
// 41 on two planes, and of 82 on three.
struct PolarChroma {
	static constexpr int kReach = 4;
	static constexpr int kSide = 2 * kReach + 1;
	// [parity: x + 2y][row][column], normalized.
	double weights[4][kSide][kSide] = {};
	double arWeights[4][kSide][kSide] = {};
	double antiring = 0;      // 0: none
};

static PolarChroma PolarChromaWeights(const UINT chromaSubsampling, const EwaKernel* pKernel)
{
	PolarChroma polar;
	// Where the chroma sample sits, in chroma texels, from the centred position.
	const double sx = (chromaSubsampling == DXVA2_VideoChromaSubsampling_MPEG1) ? 0.0 : 0.25;
	const double sy = (chromaSubsampling == DXVA2_VideoChromaSubsampling_Cosited) ? 0.25 : 0.0;
	constexpr int kReach = PolarChroma::kReach;
	const EwaKernel* pHook = ChromaEwaKernel();
	const EwaKernel* pEwa = pHook ? pHook : pKernel;
	const auto weightAt = [pEwa](const double d) { return pEwa ? EwaWeight(*pEwa, d) : JincWindowed(d); };
	// libplacebo's anti-ringing for a polar kernel reads the texels nearer than the kernel's
	// first zero.
	double arRadius = 0.0;
	if (pEwa && pEwa->antiring > 0.0) {
		for (double d = 0.0; d < 8.0 && arRadius == 0.0; d += 0.001) {
			if (EwaWeight(*pEwa, d) <= 0.0) {
				arRadius = d;
			}
		}
	}

	polar.antiring = arRadius > 0.0 ? pEwa->antiring : 0.0;

	for (int py = 0; py < 2; py++) {
		for (int px = 0; px < 2; px++) {
			auto& w = polar.weights[px + 2 * py];
			double total = 0;
			for (int j = -kReach; j <= kReach; j++) {
				for (int i = -kReach; i <= kReach; i++) {
					const double dx = i + 0.5 - (px + 0.5) / 2 - sx;
					const double dy = j + 0.5 - (py + 0.5) / 2 - sy;
					const double d = std::sqrt(dx * dx + dy * dy);
					const double weight = weightAt(d);
					w[j + kReach][i + kReach] = weight;
					// Only a kernel that has the anti-ringing reads texels for it. Without
					// one the radius is 0, and chroma sited top-left puts a texel exactly
					// on a pixel, at a distance of 0: that one texel had the code below
					// read ewa_ar, which only an anti-ringing kernel declares, and the pass
					// did not compile -- for Jinc, EWA Lanczos Sharp and EWA Ginseng on
					// every source sited so, which UHD and HDR10 ones are.
					polar.arWeights[px + 2 * py][j + kReach][i + kReach] = (arRadius > 0.0 && d <= arRadius) ? std::max(weight, 0.0) : 0.0;
					total += weight;
				}
			}
			for (auto& row : w) {
				for (double& weight : row) {
					weight /= total;
				}
			}
		}
	}
	return polar;
}

// The same disc by 2x2s of texels, for Gather, which reads four in one fetch: the weights a
// parity, in the order Gather gives the texels, x (0,1), y (1,1), z (1,0), w (0,0).
struct PolarQuad {
	int i, j;
	double w[4][4], a[4][4];
	bool bAr;
};

static std::vector<PolarQuad> PolarQuads(const PolarChroma& polar)
{
	static constexpr int kAt[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
	std::vector<PolarQuad> best;
	for (int start = 0; start < 4; start++) {   // of the four ways to lay the 2x2s, the one with the fewest
		std::vector<PolarQuad> quads;
		for (int j = -PolarChroma::kReach - (start >> 1); j <= PolarChroma::kReach; j += 2) {
			for (int i = -PolarChroma::kReach - (start & 1); i <= PolarChroma::kReach; i += 2) {
				PolarQuad q = {};
				q.i = i;
				q.j = j;
				bool bUsed = false;
				for (int p = 0; p < 4; p++) {
					for (int k = 0; k < 4; k++) {
						const int x = i + kAt[k][0] + PolarChroma::kReach, y = j + kAt[k][1] + PolarChroma::kReach;
						if (x >= 0 && x < PolarChroma::kSide && y >= 0 && y < PolarChroma::kSide) {
							q.w[p][k] = polar.weights[p][y][x];
							q.a[p][k] = polar.arWeights[p][y][x];
							bUsed = bUsed || q.w[p][k] != 0.0;
							q.bAr = q.bAr || q.a[p][k] != 0.0;
						}
					}
				}
				if (bUsed) {
					quads.push_back(q);
				}
			}
		}
		if (best.empty() || quads.size() < best.size()) {
			best = std::move(quads);
		}
	}
	return best;
}

static std::string QuadMatrix(const double (&m)[4][4])
{
	std::string s = "float4x4(";
	for (int p = 0; p < 4; p++) {
		for (int k = 0; k < 4; k++) {
			s += std::format("{}{:.8f}", p + k ? ", " : "", m[p][k]);
		}
	}
	return s + ")";
}

// What AppendJincChroma420 needs before main when it gathers: libplacebo's soft minimum and
// maximum on four texels at once. No .w in what is generated: w is the picture's width here.
const char code_EwaRange[] =
	"float4 ewa_pow32(float4 x) { x *= x; x *= x; x *= x; x *= x; return x * x; }\n"
	"void ewa_range(float4 a, float4 s, inout float2 ar, inout float2 total)\n"
	"{\n"
	"const float4 lo = a * ewa_pow32(1.1 - s), hi = a * ewa_pow32(s + 0.1);\n"
	"ar += float2(dot(lo, 1.0 - s), dot(hi, s));\n"
	"total += float2(dot(lo, 1.0), dot(hi, 1.0));\n"
	"}\n";

static void AppendJincChroma420(const UINT chromaSubsampling, const EwaKernel* pKernel, const char* sample,
	const char* target, const char* gatherU, const char* gatherV, std::string& code)
{
	const PolarChroma polar = PolarChromaWeights(chromaSubsampling, pKernel);
	constexpr int kReach = PolarChroma::kReach;

	code.append(
		"uint2 jinc_parity = uint2(input.Tex * wh) & 1u;\n"
		"const float4 jinc_pick = float4(jinc_parity.x == 0u && jinc_parity.y == 0u, jinc_parity.x == 1u && jinc_parity.y == 0u,\n"
		"                                jinc_parity.x == 0u && jinc_parity.y == 1u, jinc_parity.x == 1u && jinc_parity.y == 1u);\n");
	code += std::format("{} = 0;\n", target);
	const bool bAntiring = polar.antiring > 0.0;
	if (bAntiring) {
		code.append("float4 ewa_ar = 0, ewa_wwsum = 0;\n");
	}
	if (gatherU) {
		// The corner the chroma texel shares with the one below it on the right: half a texel from
		// where any other four would be read, so that no rounding can move it.
		code.append(
			"const float2 jinc_corner = (float2(uint2(input.Tex * wh) >> 1u) + 1.0) * dxdy2;\n"
			"float4 jinc_w, jinc_u, jinc_v;\n");
		for (const PolarQuad& q : PolarQuads(polar)) {
			code += std::format("jinc_u = {0}(samp, jinc_corner, int2({2}, {3})); jinc_v = {1}(samp, jinc_corner, int2({2}, {3}));\n",
				gatherU, gatherV, q.i, q.j);
			code += std::format("jinc_w = mul(jinc_pick, {});\n", QuadMatrix(q.w));
			code += std::format("{} += float2(dot(jinc_w, jinc_u), dot(jinc_w, jinc_v));\n", target);
			if (bAntiring && q.bAr) {
				code += std::format("jinc_w = mul(jinc_pick, {});\n", QuadMatrix(q.a));
				code.append("ewa_range(jinc_w, jinc_u, ewa_ar.xy, ewa_wwsum.xy); ewa_range(jinc_w, jinc_v, ewa_ar.zw, ewa_wwsum.zw);\n");
			}
		}
	}
	for (int j = -kReach; j <= kReach && !gatherU; j++) {
		for (int i = -kReach; i <= kReach; i++) {
			const double* w[4] = {};
			const double* a[4] = {};
			bool bUsed = false, bAr = false;
			for (int p = 0; p < 4; p++) {
				w[p] = &polar.weights[p][j + kReach][i + kReach];
				a[p] = &polar.arWeights[p][j + kReach][i + kReach];
				bUsed = bUsed || *w[p] != 0.0;
				bAr = bAr || *a[p] != 0.0;
			}
			if (!bUsed) {
				continue;
			}
			if (bAr) {
				// libplacebo's soft minimum and maximum (sampling.c, polar): each texel weighed
				// by its kernel weight and by (1 - c + 0.1)^32 for the low end, (c + 0.1)^32 the high.
				code += "{\nconst float2 ewa_s = " + std::vformat(sample, std::make_format_args(i, j)) + ";\n";
				code += std::format("{} += dot(float4({:.8f}, {:.8f}, {:.8f}, {:.8f}), jinc_pick) * ewa_s;\n",
					target, *w[0], *w[1], *w[2], *w[3]);
				code += std::format("const float ewa_a = dot(float4({:.8f}, {:.8f}, {:.8f}, {:.8f}), jinc_pick);\n",
					*a[0], *a[1], *a[2], *a[3]);
				code.append(
					"const float4 ewa_cc = float4(1.0 - ewa_s.x, ewa_s.x, 1.0 - ewa_s.y, ewa_s.y);\n"
					"float4 ewa_ww = ewa_cc + 0.10; ewa_ww *= ewa_ww; ewa_ww *= ewa_ww; ewa_ww *= ewa_ww;\n"
					"ewa_ww *= ewa_ww; ewa_ww *= ewa_ww; ewa_ww *= ewa_a;\n"
					"ewa_ar += ewa_ww * ewa_cc; ewa_wwsum += ewa_ww;\n}\n");
				continue;
			}
			code += std::format("{} += dot(float4({:.8f}, {:.8f}, {:.8f}, {:.8f}), jinc_pick) * ",
				target, *w[0], *w[1], *w[2], *w[3]);
			code += std::vformat(sample, std::make_format_args(i, j));
			code.append(";\n");
		}
	}
	if (bAntiring) {
		code += std::format(
			"{{\nconst float4 ewa_e = ewa_ar / max(ewa_wwsum, 1e-30);\n"
			"const float2 ewa_lo = 1.0 - ewa_e.xz, ewa_hi = ewa_e.yw;\n"
			"float2 ewa_c = clamp({0}, ewa_lo, ewa_hi);\n"
			"ewa_c = ewa_lo > ewa_hi ? 0.5 * (ewa_lo + ewa_hi) : ewa_c;\n"
			"{0} = lerp({0}, ewa_c, {1:.3f});\n}}\n", target, polar.antiring);
	}
}

void ShaderGetPixels(
	const bool bDX11,
	const FmtConvParams_t& fmtParams,
	const UINT chromaSubsampling,
	int chromaScaling,
	const bool blendDeinterlace,
	const DXGI_FORMAT packedFormat,   // DXGI_FORMAT_UNKNOWN: a pixel shader, as usual
	const bool bGather,               // the code is compiled for shader model 5
	std::string& code)
{
	int planes = 1;
	if (bDX11) {
		if (fmtParams.pDX11Planes) {
			if (fmtParams.pDX11Planes->FmtPlane3) {
				planes = 3;
			}
			else if (fmtParams.pDX11Planes->FmtPlane2) {
				planes = 2;
			}
		}
	} else {
		if (fmtParams.pDX9Planes) {
			if (fmtParams.pDX9Planes->FmtPlane3) {
				planes = 3;
			}
			else if (fmtParams.pDX9Planes->FmtPlane2) {
				planes = 2;
			}
		}
	}
	DLog(L"ConvertColorShader: frame consists of {} planes", planes);

	// RAVU-zoom: the renderer has already brought Cb and Cr to the luma size, into
	// t1 and t2, sited on the luma pixels. The pixel shader then only reads them.
	const bool chromaPrescaled = bDX11 && chromaScaling == CHROMA_RAVU && fmtParams.Subsampling == 420 && planes >= 2;

	// The polar kernels (Jinc and libplacebo's) are written for 4:2:0 in planes, under
	// Direct3D 11. Catmull-Rom stands in for them anywhere else, and for a prescaler the
	// renderer could not start.
	const bool bJinc = bDX11 && IsPolarChroma(chromaScaling) && fmtParams.Subsampling == 420 && planes >= 2;
	const EwaKernel* pChromaKernel = bJinc ? ChromaListKernel(chromaScaling) : nullptr;
	if (!bJinc && (IsPolarChroma(chromaScaling) || chromaScaling == CHROMA_FSRCNNX8AR)) {
		chromaScaling = CHROMA_CatmullRom;
	}

	if (chromaPrescaled) {
		planes = 3;
	}

	const bool packed422 = (fmtParams.cformat == CF_YUY2 || fmtParams.cformat == CF_UYVY
		|| fmtParams.cformat == CF_Y210
		|| fmtParams.cformat == CF_Y216
		|| fmtParams.cformat == CF_v210);
	const bool blendDeint420 = (blendDeinterlace && fmtParams.Subsampling == 420);

	const char* strChromaPos = "";
	const char* strChromaPos2 = "";
	if (fmtParams.Subsampling == 420) {
		switch (chromaSubsampling) {
		case DXVA2_VideoChromaSubsampling_Cosited:
			strChromaPos = "+float2(dx*0.5,dy*0.5)";
			strChromaPos2 = "+float2(-0.25,-0.25)";
			DLog(L"ConvertColorShader: chroma location - Co-sited");
			break;
		case DXVA2_VideoChromaSubsampling_MPEG1:
			//strChromaPos = "";
			strChromaPos2 = "+float2(-0.5,-0.5)";
			DLog(L"ConvertColorShader: chroma location - MPEG-1");
			break;
		case DXVA2_VideoChromaSubsampling_MPEG2:
		default:
			strChromaPos = "+float2(dx*0.5,0)";
			strChromaPos2 = "+float2(-0.25,-0.5)";
			DLog(L"ConvertColorShader: chroma location - MPEG-2");
		}
	}
	else if (fmtParams.Subsampling == 422) {
		strChromaPos = "+float2(dx*0.5,0)";
		DLog(L"ConvertColorShader: chroma location - YUV 4:2:2");
	}

	if (chromaScaling == CHROMA_CatmullRom && fmtParams.Subsampling == 422) {
		code.append("#define CATMULLROM_05(c0,c1,c2,c3) (9*(c1+c2)-(c0+c3))*0.0625\n");
	}

	if (bDX11) {
		switch (planes) {
		case 1:
			code.append("Texture2D tex : register(t0);\n");
			break;
		case 2:
			code.append("Texture2D texY : register(t0);\n");
			code.append("Texture2D texUV : register(t1);\n");
			break;
		case 3:
			code.append("Texture2D texY : register(t0);\n");
			if (!chromaPrescaled && (fmtParams.cformat == CF_YV12 || fmtParams.cformat == CF_YV16 || fmtParams.cformat == CF_YV24)) {
				code.append("Texture2D texV : register(t1);\n");
				code.append("Texture2D texU : register(t2);\n");
			} else {
				code.append("Texture2D texU : register(t1);\n");
				code.append("Texture2D texV : register(t2);\n");
			}
			break;
		}

		code.append(
			"SamplerState samp : register(s0);\n"
			"SamplerState sampL : register(s1);\n");

		code.append(
			"struct PS_INPUT {"
				"float4 Pos : SV_POSITION;"
				"float2 Tex : TEXCOORD;"
			"};\n");
		if (bJinc && bGather) {
			code.append(code_EwaRange);
		}

		if (packedFormat != DXGI_FORMAT_UNKNOWN) {
			// One thread per pixel of the picture the video processor will read; the
			// reads and the chroma upsampling below are the pixel shader's, unchanged.
			code.append("RWTexture2D<uint> packed : register(u0);\n");
			code.append("\n[numthreads(8, 8, 1)]\nvoid main(uint3 threadId : SV_DispatchThreadID)\n{\n");
			code.append(
				"uint packedW, packedH;\n"
				"packed.GetDimensions(packedW, packedH);\n"
				"if (threadId.x >= packedW || threadId.y >= packedH) {\n"
					"return;\n"
				"}\n"
				"PS_INPUT input;\n"
				"input.Pos = 0;\n"
				"input.Tex = ((float2)threadId.xy + 0.5) / wh;\n");
		} else {
			code.append("\nfloat4 main(PS_INPUT input) : SV_Target\n{\n");
		}

		switch (planes) {
		case 1:
			switch (fmtParams.cformat) {
			default:
				code.append("float4 color = tex.Sample(samp, input.Tex);\n");
				break;
			case CF_AYUV:
				code.append("float4 color = tex.Sample(samp, input.Tex).zyxw;\n");
				break;
			case CF_Y410:
			case CF_Y416:
				code.append("float4 color = tex.Sample(samp, input.Tex).yxzw;\n");
				break;
			}
			if (fmtParams.cformat == CF_UYVY) {
				code.append("if (fmod(input.Tex.x*w, 2) < 1.0) {\n"
					"color = float4(color.yxz, 1);\n"
					"} else {\n");
				if (chromaScaling == CHROMA_CatmullRom) {
					code.append(
						"float2 c0 = tex.Sample(samp, input.Tex, int2(-1, 0)).xz;\n"
						"float2 c1 = color.xz;\n"
						"float2 c2 = tex.Sample(samp, input.Tex, int2(1, 0)).xz;\n"
						"float2 c3 = tex.Sample(samp, input.Tex, int2(2, 0)).xz;\n"
						"float2 chroma = CATMULLROM_05(c0,c1,c2,c3);\n");
				} else { // linear
					code.append("float2 chroma = (color.xz + tex.Sample(samp, input.Tex, int2(1, 0)).xz) * 0.5;\n");
				}
				code.append("color = float4(color[3], chroma, 1);\n"
					"}\n");
			}
			else if (packed422) {
				code.append("if (fmod(input.Tex.x*w, 2) < 1.0) {\n"
					"color = float4(color.xyw, 1);\n"
					"} else {\n");
				if (chromaScaling == CHROMA_CatmullRom) {
					code.append(
						"float2 c0 = tex.Sample(samp, input.Tex, int2(-1, 0)).yw;\n"
						"float2 c1 = color.yw;\n"
						"float2 c2 = tex.Sample(samp, input.Tex, int2(1, 0)).yw;\n"
						"float2 c3 = tex.Sample(samp, input.Tex, int2(2, 0)).yw;\n"
						"float2 chroma = CATMULLROM_05(c0,c1,c2,c3);\n");
				} else { // linear
					code.append("float2 chroma = (color.yw + tex.Sample(samp, input.Tex, int2(1, 0)).yw) * 0.5;\n");
				}
				code.append("color = float4(color.z, chroma, 1);\n"
					"}\n");
			}
			break;
		case 2:
			code.append("float colorY = texY.Sample(samp, input.Tex).r;\n");
			if (blendDeint420) {
				code.append(
					"float y1 = texY.Sample(samp, input.Tex, int2(0, -1));\n"
					"float y2 = texY.Sample(samp, input.Tex, int2(0, 1));\n"
					"colorY = (colorY * 2 + y1 + y2) / 4;\n");
			}
			code.append("float2 colorUV;\n");
			if (chromaScaling == CHROMA_Nearest || fmtParams.Subsampling == 444) {
				code.append("colorUV = texUV.Sample(samp, input.Tex).rg;\n");
			}
			else if (chromaScaling == CHROMA_CatmullRom && fmtParams.Subsampling == 420) {
				code += std::format("float2 t = frac(input.Tex * (wh*0.5)){};\n", strChromaPos2);
				code.append(code_CatmullRom_segment);
				code.append(code_CatmullRom_weights);
				for (int y = 0; y < 4; y++) {
					for (int x = 0; x < 4; x++) {
						code += std::format("float2 c{}{} = texUV.Sample(samp, input.Tex, int2({}, {})).rg;\n", x, y, x-1, y-1);
					}
				}
				code.append(code_Bicubic_UV);
			}
			else if (bJinc) {
				AppendJincChroma420(chromaSubsampling, pChromaKernel, "texUV.Sample(samp, input.Tex, int2({}, {})).rg", "colorUV",
					bGather ? "texUV.GatherRed" : nullptr, "texUV.GatherGreen", code);
			}
			else if (chromaScaling == CHROMA_CatmullRom && fmtParams.Subsampling == 422) {
				code.append(
					"if (fmod(input.Tex.x*w, 2) < 1.0) {\n"
						"colorUV = texUV.Sample(samp, input.Tex).rg;\n"
					"} else {\n"
						"input.Tex.x -= dx;\n"
						"float2 c0 = texUV.Sample(samp, input.Tex + float2(-2*dx, 0)).rg;\n"
						"float2 c1 = texUV.Sample(samp, input.Tex).rg;\n"
						"float2 c2 = texUV.Sample(samp, input.Tex + float2(2*dx, 0)).rg;\n"
						"float2 c3 = texUV.Sample(samp, input.Tex + float2(4*dx, 0)).rg;\n"
						"colorUV = CATMULLROM_05(c0,c1,c2,c3);\n"
					"}\n");
			}
			else { // CHROMA_Bilinear
				code += std::format("float2 pos = input.Tex{};\n", strChromaPos);
				code.append(
					"colorUV = texUV.Sample(sampL, pos).rg;\n"
				);
			}
			code.append("float4 color = float4(colorY, colorUV, 1);\n");
			break;
		case 3:
			code.append("float colorY = texY.Sample(samp, input.Tex).r;\n");
			if (blendDeint420) {
				code.append(
					"float y1 = texY.Sample(samp, input.Tex, int2(0, -1));\n"
					"float y2 = texY.Sample(samp, input.Tex, int2(0, 1));\n"
					"colorY = (colorY * 2 + y1 + y2) / 4;\n");
			}
			code.append("float2 colorUV;\n");
			if (chromaScaling == CHROMA_Nearest || fmtParams.Subsampling == 444 || chromaPrescaled) {
				code.append(
					"colorUV[0] = texU.Sample(samp, input.Tex).r;\n"
					"colorUV[1] = texV.Sample(samp, input.Tex).r;\n"
				);
			}
			else if (chromaScaling == CHROMA_CatmullRom && fmtParams.Subsampling == 420) {
				code += std::format("float2 t = frac(input.Tex * (wh*0.5)){};\n", strChromaPos2);
				code.append(code_CatmullRom_segment);
				code.append(code_CatmullRom_weights);
				code.append("float2 c00,c10,c20,c30,c01,c11,c21,c31,c02,c12,c22,c32,c03,c13,c23,c33;\n");
				for (int y = 0; y < 4; y++) {
					for (int x = 0; x < 4; x++) {
						code += std::format("c{}{}[0] = texU.Sample(samp, input.Tex, int2({}, {})).r;\n", x, y, x-1, y-1);
						code += std::format("c{}{}[1] = texV.Sample(samp, input.Tex, int2({}, {})).r;\n", x, y, x-1, y-1);
					}
				}
				code.append(code_Bicubic_UV);
			}
			else if (bJinc) {
				AppendJincChroma420(chromaSubsampling, pChromaKernel,
					"float2(texU.Sample(samp, input.Tex, int2({0}, {1})).r, texV.Sample(samp, input.Tex, int2({0}, {1})).r)",
					"colorUV", bGather ? "texU.GatherRed" : nullptr, "texV.GatherRed", code);
			}
			else if (chromaScaling == CHROMA_CatmullRom && fmtParams.Subsampling == 422) {
				code.append(
					"if (fmod(input.Tex.x*w, 2) < 1.0) {\n"
						"colorUV[0] = texU.Sample(samp, input.Tex).r;\n"
						"colorUV[1] = texV.Sample(samp, input.Tex).r;\n"
					"} else {\n"
						"input.Tex.x -= dx;\n"
						"float2 c0,c1,c2,c3;\n"
						"c0[0] = texU.Sample(samp, input.Tex + float2(-2*dx, 0)).r;\n"
						"c1[0] = texU.Sample(samp, input.Tex).r;\n"
						"c2[0] = texU.Sample(samp, input.Tex + float2(2*dx, 0)).r;\n"
						"c3[0] = texU.Sample(samp, input.Tex + float2(4*dx, 0)).r;\n"
						"c0[1] = texV.Sample(samp, input.Tex + float2(-2*dx, 0)).r;\n"
						"c1[1] = texV.Sample(samp, input.Tex).r;\n"
						"c2[1] = texV.Sample(samp, input.Tex + float2(2*dx, 0)).r;\n"
						"c3[1] = texV.Sample(samp, input.Tex + float2(4*dx, 0)).r;\n"
						"colorUV = CATMULLROM_05(c0,c1,c2,c3);\n"
					"}\n");
			}
			else { // CHROMA_Bilinear
				code += std::format("float2 pos = input.Tex{};\n", strChromaPos);
				code.append(
					"colorUV[0] = texU.Sample(sampL, pos).r;\n"
					"colorUV[1] = texV.Sample(sampL, pos).r;\n"
				);
			}
			code.append("float4 color = float4(colorY, colorUV, 1);\n");
			break;
		}
	}
	else {
		switch (planes) {
		case 1:
			code.append("sampler s0 : register(s0);\n");
			break;
		case 2:
			code.append("sampler sY : register(s0);\n");
			code.append("sampler sUV : register(s1);\n");
			break;
		case 3:
			code.append("sampler sY : register(s0);\n");
			if (fmtParams.cformat == CF_YV12 || fmtParams.cformat == CF_YV16 || fmtParams.cformat == CF_YV24) {
				code.append("sampler sV : register(s1);\n");
				code.append("sampler sU : register(s2);\n");
			} else {
				code.append("sampler sU : register(s1);\n");
				code.append("sampler sV : register(s2);\n");
			}
			break;
		}

		switch (planes) {
		case 1:
			code.append(
				"\n"
				"float4 main(float2 tex : TEXCOORD0) : COLOR\n"
				"{\n"
			);
			switch (fmtParams.cformat) {
			default:
				code.append("float4 color = tex2D(s0, tex);\n");
				break;
			case CF_AYUV:
				code.append("float4 color = tex2D(s0, tex).xyzw;\n");
				break;
			case CF_Y410:
			case CF_Y416:
				code.append("float4 color = tex2D(s0, tex).yxzw;\n");
				break;
			}
			if (fmtParams.cformat == CF_UYVY) {
				code.append("if (fmod(tex.x*w, 2) < 1.0) {\n"
					"color = float4(color.yzx, 1);\n"
					"} else {\n");
				if (chromaScaling == CHROMA_CatmullRom) {
					code.append(
						"float2 c0 = tex2D(s0, tex + float2(-dx, 0)).zx;\n"
						"float2 c1 = color.zx;\n"
						"float2 c2 = tex2D(s0, tex + float2(dx, 0)).zx;\n"
						"float2 c3 = tex2D(s0, tex + float2(2*dx, 0)).zx;\n"
						"float2 chroma = CATMULLROM_05(c0,c1,c2,c3);\n");
				} else { // linear
					code.append("float2 chroma = (color.zx + tex2D(s0, tex + float2(dx, 0)).zx) * 0.5;\n");
				}
				code.append("color = float4(color[3], chroma, 1);\n"
					"}\n");
			}
			else if (packed422) {
				code.append("if (fmod(tex.x*w, 2) < 1.0) {\n"
					"color = float4(color.zyw, 1);\n"
					"} else {\n");
				if (chromaScaling == CHROMA_CatmullRom) {
					code.append(
						"float2 c0 = tex2D(s0, tex + float2(-dx, 0)).yw;\n"
						"float2 c1 = color.yw;\n"
						"float2 c2 = tex2D(s0, tex + float2(dx, 0)).yw;\n"
						"float2 c3 = tex2D(s0, tex + float2(2*dx, 0)).yw;\n"
						"float2 chroma = CATMULLROM_05(c0,c1,c2,c3);\n");
				} else { // linear
					code.append("float2 chroma = (color.yw + tex2D(s0, tex + float2(dx, 0)).yw) * 0.5;\n");
				}
				code.append("color = float4(color.x, chroma, 1);\n"
					"}\n");
			}
			break;
		case 2:
			code.append(
				"\n"
				"float4 main(float2 t0 : TEXCOORD0, float2 t1 : TEXCOORD1) : COLOR\n"
				"{\n"
				"float colorY = tex2D(sY, t0).r;\n");
			if (blendDeint420) {
				code.append(
					"float y1 = tex2D(sY, t0 + float2(0, -dy)).r;\n"
					"float y2 = tex2D(sY, t0 + float2(0, dy)).r;\n"
					"colorY = (colorY * 2 + y1 + y2) / 4;\n");
			}
			code.append("float2 colorUV;\n");
			if (chromaScaling == CHROMA_Nearest || fmtParams.Subsampling == 444) {
				if (fmtParams.cformat == CF_NV12) {
					code.append("colorUV = tex2D(sUV, t0).ra;\n");
				} else {
					code.append("colorUV = tex2D(sUV, t0).rg;\n");
				}
			}
			else if (chromaScaling == CHROMA_CatmullRom && fmtParams.Subsampling == 420) {
				code.append("float2 pos = t0 * (wh*0.5);\n"
					"float2 t = frac(pos);\n"
					"pos -= t;\n");
				code += std::format("t = t{};\n", strChromaPos2);
				code.append("float2 seg = t < 0.0 ? 1.0 : 0.0;\nt += seg;\npos -= seg;\n"); // code_CatmullRom_segment, as Direct3D 9 has it
				code.append(code_CatmullRom_weights);
				for (int y = 0; y < 4; y++) {
					for (int x = 0; x < 4; x++) {
						if (fmtParams.cformat == CF_NV12) {
							code += std::format("float2 c{}{} = tex2D(sUV, (pos + float2({}+0.5, {}+0.5))*dxdy2).ra;\n", x, y, x - 1, y - 1);
						} else {
							code += std::format("float2 c{}{} = tex2D(sUV, (pos + float2({}+0.5, {}+0.5))*dxdy2).rg;\n", x, y, x - 1, y - 1);
						}
					}
				}
				code.append(code_Bicubic_UV);
			}
			else if (chromaScaling == CHROMA_CatmullRom && fmtParams.Subsampling == 422) {
				code.append(
					"if (fmod(t0.x*w, 2) < 1.0) {\n"
						"t0.x += 0.5*dx;\n"
						"colorUV = tex2D(sUV, t0).rg;\n"
					"} else {\n"
						"t0.x -= 0.5*dx;\n"
						"float2 c0 = tex2D(sUV, t0 + float2(-2*dx, 0)).rg;\n"
						"float2 c1 = tex2D(sUV, t0).rg;\n"
						"float2 c2 = tex2D(sUV, t0 + float2(2*dx, 0)).rg;\n"
						"float2 c3 = tex2D(sUV, t0 + float2(4*dx, 0)).rg;\n"
						"colorUV = CATMULLROM_05(c0,c1,c2,c3);\n"
					"}\n");
			}
			else { // CHROMA_Bilinear
				if (fmtParams.cformat == CF_NV12) {
					code.append("colorUV = tex2D(sUV, t1).ra;\n");
				} else {
					code.append("colorUV = tex2D(sUV, t1).rg;\n");
				}
			}
			code.append("float4 color = float4(colorY, colorUV, 1);\n");
			break;
		case 3:
			code.append(
				"\n"
				"float4 main(float2 t0 : TEXCOORD0, float2 t1 : TEXCOORD1) : COLOR\n"
				"{\n"
				"float colorY = tex2D(sY, t0).r;\n");
			if (blendDeint420) {
				code.append(
					"float y1 = tex2D(sY, t0 + float2(0, -dy)).r;\n"
					"float y2 = tex2D(sY, t0 + float2(0, dy)).r;\n"
					"colorY = (colorY * 2 + y1 + y2) / 4;\n");
			}
			code.append("float2 colorUV;\n");
			if (chromaScaling == CHROMA_Nearest || fmtParams.Subsampling == 444) {
				code.append(
					"colorUV[0] = tex2D(sU, t0).r;\n"
					"colorUV[1] = tex2D(sV, t0).r;\n"
				);
			}
			else if (chromaScaling == CHROMA_CatmullRom && fmtParams.Subsampling == 420) {
				code.append("float2 pos = t0 * (wh*0.5);\n"
					"float2 t = frac(pos);\n"
					"pos -= t;\n");
				code += std::format("t = t{};\n", strChromaPos2);
				code.append("float2 seg = t < 0.0 ? 1.0 : 0.0;\nt += seg;\npos -= seg;\n"); // code_CatmullRom_segment, as Direct3D 9 has it
				code.append(code_CatmullRom_weights);
				code.append("float2 c00,c10,c20,c30,c01,c11,c21,c31,c02,c12,c22,c32,c03,c13,c23,c33;\n");
				for (int y = 0; y < 4; y++) {
					for (int x = 0; x < 4; x++) {
						code += std::format("c{}{}[0] = tex2D(sU, (pos + float2({}+0.5, {}+0.5))*dxdy2).r;\n", x, y, x-1, y-1);
						code += std::format("c{}{}[1] = tex2D(sV, (pos + float2({}+0.5, {}+0.5))*dxdy2).r;\n", x, y, x-1, y-1);
					}
				}
				code.append(code_Bicubic_UV);
			}
			else if (chromaScaling == CHROMA_CatmullRom && fmtParams.Subsampling == 422) {
				code.append(
					"if (fmod(t0.x*w, 2) < 1.0) {\n"
						"t0.x += 0.5*dx;\n"
						"colorUV[0] = tex2D(sU, t0).r;\n"
						"colorUV[1] = tex2D(sV, t0).r;\n"
					"} else {\n"
						"t0.x -= 0.5*dx;\n"
						"float2 c0,c1,c2,c3;\n"
						"c0[0] = tex2D(sU, t0 + float2(-2*dx, 0)).r;\n"
						"c1[0] = tex2D(sU, t0).r;\n"
						"c2[0] = tex2D(sU, t0 + float2(2*dx, 0)).r;\n"
						"c3[0] = tex2D(sU, t0 + float2(4*dx, 0)).r;\n"
						"c0[1] = tex2D(sV, t0 + float2(-2*dx, 0)).r;\n"
						"c1[1] = tex2D(sV, t0).r;\n"
						"c2[1] = tex2D(sV, t0 + float2(2*dx, 0)).r;\n"
						"c3[1] = tex2D(sV, t0 + float2(4*dx, 0)).r;\n"
						"colorUV = CATMULLROM_05(c0,c1,c2,c3);\n"
					"}\n");
			}
			else { // CHROMA_Bilinear
				code.append(
					"colorUV[0] = tex2D(sU, t1).r;\n"
					"colorUV[1] = tex2D(sV, t1).r;\n"
				);
			}
			code.append("float4 color = float4(colorY, colorUV, 1);\n");
			break;
		}
	}
}

void ShaderDoviReshapePoly(std::string& code)
{
	code.append(
		"// dovi reshape\n"
		"float3 sig = saturate(color.rgb);\n"
		"[unroll(3)]\n"
		"for (uint c = 0; c < 3; c++) {\n"
		"    float s = sig[c];\n"
		"    #define test(i) (s < curves[c].pivots_data[i])\n"
		"    #define coef(i) curves[c].coeffs_data[i]\n"
		"    float4 coeffs = test(3)\n"
		"        ? (test(1) ? (test(0) ? coef(0) : coef(1))\n"
		"                   : (test(2) ? coef(2) : coef(3)))\n"
		"        : (test(5) ? (test(4) ? coef(4) : coef(5))\n"
		"                   : (test(6) ? coef(6) : coef(7)));\n"
		"    #undef test\n"
		"    #undef coef\n"
		"    s = (coeffs.z * s + coeffs.y) * s + coeffs.x;\n"
		"    color[c] = saturate(s);\n"
		"}\n"
	);
}

void ShaderDoviReshape(std::string& code)
{
	// based on libplacebo source code
	code.append(
		"{// dovi reshape\n"
		"    const float3 sig = saturate(color.rgb);\n"
		"    [unroll(3)]\n"
		"    for (uint c = 0; c < 3; c++) {\n"
		"        float s = sig[c];\n"
		"        #define test(i) (s < curves[c].pivots_data[i])\n"
		"        #define coef(i) curves[c].coeffs_data[i]\n"
		"        float4 coeffs = test(3)\n"
		"            ? (test(1) ? (test(0) ? coef(0) : coef(1))\n"
		"                       : (test(2) ? coef(2) : coef(3)))\n"
		"            : (test(5) ? (test(4) ? coef(4) : coef(5))\n"
		"                       : (test(6) ? coef(6) : coef(7)));\n"
		"        #undef test\n"
		"        #undef coef\n"
		"        if (curves[c].params.methods == PS_RESHAPE_POLY + PS_RESHAPE_MMR) {\n"
		"            if (coeffs[3] == 0.0) {\n"
		"                // reshape_poly\n"
		"                s = (coeffs.z * s + coeffs.y) * s + coeffs.x;\n"
		"            } else {\n"
		"                s = reshape_mmr(coeffs, sig, c, curves[c].params.mmr_single, curves[c].params.min_order, curves[c].params.max_order);\n"
		"            }\n"
		"        } else if (curves[c].params.methods == PS_RESHAPE_POLY) {\n"
		"            // reshape_poly\n"
		"            s = (coeffs.z * s + coeffs.y) * s + coeffs.x;\n"
		"        } else {\n"
		"            s = reshape_mmr(coeffs, sig, c, curves[c].params.mmr_single, curves[c].params.min_order, curves[c].params.max_order);\n"
		"        }\n"
		"        color[c] = saturate(s);\n"
		"    }\n"
		"}\n"
	);
}

//////////////////////////////

HRESULT GetShaderConvertColor(
	const bool bDX11,
	const UINT width,
	const long texW, long texH,
	const RECT rect,
	const FmtConvParams_t& fmtParams,
	const DXVA2_ExtendedFormat exFmt,
	const MediaSideDataDOVIMetadata* const pDoviMetadata,
	const int chromaScaling,
	const int convertType,
	const bool blendDeinterlace,
	const bool bSdrToneMapping,
	ID3DBlob** ppCode,
	const bool bShaderModel5)
{
	DLog(L"GetShaderConvertColor() started for {} {}x{} extfmt:{:#010x} chroma:{}", fmtParams.str, texW, texH, exFmt.value, chromaScaling);

	std::string code;
	HRESULT hr = S_OK;
	LPVOID data;
	DWORD size;

	const bool bBT2020Primaries = (exFmt.VideoPrimaries == MFVideoPrimaries_BT2020);
	const bool bConvertHDRtoSDR = (convertType == SHADER_CONVERT_TO_SDR && (exFmt.VideoTransferFunction == MFVideoTransFunc_2084 || exFmt.VideoTransferFunction == MFVideoTransFunc_HLG || pDoviMetadata));
	const bool bApplyHLG = (exFmt.VideoTransferFunction == MFVideoTransFunc_HLG && !pDoviMetadata);
	const bool bConvertHLGtoPQ = (convertType == SHADER_CONVERT_TO_PQ && bApplyHLG);

	if (bApplyHLG) {
		hr = GetDataFromResource(data, size, IDF_HLSL_HLG);
		if (S_OK == hr) {
			code.append((LPCSTR)data, size);
			code += '\n';
		}
	}

	if (bConvertHDRtoSDR || bConvertHLGtoPQ || pDoviMetadata) {
		hr = GetDataFromResource(data, size, IDF_HLSL_ST2084);
		if (S_OK == hr) {
			code.append((LPCSTR)data, size);
			code += '\n';
		}
	}

	if (bBT2020Primaries || bConvertHDRtoSDR) {
		float matrix_conv_prim[3][3];
		GetColorspaceGamutConversionMatrix(matrix_conv_prim, MP_CSP_PRIM_BT_2020, MP_CSP_PRIM_BT_709);
		code.append("static const float3x3 matrix_conv_prim = {\n");
		for (int i = 0; i < 3; i++) {
			for (int j = 0; j < 3; j++) {
				code += std::format("{}, ", matrix_conv_prim[i][j]);
			}
			code.append("\n");
		}
		code.append("};\n");
	}

	if (bConvertHDRtoSDR) {
		hr = GetDataFromResource(data, size, IDF_HLSL_HDR_TONE_MAPPING);
		if (S_OK == hr) {
			code.append((LPCSTR)data, size);
			code += '\n';
		}
		if (bSdrToneMapping) {
			hr = GetDataFromResource(data, size, IDF_HLSL_HDR_TONE_MAPPING_SPLINE);
			if (S_OK == hr) {
				code.append((LPCSTR)data, size);
				code += '\n';
			}
		}
	}

	const bool packed422 = (fmtParams.cformat == CF_YUY2 || fmtParams.cformat == CF_UYVY
		|| fmtParams.cformat == CF_Y210
		|| fmtParams.cformat == CF_Y216
		|| fmtParams.cformat == CF_v210);
	const bool fix422 = (packed422 && texW * 2 == width);

	code += std::format("#define w {}\n", fix422 ? width : texW);
	code += std::format("#define dx (1.0/{})\n", texW);
	code += std::format("#define dy (1.0/{})\n", texH);
	code += std::format("static const float2 wh = {{{}, {}}};\n", fix422 ? width : texW, texH);
	code += std::format("static const float2 dxdy2 = {{2.0/{}, 2.0/{}}};\n", texW, texH);

	if (bDX11) {
		code.append(
			"cbuffer PS_COLOR_TRANSFORM : register(b0) {\n"
			"float3 cm_r;\n" // NB: sizeof(float3) == sizeof(float4)
			"float3 cm_g;\n"
			"float3 cm_b;\n"
			"float3 cm_c;\n"
			"};\n"
		);
		if (bConvertHDRtoSDR) {
			code.append(
				"cbuffer PS_PARAMETERS : register(b1) {\n"
				"float LuminanceScale;\n"
				"float param2;\n"
				"};\n"
			);
		}
	}
	else {
		code.append(
			"float3 cm_r : register(c0);\n"
			"float3 cm_g : register(c1);\n"
			"float3 cm_b : register(c2);\n"
			"float3 cm_c : register(c3);\n"
		);
		if (bConvertHDRtoSDR) {
			code.append(
				"float4 parameters : register(c4);\n"
				"#define LuminanceScale parameters[0]\n"
				"#define param2         parameters[1]\n"
			);
		}
	}

	bool has_mmr = false;

	if (pDoviMetadata) {
		if (bDX11) {
			for (const auto& curve : pDoviMetadata->Mapping.curves) {
				for (uint8_t i = 0; i < (curve.num_pivots - 1); i++) {
					if (curve.mapping_idc[i] == 1) {
						has_mmr = true;
						break;
					}
				}
			}

			if (has_mmr) {
				code.append(
					"#define PS_RESHAPE_POLY 1\n"
					"#define PS_RESHAPE_MMR  2\n"
					"struct PS_DOVI_CURVE {\n"
					"    float pivots_data[7];\n" // NB: sizeof(float) == sizeof(float4)
					"    float4 coeffs_data[8];\n"
					"    float4 mmr_data[8 * 6];\n"
					"    struct {\n"
					"        uint methods;\n"
					"        uint mmr_single;\n"
					"        uint min_order;\n"
					"        uint max_order;\n"
					"    } params;\n"
					"};\n"
					"cbuffer PS_DOVI_CURVES : register(b2) {\n"
					"    PS_DOVI_CURVE curves[3];\n"
					"};\n"
				);
				code.append(
					"const float reshape_mmr(const float4 coeffs, const float3 sig, uint c,\n"
					"    const uint mmr_single, const uint min_order, const uint max_order)\n"
					"{\n"
					"    uint mmr_idx = mmr_single ? 0u : uint(coeffs.y);\n"
					"    float s = coeffs.x;\n"
					"    float4 sigX;\n"
					"    sigX.xyz = sig.xxy * sig.yzz;\n"
					"    sigX[3] = sigX.x * sig.z;\n"
					"    s += dot(curves[c].mmr_data[mmr_idx + 0].xyz, sig);\n"
					"    s += dot(curves[c].mmr_data[mmr_idx + 1], sigX);\n"
					"    if (max_order >= 2) {\n"
					"        uint order = uint(coeffs[3]);\n"
					"        if (min_order < 2 && order < 2) {\n"
					"            return s;\n"
					"        }\n"
					"        float3 sig2 = sig * sig;\n"
					"        float4 sigX2 = sigX * sigX;\n"
					"        s += dot(curves[c].mmr_data[mmr_idx + 2].xyz, sig2);\n"
					"        s += dot(curves[c].mmr_data[mmr_idx + 3], sigX2);\n"
					"        if (max_order == 3) {\n"
					"            if (min_order < 3 && order < 3) {\n"
					"                return s;\n"
					"            }\n"
					"            s += dot(curves[c].mmr_data[mmr_idx + 4].xyz, sig2 * sig);\n"
					"            s += dot(curves[c].mmr_data[mmr_idx + 5], sigX2 * sigX);\n"
					"        }\n"
					"    }\n"
					"    return s;\n"
					"}\n"
				);
			}
			else {
				code.append(
					"struct PS_DOVI_POLY_CURVE {\n"
					"    float pivots_data[7];\n" // NB: sizeof(float) == sizeof(float4)
					"    float4 coeffs_data[8];\n"
					"};\n"
					"cbuffer PS_DOVI_POLY_CURVES : register(b2) {\n"
					"    PS_DOVI_POLY_CURVE curves[3];\n"
					"};\n"
				);
			}

			code.append(
				"cbuffer DolbyConstants : register(b3) {\n"
				"    float ChromaWeight;\n"
				"    float SaturationGain;\n"
				"    float TrimSlope;\n"
				"    float TrimOffset;\n"
				"    float TrimPower;\n"
				"    uint L2Enabled;\n"
				"    float L2Padding[2];\n"
				"}; \n"
			);
			code.append(
				"float4 DolbyVisionTrims(float4 color)\n"
				"{\n"
				"    color = pow((color * TrimSlope) + TrimOffset, TrimPower);\n"
				"    color.rgb = max(color.rgb, 0.00001);\n"
				"    float Y = 0.2627f * color.r + 0.6780f * color.g + 0.0593f * color.b;\n"
				"    color = color * pow((1.0 + ChromaWeight) * color / Y, SaturationGain);\n"
				"    return color;\n"
				"}\n"
			);
		}
		else {
			code.append(
				"struct PS_DOVI_POLY_CURVE {\n"
				"    float pivots_data[7];\n" // NB: sizeof(float) == sizeof(float4)
				"    float4 coeffs_data[8];\n"
				"};\n"
				"PS_DOVI_POLY_CURVE curves[3] : register(c5);\n"
			);
		}
	}

	ShaderGetPixels(bDX11, fmtParams, exFmt.VideoChromaSubsampling, chromaScaling, blendDeinterlace, DXGI_FORMAT_UNKNOWN, bShaderModel5, code);

	if (pDoviMetadata) {
		if (has_mmr) {
			ShaderDoviReshape(code);
		} else {
			ShaderDoviReshapePoly(code);
		}
	}

	code.append("//convert color\n");
	code.append("color.rgb = float3(mul(cm_r, color.rgb), mul(cm_g, color.rgb), mul(cm_b, color.rgb)) + cm_c;\n");

	bool isLinear = false;

	if (pDoviMetadata) {
		float dovi_lms2rgb[3][3] = {
			{ 3.06441879f, -2.16597676f,  0.10155818f},
			{-0.65612108f,  1.78554118f, -0.12943749f},
			{ 0.01736321f, -0.04725154f,  1.03004253f},
		};
		float linear[3][3];
		for (int i = 0; i < 3; i++) {
			linear[i][0] = (float)pDoviMetadata->ColorMetadata.rgb_to_lms_matrix[i * 3 + 0];
			linear[i][1] = (float)pDoviMetadata->ColorMetadata.rgb_to_lms_matrix[i * 3 + 1];
			linear[i][2] = (float)pDoviMetadata->ColorMetadata.rgb_to_lms_matrix[i * 3 + 2];
		}
		float mat[3][3];
		mul_matrix3x3(mat, dovi_lms2rgb, linear);

		code.append("float3x3 mat = {\n");
		code += std::format("{}, {}, {},\n", mat[0][0], mat[0][1], mat[0][2]);
		code += std::format("{}, {}, {},\n", mat[1][0], mat[1][1], mat[1][2]);
		code += std::format("{}, {}, {}\n", mat[2][0], mat[2][1], mat[2][2]);
		code.append("};\n");

		// PQ EOTF
		code.append(
			"color = max(color, 0.0);\n"
			"color = ST2084ToLinear(color, 1.0);\n"
		);

		// LMS matrix
		code.append("color.rgb = mul(mat, color.rgb); \n");

		// PQ OETF
		code.append(
			"color = max(color, 0.0);\n"
			"color = LinearToST2084(color, 1.0);\n"
		);
	}

	if (bConvertHDRtoSDR) {
		if (bApplyHLG) {
			code.append(
				"color = saturate(color);\n"
				"color.rgb = HLGtoLinear(color.rgb);\n"
				"color = LinearToST2084(color, 10000.0);\n"
			);
		}

		code.append(
			"color = saturate(color);\n"
		);
		if (pDoviMetadata && bDX11) {
			code.append(
				"if (L2Enabled) color = DolbyVisionTrims(color);\n"
			);
		}
		code.append("color = ST2084ToLinear(color, LuminanceScale);\n");
		if (bSdrToneMapping) {
			code.append("color.rgb = ToneMappingSdr(color.rgb, LuminanceScale, param2, matrix_conv_prim);\n");
		} else {
			code.append("color.rgb = ToneMappingHable(color.rgb);\n");
		}
		code.append("color.rgb = mul(matrix_conv_prim, color.rgb);\n");
		isLinear = true;
	}
	else if (bConvertHLGtoPQ) {
		code.append(
			"color = saturate(color);\n"
			"color.rgb = HLGtoLinear(color.rgb);\n"
			"color = LinearToST2084(color, 10000.0);\n"
		);
	}
	else if (bBT2020Primaries) {
		std::string toLinear;
		switch (exFmt.VideoTransferFunction) {
		case DXVA2_VideoTransFunc_10:   toLinear = "\\\\nothing\n";                  break;
		case DXVA2_VideoTransFunc_18:   toLinear = "color = pow(color, 1.8);\n"; break;
		case DXVA2_VideoTransFunc_20:   toLinear = "color = pow(color, 2.0);\n"; break;
		case MFVideoTransFunc_HLG: // HLG compatible with SDR
		case DXVA2_VideoTransFunc_22:
		case DXVA2_VideoTransFunc_709:
		case DXVA2_VideoTransFunc_240M: toLinear = "color = pow(color, 2.2);\n"; break;
		case DXVA2_VideoTransFunc_sRGB: toLinear = "color = pow(color, 2.2);\n"; break;
		case DXVA2_VideoTransFunc_28:   toLinear = "color = pow(color, 2.8);\n"; break;
		case MFVideoTransFunc_26:       toLinear = "color = pow(color, 2.6);\n"; break;
		}

		if (toLinear.size()) {
			code.append("color = saturate(color);\n");
			code.append(toLinear);
			code.append(
				"color.rgb = mul(matrix_conv_prim, color.rgb);\n"
			);
			isLinear = true;
		}
	}

	if (isLinear) {
		// Linear to sRGB
		code.append(
			"color = saturate(color);\n"
			"color = pow(color, 1.0/2.2);\n"
		);
	}

	code.append("return color;\n}");

	LPCSTR target = bDX11 ? (bShaderModel5 ? "ps_5_0" : "ps_4_0") : "ps_3_0";

	return CompileShader(code, nullptr, target, ppCode);
}

HRESULT GetShaderConvertTo444(
	const UINT width,
	const long texW, const long texH,
	const FmtConvParams_t& fmtParams,
	const DXVA2_ExtendedFormat exFmt,
	const int chromaScaling,
	const DXGI_FORMAT packedFormat,
	ID3DBlob** ppCode,
	UINT* pGroupSide)
{
	DLog(L"GetShaderConvertTo444() started for {} {}x{} to {} chroma:{}", fmtParams.str, texW, texH,
		DXGIFormatToString(packedFormat), chromaScaling);

	const bool packed422 = (fmtParams.cformat == CF_YUY2 || fmtParams.cformat == CF_UYVY
		|| fmtParams.cformat == CF_Y210
		|| fmtParams.cformat == CF_Y216
		|| fmtParams.cformat == CF_v210);
	const bool fix422 = (packed422 && texW * 2 == width);

	std::string code;
	code += std::format("#define w {}\n", fix422 ? width : texW);
	code += std::format("#define dx (1.0/{})\n", texW);
	code += std::format("#define dy (1.0/{})\n", texH);
	code += std::format("static const float2 wh = {{{}, {}}};\n", fix422 ? width : texW, texH);
	code += std::format("static const float2 dxdy2 = {{2.0/{}, 2.0/{}}};\n", texW, texH);

	// color now holds Y, Cb and Cr as the source stores them, 0 to 1 of its own scale.
	// The video processor reads the studio range as 16/255 to 235/255 of the full
	// scale whatever the depth, so the code written is the source's value brought to
	// that scale: the same multiplier for luma and chroma, and nothing else to do.
	const int maxCode = (packedFormat == DXGI_FORMAT_AYUV) ? 255 : 1023;
	double srcBlack = 16.0 / 255.0, srcWhite = 235.0 / 255.0;
	if (fmtParams.CDepth == 10) {
		srcBlack = 64.0 / 1023.0;
		srcWhite = 940.0 / 1023.0;
	} else if (fmtParams.CDepth > 10) {
		srcBlack = 4096.0 / 65535.0;   // ten bits in the high bits of sixteen
		srcWhite = 60160.0 / 65535.0;
	}
	// A full-range source is handed over as it is: the processor is told so and reads
	// the whole scale, so there is nothing to stretch.
	const bool fullrange = (exFmt.NominalRange == DXVA2_NominalRange_0_255);
	const double scale = fullrange ? maxCode : maxCode * (235.0 - 16.0) / 255.0 / (srcWhite - srcBlack);

	// V, U, Y, A through an R8G8B8A8 view, so V is the low byte; or Y410: U, Y, V, A through
	// an R10G10B10A2 one.
	const std::string toCode = std::format("(uint3)clamp(round(color.rgb * {}), 0, {})", scale, maxCode);
	const char* pack = (packedFormat == DXGI_FORMAT_AYUV)
		? "q.z | (q.y << 8) | (q.x << 16) | (255u << 24)"
		: "q.y | (q.x << 10) | (q.z << 20) | (3u << 30)";

	// A polar kernel on 4:2:0 planes has the four pixels round a chroma sample read the same
	// texels, so one thread makes the four of them: 29 fetches for four pixels where each took
	// 42 of its own. A kernel with the anti-ringing keeps a thread a pixel, its range being
	// each pixel's.
	const bool bPlanes = fmtParams.pDX11Planes && fmtParams.pDX11Planes->FmtPlane2;
	if (pGroupSide && IsPolarChroma(chromaScaling) && fmtParams.Subsampling == 420 && bPlanes) {
		const PolarChroma polar = PolarChromaWeights(exFmt.VideoChromaSubsampling, ChromaListKernel(chromaScaling));
		if (polar.antiring <= 0.0) {
			const bool bThree = fmtParams.pDX11Planes->FmtPlane3 != DXGI_FORMAT_UNKNOWN;
			const bool bVFirst = fmtParams.cformat == CF_YV12;
			code.append("Texture2D texY : register(t0);\n");
			if (bThree) {
				code += std::format("Texture2D texU : register(t{});\nTexture2D texV : register(t{});\n", bVFirst ? 2 : 1, bVFirst ? 1 : 2);
			} else {
				code.append("Texture2D texUV : register(t1);\n");
			}
			code.append("SamplerState samp : register(s0);\nRWTexture2D<uint> packed : register(u0);\n");
			code += std::format("void Put(uint2 at, float3 color)\n{{\nconst uint3 q = {};\npacked[at] = {};\n}}\n", toCode, pack);
			code.append(
				"[numthreads(8, 8, 1)]\nvoid main(uint3 threadId : SV_DispatchThreadID)\n{\n"
				"uint packedW, packedH;\n"
				"packed.GetDimensions(packedW, packedH);\n"
				"const uint2 at = threadId.xy * 2;\n"
				"if (at.x >= packedW || at.y >= packedH) {\nreturn;\n}\n"
				"const float2 corner = (float2(threadId.xy) + 1.0) * dxdy2;\n"
				"float4 u = 0, v = 0, cu, cv;\n"      // the four pixels, in the order of the parity: x + 2y
				"float4x4 m;\n");
			for (const PolarQuad& q : PolarQuads(polar)) {
				code += std::format("cu = {0}(samp, corner, int2({2}, {3})); cv = {1}(samp, corner, int2({2}, {3}));\n",
					bThree ? "texU.GatherRed" : "texUV.GatherRed", bThree ? "texV.GatherRed" : "texUV.GatherGreen", q.i, q.j);
				code += std::format("m = {};\nu += mul(m, cu); v += mul(m, cv);\n", QuadMatrix(q.w));
			}
			code.append(
				"const float4 y = texY.GatherRed(samp, (float2(at) + 1.0) * float2(dx, dy));\n"
				"Put(at,               float3(y.a, u.r, v.r));\n"
				"Put(at + uint2(1, 0), float3(y.b, u.g, v.g));\n"
				"Put(at + uint2(0, 1), float3(y.r, u.b, v.b));\n"
				"Put(at + uint2(1, 1), float3(y.g, u.a, v.a));\n}\n");
			if (pGroupSide) {
				*pGroupSide = 16;
			}
			return CompileShader(code, nullptr, "cs_5_0", ppCode);
		}
	}
	if (pGroupSide) {
		*pGroupSide = 8;
	}

	ShaderGetPixels(true, fmtParams, exFmt.VideoChromaSubsampling, chromaScaling, false, packedFormat, true, code);
	SampleAtTopLevel(code);
	code += std::format("const uint3 q = {};\npacked[threadId.xy] = {};\n}}\n", toCode, pack);

	return CompileShader(code, nullptr, "cs_5_0", ppCode);
}

HRESULT GetShaderRgbToVideo(
	const int part,
	const bool bBT2020,
	const UINT width, const UINT height,
	const double scale10,
	ID3DBlob** ppCode,
	const float placeX, const float placeY)
{
	DLog(L"GetShaderRgbToVideo() started for part {} {}x{} {}", part, width, height, bBT2020 ? L"BT.2020" : L"BT.709");

	const double kr = bBT2020 ? 0.2627 : 0.2126;
	const double kb = bBT2020 ? 0.0593 : 0.0722;
	const double kg = 1.0 - kr - kb;

	std::string code;
	code += "Texture2D<float4> tex : register(t0);\n";
	code += std::format("static const int2 last = int2({}, {});\n", width - 1, height - 1);
	code += std::format("static const float3 kY = float3({}, {}, {});\n", kr, kg, kb);
	// The texture written may be a pixel larger than the picture, to be even: what
	// lies past the picture's edge repeats it.
	code += "float3 Pixel(int2 p) { return tex.Load(int3(clamp(p, int2(0, 0), last), 0)).rgb; }\n";
	// Y', Cb and Cr in levels of the 8-bit scale, studio range.
	code += std::format(
		"float3 ToYCbCr(float3 c)\n"
		"{{\n"
		"	const float y = dot(c, kY);\n"
		"	return float3(16.0 + 219.0 * y, 128.0 + 224.0 * (c.b - y) / {}, 128.0 + 224.0 * (c.r - y) / {});\n"
		"}}\n", 2.0 * (1.0 - kb), 2.0 * (1.0 - kr));

	if (part == RGBTOVIDEO_Packed) {
		// Y410: U, Y, V, A through an R10G10B10A2 view.
		code += "RWTexture2D<uint> packed : register(u0);\n"
			"[numthreads(8, 8, 1)]\n"
			"void main(uint3 id : SV_DispatchThreadID)\n"
			"{\n";
		code += std::format("	const uint3 q = (uint3)clamp(round(ToYCbCr(Pixel(int2(id.xy))) * {}), 0.0, 1023.0);\n", scale10);
		code += "	packed[id.xy] = q.y | (q.x << 10) | (q.z << 20) | (3u << 30);\n"
			"}\n";
		return CompileShader(code, nullptr, "cs_5_0", ppCode);
	}

	// P010 keeps its ten bits in the high bits of sixteen.
	const double unorm = scale10 * 64.0 / 65535.0;
	code += "struct PS_INPUT { float4 Pos : SV_POSITION; float2 Tex : TEXCOORD; };\n"
		"float4 main(PS_INPUT input) : SV_Target\n"
		"{\n";
	if (part == RGBTOVIDEO_Luma) {
		code += std::format("	return float4(ToYCbCr(Pixel(int2(input.Pos.xy))).x * {}, 0, 0, 1);\n", unorm);
	} else {
		// One chroma sample for two columns and two rows. On a pixel, 1 2 1 round it; between
		// two, the two alike: MPEG-2's place is on the even column and between the two rows.
		const auto taps = [](const float place, int& first, double (&w)[3]) {
			const int twice = (int)std::lround(2 * place);   // odd: the middle of a pixel
			const bool bOn = twice & 1;
			first = bOn ? (twice - 1) / 2 - 1 : twice / 2 - 1;
			w[0] = bOn ? 0.25 : 0.5;
			w[1] = 0.5;
			w[2] = bOn ? 0.25 : 0.0;
		};
		int firstX, firstY;
		double wx[3], wy[3];
		taps(placeX, firstX, wx);
		taps(placeY, firstY, wy);
		code += "	const int2 p = int2(input.Pos.xy) * 2;\n"
			"	float3 c = 0;\n";
		for (int y = 0; y < 3; y++) {
			for (int x = 0; x < 3; x++) {
				if (wx[x] * wy[y] > 0) {
					code += std::format("	c += {} * Pixel(p + int2({}, {}));\n", wx[x] * wy[y], firstX + x, firstY + y);
				}
			}
		}
		code += std::format("	return float4(ToYCbCr(c).yz * {}, 0, 1);\n", unorm);
	}
	code += "}\n";

	return CompileShader(code, nullptr, "ps_4_0", ppCode);
}
