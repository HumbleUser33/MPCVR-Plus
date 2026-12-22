// Does the 4:4:4 compute shader the filter generates actually compile, for each
// source format, each chroma method and each place the chroma can be sited? And the
// conversion the shaders do themselves, which writes its chroma with the same code?
// Prints the compiler's own words if not.

#include "stdafx.h"
#include <d3d11.h>
#include <D3Dcompiler.h>
#include <cstdio>
#include "Helper.h"
#include "IVideoRenderer.h"
#include "Shaders.h"

// The GUIDs the filter's own sources name are defined once, in shader444_guids.cpp.

#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxva2.lib")

// The polar kernels' texels gathered (shader model 5), against the same read one at a time: the
// two shaders of each kernel, siting and layout run on the same planes of noise, which hides
// nothing. The conversion's to a part of a 10-bit level, the order of the additions being all
// that differs; the 4:4:4 pass's codes, which round, to one code on a few pixels in a million.
static int CompareGathered()
{
	wprintf(L"The polar kernels gathered, against a read a texel:\n");
	CComPtr<ID3D11Device> dev;
	CComPtr<ID3D11DeviceContext> ctx;
	const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
	if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx))
			&& FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx))) {
		wprintf(L"  no Direct3D 11 device\n");
		return 1;
	}
	constexpr UINT W = 642, H = 362;   // chroma 321 x 181: nothing a multiple of a group
	auto noise = [&](UINT w, UINT h, DXGI_FORMAT fmt, UINT channels, unsigned seed) {
		std::vector<uint16_t> v((size_t)w * h * channels);
		for (auto& s : v) {
			seed = seed * 1664525u + 1013904223u;
			s = (uint16_t)(seed >> 16);
		}
		D3D11_TEXTURE2D_DESC d = { w, h, 1, 1, fmt, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
		const D3D11_SUBRESOURCE_DATA data = { v.data(), w * channels * 2, 0 };
		CComPtr<ID3D11Texture2D> tex;
		CComPtr<ID3D11ShaderResourceView> srv;
		if (SUCCEEDED(dev->CreateTexture2D(&d, &data, &tex))) {
			dev->CreateShaderResourceView(tex, nullptr, &srv);
		}
		return srv;
	};
	auto target = [&](DXGI_FORMAT fmt, UINT bind, CComPtr<ID3D11Texture2D>& tex, CComPtr<ID3D11Texture2D>& stage) {
		D3D11_TEXTURE2D_DESC d = { W, H, 1, 1, fmt, { 1, 0 }, D3D11_USAGE_DEFAULT, bind };
		if (FAILED(dev->CreateTexture2D(&d, nullptr, &tex))) {
			return false;
		}
		d.Usage = D3D11_USAGE_STAGING;
		d.BindFlags = 0;
		d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		return SUCCEEDED(dev->CreateTexture2D(&d, nullptr, &stage));
	};
	const auto y = noise(W, H, DXGI_FORMAT_R16_UNORM, 1, 1), uv = noise(W / 2, H / 2, DXGI_FORMAT_R16G16_UNORM, 2, 2);
	const auto a = noise(W / 2, H / 2, DXGI_FORMAT_R16_UNORM, 1, 3), b = noise(W / 2, H / 2, DXGI_FORMAT_R16_UNORM, 1, 4);
	CComPtr<ID3D11Texture2D> rgb, rgbStage, codes, codesStage;
	CComPtr<ID3D11RenderTargetView> rtv;
	CComPtr<ID3D11UnorderedAccessView> uav;
	CComPtr<ID3D11SamplerState> point;
	CComPtr<ID3D11VertexShader> vs;
	CComPtr<ID3D11Buffer> matrix;
	CComPtr<ID3D11RasterizerState> raster;
	D3D11_SAMPLER_DESC sd = { D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP,
		0, 1, D3D11_COMPARISON_NEVER, {}, 0, D3D11_FLOAT32_MAX };
	D3D11_RASTERIZER_DESC rd = { D3D11_FILL_SOLID, D3D11_CULL_NONE };
	CComPtr<ID3DBlob> vsCode;
	const std::string vsText =
		"struct O { float4 Pos : SV_POSITION; float2 Tex : TEXCOORD; };\n"
		"O main(uint i : SV_VertexID) { O o; o.Tex = float2((i << 1) & 2, i & 2); o.Pos = float4(o.Tex * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n";
	// Y, Cb and Cr straight through: what is compared is the chroma.
	const float through[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0 };
	const D3D11_BUFFER_DESC bd = { sizeof(through), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER };
	const D3D11_SUBRESOURCE_DATA bi = { through };
	if (!y || !uv || !a || !b
			|| !target(DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET, rgb, rgbStage)
			|| !target(DXGI_FORMAT_R32_UINT, D3D11_BIND_UNORDERED_ACCESS, codes, codesStage)
			|| FAILED(dev->CreateRenderTargetView(rgb, nullptr, &rtv)) || FAILED(dev->CreateUnorderedAccessView(codes, nullptr, &uav))
			|| FAILED(dev->CreateSamplerState(&sd, &point)) || FAILED(dev->CreateRasterizerState(&rd, &raster))
			|| FAILED(CompileShader(vsText, nullptr, "vs_4_0", &vsCode))
			|| FAILED(dev->CreateVertexShader(vsCode->GetBufferPointer(), vsCode->GetBufferSize(), nullptr, &vs))
			|| FAILED(dev->CreateBuffer(&bd, &bi, &matrix))) {
		wprintf(L"  the pictures could not be made\n");
		return 1;
	}
	auto read = [&](ID3D11Texture2D* from, ID3D11Texture2D* stage, UINT bytes) {
		std::vector<BYTE> v((size_t)W * H * bytes);
		ctx->CopyResource(stage, from);
		D3D11_MAPPED_SUBRESOURCE mr = {};
		if (SUCCEEDED(ctx->Map(stage, 0, D3D11_MAP_READ, 0, &mr))) {
			for (UINT r = 0; r < H; r++) {
				memcpy(&v[(size_t)r * W * bytes], (const BYTE*)mr.pData + (size_t)r * mr.RowPitch, (size_t)W * bytes);
			}
			ctx->Unmap(stage, 0);
		}
		return v;
	};

	int failures = 0;
	DXVA2_ExtendedFormat exFmt = {};
	exFmt.SampleFormat           = DXVA2_SampleProgressiveFrame;
	exFmt.NominalRange           = DXVA2_NominalRange_0_255;
	exFmt.VideoTransferMatrix    = DXVA2_VideoTransferMatrix_BT709;
	exFmt.VideoPrimaries         = DXVA2_VideoPrimaries_BT709;
	exFmt.VideoTransferFunction  = DXVA2_VideoTransFunc_709;
	const RECT rect = { 0, 0, (LONG)W, (LONG)H };
	for (const ColorFormat_t format : { CF_P010, CF_YV12 }) {
		const FmtConvParams_t& params = GetFmtConvParams(format);
		const DXGI_FORMAT packed = format == CF_P010 ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_AYUV;
		ID3D11ShaderResourceView* srvs[3] = { y, format == CF_P010 ? uv.p : a.p, format == CF_P010 ? nullptr : b.p };
		for (const UINT siting : { DXVA2_VideoChromaSubsampling_MPEG2, DXVA2_VideoChromaSubsampling_Cosited, DXVA2_VideoChromaSubsampling_MPEG1 }) {
			exFmt.VideoChromaSubsampling = siting;
			for (const int kernel : { CHROMA_Jinc, CHROMA_EwaLanczosSharp, CHROMA_EwaLanczos4Sharpest, CHROMA_EwaGinseng }) {
				std::vector<BYTE> pictures[2], packs[2];
				bool ok = true;
				for (int gathered = 0; gathered < 2 && ok; gathered++) {
					CComPtr<ID3DBlob> psCode, csCode;
					CComPtr<ID3D11PixelShader> ps;
					CComPtr<ID3D11ComputeShader> cs;
					UINT side = 8;
					ok = SUCCEEDED(GetShaderConvertColor(true, W, W, H, rect, params, exFmt, nullptr, kernel, SHADER_CONVERT_NONE, false, false, &psCode, gathered != 0))
						&& SUCCEEDED(dev->CreatePixelShader(psCode->GetBufferPointer(), psCode->GetBufferSize(), nullptr, &ps))
						&& SUCCEEDED(GetShaderConvertTo444(W, W, H, params, exFmt, kernel, packed, &csCode, gathered ? &side : nullptr))
						&& SUCCEEDED(dev->CreateComputeShader(csCode->GetBufferPointer(), csCode->GetBufferSize(), nullptr, &cs));
					if (!ok) {
						break;
					}
					const D3D11_VIEWPORT vp = { 0, 0, (float)W, (float)H, 0, 1 };
					ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
					ctx->RSSetState(raster);
					ctx->RSSetViewports(1, &vp);
					ctx->VSSetShader(vs, nullptr, 0);
					ctx->PSSetShader(ps, nullptr, 0);
					ctx->PSSetConstantBuffers(0, 1, &matrix.p);
					ctx->PSSetShaderResources(0, 3, srvs);
					ctx->PSSetSamplers(0, 1, &point.p);
					ctx->OMSetRenderTargets(1, &rtv.p, nullptr);
					ctx->Draw(3, 0);
					ctx->OMSetRenderTargets(0, nullptr, nullptr);
					pictures[gathered] = read(rgb, rgbStage, 16);
					ctx->CSSetShader(cs, nullptr, 0);
					ctx->CSSetShaderResources(0, 3, srvs);
					ctx->CSSetSamplers(0, 1, &point.p);
					ctx->CSSetUnorderedAccessViews(0, 1, &uav.p, nullptr);
					ctx->Dispatch((W + side - 1) / side, (H + side - 1) / side, 1);
					ID3D11UnorderedAccessView* none = nullptr;
					ctx->CSSetUnorderedAccessViews(0, 1, &none, nullptr);
					packs[gathered] = read(codes, codesStage, 4);
				}
				double worst = 0, spread = 0;
				int worstCode = 0;
				size_t moved = 0;
				if (ok) {
					const float* p[2] = { (const float*)pictures[0].data(), (const float*)pictures[1].data() };
					for (size_t i = 0; i < (size_t)W * H * 4; i++) {
						worst = std::max(worst, (double)std::abs(p[0][i] - p[1][i]));
						spread = std::max(spread, (double)std::abs(p[0][i]));
					}
					const uint32_t* q[2] = { (const uint32_t*)packs[0].data(), (const uint32_t*)packs[1].data() };
					const int bits = format == CF_P010 ? 10 : 8;
					for (size_t i = 0; i < (size_t)W * H; i++) {
						for (int c = 0; c < 3; c++) {
							const int d = std::abs((int)(q[0][i] >> (bits * c) & ((1 << bits) - 1)) - (int)(q[1][i] >> (bits * c) & ((1 << bits) - 1)));
							worstCode = std::max(worstCode, d);
							moved += d != 0;
						}
					}
				}
				// The picture is noise from 0 to 1: one that did not vary was not drawn.
				ok = ok && spread > 0.9 && worst < 0.05 / 1023.0 && worstCode <= 1 && moved < (size_t)W * H * 3 / 1000;
				static const wchar_t* const sites[] = { L"?", L"left", L"centre", L"top-left" };
				const wchar_t* site = siting == DXVA2_VideoChromaSubsampling_MPEG2 ? sites[1] : siting == DXVA2_VideoChromaSubsampling_MPEG1 ? sites[2] : sites[3];
				wprintf(L"  %-5s %-9s %-22s : %s the picture within %.4f of a 10-bit level, %zu of the pass's %u codes one apart\n",
					params.str, site, kernel == CHROMA_Jinc ? L"Jinc" : kernel == CHROMA_EwaLanczosSharp ? L"EWA Lanczos Sharp"
						: kernel == CHROMA_EwaLanczos4Sharpest ? L"EWA Lanczos4 Sharpest" : L"EWA Ginseng",
					ok ? L"ok  " : L"FAIL", worst * 1023.0, moved, W * H * 3);
				failures += ok ? 0 : 1;
			}
		}
	}
	wprintf(L"\n");
	return failures;
}

int wmain()
{
	wprintf(L"The 4:4:4 chroma pass the filter generates for \"Replace VP chroma upsampling\",\n"
		L"compiled for each source format and each chroma method. A compute shader has\n"
		L"rules a pixel shader has not, and one that does not compile leaves the picture\n"
		L"to the video processor without a word.\n\n");

	const struct { const wchar_t* name; ColorFormat_t cformat; DXGI_FORMAT packed; } sources[] = {
		{ L"NV12", CF_NV12, DXGI_FORMAT_AYUV },
		{ L"P010", CF_P010, DXGI_FORMAT_Y410 },
		{ L"P016", CF_P016, DXGI_FORMAT_Y410 },
		{ L"YUY2", CF_YUY2, DXGI_FORMAT_AYUV },
		{ L"YV12", CF_YV12, DXGI_FORMAT_AYUV },
	};
	const struct { const wchar_t* name; int chroma; } methods[] = {
		{ L"Nearest",     CHROMA_Nearest },
		{ L"Bilinear",    CHROMA_Bilinear },
		{ L"Catmull-Rom", CHROMA_CatmullRom },
		{ L"RAVU-zoom",   CHROMA_RAVU },
		{ L"Jinc",        CHROMA_Jinc },
		{ L"EWA Lanczos Sharp",     CHROMA_EwaLanczosSharp },
		{ L"EWA Lanczos4 Sharpest", CHROMA_EwaLanczos4Sharpest },
		{ L"EWA Ginseng", CHROMA_EwaGinseng },
	};
	// Where the chroma sample sits decides which texels a polar kernel reads and at
	// what distance. Top-left, as UHD and HDR10 sources have it, puts one exactly on a
	// pixel: that is what Jinc, EWA Lanczos Sharp and EWA Ginseng did not compile with.
	const struct { const wchar_t* name; UINT siting; } sitings[] = {
		{ L"Chroma sited left (MPEG-2)",                   DXVA2_VideoChromaSubsampling_MPEG2 },
		{ L"Chroma sited top-left (co-sited), as UHD has", DXVA2_VideoChromaSubsampling_Cosited },
		{ L"Chroma sited in the centre (MPEG-1)",          DXVA2_VideoChromaSubsampling_MPEG1 },
	};

	DXVA2_ExtendedFormat exFmt = {};
	exFmt.SampleFormat           = DXVA2_SampleProgressiveFrame;
	exFmt.NominalRange           = DXVA2_NominalRange_16_235;
	exFmt.VideoTransferMatrix    = DXVA2_VideoTransferMatrix_BT709;
	exFmt.VideoPrimaries         = DXVA2_VideoPrimaries_BT709;
	exFmt.VideoTransferFunction  = DXVA2_VideoTransFunc_709;

	int failures = 0;
	for (const auto& siting : sitings) {
		exFmt.VideoChromaSubsampling = siting.siting;
		wprintf(L"%s:\n", siting.name);
		for (const auto& source : sources) {
			const FmtConvParams_t& params = GetFmtConvParams(source.cformat);
			for (const auto& method : methods) {
				CComPtr<ID3DBlob> code;
				const HRESULT hr = GetShaderConvertTo444(1920, 1920, 1080, params, exFmt, method.chroma, source.packed, &code);
				wprintf(L"  %-5s %-22s -> %-5s : %s\n", source.name, method.name,
					source.packed == DXGI_FORMAT_AYUV ? L"AYUV" : L"Y410",
					SUCCEEDED(hr) ? L"compiles" : std::format(L"FAILED {:#010x}", (unsigned)hr).c_str());
				failures += FAILED(hr);
			}
		}
		wprintf(L"\n");
	}

	// The same chroma code in the pixel shader that converts the picture when the
	// shaders do it all, which the Dolby Vision reshaping is part of: one that does not
	// compile falls back to a stock conversion without the chosen method.
	wprintf(L"And the conversion the shaders do themselves, the same chroma code in a pixel shader:\n");
	const RECT rect = { 0, 0, 1920, 1080 };
	for (const auto& siting : sitings) {
		exFmt.VideoChromaSubsampling = siting.siting;
		wprintf(L"%s:\n", siting.name);
		for (const auto& source : sources) {
			const FmtConvParams_t& params = GetFmtConvParams(source.cformat);
			for (const auto& method : methods) {
				CComPtr<ID3DBlob> code;
				const HRESULT hr = GetShaderConvertColor(true, 1920, 1920, 1080, rect, params, exFmt, nullptr,
					method.chroma, SHADER_CONVERT_NONE, false, false, &code);
				wprintf(L"  %-5s %-22s -> RGB   : %s\n", source.name, method.name,
					SUCCEEDED(hr) ? L"compiles" : std::format(L"FAILED {:#010x}", (unsigned)hr).c_str());
				failures += FAILED(hr);
			}
		}
		wprintf(L"\n");
	}
	failures += CompareGathered();
	wprintf(L"%d failure(s)\n", failures);
	return failures ? 1 : 0;
}
