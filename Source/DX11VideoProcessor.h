/*
* (C) 2018-2026 see Authors.txt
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

#include <DXGI1_2.h>
#include <dxva2api.h>
#include <dxgi1_5.h>
#include <strmif.h>
#include <map>
#include "IVideoRenderer.h"
#include "DX11Helper.h"
#include "D3D11VP.h"
#include "DX11LogoHider.h"
#include "GpuDone.h"
#include "Clean/CleanParams.h"
#include "Clean/Deblock.h"
#include "Clean/Grain.h"
#include "VPChromaPlace.h"
#include "D3DUtil/D3D11Font.h"
#include "OsdPlus/Overlay.h"
#include "D3DUtil/D3D11Geometry.h"
#include "DLSS/DlssStabilizer.h"
#include "DLSS/DlssCompose.h"
#include "DLSS/DlssNR.h"
#include "DLSS/DlssSR.h"
#include "DLSS/DlssTiming.h"
#include "DLSS/DwmKeepAlive.h"
#include "Cadence/SceneCut.h"
#include "HdrCurve.h"
#include "FrameGen/FrameMaker.h"
#include "Upscale/MpvShader.h"
#include "NvidiaAppSettings.h"
#include "VideoProcessor.h"
#include "SubPic/DX11SubPic.h"

#include <atomic>
#include <bit>

#define TEST_SHADER 0

class CVideoRendererInputPin;

class CDX11VideoProcessor
	: public CVideoProcessor
{
private:
	friend class CVideoRendererInputPin;

	// Direct3D 11
	CComPtr<ID3D11Device1>        m_pDevice;
	CComPtr<ID3D11DeviceContext1> m_pDeviceContext;
	CComPtr<ID3D11SamplerState>   m_pSamplerPoint;
	CComPtr<ID3D11SamplerState>   m_pSamplerLinear;
	CComPtr<ID3D11SamplerState>   m_pSamplerDither;
	CComPtr<ID3D11BlendState>     m_pAlphaBlendState;
	CComPtr<ID3D11VertexShader>   m_pVS_Simple;
	CComPtr<ID3D11PixelShader>    m_pPS_Simple;
	CComPtr<ID3D11PixelShader>    m_pPS_BitmapToFrame;
	CComPtr<ID3D11InputLayout>    m_pVSimpleInputLayout;
	CComPtr<ID3D11Buffer>         m_pVertexBuffer;
	CComPtr<ID3D11Buffer>         m_pResizeShaderConstantBuffer;
	CComPtr<ID3D11Buffer>         m_pHalfOUtoInterlaceConstantBuffer;
	CComPtr<ID3D11Buffer>         m_pFinalPassConstantBuffer;

	DXGI_SWAP_EFFECT              m_UsedSwapEffect = DXGI_SWAP_EFFECT_DISCARD;
	// A window that has carried a flip model swap chain keeps it: Windows never takes
	// one back to the older model, and a picture presented the old way into such a
	// window never reaches the screen.
	HWND                          m_hWndFlipModel = nullptr;

#if TEST_SHADER
	CComPtr<ID3D11PixelShader>    m_pPS_TEST;
#endif

	Tex11Video_t m_TexSrcVideo; // for copy of frame
	Tex2D_t m_TexConvertOutput;
	Tex2D_t m_TexVPRotation; // what the NVIDIA VP writes of a picture to be turned (UseShaderVPRotation)
	Tex2D_t m_TexResize;        // for intermediate result of two-pass resize
	CTex2DRing m_TexsPostScale;
	Tex2D_t m_TexDither;
	Tex2D_t m_TexDlssIn;  // RGBA16F copy of the converted frame, only when a format change is needed
	Tex2D_t m_TexDlssOut; // RGBA16F NGX output, always UAV-capable

	// for GetAlignmentSize()
	struct Alignment_t {
		Tex11Video_t texture;
		ColorFormat_t cformat = {};
		LONG cx = {};
	} m_Alignment;

	// D3D11 Video Processor
	CD3D11VP m_D3D11VP;

	CComPtr<ID3D11Buffer> m_pCorrectionConstants;
	CComPtr<ID3D11PixelShader> m_pPSCorrection;

	// per-frame measurement of the content peak, for the HDR to SDR conversion and local tone mapping
	CComPtr<ID3D11ComputeShader>        m_pCSHdrHist;
	CComPtr<ID3D11ComputeShader>        m_pCSHdrResolve;
	CComPtr<ID3D11Buffer>               m_pHdrHistBuffer;
	CComPtr<ID3D11UnorderedAccessView>  m_pHdrHistUAV;
	CComPtr<ID3D11Buffer>               m_pHdrStateBuffer;
	CComPtr<ID3D11UnorderedAccessView>  m_pHdrStateUAV;
	CComPtr<ID3D11ShaderResourceView>   m_pHdrStateSRV;
	CComPtr<ID3D11Buffer>               m_pHdrMeasureConstants;
	CComPtr<ID3D11Buffer>               m_pHdrResolveConstants;
	CComPtr<ID3D11Buffer>               m_pHdrStateStaging; // for the statistics only
	bool  m_bSdrMeasureActive     = false; // the measuring variant of the correction shader is in use
	bool  m_bHdrLocalMeasureActive = false; // the measuring variant of the local tone mapping shader is in use
	// RTX Video HDR's output is measured for the statistics, while they are shown: what
	// the driver wrote, which nothing else in the renderer reads.
	bool  m_bRtxHdrMeasureActive  = false;
	bool  m_bHdrStatsCopyPending  = false;
	float m_fHdrMeasuredPeakNits  = 0.0f;
	float m_fHdrSmoothedPeakNits  = 0.0f;
	float m_fHdrMeasuredAvgNits   = 0.0f;
	CNvidiaAppSettings m_NvidiaApp; // what the NVIDIA app has the driver do with RTX Video

	struct HdrMeasureConstants_t {
		UINT rectOrigin[2];
		UINT rectSize[2];
	};
	struct HdrResolveConstants_t { // must match cbuffer ResolveConstants in cs_hdr_resolve.hlsl
		float frameTime;
		float releaseTime;
		float sceneCutPQ;
		float peakFraction;
		float windowTime;
		float peakFloor;
		float padding[2];
	};
	const wchar_t* m_strCorrection = nullptr;

	// HDR tonemapping
	struct HDRParamsConstantBuffer_t {
		float MasteringMinLuminanceNits;
		float MasteringMaxLuminanceNits;
		float maxCLL;
		float maxFALL;
		float displayMaxNits;
		UINT selection; // 1 = ACES, 2 = Reinhard, 3 = Habel, 4 = Möbius, 5 = BT2390, 6 = ST 2094-10
		float padding[2];
	};
	struct DoViDynamicConstantsBuffer_t {
		float trim_chroma_weight;
		float trim_saturation_gain;
		float trim_slope;
		float trim_offset;
		float trim_power;
		UINT enabled;
		float padding[2];
	};
	HDRParamsConstantBuffer_t m_lastHDRParamsConstantBuffer = {};
	DoViDynamicConstantsBuffer_t m_lastDoViDynamicConstantsBuffer = {};
	CComPtr<ID3D11Buffer> m_pHDR10ToneMappingConstants;
	CComPtr<ID3D11Buffer> m_pDoViDynamicConstants;
	CComPtr<ID3D11PixelShader> m_pPSHDR10ToneMapping;

	// D3D11 Shader Video Processor
	CComPtr<ID3D11PixelShader> m_pPSConvertColor;
	CComPtr<ID3D11PixelShader> m_pPSConvertColorDeint;
	struct {
		bool bEnable = false;
		ID3D11Buffer* pVertexBuffer = nullptr;
		ID3D11Buffer* pConstants = nullptr;
		void Release() {
			bEnable = false;
			SAFE_RELEASE(pVertexBuffer);
			SAFE_RELEASE(pConstants);
		}
	} m_PSConvColorData;

	CComPtr<ID3D11Buffer> m_pDoviCurvesConstantBuffer;

	CComPtr<ID3D11PixelShader> m_pShaderUpscaleX;
	CComPtr<ID3D11PixelShader> m_pShaderUpscaleY;
	CComPtr<ID3D11PixelShader> m_pShaderDownscaleX;
	CComPtr<ID3D11PixelShader> m_pShaderDownscaleY;

	std::vector<ExternalPixelShader11_t> m_pPreScaleShaders;
	std::vector<ExternalPixelShader11_t> m_pPostScaleShaders;
	CComPtr<ID3D11Buffer> m_pPostScaleConstants;
	CComPtr<ID3D11PixelShader> m_pPSHalfOUtoInterlace;
	CComPtr<ID3D11PixelShader> m_pPSFinalPass;

	CComPtr<IDXGIFactory2>   m_pDXGIFactory2;
	CComPtr<IDXGISwapChain1> m_pDXGISwapChain1;
	CComPtr<IDXGISwapChain4> m_pDXGISwapChain4;
	CComPtr<IDXGIOutput>    m_pDXGIOutput;
	DXGI_COLOR_SPACE_TYPE m_currentSwapChainColorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;

	// Input parameters
	DXGI_FORMAT m_srcDXGIFormat = DXGI_FORMAT_UNKNOWN;

	// D3D11 VP texture format
	DXGI_FORMAT m_D3D11OutputFmt = DXGI_FORMAT_UNKNOWN;

	// intermediate texture format
	DXGI_FORMAT m_InternalTexFmt = DXGI_FORMAT_B8G8R8A8_UNORM;

	// swap chain format
	DXGI_FORMAT m_SwapChainFmt = DXGI_FORMAT_B8G8R8A8_UNORM;
	UINT32 m_DisplayBitsPerChannel = 8;

	D3D11_VIDEO_FRAME_FORMAT m_SampleFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;

	CComPtr<IDXGIFactory1> m_pDXGIFactory1;

	bool m_bSubPicWasRendered = false;

	// AlphaBitmap
	Tex2D_t m_TexAlphaBitmap;
	CComPtr<ID3D11Buffer> m_pAlphaBitmapVertex;

	// Statistics
	CD3D11Rectangle m_StatsBackground;
	CD3D11Font      m_Font3D;
	// The notice: a preset's name, in a face of its own, larger than the statistics,
	// on a box that keeps it readable over a bright picture.
	CD3D11Font      m_FontNotice;
	CD3D11Rectangle m_NoticeBackground;
	CD3D11Rectangle m_Rect3D;
	CD3D11Rectangle m_Underlay;
	CD3D11Lines     m_Lines;
	CD3D11Polyline  m_SyncLine;

	bool m_bExclusiveScreen = false;
	bool m_bFullScreen = false;

	int m_iVPSuperRes = SUPERRES_Disable;
	bool m_bVPUseSuperRes = false; // but it is not exactly

	bool m_bVPRTXVideoHDR = false;
	bool m_bVPUseRTXVideoHDR = false;
	// How deep the HDR swap-chain retry in InitializeD3D11VP has gone into itself.
	int m_nHdrSwapChainRetry = 0;
	// How often resizing the swap chain to the window has failed and had to be
	// answered by building it again. Nothing should ever raise this; the
	// statistics carry it because a picture that stops reaching the screen looks
	// like nothing at all from inside the renderer.
	int m_nSwapChainResizeFailed = 0;
	// Renewed because its flips had begun to be held back (CPresentSchedule::kStuckRun), and
	// when; given up when that came back within a minute, until the next swap chain.
	int m_nSwapChainRenewed = 0;
	uint64_t m_tickSwapChainRenewed = 0;
	bool m_bSwapChainRenewGivenUp = false;
	void RenewSwapChainIfStuck();

	// Sharpening, a step of the post-scale chain: the method, which of the five
	// levels, and the shader that does it.
	int m_iSharpen = SHARPEN_Disabled;
	int m_iSharpenLevel = SHARPEN_LEVEL_DEF;
	float m_fSharpenTestStrength = 0;   // MPCVR_SHARPEN_STRENGTH, 0 when not set
	CComPtr<ID3D11PixelShader> m_pPSSharpen;
	CComPtr<ID3D11Buffer> m_pSharpenConstants;
	// The same method ending on the dither, for when sharpening is the last step
	// before it: one pass to the screen where there were two.
	CComPtr<ID3D11PixelShader> m_pPSSharpenDither;
	bool SharpenTakesDither() const {
		return m_bFinalPass && m_pPSSharpen && m_pPSSharpenDither && m_pPostScaleShaders.empty() && !m_pPSHalfOUtoInterlace && !m_bGrainStep;
	}
	void UpdateSharpenDitherShader();
	// So do the HDR curve and Jinc2m where nothing else comes between them and the dither.
	enum DitherTail { TAIL_Jinc2, TAIL_HdrCurve, TAIL_COUNT };
	bool m_bDitherWithResize = false;   // the last picture's was put on by Jinc2m
	CComPtr<ID3D11PixelShader> m_pPSDitherTail[TAIL_COUNT];   // made when first asked for, for the swap chain's depth
	bool HdrCurveTakesDither() const {
		return m_bFinalPass && HdrCurveStepCounted() && !m_pPSSharpen && m_pPostScaleShaders.empty() && !m_pPSHalfOUtoInterlace && !m_bGrainStep;
	}
	bool DitherIsAStep() const { return m_bFinalPass && !SharpenTakesDither() && !HdrCurveTakesDither() && !GrainIsAStep(); }
	bool JincTakesDither(const CRect& srcRect, const CRect& dstRect, int rotation, UINT numSteps);
	ID3D11PixelShader* DitherTailShader(DitherTail tail);
	bool SetDitherTail(bool bSet);

	// Where the dither's pattern starts for the picture being finished: the pattern
	// moved each picture with Settings_t::bDitherMoving, where it is otherwise.
	UINT m_nDitherPicture = 0;
	REFERENCE_TIME m_rtDitherPicture = 0;   // the picture it was moved for
	bool m_bDitherPictureKnown = false;
	void NextDitherOffset(float& x, float& y);

	bool m_bVPReplaceChroma = false;    // the setting
	bool m_bChromaReplacedVP = false;   // and the shaders rebuild this source's chroma
	bool m_bChromaPassFailed = false;   // asked to and could not: the pass did not compile
	DXGI_FORMAT m_VPInputFmt = DXGI_FORMAT_UNKNOWN;   // what the processor reads: the source, or packed 4:4:4
	CComPtr<ID3D11ComputeShader> m_pCSConvertTo444;   // what writes that 4:4:4 picture
	UINT m_convertTo444Group = 8;                     // the pixels one of its groups makes each way

	// Artifact removal on the decoded planes (DX11VideoProcessorClean.cpp): the settings,
	// whether this media type gets it, and the planes it writes.
	int  m_iDeblock = DEBLOCK_Off; // the method, DEBLOCK_*
	int  m_iDeblockLevel = CLEAN_LEVEL_DEF;
	bool m_bDeband = false;
	int  m_iDebandLevel = CLEAN_LEVEL_DEF;
	bool m_bCleanActive = false;   // this media type is cleaned
	bool m_bCleanVP = false;       // and the processor, keeping its own chroma, is given the planes back
	bool m_bCleanFailed = false;   // its planes took no render target: left out from then on
	int  m_iCleanResult = 0;       // the picture in m_TexSrcVideo was cleaned: 1 deblocked (A), 2 debanded (B)
	uint32_t m_uCleanSeed = 0;     // the grain's, from the picture's time
	std::wstring m_strCleanStatus; // for the statistics
	bool DeblocksOnGrid() const { return m_iDeblock == DEBLOCK_Grid || m_iDeblock == DEBLOCK_Net; }
	std::wstring GridText();
	const wchar_t* PlanesWhyNot() const;
	// A picture really interlaced has come, on a media type that only says they may be.
	bool InterlacedForReal() const { return m_bInterlaced && m_bInterlacedSeen; }
	CComPtr<ID3D11ComputeShader> m_pCSDeblock[2][2];   // [PP7, SPP][one channel, two (Cb and Cr together)]
	CGridDeblock m_GridDeblock;    // the codec's grid measured, and the filter on it
	CNetDeblock m_NetDeblock;      // the network, which is told where that grid runs
	Clean::GridReading m_GridReading;   // what the measure said lately, for the statistics
	bool m_bGridRead = false;
	CComPtr<ID3D11ComputeShader> m_pCSDeband[2];
	CComPtr<ID3D11Buffer> m_pCleanConstants;
	struct CleanPlane {
		Tex2D_t tex;
		CComPtr<ID3D11UnorderedAccessView> pUav;
		int channels = 1;
	};
	CleanPlane m_CleanA[3], m_CleanB[3];
	struct CleanTarget {
		ID3D11Texture2D* pTexture = nullptr;   // identity only
		CComPtr<ID3D11RenderTargetView> pLuma, pChroma;
	};
	std::vector<CleanTarget> m_CleanTargets;   // the processor's input textures, a render target a plane
	// The grain given back where the cleaning took patches out (Clean/Grain.h): measured with the
	// cleaning, laid as the last step of the picture, which takes the dither on. Decided with the
	// count of the steps, and never on a snapshot nor after the 3D conversion.
	int  m_iCleanGrain = 0;
	bool m_bGrainStep = false;
	CCleanGrain m_Grain;
	bool GrainWanted() const;
	bool GrainIsAStep() const { return m_bGrainStep && !m_pPSHalfOUtoInterlace; }
	HRESULT GrainPass(const Tex2D_t& input, ID3D11Texture2D* pRT, const CRect& rRead, const CRect& rect, const CRect& srcRect, const CRect& dstRect, int rotation);
	bool m_bCleanFilters = false;  // the deblocking or the debanding runs on this media type
	bool m_bCleanByNet = false;    // and the network does the deblocking: it takes 4:2:0 alone
	bool m_bCleanDeep = false;     // and an 8-bit film is worked on in ten bits for it (CleanDeepWanted)
	// Hiding a channel's logo, the first step of the cleaning (DX11LogoHider.cpp,
	// DX11VideoProcessorClean.cpp): the setting, whether this media type gets it, and the
	// time of the picture last cleaned, for a redraw of it.
	bool m_bHideLogo = false;
	int  m_iLogoMargin = LOGO_MARGIN_DEF;
	bool m_bLogoActive = false;
	std::wstring m_strLogoWhyNot;  // for the statistics, when asked for and not done
	REFERENCE_TIME m_rtCleaned = 0;
	CDX11LogoHider m_Logo;
	bool LogoFormatOk(const FmtConvParams_t& params) const;
	bool CleanVPWanted(const FmtConvParams_t& params) const;
	// The chroma the processor converts itself, moved against where its driver puts it
	// (VPChromaPlace.h, DX11VideoProcessorClean.cpp): the plane it is given back is not the
	// film's own then, cleaned or not. Off for a driver that puts it right.
	CVPChromaPlace m_VPChromaPlace;
	VPChroma::Shift m_VPChromaBack;
	CComPtr<ID3D11PixelShader> m_pPSVPChromaPlace;
	CComPtr<ID3D11Buffer> m_pVPChromaConstants;
	void UpdateVPChromaBack(const FmtConvParams_t& params, int deinterlacing, bool bHdrPassthrough);
	bool VPChromaLeftAlone() const;
	bool SetVPPlane(VPChroma::Shift shift, UINT width, UINT height);
	float VPPlaneStep() const;
	HRESULT WriteVPInput(ID3D11Texture2D* pInput, bool bPlace);
	bool NetTakesFilm() const;
	// The shaders read the film's planes: they convert it, rebuild its chroma or clean it.
	bool PlanesRead() { return m_bChromaReplacedVP || m_bCleanVP || !m_D3D11VP.IsReady(); }
	std::wstring LogoFilm() const;
	bool CleaningAllowed(UINT width = 0, UINT height = 0) const;
	bool CleanDeepWanted(const FmtConvParams_t& params, const bool bShaders, const UINT width, const UINT height) const;
	void UpdateCleanDeep(const FmtConvParams_t& params, const bool bShaders, const UINT width, const UINT height);
	bool CleanFormatOk(const FmtConvParams_t& params) const;
	bool CleanPlaneTargetsOk(const DXGI_FORMAT fmt) const;
	HRESULT UpdateCleanShaders();
	void ReleaseClean(const bool bShaders);
	void UpdateClean();
	void UpdateCleanStatus();
	void CleanPlaneInfo(const int i, UINT& w, UINT& h, int& channels) const;
	int CleanPlaneCount() const;
	HRESULT CleanTargets(CleanPlane* set);
	void CleanRun(const REFERENCE_TIME rt, const bool newPicture);
	void CleanPass(IMediaSample* pSample);
	HRESULT CleanToVPInput(ID3D11Texture2D* pInput);
	void CleanAgain();
	// The planes as the conversion reads them: cleaned when the cleaning ran on this
	// picture, the decoder's otherwise. 0 luma, 1 the second plane, 2 the third.
	ID3D11ShaderResourceView* SrcPlane(const int i) const;

	CDlssNR m_DlssNR;
	CDlssNR::Params m_DlssParams;
	std::wstring m_strDlssNRDllPath;
	bool m_bDlssNR = false;       // user setting
	bool m_bDlssNRActive = false; // setting AND actually working
	bool m_bDlssNRUavOk = false;  // RGBA16F typed UAV store supported
	bool m_bDlssNRAfterUpscale = false; // run at display resolution instead
	CDlssStabilizer m_DlssStabilizer;   // steadies the network's effect after it runs
	int  m_iDlssNRStabilizer = DLSSNR_STAB_DEF;
	// Below 100 the network and the stabilizer work on the picture reduced, and what
	// they changed is carried back onto it (CDlssCompose). The pass takes and gives a
	// picture of m_DlssNRPictureSize either way; m_TexDlssIn and m_TexDlssOut are the
	// working size.
	int  m_iDlssNRWorkingScale = DLSSNR_SCALE_DEF;
	// At Auto, the size chosen, and that the network is to be made at it before the next picture.
	CNRWorkingSize m_NRWorkingSize;
	bool m_bNRResize = false;
	int  NRWorkingScale() const { return m_iDlssNRWorkingScale != DLSSNR_SCALE_AUTO ? m_iDlssNRWorkingScale : m_NRWorkingSize.Percent(); }
	CGpuSpan m_DrawSpan;                   // a new picture's drawing, while the size is being found or frames are made
	bool DrawSpanWatched() const { return NRSizeWatched() || m_iFrameGen != FRAMEGEN_Off || m_iCadenceSlips == CADENCE_SLIPS_OnCutOrMade; }
	double m_dDrawSpanMs = -1;             // the last one known
	double m_dNRSpanMs = -1;
	double NRFrameMs() const;              // a frame of the film, 0 where nothing is to be found
	// A sample whose refresh has gone by while the GPU is still at the picture before it: left out before
	// anything is spent on it.
	bool LeaveUndrawn(REFERENCE_TIME rtStart);
	void LeftOutUndrawn(REFERENCE_TIME rtStart);
	int m_undrawnRun = 0;
	bool NRSizeWatched() const { return m_iDlssNRWorkingScale == DLSSNR_SCALE_AUTO && m_bDlssNRActive && !m_NRWorkingSize.Settled(); }
	void WatchNRWorkingSize();             // a new picture has been drawn
	void ResizeDlssNR();
	CDlssCompose m_DlssCompose;
	CComPtr<ID3D11RenderTargetView> m_pDlssInTarget;   // where the reduction writes the network's input
	Tex2D_t m_TexDlssPicture;           // the picture on its own, when it is a part of a larger texture
	CSize m_DlssNRPictureSize;
	int  m_iDlssNRFlowDivider = DLSSNR_FLOW_DEF;   // Optical Flow on the film's picture divided by this, for everyone; 0: Auto
	int  m_iMotionSR = MOTION_VEC_Auto;            // the vectors DLSS SR is given as it enlarges, MOTION_VEC_*
	int  m_iMotionNR = MOTION_VEC_Auto;            // DLSS 5 NR's network
	int  m_iMotionDlaa = MOTION_VEC_Auto;          // the DLAA: the Picture cleaner, DLSS SR where it enlarges nothing
	int  m_iMotionMade = MOTION_MADE_Auto;         // what EchoFG's pictures stand on, MOTION_MADE_*
	bool m_bMotionEdgeAegisHalf = true;            // Edge Aegis at half resolution on a picture more than 2560 wide
	bool m_bDlssNewPicture = false;     // the next DLSS pass sees a new picture, not a redraw
	ID3D11Texture2D* m_pDlssNRVectorsGiven = nullptr;   // what the network holds as its vectors; identity only
	// A session whose evaluation failed is started again, a moment later and no more
	// than this many times until the film is flushed or the setting changes.
	static constexpr int kDlssNRRecoveries = 2;
	int m_nDlssNRRecoveries = 0;
	uint64_t m_tickDlssNRRecover = 0;   // when the next one is due; 0: none

	// DLSS Super Resolution in place of the resize shaders when the picture grows.
	CDlssSR m_DlssSR;
	std::wstring m_strDlssSRDllPath;
	bool m_bDlssSR = false;             // user setting
	bool m_bDlssSRActive = false;
	bool m_bDlssSRDlaa = false;   // run it at the picture's own size as well, and after the downscalers
	bool m_bDlssSRDownscaled = false;   // the picture at hand shrinks, and DLSS's DLAA follows the downscalers
	// The DLAA Picture cleaner, after the resizing whoever resizes or before it, with DLSS
	// Super Resolution off: the settings, and whether its session is up.
	bool m_bDlaaAfterScaling = false;   // the cleaner asked for, wherever it runs (its first name)
	bool m_bDlaaAfterNR = false;
	int  m_iDlaaPlace = DLAA_PLACE_After;
	int  m_iDlaaPreset = DLSSSR_PRESET_DEF;
	bool m_bDlaaAfterActive = false;    // its session is up, wherever it runs
	bool m_bDlaaAfterRan = false;   // the last picture went through it (a snapshot leaves it as it was)

	// The HDR curve (Source/HdrCurve.h), the last change to the light of every picture that
	// leaves in HDR: the settings, the constants they resolve to on this display, and the
	// cap the HDR10 metadata last announced, so that a new one is sent when it changes.
	bool m_bHdrCurve = false;
	int  m_iHdrCurvePreset = HdrCurve::Custom;
	int  m_iHdrCurveStrength = HdrCurve::kStrengthDef;
	HdrCurve::Values m_HdrCurveValues;
	HdrCurve::Constants m_HdrCurveConstants = {};
	HdrCurve::Constants m_HdrCurveUploaded = {};   // what the constant buffer holds
	CComPtr<ID3D11PixelShader> m_pPSHdrCurve;
	CComPtr<ID3D11Buffer> m_pHdrCurveConstantBuffer;
	unsigned m_uHdrCurveSentCap = 0;
	bool m_bHdrCurveStep = false;   // a step of the post-scale chain (UpdatePostScaleTexures)
	bool m_bHdrCurveRan = false;    // the last picture went through it, for the statistics
	bool m_bSnapshot = false;       // GetCurentImage is drawing its SDR copy
	// The curve's tune (VideoRendererHdrTune.cpp): the step drawn for its measurement alone,
	// while it scans the film and the curve changes nothing; the picture being one it waits
	// for; and what it is measured with (cs_hdr_tune_hist.hlsl), made when first wanted.
	bool m_bHdrTuneStep = false;
	bool m_bHdrTunePicture = false;
	CComPtr<ID3D11ComputeShader> m_pCSHdrTuneHist;
	CComPtr<ID3D11Buffer> m_pHdrTuneBuffer;
	CComPtr<ID3D11UnorderedAccessView> m_pHdrTuneUAV;
	CComPtr<ID3D11Buffer> m_pHdrTuneStaging;
	CComPtr<ID3D11Buffer> m_pHdrTuneConstants;
	// The Upscaling method for an enlargement under five per cent, and the one of
	// the two that the picture at hand is really getting.
	bool m_bUpscalingSmall = false;
	int  m_iUpscalingSmall = UPSCALE_Jinc2;
	int  m_iUpscalingInUse = UPSCALE_Jinc2;
	int  UpscalingFor(int w1, int h1, int w2, int h2) const;       // setting AND the NGX session is up
	int  m_iDlssSRPreset = DLSSSR_PRESET_DEF;
	bool m_bDlssSRNewPicture = false;   // the next pass sees a new picture, not a redraw
	std::wstring m_strDlssSRMotion;     // where the vectors came from, for the statistics
	// Whether the pass will run on a picture of rSrc shown in dstRect: DLSS enlarges it, or
	// holds its size or follows the downscalers with DLAA (DlssSRPass).
	bool DlssSRWillRun(const CRect& rSrc, const CRect& dstRect, int rotation) const;
	// And whether it then enlarges nothing, its DLAA, which takes the DLAA's vectors.
	bool DlssSRAsDlaa(const CRect& rSrc, const CRect& dstRect, int rotation) const;

	// The motion of every picture, measured once on the first picture of the chain in RGB,
	// before DLSS 5 NR and anything that enlarges it, for all that want it: DLSS 5 NR and
	// its stabilizer, DLSS SR, the DLAA Picture cleaner, EchoFG (Source/Motion/MotionStage.h). Each
	// takes it in a slot of its own, at its own size; EchoFG's Camera + raw in three.
	CMotionStage m_MotionStage;
	enum MotionSlot { kMotionNRRaw = 0, kMotionNRVectors = 1, kMotionSR = 2, kMotionMade = 3, kMotionMadeRaw = 4, kMotionMadeBack = 5 };
	bool m_bMotionNewPicture = false;   // the next Process sees a new picture, not a redraw
	bool m_bMotionMeasured = false;     // the stage measured the picture at hand
	bool m_bMotionForMade = false;      // and for EchoFG's pictures, which may take its vectors
	bool m_bMotionCutTraced = false;    // and its cut went to the trace
	uint64_t m_motionId = 0;            // the picture's name for the cut it read back
	uint64_t m_cutCounter = 0;          // names for every picture tested for a cut, the stage's or the slips'
	int  m_motionRotation = 0;          // what still turns and flips the stage's picture on the way to the screen
	bool m_bMotionFlip = false;
	// The name EchoFG's vectors from the stage are given under (CFrameMaker::Make's motionName):
	// a new one whenever the stage's measurement, or what is drawn of it for EchoFG, changes.
	uint64_t m_madeMotionFor = 0;
	CMotionStage::Output m_madeMotionOutput;
	uint64_t m_madeMotionName = 0;
	// Where the consumer about to read the motion lies in the stage's picture: DLSS 5 NR
	// after the resizing and the Picture cleaner after it are on the screen's side of it.
	CMotionStage::Place m_motionPlaceNR;
	CMotionStage::Place m_motionPlaceSR;
	Tex2D_t m_TexMotionPicture;         // the picture copied out, when it is a part of a larger texture
	std::wstring m_strMotion;           // what measured it, for whom, for the statistics
	void MeasureMotion(Tex2D_t* pInput, const CRect& rect, int rotation, const CRect& dstRect);
	float MotionFlowFactor(UINT height, bool bNR, bool bSR, bool bDlaa, const CRect& dstRect) const;
	void ReleaseMotion();

	// Render ahead while a DLSS pass runs: samples are processed early by what the
	// passes take, and each finished picture waits for its time (CRenderAhead).
	bool m_bDlssRenderAhead = true;     // user setting
	CRenderAhead m_RenderAhead;
	CPreciseSleep m_PreciseSleep;
	CGpuDone m_PictureDone;                    // with what is to be presented next
	// What DXGI says of the pictures handed to it: how many are still waiting for a
	// refresh, and when the one just presented is due on the screen. The Sync offset
	// is taken when Present returns, which is neither.
	void MeasurePresentQueue();
	void DrawNotice(ID3D11Texture2D* pRenderTarget);
	UINT     m_uPresentQueue = 0;
	uint64_t m_tickOnScreen = 0;        // GetPreciseTick() scale; 0 when DXGI would not say
	unsigned m_offGridNoted = 0;        // DXGI's times off the refreshes, as last noted in the trace
	REFERENCE_TIME m_rtOnScreenOffset = 0;
	bool     m_bOnScreenKnown = false;
	uint64_t m_tickPresentCall = 0;     // GetPreciseTick() just before Present was called
	uint64_t m_tickSampleStart = 0;     // GetPreciseTick() when ProcessSample began on the current sample
	uint64_t m_presentWaitTicks = 0;    // of m_RenderStats.presentticks, the wait before Present was called
	// Time of each step a picture goes through, for the statistics.
	CGpuStageTimes m_DlssStageTimes;
	CRollingMs m_DlssNRTimes;           // DLSS 5 NR's GPU time, from its own queue
	unsigned m_uDlssNRTimed = 0;        // the last of its timings taken into it
	// One texel of the video processor's output, copied so that the timestamp after it
	// waits for the processor's own engine (WaitForVPForTiming).
	CComPtr<ID3D11Texture2D> m_pVPTimingProbe;
	void WaitForVPForTiming(ID3D11Texture2D* pOutput);
	void BeginVPForTiming(CGpuStageTimes::Stage stage);

	// mpv prescalers (Shaders/mpv). As the Upscaling method, FSRCNNX, RAVU-zoom or
	// ArtCNN enlarges the luma and Catmull-Rom the picture, which takes the network's
	// luma; the resize shaders then scale what is left. As Chroma upsampling, RAVU-zoom
	// or FSRCNNX brings Cb and Cr to the luma size before the conversion shader reads
	// them. The AR methods add anti-ringing: what the network invented beyond the range
	// the source really covers is taken back.
	CMpvShader m_MpvLuma;                     // loaded while the Upscaling method names one
	CMpvShader m_MpvChroma;                   // the prescaler the Chroma upsampling method names
	CComPtr<ID3D11PixelShader> m_pPSMpvLuma;
	CComPtr<ID3D11PixelShader> m_pPSMpvCombine;
	CComPtr<ID3D11PixelShader> m_pPSMpvCombineAR;
	CComPtr<ID3D11PixelShader> m_pPSMpvChromaPlane;
	CComPtr<ID3D11PixelShader> m_pPSMpvChromaAR;
	CComPtr<ID3D11Buffer> m_pMpvChromaPlaneConstants;
	Tex2D_t m_TexMpvLuma;                     // luma of the picture at the source size
	Tex2D_t m_TexMpvResize;                   // Catmull-Rom's first pass
	Tex2D_t m_TexMpvOutput;                   // that picture with the prescaler's luma
	CMpvShader::Texture m_TexMpvLumaOut;      // the prescaler's luma
	Tex2D_t m_TexMpvChromaIn[2];              // Cb and Cr in red, at the chroma size
	CMpvShader::Texture m_TexMpvChromaOut[2]; // Cb and Cr at the luma size
	Tex2D_t m_TexMpvChromaAR[2];              // and those two held to the source's range
	bool m_bMpvChromaActive = false;          // the conversion shader reads the planes below
	bool m_bMpvChromaAntiRing = false;        // ... through m_TexMpvChromaAR
	bool m_bMpvLumaAntiRing = false;          // the combine pass holds the luma to that range
	bool m_bMpvChromaFailed = false;          // latched off until the format or the setting changes

	// Where the conversion shader reads Cb (0) and Cr (1) while a prescaler is running:
	// the anti-ringing pass's output where there is one, what the prescaler wrote when
	// that pass has not run.
	ID3D11ShaderResourceView* MpvChromaPlane(const int c) const {
		return (m_bMpvChromaAntiRing && m_TexMpvChromaAR[c].pShaderResource)
			? m_TexMpvChromaAR[c].pShaderResource.p : m_TexMpvChromaOut[c].pShaderResource.p;
	}

	// The chroma method the conversion shader is built for: a prescaler that runs tells
	// it to read the planes the prescaler wrote, and one that cannot run leaves
	// Catmull-Rom in its place.
	int ChromaScalingForShader() const;

	// A prescaler counts while it runs, not while it is merely loaded: a film shown
	// at its own size keeps the network in memory and gives it nothing to do, and
	// holding those pictures back counted every one of them late for no reason.
	// And every picture counts while pictures are being presented for a refresh chosen
	// in advance: each has to be asked for early to be there for its own.
	bool RenderAheadActive() const { return m_bDlssRenderAhead && (m_bScheduled || m_bDlssNRActive || m_bDlssSRActive || m_bDlaaAfterActive || m_bMpvLumaRan); }

	// Who resizes when "Use the video processor for resizing" is ticked: the processor,
	// in whichever of its two turns comes after everything that needs the source's
	// size. On its first and only one in the ordinary way, as it converts. With DLSS 5 NR
	// before the resizing, the network needs the picture at the source's size, so the
	// first turn only converts and the processor is given the network's picture to
	// enlarge in a second (VPScalePass). The DLAA Picture cleaner before the resizing is
	// given the same: DLSS cleans the film at its own size, and the processor enlarges what
	// it leaves. DLSS Super Resolution enlarges by itself and takes the resizing from both.
	bool SourceSizeSteps() const { return (m_bDlssNRActive && !m_bDlssNRAfterUpscale) || DlaaBeforeCounted(); }
	bool VPResizesFirst() const { return m_bVPScaling && !m_bDlssSRActive && !SourceSizeSteps(); }
	bool VPResizesAfterNR() const { return m_bVPScaling && !m_bDlssSRActive && SourceSizeSteps(); }
	bool VPSuperResAllowed(const int depth) const;
	void UpdateVPSuperRes(const int depth);
	bool VPSuperResOutputsEightBits(const int depth);   // not const: SourceIsHDR is not
	bool m_bVPOutEightBitsAsked = false;   // the first turn was made to write eight bits for it

	// RTX Video HDR is applied by the driver only when what the processor writes has
	// 640x360 pixels or more: measured on a 640x270 XviD through the processor resized to
	// one size after another, 672x342 (229 824 pixels) and 768x288 untouched, 640x360 and
	// 960x270 tone mapped -- the area decides, not either side, and a 1920x800 picture gets
	// it at its own size. The texture written counts for nothing: the picture at its own
	// size in the corner of a 640x360 one was left out all the same.
	static constexpr UINT64 kRtxHdrMinPixels = 640 * 360;
	// Where the shaders resize, the first turn enlarges a smaller picture just past that,
	// and the shaders enlarge the rest (VPConvertTexSize).
	CSize VPConvertTexSize() const;
	bool m_bVPPreEnlarged = false;   // the first turn writes the picture larger than the source, for RTX Video HDR

	// The processor's second turn.
	CD3D11VP m_D3D11VPScale;
	Tex2D_t m_TexVPScaleOut;                    // what it enlarges into, the size of the picture on the screen
	// What it was made for; anything else and it is made again.
	struct VPScaleKey {
		UINT w = 0, h = 0;                      // the picture DLSS 5 NR leaves
		int superRes = 0;                       // Super Resolution as asked for
		bool bPq = false;                       // the first turn hands over PQ BT.2020
		bool bKeepChroma = false;               // "Replace VP chroma upsampling": 4:4:4 all the way
		DXGI_FORMAT outFmt = DXGI_FORMAT_UNKNOWN;  // what the first turn leaves it in
		bool operator==(const VPScaleKey&) const = default;
	};
	VPScaleKey m_VPScaleKey;
	DXGI_FORMAT m_VPScaleInputFmt = DXGI_FORMAT_UNKNOWN;  // P010 for Super Resolution to act on, Y410 otherwise
	CComPtr<ID3D11PixelShader>   m_pPSRgbToLuma;
	CComPtr<ID3D11PixelShader>   m_pPSRgbToChroma;
	CComPtr<ID3D11ComputeShader> m_pCSRgbToPacked;
	struct VPScalePlanes {
		ID3D11Texture2D* pTexture = nullptr;    // identity only
		CComPtr<ID3D11RenderTargetView> pLuma, pChroma;
	};
	std::vector<VPScalePlanes> m_VPScalePlanes; // the planes of its input textures, as the render targets they are written through
	bool m_bVPScaleSuperRes = false;            // the driver's Super Resolution is on in it
	bool m_bVPScaleFailed   = false;            // it could not be made, or refused a picture: the shaders enlarge
	bool m_bVPScaled        = false;            // it enlarged the last picture
	void UpdateVPScale();
	void ReleaseVPScale();
	HRESULT VPScalePass(Tex2D_t* pInputTexture, const CRect& rSrc, Tex2D_t** ppResult);
	bool m_bMpvLumaRan = false;
	void MarkPictureSubmitted();
	void HoldUntilPresentTime(const REFERENCE_TIME frameStartTime, const bool bMeasure);
	uint64_t m_tickPictureDone = 0;     // when the GPU was seen done with the last picture held; 0: not by its Present

	// Each picture given a refresh in advance, and Present called in time for it.
	CPresentSchedule m_PresentSchedule;
	// DWM composing on every refresh while the film plays in a window (DwmKeepAlive.h).
	CDwmKeepAlive m_DwmKeepAlive;
	bool m_bScheduled = false;                // the last picture was
	REFERENCE_TIME m_rtScheduledOffset = 0;   // its refresh, less its own time
	void ReadPresentSchedule();
	void WaitForScheduledPresent(const CPresentSchedule::Plan& plan, const bool bMeasure);
	void WaitUntilTick(long long tick);

	// The refresh a film at 23.976, 29.97 or 59.94 pictures a second owes a screen at
	// 60 Hz now and then, and the repeat or the drop a film at the screen's own rate owes
	// it once in a long while, placed on a scene cut, or shown as a picture made between
	// two (CPresentSchedule::SetCadenceSlips, DX11VideoProcessorCadence.cpp).
	int m_iCadenceSlips = CADENCE_SLIPS_Off;   // user setting
	// The one in force: the setting's; with the frame generation on, none where it makes pictures,
	// its schedule interpolating the hiccups itself (CPresentSchedule::ChooseFrames), and the
	// interpolated ones where the screen is at the film's own rate, whatever the setting.
	int CadenceSlips() const;
	bool m_bSwapChainRenew = true;             // user setting: RenewSwapChainIfStuck may rebuild it
	// The pictures made between two drawn ones: the last two finished pictures and what is
	// made from them (Source/FrameGen/FrameMaker.h).
	CFrameMaker m_FrameMaker;
	Tex2D_t m_TexCadenceKeep;                  // the drawn picture's back buffer, while the made one goes first
	bool m_bCadenceWasActive = false;          // CadenceActive() at the last picture
	bool m_bCadenceMeasured = false;           // the scene cut detector measured the last picture
	uint64_t m_cadenceId = 0;                  // the last picture measured
	long long m_cadenceMadeRt = 0;             // the last made picture's time, for its line in the trace
	CGpuDone m_CadenceDone;                    // with the drawn picture, then with the made one
	bool m_bCadenceMadeQueued = false;         // the last picture had one made, shown or not: its GPU time is not a drawn picture's
	void CadenceReadTiming();
	// The picture at t between the last two into the made picture index: on the motion stage's
	// vectors when it measured this picture for EchoFG, else on the pair's (CFrameMaker::Make).
	// bEchoFG: OccFGv3's or EchoFG's even where VFG makes the pictures, a hiccup VFG has no time for.
	// Configure's parts for what is this fork's, each in its file.
	void TakePlainSettings(const Settings_t& config);
	bool ConfigureDlss(const Settings_t& config);
	bool ConfigureFrames(const Settings_t& config);
	bool ConfigureClean(const Settings_t& config);
	bool ConfigureHdrCurve(const Settings_t& config);
	void ReadSharpenTestStrength();
	// And of UpdateTexures and Process.
	bool UpdateDlssNRTextures();
	void ProcessBeforeResize(Tex2D_t*& pInputTexture, CRect& rSrc, const CRect& dstRect, const int rotation, bool& bEnlarged);
	HRESULT SharpenPass(Tex2D_t& input, ID3D11Texture2D* pRT, const CRect& rRead, const CRect& rect);
	// And of Render, in its order.
	ID3D11Texture2D* FgDrawTarget(ID3D11Texture2D* pBackBuffer, bool bNewPicture);
	void CadenceAfterDraw(ID3D11Texture2D* pDrawn, bool bNewPicture);
	bool TraceBegin(CPacingTrace::Picture& traced, int field, REFERENCE_TIME frameStartTime, uint64_t tickDrawn);
	void PlanPicture(CPresentSchedule::Plan& plan, int& nFrames, long long& tickPictureDue, int field, REFERENCE_TIME frameDueTime, uint64_t tickStart);
	bool FgPresentPicture(int nFrames, CComPtr<ID3D11Texture2D>& pBackBuffer, ID3D11Texture2D* pDrawn, long long tickDue, bool bTrace,
		const CPacingTrace::Picture& traced);
	HRESULT PresentFor(const CPresentSchedule::Plan& plan, UINT interval, bool bDone, uint64_t& tickReturn);
	void TracePresented(CPacingTrace::Picture& traced, uint64_t tickReturn, bool bClock);
	bool CadenceMake(float t, int index, bool bTime, bool bEchoFG = false, bool bPairOnly = false);
	bool m_bMadeGeneratorSet = false;          // the frame maker was told the generator asked for

	// Frame generation: every refresh, or every k-th, shows the film at its own moment
	// (CPresentSchedule::ChooseFrames, DX11VideoProcessorCadence.cpp). FgAsked: what the settings
	// ask for, 0 off, 1 every refresh, k where the screen's rate is k times the target.
	// FgEvery: the same, and 0 where there is nothing to make (FgNothingBetween). A target of so
	// many times the film is 1, the schedule finding which refreshes (FrameGenTimes).
	int FgAsked() const;
	int FgEvery() const;
	// The pictures made for one of the film's, a frame being frameMs: what the GPU has to do besides.
	double FgMadeAPicture(double frameMs) const;
	// No refresh between two pictures of the film at that rate: a player that puts the screen at
	// the film's own rate, 24 fps on 24Hz.
	bool FgNothingBetween(int every) const;
	// The rate the screen is wanted in, told as the settings and the film change (ScreenRate.h);
	// the screen itself is put there as the film starts (FilmStarts), or as a setting is changed
	// while one plays.
	void FgWantScreen();
	int  m_iFrameGen = FRAMEGEN_Off;           // user settings
	int  m_iFrameGenTarget = FRAMEGEN_TARGET_Screen;
	int  m_iFrameGenVfgQuality = FRAMEGEN_VFG_Medium;
	CFrameMaker::Generator FgGenerator() const;   // the generator the setting asks the frame maker for
	// EchoFG stands on EchoStorm's vectors, which the frame maker measures on its pair, Edge
	// Aegis checking them or not: nothing for it from the motion stage.
	bool MadeOnEchoStorm() const { return m_iMotionMade == MOTION_MADE_EchoStorm || m_iMotionMade == MOTION_MADE_EchoStormAegis; }
	static constexpr int kMaxFrames = CFrameMaker::kMaxMade + 1;
	CPresentSchedule::Plan m_fgFrames[kMaxFrames];
	// The frames of this picture's interval, each made or taken: all but the last presented on
	// their refreshes, the last composed and held for the next picture's Render to present once
	// that picture is on the GPU (m_bFgHeld). pDrawn: this picture as drawn, everything over it.
	// False when the swap chain's buffer could not be had again.
	// What an interval's made pictures need of the GPU before the first of them, asked for as soon
	// as the picture is drawn: the pair's work for EchoFG, or RIFE's pictures themselves.
	void FgAhead(int n);
	int m_fgRifeOf[CFrameMaker::kMaxMade + 1] = {};   // which of RIFE's pictures each frame is, -1 none
	double m_fgDrawMs = 0;                     // from a sample to the GPU done with its picture, lately
	bool FgPresentFrames(int n, CComPtr<ID3D11Texture2D>& pBackBuffer, ID3D11Texture2D* pDrawn, long long tickDue, bool bTrace,
		const CPacingTrace::Picture& traced);
	// The frame held from the picture before, which Render put in the back buffer before drawing
	// this one, presented on its refresh.
	bool FgPresentHeld(CComPtr<ID3D11Texture2D>& pBackBuffer, bool bTrace);
	bool FgHeldByRife(ID3D11Texture2D* pBackBuffer);
	// One frame into pTarget: the drawn picture (t 1), the one before as it was drawn (t 0), or a
	// made one, with what goes over it drawn again at rt.
	void FgCompose(ID3D11Texture2D* pTarget, const CPresentSchedule::Plan& f, int madeIndex, ID3D11Texture2D* pDrawn, REFERENCE_TIME rt);
	// The back buffer presented for f, on its refresh, and the next one taken.
	bool FgPresent(const CPresentSchedule::Plan& f, CComPtr<ID3D11Texture2D>& pBackBuffer, bool bTrace, CPacingTrace::Picture row);
	// How many pictures may wait for a refresh: one, and the frames the frame generation keeps
	// ahead (CPresentSchedule::FrameQueue).
	UINT PresentInterval(const CPresentSchedule::Plan& plan) const;
	void StallForTest();
	void HoldFlipForTest(const CPresentSchedule::Plan& plan);
	void SetFrameLatency(UINT frames);
	UINT m_frameLatency = 1;
	UINT m_flipBuffers = 0;                    // the flip model's, of this swap chain
	Tex2D_t m_TexFgDraw;                       // the picture drawn beside the back buffer, which holds the held frame
	Tex2D_t m_TexFgHeld;                       // the last frame of the last interval, composed
	bool m_bFgHeld = false;
	CPresentSchedule::Plan m_fgHeld;
	CPacingTrace::Picture m_fgHeldRow;
	// Whether the generator can do what is asked of it, and one step cheaper where it cannot
	// (CFrameMaker::StepDown): what it takes to make an interval's pictures, against the interval;
	// and, of the last pictures planned, how many had no time.
	void FgJudge();
	CShortFrames m_fgShorts;                   // the made pictures with no time, of the last ones planned
	// The way back into step, and the pictures whose interval came short of a made one: since the film
	// began, and in a row. DLSS 5 NR's working size at Auto goes by them too (WatchNRWorkingSize).
	CCatchUp m_fgCatchUp;
	unsigned m_fgMissedBefore = 0;
	unsigned m_fgShortPictures = 0, m_fgShortRun = 0;
	void FgKeepUp();
	// EchoFG, the last of them, with no time either: the frame generation stops, and the film goes on at its
	// own cadence, its hiccups hidden, where it went on asking for frames that came late for as long as
	// it lasted. Until the setting, the film or the size on the screen changes, or a seek, three times at most.
	void FgStop(const std::wstring& why);
	bool FgStopped() const { return m_bFgStopped && m_fgStoppedSize == m_videoRect.Size(); }
	bool m_bFgStopped = false;
	CSize m_fgStoppedSize;
	int m_fgAskedAgain = 0;
	static constexpr int kFgAskAgain = 3;
	bool m_bFgRetimed = false;                 // EchoFG's time asked for again already, before it is given up
	void FgAskAgain();
	int m_fgLeft = 0;                          // what was left for want of time, as FgAskAgain last saw it
	int m_fgLeftPictures = 0;                  // pictures since
	double m_fgSpanMs = 0, m_fgLeftMs = 0;     // what a picture takes the GPU to draw, lately and then
	double m_fgFasterMs = 0;                   // how long it has been that much faster
	void FgCountAgain() { m_fgWarm = 0; m_fgShorts.Clear(); }
	unsigned m_fgLateJudged = 0;               // the schedule's count of them as FgJudge last read it
	static constexpr unsigned kFgWarm = 60;    // made pictures planned before any is counted
	// VFG left where it failed on so many pictures in a row: the frame generation's, 4 s of them at
	// 60 fps, and the hiccups', which come one at a time (VfgFails).
	static constexpr unsigned kFgVfgFails = 240, kSlipVfgFails = 4;
	unsigned m_vfgMissNoted = 0;               // pictures it failed on noted in the trace, the first few
	unsigned m_fgWarm = 0;
	// Nothing judged for this long after the screen's mode changed, or its refresh was seen to.
	static constexpr ULONGLONG kFgSettleMs = 5000;
	double m_fgJudgedPeriodMs = 0;             // the refresh period the counts are of
	ULONGLONG m_fgJudgeFromMs = 0;             // GetTickCount64 from which they are kept again
	bool m_bFgJudgeHeld = false;               // nothing judged now, the trace told so
	long long m_fgGpuFree = 0;                 // when the GPU is reckoned to be done with the last one made
	long long m_fgRifeFree = 0;                // when RIFE is reckoned to be done with what it was asked for, 0 when it is
	int m_fgRifeTraced = 0;                    // RIFE's state as the trace last said it
	bool m_bFgVfgTraced = false;               // and that VFG cannot run
	uint64_t m_fgRifeJudgedFrames = 0, m_fgRifeJudgedTaken = 0;   // RIFE's counts as FgJudge last read them
	unsigned m_fgRifeJudgedShort = 0;          // and the frames not made or left out, then
	CShortFrames m_fgRifeShorts, m_fgRifeMissed;   // the frames short while RIFE runs, and those it did not make in time
	int m_fgHeldRife = -1;                     // RIFE's picture asked for the frame held back, not done in time
	unsigned m_fgShortNoted = 0;               // pictures with no time noted in the trace, the first few
	std::atomic<bool> m_bCountsStart = false;  // the schedule's counts start over with the next picture (PicturesStart)
	std::atomic<int> m_cadenceAhead = 0;       // how much earlier samples are asked for so that one can be made, 100 ns
	unsigned m_cadenceMadeFailed = 0;          // forced slips a made picture could not be had for
	// The hiccups' interpolated frame where the frame generation makes none, VFG's model one step
	// cheaper where it has no room (CFrameMaker::StepDown): decided on what it takes against a
	// refresh before a hiccup needs it, and on two hiccups of the last four it had no time for.
	// OccFGv3 then gives way to EchoFG the same way, or before the first where it plainly cannot be
	// there in time (CadenceJudgeOwn).
	void CadenceJudgeVfg();
	void CadenceJudgeOwn();
	void CadenceShort(bool bVfg);
	void CadenceVfgDown(const std::wstring& why);
	bool VfgFails(unsigned inARow);
	bool OwnDown(const std::wstring& why);
	// The last four hiccups a generator was wanted for, a bit each: set, it had no time. In a row was
	// not enough to ask: one that missed every other one was never left.
	struct Shorts {
		unsigned bits = 0;
		void Made() { bits = bits << 1 & 0xF; }
		bool Short() { bits = (bits << 1 | 1) & 0xF; return std::popcount(bits) >= 2; }   // too many
	};
	Shorts m_cadenceShort;                     // VFG's
	Shorts m_cadenceOwnShort;                  // OccFGv3's
	int m_cadenceNoRoom = 0;                   // pictures in a row OccFGv3 would have had no time after
	// Hiccups in a row EchoFG had no time for, and the interpolated frame given up after so many: on a GPU
	// that does not keep up with the film, one in every six pictures asked for a frame and timed another for nothing.
	int m_cadenceRefusedRun = 0;
	static constexpr int kCadenceRefused = 8;
	bool CadenceMakes() const { return m_cadenceRefusedRun < kCadenceRefused; }
	// What a hiccup's made picture takes beyond its own GPU time, from the moment it is asked for to
	// the GPU being done with it: its commands written, the GPU coming to them, the drawn picture kept
	// and the overlays drawn again. The longest of the last four, VFG's apart from the others', and a
	// millisecond to spare; reckoned from the picture's time until one has been made. A hiccup refused
	// for want of that time says nothing of it: what is reckoned then comes down by itself, or one
	// frame out of the ordinary would have every hiccup after it refused.
	double CadenceMarginMs(bool bVfg) const;
	void CadenceTook(bool bVfg, double overMs);
	void CadenceRefused(bool bVfg);
	struct Over {
		float ms[4] = {};
		int count = 0, next = 0;
	};
	Over m_cadenceOver[2];                     // OccFGv3's and EchoFG's, VFG's
	int m_cadenceIdle = 0;                     // pictures drawn since one was last wanted for them
	bool m_bCadenceRetimeEcho = false;         // a hiccup refused on OccFGv3's or EchoFG's time: timed again
	void CadenceTimeUnseen(long long tickCall);
	bool m_bCadenceUnseenWanted = false;       // one to time on the picture at hand, before its Present or after it
	bool m_bCadenceUnseen = false;             // one timed after the last Present: the next picture's time is not only its own
	bool m_bCadenceWaited = false;             // SlipWaiting at the last picture
	int m_cadenceSinceTimed = 0;               // pictures
	// MPCVR_CADENCE_DUMP: the first made pictures kept with the two they were made between
	Tex2D_t m_TexCadenceDump[3];
	bool m_bCadenceDumpPending = false;
	unsigned m_cadenceDumped = 0;
	void CadenceWriteDump();
	bool CadenceActive() const;
	UINT CadenceEncoding() const;
	void CadenceTakePicture(ID3D11Texture2D* pBackBuffer);
	int CadenceReadCut(CPacingTrace::Picture* pTraced);
	bool CadencePresentMade(const CPresentSchedule::Plan& plan, CComPtr<ID3D11Texture2D>& pBackBuffer, bool bMeasure, bool bTrace, const CPacingTrace::Picture& traced);
	void CadenceUpdateAhead();
	void CadenceReset();
	// bWait: for RIFE's session, if one is being made. bAskVfgAgain: a VFG that could not run is tried
	// again when it is next wanted.
	void CadenceRelease(bool bWait = true, bool bAskVfgAgain = true);
	// rtSubtitles: the subtitles of that time, a made picture's; INVALID_TIME, the picture's own.
	void DrawOverlays(ID3D11Texture2D* pBackBuffer, HRESULT& hr, REFERENCE_TIME rtSubtitles = INVALID_TIME);

	// Every picture's way to the screen, written to a file when one is asked for.
	CPacingTrace m_PacingTrace;
	CCutReadback m_SRCutReadback;       // what DLSS SR's cut detection said of each picture, for it
	CCutReadback m_HdrTraceReadback;    // and the HDR peak measurement
	bool m_bSkipNextSample = false;     // the schedule asked for the next sample to be left out undrawn
	std::wstring m_strTraceNote;
	std::wstring m_strTraceDlss;
	unsigned m_tracePasses = 0;         // CPacingTrace flags of the DLSS passes that ran on this picture
	CDlssNR::Timing m_traceNRTiming;    // and where DLSS 5 NR's time went on it
	void ReadShownForTrace(CPacingTrace::Shown& shown);
	void NoteSwapChainForTrace();
	void NoteDlssForTrace();

	// What the film's picture is divided by for Optical Flow: 0 for Auto, two thirds 1.5.
	float MotionDivider() const
	{
		return m_iDlssNRFlowDivider == DLSSNR_FLOW_TWO_THIRDS ? 1.5f : (float)m_iDlssNRFlowDivider;
	}
	D3D_FEATURE_LEVEL m_FeatureLevel = D3D_FEATURE_LEVEL_10_0;

	bool m_bHdrPassthroughSupport             = false;
	std::atomic_bool m_bHdrDisplaySwitching   = false; // switching HDR display in progress
	bool m_bHdrDisplayModeEnabled             = false;
	bool m_bHdrAllowSwitchDisplay             = true;
	bool m_bACMEnabled                        = false;

	UINT m_srcVideoTransferFunction = 0; // need a description or rename

	std::map<std::wstring, bool> m_hdrModeSavedState;
	std::map<std::wstring, bool, std::less<>> m_hdrModeStartState;

	struct HDRMetadata {
		DXGI_HDR_METADATA_HDR10 hdr10 = {};
		bool bValid = false;
	};
	HDRMetadata m_hdr10 = {};
	HDRMetadata m_lastHdr10 = {};

	UINT m_DoviMaxMasteringLuminance = 0;
	UINT m_DoviMinMasteringLuminance = 0;
	UINT m_DoviMaxContentLightLevel = 0;
	UINT m_DoviMaxFrameAverageLightLevel = 0;

	struct DoviExtensionMetadata_t {
		struct L1_t {
			uint16_t min_pq = 0;
			uint16_t max_pq = 0;
			uint16_t avg_pq = 0;
			bool present = false;

			bool operator==(const L1_t& other) const {
				return min_pq == other.min_pq && max_pq == other.max_pq && avg_pq == other.avg_pq;
			}
			bool operator!=(const L1_t& other) const {
				return !(*this == other);
			}
		};
		L1_t L1;
		L1_t L1Cached;

		struct L2_t {
			float trim_slope = 0.f;
			float trim_offset = 0.f;
			float trim_power = 0.f;
			float trim_saturation_gain = 0.f;
			float trim_chroma_weight = 0.f;
			bool present = false;
		};
		L2_t L2;
	} m_DoviExtensionMetadata;

	HMONITOR m_lastFullscreenHMonitor = nullptr;

	D3DCOLOR m_dwStatsTextColor = D3DCOLOR_XRGB(255, 255, 255);
	COsdPlusOverlay m_OsdPlus;
	LUID m_OsdAdapterLuid = {};

	// SubPic
	CComPtr<CDX11SubPicAllocator> m_pSubPicAllocator;
	bool m_bCallbackDeviceIsSet = false;
	void SetCallbackDevice();
	void UpdateSubPic();

	std::atomic_bool m_bDisplayModeChangeAfterHDRToggle = false;
	CCritSec m_HDRToggleLock;

	bool m_bHDRModeChangeOutside = false;

	void FillDisplayParams();

public:
	CDX11VideoProcessor(CMpcVideoRenderer* pFilter, const Settings_t& config, HRESULT& hr);
	~CDX11VideoProcessor() override;

	int Type() override { return VP_DX11; }

	HRESULT Init(const HWND hwnd, const bool displayHdrChanged, bool* pChangeDevice = nullptr) override;
	bool Initialized() const;

private:
	void ReleaseVP();
	void ReleaseDevice();
	void ReleaseSwapChain();

	UINT GetPostScaleSteps();

	HRESULT CreatePShaderFromResource(ID3D11PixelShader** ppPixelShader, UINT resid);
	// Loads or drops the sharpening pass to match the setting, and fills its
	// constants. Returns whether the number of post-scale steps changed.
	bool UpdateSharpenShader();
	void SetShaderConvertColorParams();
	float GetSdrToneMappingPeak() const;
	bool HdrMeasureSupported() const;
	HRESULT InitHdrMeasure();
	void ReleaseHdrMeasure();
	HRESULT MeasureHdrPeak(const Tex2D_t& tex, const CRect& rect);
	void ReadHdrMeasureStats();
	void SetShaderLuminanceParams();

	int HdrLocalToneMappingType() const;
	HRESULT CreateHDR10ToneMappingShader();
	void SetHDR10ShaderParams(float, float, float, float, float, int);
	void SetDolbyVisionDynamicParams();

	HRESULT SetShaderDoviCurvesPoly();
	HRESULT SetShaderDoviCurves();

	void UpdateTexParams(int cdepth);
	void UpdateRenderRect();
	void UpdateScalingStrings();

	void CalcStatsParams() override;

	HRESULT MemCopyToTexSrcVideo(const BYTE* srcData, const int srcPitch);

	bool Preferred10BitOutput() const {
		return m_DisplayBitsPerChannel >= 10 && (m_InternalTexFmt == DXGI_FORMAT_R10G10B10A2_UNORM || m_InternalTexFmt == DXGI_FORMAT_R16G16B16A16_FLOAT);
	}

	bool HandleHDRToggle();
	bool ToggleHDR(const DisplayConfig_t& displayConfig, const bool bEnableAdvancedColor);

public:
	HRESULT SetDevice(ID3D11Device *pDevice, ID3D11DeviceContext *pContext);
	HRESULT InitSwapChain(bool bWindowChanged);

	BOOL VerifyMediaType(const CMediaType* pmt) override;
	BOOL InitMediaType(const CMediaType* pmt) override;

	// Whether the shaders rebuild this source's chroma before the processor takes it.
	bool ChromaToShaders(const FmtConvParams_t& params, const bool interlaced);
	// An interlaced picture has come in this media type. Many decoders mark a stream as
	// one that may be interlaced (AMINTERLACE_IsInterlaced) and then flag every picture
	// progressive -- LAV on an XviD film -- and the chroma replacement waits for the first
	// picture really interlaced before it gives way (CopySample).
	bool m_bInterlacedSeen = false;
	HRESULT UpdateConvertTo444Shader();
	const wchar_t* ChromaScalingName() const;
	void ConvertTo444Pass(ID3D11UnorderedAccessView* pUav);

	HRESULT InitializeD3D11VP(const FmtConvParams_t& params, const UINT width, const UINT height, const CMediaType* pmt);
	HRESULT InitializeTexVP(const FmtConvParams_t& params, const UINT width, const UINT height);
	void UpdatFrameProperties(); // use this after receiving modified frame from hardware decoder

	BOOL GetAlignmentSize(const CMediaType& mt, SIZE& Size) override;

	HRESULT ProcessSample(IMediaSample* pSample) override;
	HRESULT CopySample(IMediaSample* pSample);
	// Render: 1 - render first fied or progressive frame, 2 - render second fied, 0 or other - forced repeat of render.
	HRESULT Render(int field, const REFERENCE_TIME frameStartTime) override;
	HRESULT FillBlack() override;

	void SetVideoRect(const CRect& videoRect)      override;
	HRESULT SetWindowRect(const CRect& windowRect) override;
	HRESULT Reset(bool bDisplayModeChange) override;
	bool IsInit() const override { return m_bHdrDisplaySwitching; }

	HRESULT GetCurentImage(long *pDIBImage) override;
	HRESULT GetDisplayedImage(BYTE **ppDib, unsigned* pSize) override;
	HRESULT GetVPInfo(std::wstring& str) override;
	unsigned GetVideoProcessorUse() override
	{
		// Said first and said anyway: with Dolby Vision the processor is not merely
		// idle, it is not in the chain, and the page greys different things for the
		// two cases.
		const unsigned dovi = m_Dovi.bValid ? VPUSE_DoViByShaders : 0;
		if (!m_D3D11VP.IsReady()) {
			return dovi;
		}
		const bool bResizes = (VPResizesFirst() && !m_bVPScalingUseShaders) || m_bVPScaled;
		// With the chroma rebuilt before it, the processor is handed 4:4:4 and the
		// chroma list is the shaders', so it is not the one converting chroma.
		return dovi | (m_bChromaReplacedVP ? 0 : VPUSE_Converting) | (bResizes ? VPUSE_Resizing : 0);
	}

	// Settings
	void Configure(const Settings_t& config) override;
	void FilmStarts() override;
	void PicturesStart() override { m_bCountsStart = true; }

	void SetRotation(int value) override;
	void SetStereo3dTransform(int value) override;

	void Flush() override;

	void ClearPreScaleShaders() override;
	void ClearPostScaleShaders() override;

	HRESULT AddPreScaleShader(const std::wstring& name, const std::string& srcCode) override;
	HRESULT AddPostScaleShader(const std::wstring& name, const std::string& srcCode) override;

	ISubPicAllocator* GetSubPicAllocator() override;

	void SwitchFullScreen(bool set) override;

private:
	void UpdateTexures();
	void UpdatePostScaleTexures();
	void UpdateUpscalingShaders();
	void UpdateDownscalingShaders();
	HRESULT UpdateConvertColorShader();
	void UpdateBitmapShader();

	bool UseShaderVPRotation() const;
	bool PictureOnItsSide() const { return m_iRotation == 90 || m_iRotation == 270; }
	// The source's size as the picture leaves the processor's first turn, which has it upright already.
	CSize VPOutputSourceSize() const
	{
		return PictureOnItsSide() ? CSize(m_srcRectHeight, m_srcRectWidth) : CSize(m_srcRectWidth, m_srcRectHeight);
	}
	HRESULT D3D11VPPass(ID3D11Texture2D* pRenderTarget, const CRect& srcRect, const CRect& dstRect, const bool second);
	HRESULT ConvertColorPass(ID3D11Texture2D* pRenderTarget);
	HRESULT ResizeShaderPass(const Tex2D_t& Tex, ID3D11Texture2D* pRenderTarget, const CRect& srcRect, const CRect& dstRect, const int rotation);
	HRESULT FinalPass(const Tex2D_t& Tex, ID3D11Texture2D* pRenderTarget, const CRect& srcRect, const CRect& dstRect);

	void DrawSubtitles(ID3D11Texture2D* pRenderTarget);
	// bAllowDlss is false for the screenshot path, which must not disturb the
	// network's temporal history.
	HRESULT Process(ID3D11Texture2D* pRenderTarget, const CRect& srcRect, const CRect& dstRect, const bool second, const bool bAllowDlss = true);
	HRESULT DlssNRPass(Tex2D_t* pInputTexture, const CRect& rSrc, Tex2D_t** ppResult);
	bool DlssNRSupportedHere() const;
	void UpdateDlssNR();
	void ReleaseDlssNRTextures(const bool bFeature);
	void RecoverDlssNR();
	std::wstring GetDlssStatus() override;
	// Scales rSrc of the input to dstRect, before rotation, through DLSS Super
	// Resolution. S_FALSE where it does not apply -- the picture does not grow on
	// both axes, or no feature can be made for these sizes -- and the resize shaders
	// then do the whole job.
	HRESULT DlssSRPass(Tex2D_t* pInputTexture, const CRect& rSrc, const CRect& dstRect, const int rotation, Tex2D_t** ppResult);
	// The DLAA Picture cleaner on rect of pInputTexture: the picture at the size it is shown
	// at, in a post-scale texture, or the film at its own size before the resizing.
	// S_FALSE where no feature can be made for its size: the picture goes on as it is.
	HRESULT DlaaCleanerPass(Tex2D_t* pInputTexture, const CRect& rect, Tex2D_t** ppResult);
	HRESULT DlssSRRun(UINT featW, UINT featH, bool bDlaa, Tex2D_t** ppResult);
	// The cleaner as a step after the resizing, or before it, wherever it is asked for and can
	// run: counted from the settings, not from whether a picture got through.
	bool DlaaAfterStepCounted() const;
	bool DlaaBeforeCounted() const;
	// The HDR curve: whether the picture leaves in HDR, whether the curve is a step of the
	// post-scale chain, the constants worked out again from the settings, and the HDR10
	// metadata as it is to be sent, its peaks no higher than the curve's cap.
	bool HdrOutput() const;
	bool HdrCurveStepCounted() const;
	void UpdateHdrCurve();
	HRESULT HdrCurvePass(Tex2D_t* pInputTexture, ID3D11Texture2D* pRenderTarget, const CRect& rRead, const CRect& rect);
	DXGI_HDR_METADATA_HDR10 HdrMetadataToSend(const DXGI_HDR_METADATA_HDR10& hdr10);
	HRESULT MeasureHdrTune(const Tex2D_t& tex, const CRect& rect);
public:
	const wchar_t* HdrTuneRefusal() override;
	void HdrTuneStepChanged() override;
private:
	bool DlssSRSupportedHere() const;
	void UpdateDlssSR();
	std::wstring GetDlssSRStatus() override;

	// Loads the prescaler the Upscaling method names, or drops it.
	void UpdateMpvLuma();
	// Scales rSrc of the input towards dstRect, before rotation, through the luma
	// prescaler: the result is enlarged as far as the network takes it, for
	// ResizeShaderPass to finish. S_FALSE where it does not apply.
	HRESULT MpvLumaPass(Tex2D_t* pInputTexture, const CRect& rSrc, const CRect& dstRect, const int rotation,
		ID3D11Texture2D* pTarget, Tex2D_t** ppResult);
	// RAVU-zoom for Chroma upsampling where it can run, which the conversion shader follows.
	void UpdateMpvChroma();
	HRESULT MpvChromaPass();

	HRESULT AlphaBlt(ID3D11ShaderResourceView* pShaderResource, ID3D11Texture2D* pRenderTarget,
					 ID3D11Buffer* pVertexBuffer, D3D11_VIEWPORT* pViewPort,
					 ID3D11SamplerState* pSampler);
	HRESULT TextureCopyRect(const Tex2D_t& Tex, ID3D11Texture2D* pRenderTarget,
							const CRect& srcRect, const CRect& destRect,
							ID3D11PixelShader* pPixelShader, ID3D11Buffer* pConstantBuffer,
							const int iRotation, const bool bFlip);

	HRESULT TextureResizeShader(const Tex2D_t& Tex, ID3D11Texture2D* pRenderTarget,
								const CRect& srcRect, const CRect& destRect,
								ID3D11PixelShader* pPixelShader,
								const int iRotation, const bool bFlip);

	void UpdateStatsPresent();
	void UpdateStatsStatic() override;
	//void UpdateStatsPostProc();
	HRESULT DrawStats(ID3D11Texture2D* pRenderTarget);
	std::wstring GetStatsText() override;
	void FindLogo() override;
	void ForgetLogos() override;
	std::wstring GetLogoStatus() override;
	std::wstring GetLogoList() override;
	int GetLogoChoice() override;
	void ChooseLogo(int i) override;
	int GetRenderAhead() override;

public:
	// IMFVideoProcessor
	STDMETHODIMP SetProcAmpValues(DWORD dwFlags, DXVA2_ProcAmpValues *pValues) override;

	// IMFVideoMixerBitmap
	STDMETHODIMP SetAlphaBitmap(const MFVideoAlphaBitmap *pBmpParms) override;
	STDMETHODIMP UpdateAlphaBitmapParameters(const MFVideoAlphaBitmapParams *pBmpParms) override;
};
