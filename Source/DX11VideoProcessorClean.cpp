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

// CDX11VideoProcessor: the artifact removal -- deblocking and debanding on the decoded
// planes, as the sample is copied, before anything converts or resizes the picture.
// All of it is this fork's, and kept out of DX11VideoProcessor.cpp so that a merge of
// upstream's file meets as little of ours as possible (MERGING-UPSTREAM.md).
//
// The planes are where the codec made the blocks and the bands: luma in 8 x 8 blocks at
// its own size, chroma in 8 x 8 blocks at its own, the steps in the code values it
// coded. So that is where they are taken out, each plane at its size, and whatever
// converts the picture afterwards reads the cleaned planes in place of the decoder's
// (SrcPlane): the conversion shader, the 4:4:4 pre-pass, or, for the processor keeping
// its own chroma, the planes written back into its input (CleanToVPInput). Nothing
// changes size, so nothing changes who resizes, and the chroma is upsampled after the
// cleaning by whoever upsamples it -- an upsampler that sharpens would otherwise
// sharpen the block edges first (tools/dlssnr_probe --tclean --study).
//
// A channel's logo is taken out first, by CDX11LogoHider, in planes of its own the
// deblocking and the debanding then read: the logo was laid before the codec coded the
// picture, and what is left of the codec's blocks round it is the deblocking's to take.
// RTX Video Super Resolution cleans the picture itself but leaves the logo, so the logo is
// still hidden while the other two step aside for it.

#include "stdafx.h"
#include "Helper.h"
#include "resource.h"
#include "VideoRenderer.h"
#include "DX11VideoProcessor.h"
#include "DX11VideoProcessorShared.h"
#include "SettingsPage/Greying.h"
#include "Clean/CleanParams.h"

// The page's rule, asked the same way: RTX Video Super Resolution, chosen and able to
// run, cleans the picture itself, and the two step aside (Greying.h). A film being set up gives
// its own size: the members still hold the last one's.
bool CDX11VideoProcessor::CleaningAllowed(UINT width, UINT height) const
{
	width = width ? width : m_srcWidth;
	height = height ? height : m_srcHeight;
	Settings_t s;
	s.bUseD3D11 = true;
	s.VPFmts = m_VPFormats;
	s.bVPScaling = m_bVPScaling;
	s.iVPSuperRes = m_iVPSuperRes;
	s.bVPReplaceChroma = m_bVPReplaceChroma;
	s.bDlssSR = m_bDlssSR;
	const bool bWin8 = IsWindows8OrGreater() != FALSE, bWin10 = IsWindows10OrGreater() != FALSE;
	return GreyingFor(s, bWin8, bWin10, m_Dovi.bValid).bCleaning
		&& !SuperResCleans(s, bWin8, bWin10, m_Dovi.bValid, width, height);
}

// An 8-bit film cleaned by the shaders, or handed to the processor with its chroma rebuilt, was
// rounded to eight bits again as it left the planes, and nothing dithered it: the steps the
// debanding had just smoothed out came back, a level high. Worked on in ten bits instead, and
// dithered once, on the way to the screen. Not for a processor that keeps its own chroma, whose
// planes are dithered as they are written back; nor where RTX Video HDR is asked for, which has
// only been seen at work on eight.
bool CDX11VideoProcessor::CleanDeepWanted(const FmtConvParams_t& params, const bool bShaders, const UINT width, const UINT height) const
{
	return params.CDepth == 8 && m_iTexFormat == TEXFMT_AUTOINT
		&& (m_iDeblock != DEBLOCK_Off || m_bDeband)
		&& (bShaders || (m_bChromaReplacedVP && !m_bVPRTXVideoHDR))
		&& CleanFormatOk(params) && !InterlacedForReal()
		&& CleaningAllowed(width, height);
}

// Asked again where the processor, or its 4:4:4 pass, was meant to take the picture and does not.
void CDX11VideoProcessor::UpdateCleanDeep(const FmtConvParams_t& params, const bool bShaders, const UINT width, const UINT height)
{
	const bool bDeep = CleanDeepWanted(params, bShaders, width, height);
	if (bDeep != m_bCleanDeep) {
		m_bCleanDeep = bDeep;
		UpdateTexParams(params.CDepth);
	}
}

// Video in planes: luma in one, chroma in one (Cb and Cr together) or two. Packed
// formats hold luma and chroma in one texture, and RGB has no codec planes at all.
bool CDX11VideoProcessor::CleanFormatOk(const FmtConvParams_t& params) const
{
	return params.CSType == CS_YUV && params.pDX11Planes
		&& params.pDX11Planes->FmtPlane2 != DXGI_FORMAT_UNKNOWN
		&& m_pDevice && m_pDevice->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0;
}

// The processor keeping its own chroma takes the cleaned planes back in its own format,
// each plane written through a render target view of its own (NV12: R8 and R8G8).
bool CDX11VideoProcessor::CleanPlaneTargetsOk(const DXGI_FORMAT fmt) const
{
	if (fmt != DXGI_FORMAT_NV12 && fmt != DXGI_FORMAT_P010 && fmt != DXGI_FORMAT_P016) {
		return false;
	}
	UINT support = 0;
	return SUCCEEDED(m_pDevice->CheckFormatSupport(fmt, &support)) && (support & D3D11_FORMAT_SUPPORT_RENDER_TARGET);
}

// The logo is hidden in two-plane video: luma, and Cb and Cr together.
bool CDX11VideoProcessor::LogoFormatOk(const FmtConvParams_t& params) const
{
	return CleanFormatOk(params) && params.pDX11Planes->FmtPlane3 == DXGI_FORMAT_UNKNOWN
		&& params.pDX11Planes->div_chroma_w <= 2 && params.pDX11Planes->div_chroma_h <= 2;
}

// Whether the processor keeping its own chroma is to be given the planes back: the
// deblocking or the debanding wanted and allowed, or the logo hidden.
bool CDX11VideoProcessor::CleanVPWanted(const FmtConvParams_t& params) const
{
	const bool bFilters = (m_iDeblock != DEBLOCK_Off || m_bDeband) && CleaningAllowed();
	const bool bLogo = m_bHideLogo && LogoFormatOk(params);
	return !m_bCleanFailed && (bFilters || bLogo) && CleanFormatOk(params)
		&& !InterlacedForReal() && CleanPlaneTargetsOk(params.VP11Format);
}

// The film playing, for the library's word on where a logo was found: as the filter read it
// when its pin connected. Never asked of the graph from here, which runs on the streaming
// thread with the renderer's locks held (CMpcVideoRenderer::CompleteConnect).
std::wstring CDX11VideoProcessor::LogoFilm() const
{
	return m_pFilter ? m_pFilter->m_strFilm : std::wstring();
}

// MPCVR_VP_CHROMA_PLACE=0 leaves the driver to put the chroma where it does, to compare.
bool CDX11VideoProcessor::VPChromaLeftAlone() const
{
	wchar_t value[8] = {};
	return m_VendorId != PCIV_NVIDIA
		|| (GetEnvironmentVariableW(L"MPCVR_VP_CHROMA_PLACE", value, (DWORD)std::size(value)) == 1 && value[0] == L'0');
}

// Whether the chroma this processor converts itself has to be moved for it, and by how much: asked of
// the driver for this kind of picture (VPChromaPlace.h). NVIDIA's alone, the only one seen to put it
// beside its place, and progressive pictures, whose rows belong together.
void CDX11VideoProcessor::UpdateVPChromaBack(const FmtConvParams_t& params, const int deinterlacing, const bool bHdrPassthrough)
{
	m_VPChromaBack = {};
	if (VPChromaLeftAlone() || m_bChromaReplacedVP || m_bCleanFailed || InterlacedForReal()
			|| !CleanFormatOk(params) || !CleanPlaneTargetsOk(params.VP11Format)) {
		return;
	}
	HRESULT hr = S_OK;
	if (!m_pPSVPChromaPlace) {
		LPVOID data = nullptr;
		DWORD size = 0;
		hr = GetDataFromResource(data, size, IDF_PS_11_VP_CHROMA_PLACE);
		if (SUCCEEDED(hr)) {
			hr = m_pDevice->CreatePixelShader(data, size, nullptr, &m_pPSVPChromaPlace);
		}
	}
	if (SUCCEEDED(hr) && !m_pVPChromaConstants) {
		const D3D11_BUFFER_DESC desc = { sizeof(VPChroma::Constants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE };
		hr = m_pDevice->CreateBuffer(&desc, nullptr, &m_pVPChromaConstants);
	}
	if (SUCCEEDED(hr)) {
		m_VPChromaBack = m_VPChromaPlace.Back(m_pDevice, m_pDeviceContext, m_VendorId, params.VP11Format, m_srcExFmt, deinterlacing, bHdrPassthrough);
	}
	DLogIf(FAILED(hr), L"CDX11VideoProcessor::UpdateVPChromaBack() failed with error {}", HR2Str(hr));
}

// The shader's constants for a plane of the processor's input: what it keeps of each sample, and the shift.
bool CDX11VideoProcessor::SetVPPlane(const VPChroma::Shift shift, const UINT width, const UINT height)
{
	D3D11_MAPPED_SUBRESOURCE mr = {};
	if (FAILED(m_pDeviceContext->Map(m_pVPChromaConstants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mr))) {
		return false;
	}
	const VPChroma::Constants c = VPChroma::ConstantsFor(shift, width, height, VPPlaneStep());
	memcpy(mr.pData, &c, sizeof(c));
	m_pDeviceContext->Unmap(m_pVPChromaConstants, 0);
	return true;
}

HRESULT CDX11VideoProcessor::UpdateCleanShaders()
{
	if (!m_pDevice) {
		return E_POINTER;
	}
	auto create = [&](CComPtr<ID3D11ComputeShader>& cs, UINT resid) {
		if (cs) {
			return S_OK;
		}
		LPVOID data = nullptr;
		DWORD size = 0;
		HRESULT hr = GetDataFromResource(data, size, resid);
		if (SUCCEEDED(hr)) {
			hr = m_pDevice->CreateComputeShader(data, size, nullptr, &cs);
		}
		return hr;
	};
	// The deblocking of the method chosen, and only that one; the debanding.
	HRESULT hr = S_OK;
	if (m_iDeblock == DEBLOCK_SPP) {
		hr = create(m_pCSDeblock[1][0], IDF_CS_11_DEBLOCK_SPP1);
		if (SUCCEEDED(hr)) hr = create(m_pCSDeblock[1][1], IDF_CS_11_DEBLOCK_SPP2);
	} else if (m_iDeblock == DEBLOCK_PP7) {
		hr = create(m_pCSDeblock[0][0], IDF_CS_11_DEBLOCK1);
		if (SUCCEEDED(hr)) hr = create(m_pCSDeblock[0][1], IDF_CS_11_DEBLOCK2);
	} else if (DeblocksOnGrid()) {
		hr = m_GridDeblock.Create(m_pDevice);
		if (SUCCEEDED(hr) && m_iDeblock == DEBLOCK_Net) hr = m_NetDeblock.Create(m_pDevice);
	}
	if (SUCCEEDED(hr) && m_bDeband) {
		hr = create(m_pCSDeband[0], IDF_CS_11_DEBAND1);
		if (SUCCEEDED(hr)) hr = create(m_pCSDeband[1], IDF_CS_11_DEBAND2);
	}
	if (SUCCEEDED(hr) && !m_pCleanConstants) {
		D3D11_BUFFER_DESC desc = {};
		desc.ByteWidth = sizeof(Clean::Constants);
		desc.Usage = D3D11_USAGE_DYNAMIC;
		desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		hr = m_pDevice->CreateBuffer(&desc, nullptr, &m_pCleanConstants);
	}
	DLogIf(FAILED(hr), L"CDX11VideoProcessor::UpdateCleanShaders() failed with error {}", HR2Str(hr));
	return hr;
}

void CDX11VideoProcessor::ReleaseClean(const bool bShaders)
{
	for (int i = 0; i < 3; i++) {
		for (CleanPlane* set : { m_CleanA, m_CleanB }) {
			set[i].tex.Release();
			set[i].pUav.Release();
		}
	}
	m_CleanTargets.clear();
	m_iCleanResult = 0;
	// The network's pictures, which are large, go with the planes. The grid's place stays known: a
	// level changed on the same film finds it again at once, on a paused picture too (ReleaseVP
	// forgets it).
	if (m_iDeblock != DEBLOCK_Net) {
		m_NetDeblock.Release();
	}
	m_Logo.Release(bShaders);
	m_Grain.Nothing();
	if (bShaders) {
		m_Grain.Release();
		m_bGrainStep = false;
		for (int c = 0; c < 2; c++) {
			m_pCSDeblock[0][c].Release();
			m_pCSDeblock[1][c].Release();
			m_pCSDeband[c].Release();
		}
		m_GridDeblock.Release();
		m_NetDeblock.Release();
		m_pCleanConstants.Release();
	}
}

// Whether this media type is cleaned, and how; called from InitMediaType once it knows
// which processor took the picture.
void CDX11VideoProcessor::UpdateClean()
{
	ReleaseClean(false);
	if (!m_D3D11VP.IsReady()) {
		m_bCleanVP = false;   // the shaders took the picture after all
		m_VPChromaBack = {};
	}
	const bool bPlanes = CleanFormatOk(m_srcParams) && !InterlacedForReal();
	const bool bFilters = (m_iDeblock != DEBLOCK_Off || m_bDeband) && CleaningAllowed() && bPlanes;
	const bool bLogo = m_bHideLogo && bPlanes && LogoFormatOk(m_srcParams);
	m_bCleanActive = (bFilters || bLogo)
		&& (!m_D3D11VP.IsReady() || m_bChromaReplacedVP || m_bCleanVP)
		&& SUCCEEDED(UpdateCleanShaders())
		&& (!bLogo || SUCCEEDED(m_Logo.InitShaders(m_pDevice)));
	m_bCleanFilters = m_bCleanActive && bFilters;
	m_bCleanByNet = m_bCleanFilters && m_iDeblock == DEBLOCK_Net && NetTakesFilm();
	if (!m_bCleanByNet) {
		m_NetDeblock.Release();   // chosen, and nothing for it to do on this film: its pictures are large
	}
	m_bLogoActive = m_bCleanActive && bLogo;
	m_Logo.SetMargin(m_iLogoMargin);
	if (m_bLogoActive) {
		const DX11PlaneConfig_t* planes = m_srcParams.pDX11Planes;
		m_Logo.SetFormat(m_TexSrcVideo.desc.Width, m_TexSrcVideo.desc.Height, planes->div_chroma_w, planes->div_chroma_h);
	} else if (!m_bHideLogo) {
		m_Logo.Stop();
	}
	if (!m_bCleanActive) {
		m_bCleanVP = m_bCleanVP && m_VPChromaBack.On();
	}
	UpdateCleanStatus();
}

bool CDX11VideoProcessor::NetTakesFilm() const
{
	Clean::PlaneViews planes[3];
	const int count = CleanPlaneCount();
	for (int i = 0; i < count; i++) {
		CleanPlaneInfo(i, planes[i].width, planes[i].height, planes[i].channels);
	}
	return CNetDeblock::Takes(planes, count);
}

// Why nothing works on this film's planes, for the statistics.
const wchar_t* CDX11VideoProcessor::PlanesWhyNot() const
{
	return m_srcParams.CSType != CS_YUV ? L"not on RGB"
		: !m_srcParams.pDX11Planes || m_srcParams.pDX11Planes->FmtPlane2 == DXGI_FORMAT_UNKNOWN ? L"not in packed formats"
		: InterlacedForReal() ? L"not on interlaced pictures"
		: m_bCleanFailed ? L"the processor's planes take no render target here"
		: L"not applied";
}

void CDX11VideoProcessor::UpdateCleanStatus()
{
	m_strLogoWhyNot.clear();
	if (m_bHideLogo && !m_bLogoActive) {
		// Two planes, which the analysis reads back.
		m_strLogoWhyNot = m_srcParams.CSType == CS_YUV && m_srcParams.pDX11Planes && m_srcParams.pDX11Planes->FmtPlane3 != DXGI_FORMAT_UNKNOWN
			? L"not in three-plane formats" : PlanesWhyNot();
	}
	if (m_iDeblock == DEBLOCK_Off && !m_bDeband) {
		m_strCleanStatus.clear();
		return;
	}
	std::wstring what;
	if (m_iDeblock != DEBLOCK_Off) {
		static const wchar_t* const names[DEBLOCK_COUNT] = { L"", L"PP7", L"SPP", L"Grid Deblock", L"Neural Deblock" };
		const bool bNotNet = m_iDeblock == DEBLOCK_Net && m_bCleanFilters && !m_bCleanByNet;
		what = std::format(L"{} {}{}", names[bNotNet ? DEBLOCK_Grid : m_iDeblock], m_iDeblockLevel,
			bNotNet ? L" (Neural Deblock takes 4:2:0 only)" : L"");
	}
	if (m_bDeband) {
		what += std::format(L"{}deband {}", what.empty() ? L"" : L", ", m_iDebandLevel);
	}

	if (m_iCleanGrain && m_bCleanFilters) {
		what += std::format(L", grain {}", m_iCleanGrain);
	}

	if (m_bCleanFilters) {
		m_strCleanStatus = what + (m_bCleanVP ? L", back into the processor's planes" : L", on the planes");
		return;
	}
	m_strCleanStatus = what + L": " + (CleaningAllowed() ? PlanesWhyNot() : L"left to RTX Video Super Resolution");
}

// What the measure of the codec's grid says of the film, for the statistics: a line of its own, there as long
// as the measure is made. It changes from picture to picture, and after the step's own text it took that to a
// second line and back, and all the lines under it with it.
std::wstring CDX11VideoProcessor::GridText()
{
	if (!m_bCleanFilters || !DeblocksOnGrid()) {
		return {};
	}
	m_bGridRead = m_GridDeblock.Read(m_pDeviceContext, m_GridReading) || m_bGridRead;
	if (!m_bGridRead) {
		return L"not measured yet";
	}
	if (m_GridReading.limit <= 0) {
		return m_bCleanByNet ? L"none" : L"none, picture left as it is";
	}
	return std::format(L"steps x{:.2f}, moved by {:.1f} levels", m_GridReading.ratio, m_GridReading.limit);
}

// One plane of the source as the cleaning reads it, and its size.
void CDX11VideoProcessor::CleanPlaneInfo(const int i, UINT& w, UINT& h, int& channels) const
{
	const DX11PlaneConfig_t* planes = m_srcParams.pDX11Planes;
	w = m_TexSrcVideo.desc.Width;
	h = m_TexSrcVideo.desc.Height;
	channels = 1;
	if (i > 0) {
		w /= planes->div_chroma_w;
		h /= planes->div_chroma_h;
		// The second plane holds Cb and Cr together when there is no third.
		channels = (planes->FmtPlane3 == DXGI_FORMAT_UNKNOWN) ? 2 : 1;
	}
}

int CDX11VideoProcessor::CleanPlaneCount() const
{
	const DX11PlaneConfig_t* planes = m_srcParams.pDX11Planes;
	return !planes ? 0 : planes->FmtPlane3 != DXGI_FORMAT_UNKNOWN ? 3 : 2;
}

ID3D11ShaderResourceView* CDX11VideoProcessor::SrcPlane(const int i) const
{
	if (m_iCleanResult == 3 && i < 2) {
		return m_Logo.Plane(i);
	}
	if (m_iCleanResult == 1 || m_iCleanResult == 2) {
		const CleanPlane* set = (m_iCleanResult == 2) ? m_CleanB : m_CleanA;
		if (set[i].tex.pShaderResource) {
			return set[i].tex.pShaderResource;
		}
	}
	return i == 0 ? m_TexSrcVideo.pShaderResource.p : i == 1 ? m_TexSrcVideo.pShaderResource2.p : m_TexSrcVideo.pShaderResource3.p;
}

// What the planes of a set are written into: 16 bits whatever the source, so that the
// smoothing keeps what it computed until the conversion reads it.
HRESULT CDX11VideoProcessor::CleanTargets(CleanPlane* set)
{
	const int count = CleanPlaneCount();
	for (int i = 0; i < count; i++) {
		UINT w, h;
		int channels;
		CleanPlaneInfo(i, w, h, channels);
		const DXGI_FORMAT fmt = channels == 2 ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R16_UNORM;
		if (set[i].tex.pTexture && set[i].tex.desc.Width == w && set[i].tex.desc.Height == h && set[i].tex.desc.Format == fmt) {
			continue;
		}
		set[i].pUav.Release();
		HRESULT hr = set[i].tex.Create(m_pDevice, fmt, w, h, Tex2D_DefaultShaderRTargetUAV);
		if (SUCCEEDED(hr)) {
			hr = m_pDevice->CreateUnorderedAccessView(set[i].tex.pTexture, nullptr, &set[i].pUav);
		}
		if (FAILED(hr)) {
			DLog(L"CDX11VideoProcessor::CleanTargets() : plane {} failed with error {}", i, HR2Str(hr));
			return hr;
		}
		set[i].channels = channels;
	}
	return S_OK;
}

// The picture in m_TexSrcVideo, cleaned into the sets: the logo taken out into the
// hider's planes (3), the planes deblocked into A (1), debanded into B (2). The last pass
// dithers to the processor's depth when the planes are to be written back into its input;
// the shaders read them at 16 bits. rt is the picture's time; newPicture is false for the
// same picture again (a level changed while paused).
void CDX11VideoProcessor::CleanRun(const REFERENCE_TIME rt, const bool newPicture)
{
	m_iCleanResult = 0;
	m_Grain.Nothing();
	if (!m_bCleanActive) {
		return;
	}

	// Nothing may still hold a plane as a render target: these passes dispatch, so they
	// set none of their own, and Direct3D would answer the read with zeros.
	m_pDeviceContext->OMSetRenderTargets(0, nullptr, nullptr);

	ID3D11ShaderResourceView* in[3] = { SrcPlane(0), SrcPlane(1), SrcPlane(2) };
	if (m_bLogoActive) {
		m_DlssStageTimes.Begin(m_pDeviceContext, CGpuStageTimes::Logo);
		if (m_Logo.Run(m_pDeviceContext, in[0], in[1], rt, newPicture)) {
			in[0] = m_Logo.Plane(0);
			in[1] = m_Logo.Plane(1);
			m_iCleanResult = 3;
		}
		m_DlssStageTimes.End(m_pDeviceContext, CGpuStageTimes::Logo);
	}

	ID3D11ShaderResourceView* const pDecodedLuma = in[0];
	const bool bDeblock = m_bCleanFilters && m_iDeblock != DEBLOCK_Off;
	const bool bDeband = m_bCleanFilters && m_bDeband;
	CComPtr<ID3D11ComputeShader>* const deblock = m_pCSDeblock[m_iDeblock == DEBLOCK_SPP ? 1 : 0];
	if (!m_pCleanConstants || (bDeblock && !(DeblocksOnGrid() ? m_GridDeblock.IsReady() : deblock[0] != nullptr)) || (bDeband && !m_pCSDeband[0])) {
		return;
	}
	if ((bDeblock && FAILED(CleanTargets(m_CleanA))) || (bDeband && FAILED(CleanTargets(m_CleanB)))) {
		return;
	}

	const bool bLimited = m_srcExFmt.NominalRange != DXVA2_NominalRange_0_255;
	const bool bDeep = m_srcParams.CDepth > 8;
	// Grain fades out towards black for luma and towards the middle for chroma.
	const float black = bLimited ? (bDeep ? 64.0f / 1023.0f : 16.0f / 255.0f) : 0.0f;
	const float middle = bDeep ? 512.0f / 1023.0f : 128.0f / 255.0f;
	// The step the processor's input keeps: NV12 eight bits, P010 ten in the top of 16.
	// Where the chroma is moved for the processor as it is written back, it is rounded there, once.
	const float step = m_bCleanVP && !m_VPChromaBack.On() ? VPPlaneStep() : 0.0f;

	const int count = CleanPlaneCount();

	auto dispatch = [&](ID3D11ComputeShader* cs, const Clean::Constants& c, ID3D11ShaderResourceView* srv, ID3D11UnorderedAccessView* uav) {
		D3D11_MAPPED_SUBRESOURCE mr;
		if (FAILED(m_pDeviceContext->Map(m_pCleanConstants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mr))) {
			return;
		}
		memcpy(mr.pData, &c, sizeof(c));
		m_pDeviceContext->Unmap(m_pCleanConstants, 0);
		m_pDeviceContext->CSSetShader(cs, nullptr, 0);
		m_pDeviceContext->CSSetShaderResources(0, 1, &srv);
		m_pDeviceContext->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
		m_pDeviceContext->CSSetConstantBuffers(0, 1, &m_pCleanConstants.p);
		m_pDeviceContext->Dispatch((c.width + 15) / 16, (c.height + 15) / 16, 1);
		// A plane written here is read by the next pass: unbound before it is.
		ID3D11ShaderResourceView* noSrv = nullptr;
		ID3D11UnorderedAccessView* noUav = nullptr;
		m_pDeviceContext->CSSetShaderResources(0, 1, &noSrv);
		m_pDeviceContext->CSSetUnorderedAccessViews(0, 1, &noUav, nullptr);
	};

	if (bDeblock) {
		m_DlssStageTimes.Begin(m_pDeviceContext, CGpuStageTimes::Deblock);
		if (DeblocksOnGrid()) {
			Clean::PlaneViews planes[3];
			for (int i = 0; i < count; i++) {
				const CleanPlane& p = m_CleanA[i];
				planes[i] = { in[i], p.pUav, p.tex.desc.Width, p.tex.desc.Height, p.channels };
				in[i] = p.tex.pShaderResource;
			}
			if (m_srcParams.cformat == CF_YV12) {
				std::swap(planes[1], planes[2]);   // Cr is stored first, and the network knows which is which
			}
			const int level = Clean::LevelIndex(m_iDeblockLevel);
			const float quantStep = bDeband ? 0.0f : step;
			m_GridDeblock.Measure(m_pDeviceContext, planes, count, Clean::kDeblockGrid[level], newPicture, m_bShowStats);
			// The filter alone where the network takes no such picture: chroma other than 4:2:0.
			bool bByNet = m_bCleanByNet && SUCCEEDED(CleanTargets(m_CleanB));
			if (bByNet) {
				Clean::PlaneViews between[3];
				for (int i = 0; i < count; i++) {
					between[i] = planes[i];
					between[i].pSrc = m_CleanB[i].tex.pShaderResource;
					between[i].pDst = m_CleanB[i].pUav;
				}
				bByNet = DeblockByNet(m_pDeviceContext, m_GridDeblock, m_NetDeblock, planes, between, count,
					Clean::kDeblockNet[level], quantStep);
			}
			if (!bByNet) {
				m_GridDeblock.Filter(m_pDeviceContext, planes, count, quantStep);
			}
		}
		for (int i = 0; i < count && !DeblocksOnGrid(); i++) {
			const CleanPlane& p = m_CleanA[i];
			const Clean::Constants c = Clean::DeblockConstants(m_iDeblock, m_iDeblockLevel, p.tex.desc.Width, p.tex.desc.Height,
				bDeband ? 0.0f : step);
			dispatch(deblock[p.channels - 1], c, in[i], p.pUav);
			in[i] = p.tex.pShaderResource;
		}
		m_DlssStageTimes.End(m_pDeviceContext, CGpuStageTimes::Deblock);
		m_iCleanResult = 1;
	}
	if (bDeband) {
		m_DlssStageTimes.Begin(m_pDeviceContext, CGpuStageTimes::Deband);
		for (int i = 0; i < count; i++) {
			const CleanPlane& p = m_CleanB[i];
			const Clean::Constants c = Clean::DebandConstants(m_iDebandLevel, p.tex.desc.Width, p.tex.desc.Height,
				i == 0 ? black : middle, m_uCleanSeed, step);
			dispatch(m_pCSDeband[p.channels - 1], c, in[i], p.pUav);
		}
		m_DlssStageTimes.End(m_pDeviceContext, CGpuStageTimes::Deband);
		m_iCleanResult = 2;
	}
	if (m_bGrainStep && (bDeblock || bDeband)) {
		m_DlssStageTimes.Begin(m_pDeviceContext, CGpuStageTimes::Grain);
		const bool bTurned = m_iRotation == 90 || m_iRotation == 270;
		const int across = bTurned ? m_videoRect.Height() : m_videoRect.Width();
		m_Grain.Measure(m_pDeviceContext, pDecodedLuma, SrcPlane(0), m_TexSrcVideo.desc.Width, m_TexSrcVideo.desc.Height,
			Clean::kGrain[Clean::LevelIndex(m_iCleanGrain)], m_srcRect.Width() > 0 ? (float)across / m_srcRect.Width() : 1.0f);
		m_DlssStageTimes.End(m_pDeviceContext, CGpuStageTimes::Grain);
	}
	m_pDeviceContext->CSSetShader(nullptr, nullptr, 0);
}

// As the sample is copied: a progressive picture is cleaned, an interlaced one is not
// (a woven 8 x 8 block holds two fields, and the processor needs them as they came).
void CDX11VideoProcessor::CleanPass(IMediaSample* pSample)
{
	m_iCleanResult = 0;
	m_Grain.Nothing();
	if (!m_bCleanActive || m_SampleFormat != D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE) {
		return;
	}
	// The grain's seed is the picture's own time, so that the same picture always gets
	// the same grain: a redraw, a step or a pause does not make it shimmer.
	REFERENCE_TIME rtStart = 0, rtEnd = 0;
	if (pSample && SUCCEEDED(pSample->GetTime(&rtStart, &rtEnd))) {
		m_uCleanSeed = (uint32_t)(rtStart / 10000) ^ (uint32_t)((uint64_t)rtStart >> 32);
	} else {
		m_uCleanSeed++;
		rtStart = INT64_MIN;   // the logo's analysis then takes one picture in so many
	}
	m_rtCleaned = rtStart;
	CleanRun(rtStart, true);
}

// Whether the grain is laid: asked for, on a film something is cleaned on, for a screen and not a file.
bool CDX11VideoProcessor::GrainWanted() const
{
	return m_iCleanGrain > 0 && m_bCleanFilters && !m_bSnapshot
		&& (m_SwapChainFmt == DXGI_FORMAT_B8G8R8A8_UNORM || m_SwapChainFmt == DXGI_FORMAT_R10G10B10A2_UNORM);
}

// The last step of the picture where there is a grain: it is laid at the size the picture is shown at,
// after what enlarges and sharpens it, and the dither goes on in the same pass.
HRESULT CDX11VideoProcessor::GrainPass(const Tex2D_t& input, ID3D11Texture2D* pRT, const CRect& rRead, const CRect& rect,
	const CRect& srcRect, const CRect& dstRect, const int rotation)
{
	CCleanGrain::Draw draw;
	draw.src = srcRect;
	draw.dst = dstRect;
	draw.rotation = rotation;
	draw.bFlip = m_bFlip;
	draw.seed = m_uCleanSeed;
	draw.bPQ = HdrOutput();
	draw.b10 = m_SwapChainFmt == DXGI_FORMAT_R10G10B10A2_UNORM;
	if (m_bFinalPass) {
		draw.pDither = m_TexDither.pShaderResource;
		NextDitherOffset(draw.cellX, draw.cellY);
		draw.cellX *= 32;   // in cells of the matrix
		draw.cellY *= 32;
		m_bDitherUsed = true;
	}
	ID3D11Buffer* pConstants = nullptr;
	ID3D11PixelShader* const pShader = m_Grain.Begin(m_pDeviceContext, draw, &pConstants);
	const HRESULT hr = TextureCopyRect(input, pRT, rRead, rect, pShader ? pShader : m_pPS_Simple.p, pConstants, 0, false);
	m_Grain.End(m_pDeviceContext);
	return hr;
}

// What the processor's input keeps of a sample at sixteen bits.
float CDX11VideoProcessor::VPPlaneStep() const
{
	return (m_VPInputFmt == DXGI_FORMAT_NV12) ? 1.0f / 255.0f
		: (m_VPInputFmt == DXGI_FORMAT_P010) ? 64.0f / 65535.0f : 0.0f;
}

// The cleaned planes into the processor's next input, a plane at a time, each through
// a render target view of its own; the picture as it came when it was not cleaned. The
// chroma, cleaned or not, moved against where the driver puts it (UpdateVPChromaBack).
HRESULT CDX11VideoProcessor::CleanToVPInput(ID3D11Texture2D* pInput)
{
	if (!pInput) {
		return E_POINTER;
	}
	const bool bPlace = m_VPChromaBack.On() && m_SampleFormat == D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
	if (bPlace) {
		m_DlssStageTimes.Begin(m_pDeviceContext, CGpuStageTimes::Prepass);
	}
	const HRESULT hr = WriteVPInput(pInput, bPlace);
	if (bPlace) {
		m_DlssStageTimes.End(m_pDeviceContext, CGpuStageTimes::Prepass);
	}
	return hr;
}

// The write itself, timed by the one above when the chroma is moved: the picture's copy included, which
// is most of it.
HRESULT CDX11VideoProcessor::WriteVPInput(ID3D11Texture2D* pInput, const bool bPlace)
{
	if (!m_iCleanResult) {
		m_pDeviceContext->CopyResource(pInput, m_TexSrcVideo.pTexture);
		if (!bPlace) {
			return S_OK;
		}
	}

	auto targets = std::find_if(m_CleanTargets.begin(), m_CleanTargets.end(),
		[&](const CleanTarget& t) { return t.pTexture == pInput; });
	if (targets == m_CleanTargets.end()) {
		CleanTarget made;
		made.pTexture = pInput;
		const bool b8 = m_VPInputFmt == DXGI_FORMAT_NV12;
		D3D11_RENDER_TARGET_VIEW_DESC desc = {};
		desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
		desc.Format = b8 ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R16_UNORM;
		HRESULT hr = m_pDevice->CreateRenderTargetView(pInput, &desc, &made.pLuma);
		if (SUCCEEDED(hr)) {
			desc.Format = b8 ? DXGI_FORMAT_R8G8_UNORM : DXGI_FORMAT_R16G16_UNORM;
			hr = m_pDevice->CreateRenderTargetView(pInput, &desc, &made.pChroma);
		}
		if (FAILED(hr)) {
			// Latched off: the processor goes back to reading the decoder's picture in
			// place, from the next media type on, and the statistics say why.
			DLog(L"CDX11VideoProcessor::CleanToVPInput() : no render target on a plane ({})", HR2Str(hr));
			m_bCleanFailed = true;
			m_VPChromaBack = {};
			m_pDeviceContext->CopyResource(pInput, m_TexSrcVideo.pTexture);
			UpdateCleanStatus();
			return hr;
		}
		m_CleanTargets.push_back(made);
		targets = m_CleanTargets.end() - 1;
	}

	ID3D11RenderTargetView* views[2] = { targets->pLuma, targets->pChroma };
	for (int i = m_iCleanResult ? 0 : 1; i < 2; i++) {
		UINT w, h;
		int channels;
		CleanPlaneInfo(i, w, h, channels);
		const CRect rect(0, 0, w, h);
		HRESULT hr = FillVertexBuffer(m_pDeviceContext, m_pVertexBuffer, w, h, rect, 0, false);
		if (FAILED(hr)) {
			return hr;
		}
		const bool bOurs = bPlace && SetVPPlane(i ? m_VPChromaBack : VPChroma::Shift(), w, h);
		D3D11_VIEWPORT viewport = { 0, 0, (FLOAT)w, (FLOAT)h, 0, 1 };
		TextureBlt11(m_pDeviceContext, views[i], viewport, m_pVSimpleInputLayout, m_pVS_Simple,
			bOurs ? m_pPSVPChromaPlace : m_pPS_Simple,
			SrcPlane(i), m_pSamplerPoint, bOurs ? m_pVPChromaConstants.p : nullptr, m_pVertexBuffer);
	}
	// The processor reads what was just drawn into.
	m_pDeviceContext->OMSetRenderTargets(0, nullptr, nullptr);
	ID3D11ShaderResourceView* noViews[1] = {};
	m_pDeviceContext->PSSetShaderResources(0, 1, noViews);
	return S_OK;
}

// A level changed while a picture is on the screen: the same picture cleaned again,
// and written where the converter reads it, so that a paused redraw shows the change.
void CDX11VideoProcessor::CleanAgain()
{
	if (!m_TexSrcVideo.pTexture || m_SampleFormat != D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE) {
		return;
	}
	if (m_bCleanActive) {
		CleanRun(m_rtCleaned, false);
	}
	if (m_D3D11VP.IsReady()) {
		if (m_bChromaReplacedVP) {
			ConvertTo444Pass(m_D3D11VP.GetInputUav()); // off as well: it is the raw picture again
		} else if (m_bCleanVP) {
			// The newest texture of the processor's ring, the one it shows now.
			CleanToVPInput(m_D3D11VP.HoldFrame().pTexture);
		}
	}
}

// "Find the logo": a new analysis on the pictures to come, the logo hidden meanwhile kept.
void CDX11VideoProcessor::FindLogo()
{
	if (m_bLogoActive) {
		m_Logo.Find(LogoFilm());
	}
}

void CDX11VideoProcessor::ForgetLogos()
{
	m_Logo.Forget();
}

std::wstring CDX11VideoProcessor::GetLogoStatus()
{
	if (!m_bHideLogo) {
		return {};
	}
	return m_bLogoActive ? m_Logo.Status() : m_strLogoWhyNot;
}

std::wstring CDX11VideoProcessor::GetLogoList()
{
	return m_Logo.List();
}

int CDX11VideoProcessor::GetLogoChoice()
{
	return m_Logo.Choice();
}

// A logo of the list chosen on the settings page, or (0) back to the one recognised.
void CDX11VideoProcessor::ChooseLogo(int i)
{
	if (m_bLogoActive) {
		m_Logo.Choose(i);
	}
}

// The artifact removal's settings: its levels are taken at the next picture, and the picture on the
// screen is cleaned again (Configure). True when something of it changed.
bool CDX11VideoProcessor::ConfigureClean(const Settings_t& config)
{
	if (config.iDeblock != m_iDeblock || config.iDeblockLevel != m_iDeblockLevel
			|| config.bDeband != m_bDeband || config.iDebandLevel != m_iDebandLevel
			|| config.iCleanGrain != m_iCleanGrain || config.bHideLogo != m_bHideLogo || config.iLogoMargin != m_iLogoMargin) {
		m_iDeblock      = config.iDeblock;
		m_iDeblockLevel = config.iDeblockLevel;
		m_bDeband       = config.bDeband;
		m_iDebandLevel  = config.iDebandLevel;
		m_iCleanGrain   = config.iCleanGrain;
		m_bHideLogo     = config.bHideLogo;
		m_iLogoMargin   = config.iLogoMargin;
		return true;
	}
	return false;
}
