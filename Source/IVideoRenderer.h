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

#include <dxva2api.h>

enum :int {
	TEXFMT_AUTOINT = 0,
	TEXFMT_8INT = 8,
	TEXFMT_10INT = 10,
	TEXFMT_16FLOAT = 16,
};

enum :int {
	DEINT_Disable = 0,
	DEINT_Enable = 1,
	DEINT_HackFutureFrames = 2,
};

enum :int {
	SUPERRES_Disable = 0,
	SUPERRES_SD,
	SUPERRES_720p,
	SUPERRES_1080p,
	SUPERRES_1440p,
	SUPERRES_COUNT
};

enum :int {
	CHROMA_Nearest = 0,
	CHROMA_Bilinear,
	CHROMA_CatmullRom,
	CHROMA_RAVU,       // RAVU-zoom (mpv) on Cb and Cr: Direct3D 11 shaders, 4:2:0; Catmull-Rom elsewhere
	// Added after RAVU, so the numbers already saved keep their meaning. The order
	// the property page shows them in is the measured one, not this one.
	CHROMA_Jinc,       // ewa jinc, radius 3.2383, jinc-windowed: what madVR calls Jinc
	CHROMA_FSRCNNX8AR, // FSRCNNX 8 on Cb and Cr with anti-ringing; Catmull-Rom elsewhere
	// Three of libplacebo's polar kernels beside the Jinc, as its filters.c defines them and as
	// they measured through the filter: Direct3D 11 and 4:2:0 in planes, Catmull-Rom elsewhere.
	CHROMA_EwaLanczosSharp,     // ewa_lanczossharp: the Jinc blurred by 0.981 (the default)
	CHROMA_EwaLanczos4Sharpest, // ewa_lanczos4sharpest: four lobes, blurred by 0.885, anti-ringing 0.8
	CHROMA_EwaGinseng,          // ewa_ginseng: jinc windowed by a sinc
	CHROMA_COUNT
};

enum :int {
	UPSCALE_Nearest = 0,
	UPSCALE_Mitchell,
	UPSCALE_CatmullRom,
	UPSCALE_Lanczos2,
	UPSCALE_Lanczos3,
	UPSCALE_Jinc2,
	// mpv prescalers on luma, colour from Catmull-Rom: Direct3D 11 at feature level
	// 11.0; Catmull-Rom elsewhere and for what they leave to scale.
	UPSCALE_FSRCNNX8,
	UPSCALE_FSRCNNX16,
	UPSCALE_RAVUZoom,
	UPSCALE_FSRCNNX8AR,   // the same networks, held to the range the source covers
	UPSCALE_FSRCNNX16AR,
	UPSCALE_ArtCNN,       // ArtCNN C4F16 DS: compute passes, denoises as it enlarges
	UPSCALE_Anime4KAR,    // Anime4K CNN x2 M on the luma given as grey, held to the source's range
	UPSCALE_COUNT
};

enum :int {
	DOWNSCALE_Box = 0,
	DOWNSCALE_Bilinear,
	DOWNSCALE_Hamming,
	DOWNSCALE_Bicubic,
	DOWNSCALE_BicubicSharp,
	DOWNSCALE_Lanczos,
	// Appended, and it stays last: the Downscaling list saves the position it sits
	// on rather than a value of its own, so inserting above would move everybody's
	// saved setting one along.
	DOWNSCALE_Spline36,
	DOWNSCALE_COUNT
};

enum :int {
	SWAPEFFECT_Discard = 0,
	SWAPEFFECT_Flip,
	SWAPEFFECT_COUNT
};

enum :int {
	HDRTD_Disabled = 0,
	HDRTD_On_Fullscreen,
	HDRTD_On,
	HDRTD_OnOff_Fullscreen,
	HDRTD_OnOff
};

#define SDR_NITS_DEF 125
#define SDR_NITS_MIN  25
#define SDR_NITS_MAX 400
#define SDR_NITS_STEP  5

// HDR to SDR conversion method
enum :int {
	SDRTM_Fixed = 0, // fixed curve
	SDRTM_Metadata,  // curve built from the HDR metadata and the SDR display nits
	SDRTM_Measured,  // the same curve, from the peak measured in each frame
	SDRTM_COUNT
};

// Tuning of SDRTM_Measured. Registry only: SdrPeakWindowMs and SdrPeakFloorNits. SdrPeakSceneCuts,
// registry only upstream, is on the HDR tab here; none of the three is carried by a preset.
#define SDR_PEAK_WINDOW_DEF 3000 // ms
#define SDR_PEAK_WINDOW_MIN    0
#define SDR_PEAK_WINDOW_MAX 10000
#define SDR_PEAK_FLOOR_DEF   640 // nits
#define SDR_PEAK_FLOOR_MIN     0
#define SDR_PEAK_FLOOR_MAX 10000

constexpr inline auto HDR_NITS_DEF = 1000;
constexpr inline auto HDR_NITS_MIN = 100;
constexpr inline auto HDR_NITS_MAX = 10000;

enum :int {
	DLSSNR_STYLE_Default = 0,
	DLSSNR_STYLE_Natural,
	DLSSNR_STYLE_Cinematic,
	DLSSNR_STYLE_COUNT
};

constexpr inline auto DLSSNR_PRESET_COUNT = 4;
// Strength sliders: stored and edited as ints, divided by DLSSNR_STR_SCALE
// before being handed to NGX.
constexpr inline auto DLSSNR_STR_SCALE = 100;
constexpr inline auto DLSSNR_STR_MIN   = 0;
constexpr inline auto DLSSNR_STR_MAX   = 200;
constexpr inline auto DLSSNR_STR_DEF   = 100;
constexpr inline auto DLSSNR_SKIN_MIN  = -100;
// Temporal stabilizer, 0..100: how strongly the network's effect is steadied over
// time after it runs. 0 runs nothing; 100 is the measured setting.
constexpr inline auto DLSSNR_STAB_MIN  = 0;
constexpr inline auto DLSSNR_STAB_MAX  = 100;
constexpr inline auto DLSSNR_STAB_DEF  = 100;
// What the film's picture is divided by for NVIDIA Optical Flow, the motion measured once a
// picture for everything that takes it (DLSS 5 NR, DLSS SR, the DLAA Picture cleaner, EchoFG):
// 4, 3, 2, or 1 for the picture itself. Auto: what each of those that run was measured with,
// the finest of them -- about 540 lines of its own picture, DLSS 5 NR's working one. It
// used to be DLSS 5 NR's own, on its working picture; the saved value means the film's now.
constexpr inline auto DLSSNR_FLOW_AUTO = 0;
constexpr inline auto DLSSNR_FLOW_MAX  = 4;
constexpr inline auto DLSSNR_FLOW_DEF  = DLSSNR_FLOW_AUTO;
// Two thirds of the working size, between 1/2 and the size itself: not a whole divider,
// so a value of its own after them, which leaves every saved one where it was.
constexpr inline auto DLSSNR_FLOW_TWO_THIRDS = 5;
constexpr inline auto DLSSNR_FLOW_LAST       = DLSSNR_FLOW_TWO_THIRDS;
// The size DLSS 5 NR works at, per cent of the picture's each way. The network costs
// in proportion to the pixels it is given; below 100 it runs on the picture reduced,
// and the change it made is carried back onto the picture at its own size
// (CDlssCompose). The step is the slider's. Auto: the largest of those a frame of the film
// leaves the time for, on this card and with this chain, found as the film starts
// (CNRWorkingSize). A build without it reads 0 as 100.
constexpr inline auto DLSSNR_SCALE_AUTO = 0;
constexpr inline auto DLSSNR_SCALE_MIN  = 50;
constexpr inline auto DLSSNR_SCALE_MAX  = 100;
constexpr inline auto DLSSNR_SCALE_STEP = 5;
constexpr inline auto DLSSNR_SCALE_DEF  = DLSSNR_SCALE_AUTO;

// DLSS Super Resolution render preset, stored as the NGX number: 0 lets DLSS
// choose for the scale, 10 J and 11 K are the first transformer models, 12 L and
// 13 M the second (DLSS 4.5).
constexpr inline auto DLSSSR_PRESET_DEF = 0;
constexpr inline auto DLSSSR_PRESET_J   = 10;
constexpr inline auto DLSSSR_PRESET_M   = 13;

// Where the DLAA Picture cleaner runs (Settings_t::iDlaaPlace): on the picture at the size it is
// shown at, once it has been resized, or on the film at its own size, before anything resizes
// it. After cleans better on light grain and as well on heavy, for the cost of DLSS at the
// screen's size (tools/dlssnr_probe --tdlaa, part B).
enum :int {
	DLAA_PLACE_After = 0,
	DLAA_PLACE_Before,
	DLAA_PLACE_COUNT
};

struct VPEnableFormats_t {
	bool bNV12;
	bool bP01x;
	bool bYUY2;
	bool bOther;
};

// Sharpening, after the resize. Adaptive-sharpen is the only one that does not amplify
// grain, and the unsharp mask held to what its neighbours cover is five times cheaper and
// rings less on a clean picture (tools/dlssnr_probe --tsharpen); AMD's CAS sits between
// them and is the one asked for by name. Appended: the list saves its position.
enum : int {
    SHARPEN_Disabled = 0,
    SHARPEN_Adaptive,
    SHARPEN_UnsharpClamp,
    SHARPEN_CAS,
    SHARPEN_COUNT
};

// Five levels, and the same level means the same thing whichever method runs:
// Adaptive-Sharpen's are the anchor, and the others give, on the same chain, the
// gain in mean gradient it gives (playback_test --sharpencal). Level 3 is where the
// methods peak against the reference.
constexpr inline auto SHARPEN_LEVEL_MIN = 1;
constexpr inline auto SHARPEN_LEVEL_MAX = 5;
constexpr inline auto SHARPEN_LEVEL_DEF = 3;

// Deblocking and debanding on the decoded planes, five levels each: what each level
// does is in Source/Clean/CleanParams.h, which the measurement tools read as well.
// The deblocking has four methods. Two take whatever lies under a threshold for damage: PP7,
// light, and SPP over 8 grids, three times the cost and closer to the clean picture. Two look
// for the codec's own grid first: a filter on that grid, which leaves a picture that shows
// none as it is, and a small network. The values are Clean::DeblockMethod's.
enum : int {
    DEBLOCK_Off = 0,
    DEBLOCK_PP7,
    DEBLOCK_SPP,
    DEBLOCK_Grid,
    DEBLOCK_Net,
    DEBLOCK_COUNT
};
constexpr inline auto CLEAN_LEVEL_MIN = 1;
constexpr inline auto CLEAN_LEVEL_MAX = 5;
constexpr inline auto CLEAN_LEVEL_DEF = 3;
// The margin round a channel's logo worked with it, in luma pixels (Logo::kMargin*).
constexpr inline auto LOGO_MARGIN_MIN = 0;
constexpr inline auto LOGO_MARGIN_MAX = 3;
constexpr inline auto LOGO_MARGIN_DEF = 1;

// Where a cadence slips (Settings_t::iCadenceSlips): as it falls, on a scene cut, or on a
// scene cut and else covered by a picture made between two. The values are
// CPresentSchedule::CadenceSlips'.
enum : int {
    CADENCE_SLIPS_Off = 0,
    CADENCE_SLIPS_OnCut,
    CADENCE_SLIPS_OnCutOrMade,
    CADENCE_SLIPS_COUNT
};

// The frame generation (Settings_t::iFrameGen): who makes the pictures shown between two
// drawn ones. Auto: NVIDIA VFG where its runtime is installed and the GPU takes it, OccFGv3
// elsewhere; NVIDIA VFG, none where it cannot run; EchoFG, on any card. Too slow for the GPU, VFG
// gives way to OccFGv3, and OccFGv3 or OccFGv2 to EchoFG. Appended only.
// 4 was OccFG's, in the list of builds that never went out and judged poor by eye: it is read
// as EchoFG (ReadSettings) and stays on the bench (tools/dlssnr_probe/FG_BENCH.md).
// RIFE: the RIFE network (CRifeGenerator), its runtime a folder of its own beside the filter,
// EchoFG's picture in place of each it has not made in time. OccFGv2: EchoFG's synthesis with
// passes of our own round it, which leave less of a trail behind what moves (CEchoSynth11's
// SetJudged), on any card; EchoFG where the GPU has no time for them. OccRife: OccFGv2 with the
// motion RIFE's network finds among those it weighs, its own picture in place of each RIFE has not
// answered for in time. OccFGv3: a synthesis of our own (COccSynth3), which weighs the motions found
// round every place with a small trained network, on any card. Occ3Rife: OccFGv3 with RIFE's motion
// among them, as OccRife is OccFGv2 with it.
enum : int {
    FRAMEGEN_Off = 0,
    FRAMEGEN_Auto,
    FRAMEGEN_Vfg,
    FRAMEGEN_EchoFG,
    FRAMEGEN_OccFGRetired,
    FRAMEGEN_Rife,
    FRAMEGEN_OccFGv2,
    FRAMEGEN_OccRife,
    FRAMEGEN_OccFGv3,
    FRAMEGEN_Occ3Rife,
    FRAMEGEN_COUNT
};
// The pictures a second asked for (Settings_t::iFrameGenTarget): the screen is put in that rate
// while a film plays, and every refresh has its picture. FRAMEGEN_TARGET_Screen: the rate the
// screen is in, left alone. 2, 3 or 4: the film's own pictures that many times over, on the screen
// as it is as well -- one, two or three made between two of the film's, each on the refresh nearest
// its moment. No rate is that low, and a build that knows of rates only reads them as the screen's own.
constexpr inline auto FRAMEGEN_TARGET_Screen = 0;
constexpr inline auto FRAMEGEN_TARGET_TIMES_MIN = 2;
constexpr inline auto FRAMEGEN_TARGET_TIMES_MAX = 4;
constexpr inline auto FRAMEGEN_TARGET_MIN = 24;
constexpr inline auto FRAMEGEN_TARGET_MAX = 240;
// What a target is: how many times the film, 0 where it is none; or a rate for the screen, 0 where
// the screen is left as it is.
constexpr int FrameGenTimes(const int target) { return target >= FRAMEGEN_TARGET_TIMES_MIN && target <= FRAMEGEN_TARGET_TIMES_MAX ? target : 0; }
constexpr int FrameGenRate(const int target) { return target >= FRAMEGEN_TARGET_MIN ? target : 0; }
// NVIDIA VFG's model (Settings_t::iFrameGenVfgQuality), as its SDK numbers them. Against the
// pictures truly between two of a film at 1080p, on the RTX 4060 (tools/dlssnr_probe/FG_BENCH.md):
// low 38.44 dB for 1.1 ms of GPU a picture, medium 38.85 for 4.4 ms, high 38.93 for 31.6 ms.
// Appended only.
enum : int {
    FRAMEGEN_VFG_Low = 0,
    FRAMEGEN_VFG_Medium,
    FRAMEGEN_VFG_High,
    FRAMEGEN_VFG_COUNT
};

// The motion vectors DLSS was given, DLSS 5 NR's network and DLSS Super Resolution alike, until
// each step had a list of its own (MOTION_VEC_*): Settings_t::iMotionDlss, which is no longer
// read and is still written, from those lists, for an older build. Appended only.
enum : int {
    MOTION_DLSS_Cleaned = 0,
    MOTION_DLSS_Raw,
    MOTION_DLSS_Camera,
    MOTION_DLSS_COUNT
};
// The motion vectors a DLSS step is given (Settings_t::iMotionSR, iMotionNR, iMotionDlaa), all
// out of one measurement of NVIDIA Optical Flow a picture. Raw: as Optical Flow gives them.
// Camera: each block drawn to the picture's global motion where it lies within the noise of it,
// that motion found on blurred frames as a camera moves -- a translation, a zoom and a rotation
// (CDlssStabilizer::ForDlssCamera) -- the blocks that move on their own steadied. Auto is the best
// measured for the step: Camera for DLSS Super Resolution and DLSS 5 NR's network, and for the
// DLAA Camera with each kept vector proved on the frames as well (ForDlaaCleaner), "camera,
// strict" in the statistics. Appended only.
enum : int {
    MOTION_VEC_Auto = 0,
    MOTION_VEC_Raw,
    MOTION_VEC_Camera,
    MOTION_VEC_COUNT
};
// What EchoFG's pictures stand on, the frame generation's and the cadence slips' alike
// (Settings_t::iMotionMade). Auto: Optical Flow as it comes where it runs, EchoStorm's own
// estimate elsewhere -- the best measured on a film at every size (harness --tfgmotion
// --fgvariants). NVIDIA VFG measures its own and takes none of these. Merged, the list's
// Camera + raw, Edge Aegis: Optical Flow cleaned as MOTION_VEC_Camera has it, given Optical
// Flow's raw vector a pixel at a time where it matches the picture before better, then Edge
// Aegis checking that against the raw vectors backward (CEdgeAegis::RunMerged). EchoStormAegis:
// EchoStorm's, Edge Aegis checking them against EchoStorm's backward. OpticalFlow, Cleaned and
// Camera are no longer offered and are read as Auto; EchoStormAegis is saved as EchoStorm with
// the old Edge Aegis box ticked, which an older build reads as the same. Appended only.
enum : int {
    MOTION_MADE_Auto = 0,
    MOTION_MADE_OpticalFlow,
    MOTION_MADE_Cleaned,
    MOTION_MADE_EchoStorm,
    MOTION_MADE_Camera,
    MOTION_MADE_Merged,
    MOTION_MADE_EchoStormAegis,
    MOTION_MADE_COUNT
};

// The picture delay, in milliseconds. Later is what a slow sound asks for; earlier is
// there for a television that takes longer over the picture than the sound takes to
// arrive. The step is the slider's: a picture moves by whole refreshes in any case.
constexpr inline auto VIDEO_DELAY_MIN  = -200;
constexpr inline auto VIDEO_DELAY_MAX  = 500;
constexpr inline auto VIDEO_DELAY_STEP = 5;

struct Settings_t {
	bool bUseD3D11;
	bool bShowStats;
	int  iResizeStats;
	int  iTexFormat;
	VPEnableFormats_t VPFmts;
	int  iVPDeinterlacing;
	bool bDeintDouble;
	bool bVPScaling;
	int iVPSuperRes;
	bool bVPRTXVideoHDR;
	int  iChromaScaling;
	int  iUpscaling;
	int  iDownscaling;
	bool bInterpolateAt50pct;
	bool bUseDither;
	bool bDeintBlend;
	int  iSwapEffect;
	bool bExclusiveFS;
	bool bVBlankBeforePresent;
	bool bAdjustPresentTime;
	bool bReinitByDisplay;
	bool bHdrPreferDoVi;
	bool bHdrPassthrough;
	int  iHdrToggleDisplay;
	int  iHdrOsdBrightness;
	bool bConvertToSdr;
	int  iSdrToneMappingType;
	int  iSdrPeakWindowMs;
	int  iSdrPeakFloorNits;
	bool bSdrPeakSceneCuts;
	int  iSDRDisplayNits;
	bool bHdrLocalToneMapping;
	int  iHdrLocalToneMappingType;
	bool bHdrLocalMeasurePeak;
	int  iHdrDoviToneMappingType; // 6 = ST 2094-10, 0 = the HDR method
	int iHdrDisplayMaxNits;
	// DLSS 5 Neural Rendering. Strengths are stored x100 so the whole struct
	// stays integral and round-trips through the DWORD-only registry.
	bool bDlssNR;
	int  iDlssNRStyle;
	int  iDlssNRPreset;
	int  iDlssNRIntensity;
	int  iDlssNRLocalTone;
	int  iDlssNRLocalStructure;
	int  iDlssNRSkinStructure;
	bool bDlssNRAutoMask;
	// Retired, and kept where it is, Settings_t being append-only: nothing reads it.
	// It forced DLSSNR.Reset on every picture; the network's own blend with its last
	// output measures the same as no history, and the box is gone from the page.
	bool bDlssNRNoHistory;
	// Temporal stabilizer after the network, DLSSNR_STAB_*; 0 = off.
	int  iDlssNRStabilizer;
	// Retired the same way: the stabilizer's motion source, when a shader detector
	// could stand in for NVIDIA Optical Flow. Optical Flow is the only one left.
	int  iDlssNRMotion;
	// Retired the same way: whether the stabilizer's Optical Flow vectors also went to
	// the network. They always do now, cleaned the way DLSS SR's are, while the
	// stabilizer runs.
	bool bDlssNRMotionVectors;
	// Run the pass at display resolution, after scaling, instead of at source
	// resolution before it. Much heavier at 4K.
	bool bDlssNRAfterUpscale;
	// Virtual-key code that toggles DLSS during playback, 0 = no key.
	int  iDlssNRToggleKey;
	wchar_t szDlssNRDllPath[MAX_PATH];
	// DLSS Super Resolution in place of the Upscaling method, set on the DLSS 5
	// page and independent of DLSS 5 NR: nvngx_dlss.dll through the display
	// driver's NGX runtime.
	bool bDlssSR;
	int  iDlssSRPreset;   // DLSSSR_PRESET_*
	wchar_t szDlssSRDllPath[MAX_PATH];
	// Start the DLSS passes early by what they take, and hold each finished picture
	// until its time, so DLSS does not make the video late (see CRenderAhead).
	bool bDlssRenderAhead;

	// Added after everything upstream has, and it stays there: the video processor's
	// own chroma upsampling measures about bilinear, and on a 10-bit source the driver
	// reads the studio range as 16/255..235/255 whatever the depth, which shifts the
	// colour by about one 8-bit level. With this, the shaders rebuild the chroma of a
	// progressive 4:2:0 or 4:2:2 picture with iChromaScaling and hand the processor a
	// 4:4:4 one. Interlaced video keeps the processor's own chroma: it is the only
	// deinterlacer there is, and it deinterlaces 4:2:0 only. Direct3D 11 only.
	bool bVPReplaceChroma;

	// Sharpening after the resize: SHARPEN_*, and which of the five levels.
	int iSharpen;
	int iSharpenLevel;

	// DLSS Super Resolution at the picture's own size: the network runs and nothing
	// is enlarged, which is what games call DLAA. Reached when the picture is already
	// exactly the size it is shown at, and when it shrinks: the Downscaling method
	// brings it to the screen's size first, and DLSS runs on that.
	bool bDlssSRDlaa;

	// Another Upscaling method for an enlargement under five per cent -- a 4K film
	// cropped to 3838 across on a 3840 screen. A network doubles its source whatever
	// the target is, so there it costs a whole pass at twice the screen's size for
	// nothing anybody can see: FSRCNNX 16 measured 398.7 ms a frame.
	bool bUpscalingSmall;
	int  iUpscalingSmall;   // UPSCALE_*

	// Every picture shown this many milliseconds after its time, VIDEO_DELAY_*: for a
	// sound that reaches the ear late. The picture is all a renderer can move, and an
	// amplifier that decodes behind the television is seen by nothing in the player.
	int  iVideoDelay;

	// DLSS 5 NR at this share of the picture's size, DLSSNR_SCALE_*: 100 runs it at
	// the size itself. On the DLSS 5 page, so CopyDlssSettings carries it.
	int  iDlssNRWorkingScale;

	// What the film's picture is divided by for Optical Flow, for everything that takes its
	// motion, DLSSNR_FLOW_*, 0 being Auto and DLSSNR_FLOW_TWO_THIRDS 1.5. On the frame
	// generation's tab, with iMotionDlss and iMotionMade; its name is its first home's.
	int  iDlssNRFlowDivider;

	// Artifact removal on the decoded planes, before anything converts or resizes the
	// picture: deblocking (the codec's 8 x 8 blocks and its ringing) and debanding (the
	// steps it leaves in smooth gradients), CLEAN_LEVEL_* each. Progressive planar
	// video, Direct3D 11; RTX Video Super Resolution, which cleans the picture itself,
	// leaves them out (Greying.h). iDeblock is the method, DEBLOCK_*, 0 for off.
	int  iDeblock;
	int  iDeblockLevel;
	bool bDeband;
	int  iDebandLevel;

	// A channel's logo hidden: found by "Find the logo" on the settings page, or
	// recognised from the logos kept, and taken out of the decoded planes before the
	// deblocking. Progressive two-plane video, Direct3D 11; RTX Video Super Resolution
	// leaves it on, as it does not hide logos.
	bool bHideLogo;
	// The pixels round the logo worked with it, LOGO_MARGIN_*: for an edge the encoder
	// smeared further than the analysis saw.
	int  iLogoMargin;

	// The refresh more a film at 23.976, 29.97 or 59.94 pictures a second owes a screen at
	// 60 Hz every few seconds, and the repeat or the drop a film at the screen's own rate
	// owes it once in a long while, CADENCE_SLIPS_*: where they fall, held for a scene cut,
	// or held for one and else shown as a picture EchoFG makes between the two. Direct3D 11
	// and render ahead, which schedules every picture.
	int  iCadenceSlips;
	// Windows' own stutter at 23.976 Hz (its graphics kernel holding every flip to 1/23 s):
	// the swap chain rebuilt when pictures ready in time are shown late. Render ahead.
	bool bSwapChainRenew;

	// The dither's pattern moved each picture rather than left where it is, so that a
	// still gradient is averaged by the eye over several thresholds at every pixel.
	// Direct3D 11.
	bool bDitherMoving;

	// The DLAA Picture cleaner, on the Detail tab: DLSS's DLAA, after the resizing whoever
	// resizes -- the shaders, a prescaler, the video processor with or without RTX Video Super
	// Resolution -- at the size the picture is shown at, or before it (iDlaaPlace). Not with
	// DLSS Super Resolution, which has its own DLAA; ticked together, DLSS Super Resolution
	// wins. bDlaaAfterNR puts it after DLSS 5 NR where the network runs on the same side of the
	// resizing; before it otherwise. Their names are their first home's, the Scaling tab's.
	bool bDlaaAfterScaling;
	bool bDlaaAfterNR;

	// The HDR curve on every picture that leaves in HDR (Source/HdrCurve.h): a preset
	// (HdrCurve::Custom, DarkLift...: appended only), the values Custom applies -- the
	// shadow lift in 1/100 EV and the nits it fades out at, the mid grey, where the
	// highlights roll off and how softly, the cap, 0 for none -- and the strength, per cent.
	// Direct3D 11.
	bool bHdrCurve;
	int  iHdrCurvePreset;
	int  iHdrCurveShadowLift;
	int  iHdrCurveShadowRange;
	int  iHdrCurveMidGrey;
	int  iHdrCurveHighlightStart;
	int  iHdrCurveRollOff;
	int  iHdrCurvePeakCap;
	int  iHdrCurveStrength;
	// The key that tunes the HDR curve to the film playing (VideoRendererHdrTune.cpp), as a
	// preset's key is held: a virtual key in the low byte, PRESETKEY_* above it; 0, none.
	// Kept out of the presets.
	int  iHdrCurveTuneKey;

	// The frame generation: FRAMEGEN_*, and the pictures a second it shows, the film at each
	// one's own moment: iFrameGenTarget, which the screen is put in, the screen's own, or the
	// film's two, three or four times over (FRAMEGEN_TARGET_*). Direct3D 11 and render ahead.
	int  iFrameGen;
	int  iFrameGenTarget;

	// The motion vectors: what DLSS was given, MOTION_DLSS_*, which iMotionSR, iMotionNR and
	// iMotionDlaa replace, and what EchoFG's pictures stand on, MOTION_MADE_*. With
	// iDlssNRFlowDivider, on the frame generation's tab.
	int  iMotionDlss;
	int  iMotionMade;

	// NVIDIA VFG's model, FRAMEGEN_VFG_*: the one asked for, from which the renderer steps down
	// when the GPU has no time for it.
	int  iFrameGenVfgQuality;

	// Edge Aegis, Veyra's refinement of the vectors along the edges: on EchoStorm's vectors once
	// with bMotionEdgeAegis, now with MOTION_MADE_EchoStormAegis, which the box is read as and
	// written from; on MOTION_MADE_Merged's always. At half resolution on a picture more than
	// 2560 wide with bMotionEdgeAegisHalf, on either.
	bool bMotionEdgeAegis;
	bool bMotionEdgeAegisHalf;

	// The DLAA Picture cleaner's place, DLAA_PLACE_*, and its own DLSS preset, as iDlssSRPreset:
	// a picture is cleaned best by another model than the one that enlarges it best.
	int  iDlaaPlace;
	int  iDlaaPreset;

	// The motion vectors each DLSS step is given, MOTION_VEC_*: DLSS Super Resolution as it
	// enlarges, DLSS 5 NR's network, and the DLAA -- the Picture cleaner, and DLSS Super
	// Resolution where it enlarges nothing. On the frame generation's tab, with iMotionMade.
	int  iMotionSR;
	int  iMotionNR;
	int  iMotionDlaa;

	// The grain laid where the deblocking or the debanding took the codec's patches out, 0 (none)
	// to CLEAN_LEVEL_MAX.
	int  iCleanGrain;

	Settings_t() {
		SetDefault();
	}

	void SetDefault() {
		if (IsWindows8OrGreater()) {
			bUseD3D11                   = true;
		} else {
			bUseD3D11                   = false;
		}
		bShowStats                      = false;
		iResizeStats                    = 0;
		iTexFormat                      = TEXFMT_AUTOINT;
		VPFmts.bNV12                    = true;
		VPFmts.bP01x                    = true;
		VPFmts.bYUY2                    = true;
		VPFmts.bOther                   = true;
		iVPDeinterlacing                = DEINT_Enable;
		bDeintDouble                    = true;
		bVPScaling                      = true;
		iVPSuperRes                     = SUPERRES_Disable;
		bVPRTXVideoHDR                  = false;
		bVPReplaceChroma                = false;
		iSharpen                        = SHARPEN_Disabled;
		iSharpenLevel                   = SHARPEN_LEVEL_DEF;
		iChromaScaling                  = CHROMA_EwaLanczosSharp;
		iUpscaling                      = UPSCALE_Jinc2;
		iDownscaling                    = DOWNSCALE_Spline36;
		bInterpolateAt50pct             = true;
		bUseDither                      = true;
		bDeintBlend                     = false;
		iSwapEffect                     = SWAPEFFECT_Flip;
		bExclusiveFS                    = false;
		bVBlankBeforePresent            = false;
		bAdjustPresentTime              = true;
		bReinitByDisplay                = false;
		bHdrPreferDoVi                  = false;
		if (IsWindows10OrGreater()) {
			bHdrPassthrough             = true;
			bHdrLocalToneMapping        = false;
			iHdrLocalToneMappingType    = 7;   // Spline
			bHdrLocalMeasurePeak        = false;
			iHdrDoviToneMappingType     = 6;
			iHdrDisplayMaxNits          = 1000;
		} else {
			bHdrPassthrough             = false;
			bHdrLocalToneMapping        = false;
			iHdrLocalToneMappingType    = 7;   // Spline
			bHdrLocalMeasurePeak        = false;
			iHdrDoviToneMappingType     = 6;
			iHdrDisplayMaxNits          = 1000;
		}
		iHdrToggleDisplay               = HDRTD_Disabled;
		bConvertToSdr                   = true;
		iSdrToneMappingType             = SDRTM_Metadata;
		iSdrPeakWindowMs                = SDR_PEAK_WINDOW_DEF;
		iSdrPeakFloorNits               = SDR_PEAK_FLOOR_DEF;
		bSdrPeakSceneCuts               = false;
		iHdrOsdBrightness               = 0;
		iSDRDisplayNits                 = SDR_NITS_DEF;
		bDlssNR                         = false;
		iDlssNRStyle                    = DLSSNR_STYLE_Default;
		iDlssNRPreset                   = 0;
		// Tuned by ear on real video rather than left at neutral: the local
		// terms are the ones that amplify frame-to-frame variation, so they sit
		// well below 1.00 while overall intensity sits above it.
		iDlssNRIntensity                = 150;   // 1.50
		iDlssNRLocalTone                = 30;    // 0.30
		iDlssNRLocalStructure           = 50;    // 0.50
		iDlssNRSkinStructure            = 90;    // 0.90
		bDlssNRAutoMask                 = true;
		bDlssNRNoHistory                = false;
		bDlssNRAfterUpscale             = false;
		iDlssNRStabilizer               = DLSSNR_STAB_DEF;
		iDlssNRMotion                   = 1;   // retired: Optical Flow, as it always is now
		bDlssNRMotionVectors            = false;
		iDlssNRToggleKey                = VK_F12;
		szDlssNRDllPath[0]              = L'\0';
		bDlssSR                         = false;
		bDlssSRDlaa                     = false;
		bUpscalingSmall                 = false;
		iUpscalingSmall                 = UPSCALE_Jinc2;
		iDlssSRPreset                   = DLSSSR_PRESET_DEF;
		szDlssSRDllPath[0]              = L'\0';
		bDlssRenderAhead                = true;
		iVideoDelay                     = 0;
		iDlssNRWorkingScale             = DLSSNR_SCALE_DEF;
		iDlssNRFlowDivider              = DLSSNR_FLOW_DEF;
		iDeblock                        = DEBLOCK_Off;
		iDeblockLevel                   = CLEAN_LEVEL_DEF;
		bDeband                         = false;
		iDebandLevel                    = CLEAN_LEVEL_DEF;
		bHideLogo                       = false;
		iLogoMargin                     = LOGO_MARGIN_DEF;
		iCadenceSlips                   = CADENCE_SLIPS_Off;
		bSwapChainRenew                 = true;
		bDitherMoving                   = false;
		bDlaaAfterScaling               = false;
		bDlaaAfterNR                    = false;
		// HdrCurve.h's neutral values: off, Custom, and nothing changed were it on.
		bHdrCurve                       = false;
		iHdrCurvePreset                 = 0;
		iHdrCurveShadowLift             = 0;
		iHdrCurveShadowRange            = 10;
		iHdrCurveMidGrey                = 203;
		iHdrCurveHighlightStart         = 0;
		iHdrCurveRollOff                = 100;
		iHdrCurvePeakCap                = 0;
		iHdrCurveStrength               = 100;
		iHdrCurveTuneKey                = 0;
		iFrameGen                       = FRAMEGEN_Off;
		iFrameGenTarget                 = FRAMEGEN_TARGET_Screen;
		iMotionDlss                     = MOTION_DLSS_Cleaned;
		iMotionMade                     = MOTION_MADE_Auto;
		iFrameGenVfgQuality             = FRAMEGEN_VFG_Medium;
		bMotionEdgeAegis                = false;
		bMotionEdgeAegisHalf            = true;
		iDlaaPlace                      = DLAA_PLACE_After;   // where it ran before it had a choice
		iDlaaPreset                     = DLSSSR_PRESET_DEF;
		iMotionSR                       = MOTION_VEC_Auto;
		iMotionNR                       = MOTION_VEC_Auto;
		iMotionDlaa                     = MOTION_VEC_Auto;
		iCleanGrain                     = 0;
	}
};

// Every field of what was the DLSS 5 page, DLSS Super Resolution included, for the
// settings page's two Default buttons: the page's puts back everything but these, the
// DLSS 5 NR tab's these alone.
inline void CopyDlssSettings(Settings_t& dst, const Settings_t& src)
{
	dst.bDlssNR               = src.bDlssNR;
	dst.iDlssNRStyle          = src.iDlssNRStyle;
	dst.iDlssNRPreset         = src.iDlssNRPreset;
	dst.iDlssNRIntensity      = src.iDlssNRIntensity;
	dst.iDlssNRLocalTone      = src.iDlssNRLocalTone;
	dst.iDlssNRLocalStructure = src.iDlssNRLocalStructure;
	dst.iDlssNRSkinStructure  = src.iDlssNRSkinStructure;
	dst.bDlssNRAutoMask       = src.bDlssNRAutoMask;
	dst.iDlssNRStabilizer     = src.iDlssNRStabilizer;
	dst.bDlssNRAfterUpscale   = src.bDlssNRAfterUpscale;
	dst.iDlssNRWorkingScale   = src.iDlssNRWorkingScale;
	// iDlssNRFlowDivider is not here any more: the motion's, on the frame generation's tab.
	dst.iDlssNRToggleKey      = src.iDlssNRToggleKey;
	wcscpy_s(dst.szDlssNRDllPath, src.szDlssNRDllPath);
	dst.bDlssSR               = src.bDlssSR;
	dst.bDlssSRDlaa           = src.bDlssSRDlaa;
	dst.iDlssSRPreset         = src.iDlssSRPreset;
	wcscpy_s(dst.szDlssSRDllPath, src.szDlssSRDllPath);
	dst.bDlaaAfterScaling     = src.bDlaaAfterScaling;
	dst.bDlaaAfterNR          = src.bDlaaAfterNR;
	dst.iDlaaPlace            = src.iDlaaPlace;
	dst.iDlaaPreset           = src.iDlaaPreset;
	// bDlssRenderAhead is not here: it belongs to the main page, which sets it for
	// the prescalers as much as for DLSS.
}

// What a preset does not carry, because it belongs to the installation, the room or the
// screen rather than to a taste: where the two DLLs are, the DLSS toggle key, how late the
// room's sound is, the Measured method's tuning (registry only, as upstream has it, but
// for the start over at a scene cut, which is on the HDR tab: a preset saved before it
// was there would turn it off), the HDR curve's tune key, whether the statistics are up
// and their size, and the whole of the Presentation tab. Presets saved by earlier
// versions hold a Discard swap effect and the wait for a vertical blank, and recalling
// one turned the scheduled presentation off for every SDR picture.
inline void KeepOutOfPreset(Settings_t& sets, const Settings_t& current)
{
	sets.iDlssNRToggleKey     = current.iDlssNRToggleKey;
	sets.iHdrCurveTuneKey     = current.iHdrCurveTuneKey;
	sets.iSdrPeakWindowMs     = current.iSdrPeakWindowMs;
	sets.iSdrPeakFloorNits    = current.iSdrPeakFloorNits;
	sets.bSdrPeakSceneCuts    = current.bSdrPeakSceneCuts;
	wcscpy_s(sets.szDlssNRDllPath, current.szDlssNRDllPath);
	wcscpy_s(sets.szDlssSRDllPath, current.szDlssSRDllPath);
	sets.iVideoDelay          = current.iVideoDelay;
	sets.bShowStats           = current.bShowStats;
	sets.iResizeStats         = current.iResizeStats;
	sets.iSwapEffect          = current.iSwapEffect;
	sets.bExclusiveFS         = current.bExclusiveFS;
	sets.bVBlankBeforePresent = current.bVBlankBeforePresent;
	sets.bAdjustPresentTime   = current.bAdjustPresentTime;
	sets.bReinitByDisplay     = current.bReinitByDisplay;
	sets.bDlssRenderAhead     = current.bDlssRenderAhead;
	sets.iCadenceSlips        = current.iCadenceSlips;
	sets.bSwapChainRenew      = current.bSwapChainRenew;
}

constexpr int PRESET_COUNT = 10;

// The key that recalls a preset: a virtual key in the low byte and, above it, the
// keys that must be held with it. Ctrl+1 and 1 are two different keys.
constexpr int PRESETKEY_Shift = 0x100;
constexpr int PRESETKEY_Ctrl  = 0x200;
constexpr int PRESETKEY_Alt   = 0x400;
constexpr int PRESETKEY_Mask  = 0x7FF;

// What the hardware video processor is doing with the picture being played, which
// decides whether the shader lists have anything to do: it converts the formats it
// was given, chroma upsampling included, and resizes when it was told to and no DLSS
// pass has taken the resizing back from it.
enum :unsigned {
	VPUSE_Converting = 1,
	VPUSE_Resizing   = 2,
	// Dolby Vision is the one thing that keeps the processor out of the chain
	// altogether rather than merely idle: the picture carries Dolby Vision's own
	// colour and its own reshaping, which a fixed-function processor cannot convert,
	// so the shaders take all of it. Reported whether or not the processor is up,
	// because the page has to tell "out of the chain" from "nothing to do".
	VPUSE_DoViByShaders = 4,
};

interface __declspec(uuid("1AB00F10-5F55-42AC-B53F-38649F11BE3E"))
IVideoRenderer : public IUnknown {
	STDMETHOD(GetVideoProcessorInfo) (std::wstring& str) PURE;
	STDMETHOD_(bool, GetActive()) PURE;

	STDMETHOD_(void, GetSettings(Settings_t& setings)) PURE;
	STDMETHOD_(void, SetSettings(const Settings_t& setings)) PURE;

	STDMETHOD(SaveSettings()) PURE;

	// Everything of ours goes after everything of upstream's, and stays there. The
	// interface keeps upstream's identifier, so a caller built against upstream's
	// header finds each method by its place in the table: one of ours put in the
	// middle moves all of upstream's that follow it, and the caller then asks for
	// the settings and saves them instead. Measured, when this was in the middle:
	// setting the options on a stock build did nothing at all and wrote its defaults
	// to the registry.
	STDMETHOD_(unsigned, GetVideoProcessorUse()) PURE;

	// Presets: PRESET_COUNT whole sets of settings kept beside the ones in force,
	// each with a name and a key that recalls it while a film plays. LoadPreset
	// answers S_FALSE for a slot nothing was saved in, and so does GetPresetInfo,
	// which still hands back the name and the key the slot was given.
	STDMETHOD(SavePreset(int slot, const Settings_t& sets, LPCWSTR name, int vk)) PURE;
	STDMETHOD(LoadPreset(int slot, Settings_t& sets)) PURE;
	STDMETHOD(GetPresetInfo(int slot, LPWSTR name, int cchName, int* pVk)) PURE;
	STDMETHOD(SetPresetInfo(int slot, LPCWSTR name, int vk)) PURE;
};
