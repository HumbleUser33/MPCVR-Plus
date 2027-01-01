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

// CMpcVideoRenderer: its settings and the presets, to and from the registry, and the keys that
// act on them while a film plays: a preset recalled, the HDR curve's tune, DLSS 5 NR on and off.
//
// All of it is this fork's. Upstream reads its settings in the constructor and writes them in
// SaveSettings, a line a setting in each; here they are rows of one table (kSettings), and a
// setting upstream adds goes in there. Kept out of VideoRenderer.cpp so that a merge of
// upstream's file meets as little of ours as possible (MERGING-UPSTREAM.md).

#include "stdafx.h"
#include <format>
#include "Helper.h"
#include "VideoRenderer.h"
#include "SettingsField.h"
#include "HdrCurve.h"
#include "ShippedPresets.h"

// MPCVR-Plus keeps its settings apart from the original renderer's (TakeSettingsOver).
#define OPT_REGKEY_VIDEORENDERER           L"Software\\MPC-BE Filters\\MPC Video Renderer Plus"
#define OPT_REGKEY_ORIGINAL                L"Software\\MPC-BE Filters\\MPC Video Renderer"
#define OPT_TextureFormat                  L"TextureFormat"
#define OPT_VPRTXVideoHDR                  L"VPRTXVideoHDR"
#define OPT_HdrDoviToneMappingType         L"HdrDoviToneMappingType"
#define OPT_DlssNRDllPath                  L"DlssNRDllPath"
#define OPT_DlssSRDllPath                  L"DlssSRDllPath"
#define OPT_HdrCurveHighlightStart         L"HdrCurveHighlightStart"
#define OPT_HdrCurvePeakCap                L"HdrCurvePeakCap"
// registry only, not saved
#define OPT_SdrPeakWindowMs                L"SdrPeakWindowMs"
#define OPT_SdrPeakFloorNits               L"SdrPeakFloorNits"
// upstream's name, saved here: it is on the HDR tab
#define OPT_SdrPeakSceneCuts               L"SdrPeakSceneCuts"
#define OPT_HdrCurveTuneKey                L"HdrCurveTuneKey"
#define OPT_FrameGen                       L"FrameGen"
#define OPT_MotionDlss                     L"MotionForDlss"
#define OPT_MotionMade                     L"MotionForMade"
#define OPT_MotionEdgeAegis                L"MotionEdgeAegis"
// in the filter's own key, never a preset's: the presets it comes with went in (ShippedPresets.h)
#define OPT_ShippedPresets                 L"ShippedPresets"

// The keyboard hook is a plain callback, so it needs a way back to the filter.
// One renderer per process in practice; if a second one appears the last to
// install wins, which is no worse than two filters fighting over one key.
static CMpcVideoRenderer* g_pToggleKeyOwner = nullptr;

// A setting kept as one DWORD under its name: a box, or a whole number held to its range.
// One row is all a setting needs, to be read and written, in the filter's own key and in the
// presets. The name is what the registry holds and never changes.
struct SettingRow {
	const wchar_t* name;
	BoolField box;      // one of the two
	IntField  number;
	bool bX64;          // the 64-bit filter's only: the other neither reads nor writes it
	int  def, lo, hi;   // what a number out of its range is read as, and the range
};

#define ROW_BOOL(name, field)                 { L##name, BOOL_FIELD(field), nullptr, false, 0, 0, 0 }
#define ROW_BOOL64(name, field)               { L##name, BOOL_FIELD(field), nullptr, true,  0, 0, 0 }
#define ROW_INT(name, field, def, lo, hi)     { L##name, nullptr, INT_FIELD(field), false, def, lo, hi }
#define ROW_INT64(name, field, def, lo, hi)   { L##name, nullptr, INT_FIELD(field), true,  def, lo, hi }

// A number that can be negative goes into the registry's DWORD as two's complement and comes
// back through the same cast.
static constexpr SettingRow kSettings[] = {
	ROW_BOOL("UseD3D11", bUseD3D11),
	ROW_BOOL("ShowStatistics", bShowStats),
	ROW_INT("ResizeStatistics", iResizeStats, 0, 0, 1),
	ROW_BOOL("VPEnableNV12", VPFmts.bNV12),
	ROW_BOOL("VPEnableP01x", VPFmts.bP01x),
	ROW_BOOL("VPEnableYUY2", VPFmts.bYUY2),
	ROW_BOOL("VPEnableOther", VPFmts.bOther),
	ROW_INT("VPDeinterlacing", iVPDeinterlacing, DEINT_Enable, DEINT_Disable, DEINT_HackFutureFrames),
	ROW_BOOL("DoubleFramerateDeinterlace", bDeintDouble),
	ROW_BOOL("VPScaling", bVPScaling),
	ROW_INT("VPSuperResolution", iVPSuperRes, SUPERRES_Disable, 0, SUPERRES_COUNT - 1),
	ROW_BOOL64("VPRTXVideoHDR", bVPRTXVideoHDR),
	ROW_BOOL("VPReplaceChroma", bVPReplaceChroma),
	ROW_INT("Sharpen", iSharpen, SHARPEN_Disabled, 0, SHARPEN_COUNT - 1),
	ROW_INT("SharpenLevel", iSharpenLevel, SHARPEN_LEVEL_DEF, SHARPEN_LEVEL_MIN, SHARPEN_LEVEL_MAX),
	ROW_INT("Deblock", iDeblock, DEBLOCK_Off, DEBLOCK_Off, DEBLOCK_COUNT - 1),
	ROW_INT("DeblockLevel", iDeblockLevel, CLEAN_LEVEL_DEF, CLEAN_LEVEL_MIN, CLEAN_LEVEL_MAX),
	ROW_BOOL("Deband", bDeband),
	ROW_INT("DebandLevel", iDebandLevel, CLEAN_LEVEL_DEF, CLEAN_LEVEL_MIN, CLEAN_LEVEL_MAX),
	ROW_INT("CleanGrain", iCleanGrain, 0, 0, CLEAN_LEVEL_MAX),
	ROW_BOOL("HideLogo", bHideLogo),
	ROW_INT("LogoMargin", iLogoMargin, LOGO_MARGIN_DEF, LOGO_MARGIN_MIN, LOGO_MARGIN_MAX),
	ROW_INT("ChromaUpsampling", iChromaScaling, CHROMA_EwaLanczosSharp, 0, CHROMA_COUNT - 1),
	ROW_INT("Upscaling", iUpscaling, UPSCALE_Jinc2, 0, UPSCALE_COUNT - 1),
	ROW_INT("Downscaling", iDownscaling, DOWNSCALE_Spline36, 0, DOWNSCALE_COUNT - 1),
	ROW_BOOL("InterpolateAt50pct", bInterpolateAt50pct),
	ROW_BOOL("Dither", bUseDither),
	ROW_BOOL("DeinterlaceBlend", bDeintBlend),
	ROW_INT("SwapEffect", iSwapEffect, SWAPEFFECT_Flip, SWAPEFFECT_Discard, SWAPEFFECT_Flip),
	ROW_BOOL("ExclusiveFullscreen", bExclusiveFS),
	ROW_BOOL("VBlankBeforePresent", bVBlankBeforePresent),
	ROW_BOOL("AdjustPresentationTime", bAdjustPresentTime),
	ROW_BOOL("ReinitWhenChangingDisplay", bReinitByDisplay),
	ROW_BOOL("HdrPreferDoVi", bHdrPreferDoVi),
	ROW_BOOL("HdrPassthrough", bHdrPassthrough),
	ROW_BOOL("HdrLocalToneMapping", bHdrLocalToneMapping),
	ROW_INT("HdrLocalToneMappingType", iHdrLocalToneMappingType, 7, 1, 7),
	ROW_BOOL("HdrLocalMeasurePeak", bHdrLocalMeasurePeak),
	ROW_INT("HdrDisplayNits", iHdrDisplayMaxNits, HDR_NITS_DEF, HDR_NITS_MIN, HDR_NITS_MAX),
	ROW_INT("HdrToggleDisplay", iHdrToggleDisplay, HDRTD_On, HDRTD_Disabled, HDRTD_OnOff),
	ROW_INT("HdrOsdBrightness", iHdrOsdBrightness, 0, 0, 2),
	ROW_BOOL("ConvertToSdr", bConvertToSdr),
	ROW_INT("SdrToneMappingType", iSdrToneMappingType, SDRTM_Metadata, SDRTM_Fixed, SDRTM_COUNT - 1),
	ROW_INT("DisplayNits", iSDRDisplayNits, SDR_NITS_DEF, SDR_NITS_MIN, SDR_NITS_MAX),
	// DLSS: the NGX runtime and DLSS 5 NR's DLL have no 32-bit build. The two DLLs' paths are
	// text, and by hand below.
	ROW_BOOL64("DlssNeuralRendering", bDlssNR),
	ROW_INT64("DlssNRStyle", iDlssNRStyle, DLSSNR_STYLE_Default, 0, DLSSNR_STYLE_COUNT - 1),
	ROW_INT64("DlssNRPreset", iDlssNRPreset, 0, 0, DLSSNR_PRESET_COUNT - 1),
	ROW_INT64("DlssNRIntensity", iDlssNRIntensity, DLSSNR_STR_DEF, DLSSNR_STR_MIN, DLSSNR_STR_MAX),
	ROW_INT64("DlssNRLocalToneStrength", iDlssNRLocalTone, DLSSNR_STR_DEF, DLSSNR_STR_MIN, DLSSNR_STR_MAX),
	ROW_INT64("DlssNRLocalStructureStrength", iDlssNRLocalStructure, DLSSNR_STR_DEF, DLSSNR_STR_MIN, DLSSNR_STR_MAX),
	ROW_INT64("DlssNRSkinStructureStrength", iDlssNRSkinStructure, DLSSNR_STR_DEF, DLSSNR_SKIN_MIN, DLSSNR_STR_MAX),
	ROW_BOOL64("DlssNRUseAutoMask", bDlssNRAutoMask),
	ROW_BOOL64("DlssNRApplyAfterUpscaling", bDlssNRAfterUpscale),
	ROW_INT64("DlssNRStabilizerStrength", iDlssNRStabilizer, DLSSNR_STAB_DEF, DLSSNR_STAB_MIN, DLSSNR_STAB_MAX),
	ROW_INT64("DlssNRWorkingScale", iDlssNRWorkingScale, DLSSNR_SCALE_DEF, DLSSNR_SCALE_MIN, DLSSNR_SCALE_MAX),
	ROW_INT64("DlssNRFlowDivider", iDlssNRFlowDivider, DLSSNR_FLOW_DEF, DLSSNR_FLOW_AUTO, DLSSNR_FLOW_LAST),
	ROW_INT64("DlssNRToggleKey", iDlssNRToggleKey, VK_F12, 0, 0xFF),
	ROW_BOOL64("DlssSRUpscaling", bDlssSR),
	ROW_BOOL64("DlssSRDlaa", bDlssSRDlaa),
	ROW_INT64("DlssSRPreset", iDlssSRPreset, DLSSSR_PRESET_DEF, DLSSSR_PRESET_J, DLSSSR_PRESET_M),
	// Not the 64-bit filter's only, for all its name: render ahead serves the mpv prescalers as
	// well, and what follows is the shaders', the presentation's or the video processor's.
	ROW_BOOL("DlssRenderAhead", bDlssRenderAhead),
	ROW_BOOL("UpscalingSmall", bUpscalingSmall),
	ROW_INT("UpscalingSmallFilter", iUpscalingSmall, UPSCALE_Jinc2, 0, UPSCALE_COUNT - 1),
	ROW_INT("VideoDelay", iVideoDelay, 0, VIDEO_DELAY_MIN, VIDEO_DELAY_MAX),
	ROW_INT("CadenceSlips", iCadenceSlips, CADENCE_SLIPS_Off, 0, CADENCE_SLIPS_COUNT - 1),
	ROW_BOOL("SwapChainRenew", bSwapChainRenew),
	ROW_BOOL("DitherMoving", bDitherMoving),
	ROW_BOOL("DlaaAfterScaling", bDlaaAfterScaling),
	ROW_BOOL("DlaaAfterNR", bDlaaAfterNR),
	ROW_INT("DlaaPlace", iDlaaPlace, DLAA_PLACE_After, DLAA_PLACE_After, DLAA_PLACE_COUNT - 1),
	ROW_INT("DlaaPreset", iDlaaPreset, DLSSSR_PRESET_DEF, DLSSSR_PRESET_J, DLSSSR_PRESET_M),
	// The HDR curve, each value held to HdrCurve.h's range.
	ROW_BOOL("HdrCurve", bHdrCurve),
	ROW_INT("HdrCurvePreset", iHdrCurvePreset, HdrCurve::Custom, HdrCurve::Custom, HdrCurve::PresetCount - 1),
	ROW_INT("HdrCurveShadowLift", iHdrCurveShadowLift, 0, HdrCurve::kLiftMin, HdrCurve::kLiftMax),
	ROW_INT("HdrCurveShadowRange", iHdrCurveShadowRange, HdrCurve::kRangeDef, HdrCurve::kRangeMin, HdrCurve::kRangeMax),
	ROW_INT("HdrCurveMidGrey", iHdrCurveMidGrey, HdrCurve::kMidNeutral, HdrCurve::kMidMin, HdrCurve::kMidMax),
	ROW_INT("HdrCurveRollOff", iHdrCurveRollOff, HdrCurve::kRollDef, HdrCurve::kRollMin, HdrCurve::kRollMax),
	ROW_INT("HdrCurveStrength", iHdrCurveStrength, HdrCurve::kStrengthDef, HdrCurve::kStrengthMin, HdrCurve::kStrengthMax),
	ROW_INT("FrameGenTarget", iFrameGenTarget, FRAMEGEN_TARGET_Screen, FRAMEGEN_TARGET_TIMES_MIN, FRAMEGEN_TARGET_MAX),
	ROW_INT("FrameGenVfgQuality", iFrameGenVfgQuality, FRAMEGEN_VFG_Medium, FRAMEGEN_VFG_Low, FRAMEGEN_VFG_COUNT - 1),
	ROW_BOOL("MotionEdgeAegisHalf", bMotionEdgeAegisHalf),
	// Each DLSS step's vectors: what a key without them had instead is set before this table is
	// read (ReadSettings).
	ROW_INT("MotionForDlssSR", iMotionSR, MOTION_VEC_Auto, MOTION_VEC_Auto, MOTION_VEC_COUNT - 1),
	ROW_INT("MotionForDlssNR", iMotionNR, MOTION_VEC_Auto, MOTION_VEC_Auto, MOTION_VEC_COUNT - 1),
	ROW_INT("MotionForDlaa", iMotionDlaa, MOTION_VEC_Auto, MOTION_VEC_Auto, MOTION_VEC_COUNT - 1),
};

#undef ROW_INT64
#undef ROW_INT
#undef ROW_BOOL64
#undef ROW_BOOL

static bool IsHere([[maybe_unused]] const SettingRow& row)
{
#ifdef _WIN64
	return true;
#else
	return !row.bX64;
#endif
}

static void ReadPath(CRegKey& key, const wchar_t* name, wchar_t (&path)[MAX_PATH])
{
	ULONG nChars = std::size(path);
	if (ERROR_SUCCESS != key.QueryStringValue(name, path, &nChars)) {
		path[0] = L'\0';
	}
	path[std::size(path) - 1] = L'\0';
}

// The settings to and from a registry key, by name. The filter's own key and each
// preset's go through these two and nothing else, so a setting added later is in
// the presets without anybody having to remember them. What is not a row of the table
// is what a row cannot say: a value read as another, or two settings that say one thing.
static void ReadSettings(CRegKey& key, Settings_t& sets)
{
	DWORD dw = 0;
	const auto Read = [&](const wchar_t* name) {
		dw = 0;   // a damaged value, shorter than its type, is read as far as it goes and no error
		return ERROR_SUCCESS == key.QueryDWORDValue(name, dw);
	};

	// Each DLSS step's vectors. Where a key has none yet, the one list they had before:
	// Raw stays raw for DLSS Super Resolution and DLSS 5 NR, Cleaned and Camera are their
	// Auto now; the DLAA had none of its own and takes its Auto. Before the table, whose
	// rows are each step's own.
	if (Read(OPT_MotionDlss)) {
		sets.iMotionDlss = discard<int>((int)dw, MOTION_DLSS_Cleaned, MOTION_DLSS_Cleaned, MOTION_DLSS_COUNT - 1);
	}
	sets.iMotionSR = sets.iMotionNR = sets.iMotionDlss == MOTION_DLSS_Raw ? MOTION_VEC_Raw : MOTION_VEC_Auto;

	for (const auto& row : kSettings) {
		if (IsHere(row) && Read(row.name)) {
			if (row.box) {
				row.box(sets) = !!dw;
			} else {
				row.number(sets) = discard<int>((int)dw, row.def, row.lo, row.hi);
			}
		}
	}

	if (Read(OPT_TextureFormat)) {
		switch (dw) {
		case TEXFMT_AUTOINT:
		case TEXFMT_8INT:
		case TEXFMT_10INT:
		case TEXFMT_16FLOAT:
			sets.iTexFormat = dw;
			break;
		default:
			sets.iTexFormat = TEXFMT_AUTOINT;
		}
	}
	if (Read(OPT_HdrDoviToneMappingType)) {
		sets.iHdrDoviToneMappingType = dw == 0 ? 0 : 6;
	}
	// A roll-off's start and a cap are 0, none, or within their range.
	if (Read(OPT_HdrCurveHighlightStart)) {
		sets.iHdrCurveHighlightStart = HdrCurve::ClampOrZero((int)dw, HdrCurve::kStartMin, HdrCurve::kStartMax);
	}
	if (Read(OPT_HdrCurvePeakCap)) {
		sets.iHdrCurvePeakCap = HdrCurve::ClampOrZero((int)dw, HdrCurve::kCapMin, HdrCurve::kCapMax);
	}
	if (Read(OPT_FrameGen)) {
		sets.iFrameGen = discard<int>((int)dw, FRAMEGEN_Off, FRAMEGEN_Off, FRAMEGEN_COUNT - 1);
		// What the list no longer offers, by what stands in its place.
		sets.iFrameGen = sets.iFrameGen == FRAMEGEN_OccFGRetired ? FRAMEGEN_EchoFG   // OccFG's analysis, without its drawing
			: sets.iFrameGen == FRAMEGEN_OccFGv2Retired ? FRAMEGEN_OccFGv3
			: sets.iFrameGen == FRAMEGEN_OccRifeRetired ? FRAMEGEN_Occ3Rife : sets.iFrameGen;
	}
	// Between the last multiple of the film and the first rate there is nothing to ask for.
	if (!FrameGenTimes(sets.iFrameGenTarget) && !FrameGenRate(sets.iFrameGenTarget)) {
		sets.iFrameGenTarget = FRAMEGEN_TARGET_Screen;
	}

	// EchoFG's: what the list no longer offers is its Auto, and EchoStorm with the Edge Aegis
	// box that used to be beside it is the list's EchoStorm, Edge Aegis (WriteSettings).
	if (Read(OPT_MotionMade)) {
		sets.iMotionMade = discard<int>((int)dw, MOTION_MADE_Auto, MOTION_MADE_Auto, MOTION_MADE_COUNT - 1);
	}
	if (Read(OPT_MotionEdgeAegis)) {
		sets.bMotionEdgeAegis = !!dw;
	}
	if (sets.iMotionMade == MOTION_MADE_OpticalFlow || sets.iMotionMade == MOTION_MADE_Cleaned
			|| sets.iMotionMade == MOTION_MADE_Camera) {
		sets.iMotionMade = MOTION_MADE_Auto;
	}
	if (sets.iMotionMade == MOTION_MADE_EchoStorm && sets.bMotionEdgeAegis) {
		sets.iMotionMade = MOTION_MADE_EchoStormAegis;
	}
	sets.bMotionEdgeAegis = sets.iMotionMade == MOTION_MADE_EchoStormAegis;

#ifdef _WIN64
	ReadPath(key, OPT_DlssNRDllPath, sets.szDlssNRDllPath);
	ReadPath(key, OPT_DlssSRDllPath, sets.szDlssSRDllPath);
#endif
}

static void WriteSettings(CRegKey& key, const Settings_t& sets)
{
	Settings_t from = sets;   // the rows give a field that may be written, which sets is not
	for (const auto& row : kSettings) {
		if (IsHere(row)) {
			key.SetDWORDValue(row.name, row.box ? (DWORD)row.box(from) : (DWORD)row.number(from));
		}
	}

	key.SetDWORDValue(OPT_TextureFormat,          sets.iTexFormat);
	key.SetDWORDValue(OPT_HdrDoviToneMappingType, sets.iHdrDoviToneMappingType);
	key.SetDWORDValue(OPT_HdrCurveHighlightStart, sets.iHdrCurveHighlightStart);
	key.SetDWORDValue(OPT_HdrCurvePeakCap,        sets.iHdrCurvePeakCap);
	key.SetDWORDValue(OPT_FrameGen,               sets.iFrameGen);
	// For an older build, the one list DLSS had, from the two steps it served, and EchoFG's
	// EchoStorm, Edge Aegis as EchoStorm and the box it had then.
	const bool bEchoStormAegis = sets.iMotionMade == MOTION_MADE_EchoStormAegis;
	key.SetDWORDValue(OPT_MotionDlss,             sets.iMotionSR == MOTION_VEC_Raw && sets.iMotionNR == MOTION_VEC_Raw
		? MOTION_DLSS_Raw : MOTION_DLSS_Camera);
	key.SetDWORDValue(OPT_MotionMade,             bEchoStormAegis ? MOTION_MADE_EchoStorm : sets.iMotionMade);
	key.SetDWORDValue(OPT_MotionEdgeAegis,        bEchoStormAegis);
#ifdef _WIN64
	key.SetStringValue(OPT_DlssNRDllPath,         sets.szDlssNRDllPath);
	key.SetStringValue(OPT_DlssSRDllPath,         sets.szDlssSRDllPath);
#endif
}

// The settings are this renderer's own. The original is often on the same machine -- MPC-HC
// carries it in its MPCVR folder, MPC-BE installs it -- and a key shared with it was read
// by a renderer that knows none of the methods added to the lists here, which it set back
// to its defaults and wrote back so the first time its page was applied. The first time,
// the original's key is copied, settings and presets, and left as it is; a key of ours
// that exists, even empty, is never copied over (Reset_Settings.cmd leaves one).
static void TakeSettingsOver()
{
	CRegKey plus;
	if (ERROR_SUCCESS == plus.Open(HKEY_CURRENT_USER, OPT_REGKEY_VIDEORENDERER, KEY_READ)) {
		return;
	}
	CRegKey original;
	if (ERROR_SUCCESS != original.Open(HKEY_CURRENT_USER, OPT_REGKEY_ORIGINAL, KEY_READ)) {
		return;
	}
	// RegCopyTreeW wants every right on the key it copies into: with KEY_READ | KEY_WRITE
	// it is ERROR_ACCESS_DENIED and nothing is copied. A copy that fails takes its empty
	// key away again, or the defaults would stay for good; the next start tries again.
	if (ERROR_SUCCESS == plus.Create(HKEY_CURRENT_USER, OPT_REGKEY_VIDEORENDERER, REG_NONE, REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS)) {
		const LSTATUS ret = RegCopyTreeW(original, nullptr, plus);
		if (ret != ERROR_SUCCESS) {
			DLog(L"TakeSettingsOver() : the original's settings were not copied, error {}", ret);
			plus.Close();
			RegDeleteTreeW(HKEY_CURRENT_USER, OPT_REGKEY_VIDEORENDERER);
		}
	}
}

// Presets: ten keys beside the settings, each holding a whole Settings_t under
// the same names, the name the user gave it and the key that recalls it.
static std::wstring PresetKeyPath(int slot)
{
	return std::format(L"{}\\Presets\\{}", OPT_REGKEY_VIDEORENDERER, slot + 1);
}

// The presets the filter comes with (ShippedPresets.h). At a start, once: each in its slot if
// nothing was saved there and it has no name nor key, so that a user's own preset is never
// overwritten. The settings page's Default asks again for the slots in again, on Apply, and
// those are written whatever they hold. A key that another preset, the DLSS 5 NR toggle or
// the HDR curve's tune already answers is not taken: the hook can do one thing with a key.
static void ShipPresets(unsigned again, int toggleKey, int tuneKey)
{
	CRegKey plus;
	if (ERROR_SUCCESS != plus.Open(HKEY_CURRENT_USER, OPT_REGKEY_VIDEORENDERER, KEY_READ | KEY_WRITE)) {
		// No key of ours while the original's is there is a copy that failed, which the next
		// start tries again (TakeSettingsOver) as long as nothing makes ours in the meantime.
		CRegKey original;
		if (ERROR_SUCCESS == original.Open(HKEY_CURRENT_USER, OPT_REGKEY_ORIGINAL, KEY_READ)
				|| ERROR_SUCCESS != plus.Create(HKEY_CURRENT_USER, OPT_REGKEY_VIDEORENDERER)) {
			return;
		}
	}
	DWORD shipped = 0;
	if (!again && ERROR_SUCCESS == plus.QueryDWORDValue(OPT_ShippedPresets, shipped)
			&& shipped >= (DWORD)ShippedPresets::kVersion) {
		return;
	}

	bool bTaken[PRESET_COUNT] = {};
	int keys[PRESET_COUNT] = {};
	for (int slot = 0; slot < PRESET_COUNT; slot++) {
		CRegKey key;
		if (ERROR_SUCCESS != key.Open(HKEY_CURRENT_USER, PresetKeyPath(slot).c_str(), KEY_READ)) {
			continue;
		}
		DWORD dw = 0;
		if (ERROR_SUCCESS == key.QueryDWORDValue(L"Key", dw)) {
			keys[slot] = (int)(dw & PRESETKEY_Mask);
		}
		wchar_t name[64] = {};
		ULONG chars = (ULONG)std::size(name);
		const LONG named = key.QueryStringValue(L"Name", name, &chars);
		bTaken[slot] = (ERROR_SUCCESS == key.QueryDWORDValue(L"Saved", dw) && dw) || keys[slot]
			|| named == ERROR_MORE_DATA || (named == ERROR_SUCCESS && name[0]);
	}

	for (const auto& p : ShippedPresets::kPresets) {
		if (again ? !(again & (1u << p.slot)) : bTaken[p.slot]) {
			continue;
		}
		int vk = p.key;
		for (int slot = 0; slot < PRESET_COUNT; slot++) {
			if (slot != p.slot && keys[slot] == vk) {
				vk = 0;
			}
		}
		if (vk == toggleKey || vk == tuneKey) {
			vk = 0;
		}
		// Nothing left of what the slot held: the 32-bit filter writes no DLSS value, and one
		// left from an earlier preset would be the 64-bit filter's.
		RegDeleteTreeW(HKEY_CURRENT_USER, PresetKeyPath(p.slot).c_str());
		CRegKey key;
		if (ERROR_SUCCESS != key.Create(HKEY_CURRENT_USER, PresetKeyPath(p.slot).c_str())) {
			continue;
		}
		const Settings_t sets = ShippedPresets::SettingsOf(p);
		WriteSettings(key, sets);
#ifndef _WIN64
		key.SetDWORDValue(OPT_VPRTXVideoHDR, sets.bVPRTXVideoHDR);   // the 64-bit filter's to read
#endif
		key.SetDWORDValue(L"Saved", 1);
		key.SetStringValue(L"Name", p.name);
		key.SetDWORDValue(L"Key", (DWORD)vk);
		keys[p.slot] = vk;
	}
	plus.SetDWORDValue(OPT_ShippedPresets, ShippedPresets::kVersion);
}

// Every setting as the filter was last left, when it is made.
void CMpcVideoRenderer::ReadStoredSettings()
{
	TakeSettingsOver();
	CRegKey key;
	if (ERROR_SUCCESS == key.Open(HKEY_CURRENT_USER, OPT_REGKEY_VIDEORENDERER, KEY_READ)) {
		ReadSettings(key, m_Sets);
		// Upstream's registry-only tuning of the Measured method: read here and nowhere
		// else, never in a preset. The window and the floor are never written either;
		// the start over at a scene cut is on the HDR tab, and SaveSettings writes it.
		DWORD dw;
		if (ERROR_SUCCESS == key.QueryDWORDValue(OPT_SdrPeakWindowMs, dw)) {
			m_Sets.iSdrPeakWindowMs = discard<int>(dw, SDR_PEAK_WINDOW_DEF, SDR_PEAK_WINDOW_MIN, SDR_PEAK_WINDOW_MAX);
		}
		if (ERROR_SUCCESS == key.QueryDWORDValue(OPT_SdrPeakFloorNits, dw)) {
			m_Sets.iSdrPeakFloorNits = discard<int>(dw, SDR_PEAK_FLOOR_DEF, SDR_PEAK_FLOOR_MIN, SDR_PEAK_FLOOR_MAX);
		}
		if (ERROR_SUCCESS == key.QueryDWORDValue(OPT_SdrPeakSceneCuts, dw)) {
			m_Sets.bSdrPeakSceneCuts = !!dw;
		}
		// The HDR curve's tune key, as a preset's key: read here, written by SaveSettings, in
		// no preset.
		if (ERROR_SUCCESS == key.QueryDWORDValue(OPT_HdrCurveTuneKey, dw)) {
			m_Sets.iHdrCurveTuneKey = (dw & 0xFF) ? (int)(dw & PRESETKEY_Mask) : 0;
		}
	}
	ShipPresets(0, m_Sets.iDlssNRToggleKey, m_Sets.iHdrCurveTuneKey);
	ReadPresetKeys();
}

STDMETHODIMP CMpcVideoRenderer::SaveSettings()
{
	CRegKey key;
	if (ERROR_SUCCESS == key.Create(HKEY_CURRENT_USER, OPT_REGKEY_VIDEORENDERER)) {
		WriteSettings(key, m_Sets);
		// Here and not in WriteSettings, which writes the presets too: none carries them.
		key.SetDWORDValue(OPT_SdrPeakSceneCuts, m_Sets.bSdrPeakSceneCuts);
		key.SetDWORDValue(OPT_HdrCurveTuneKey, m_Sets.iHdrCurveTuneKey);
	}

	return S_OK;
}

// The settings page's Default, on Apply: one bit a slot (ShippedPresets.h).
void CMpcVideoRenderer::ShipPresetsAgain(unsigned slots)
{
	ShipPresets(slots & ShippedPresets::AllSlots(), m_Sets.iDlssNRToggleKey, m_Sets.iHdrCurveTuneKey);
	ReadPresetKeys();
	InstallToggleKeyHook();
}

// ---------------------------------------------------------------------------
// DLSS toggle key
//
// A thread-local WH_KEYBOARD hook on the thread that owns the video window, so
// it sees only that thread's input -- no system-wide hook. It swallows the one
// key it is bound to, F12 unless another was chosen, and passes everything else
// through untouched: the player keeps every other shortcut of its own. The presets'
// keys, the HDR curve's tune key and Ctrl+J, for the statistics, came to it since.
// ---------------------------------------------------------------------------

// What is held with a key, as PRESETKEY_*.
static int HeldKeys()
{
	return (GetKeyState(VK_SHIFT) < 0 ? PRESETKEY_Shift : 0)
	     | (GetKeyState(VK_CONTROL) < 0 ? PRESETKEY_Ctrl : 0)
	     | (GetKeyState(VK_MENU) < 0 ? PRESETKEY_Alt : 0);
}

// A caret means somebody is typing: a Shift+1 meant for a file name is not ours.
static bool SomebodyIsTyping()
{
	GUITHREADINFO gui = { sizeof(gui) };
	return GetGUIThreadInfo(GetCurrentThreadId(), &gui) && gui.hwndCaret;
}

// Whether the player has Ctrl+J for the statistics itself, and asks the filter for them
// ("statsEnable"): MPC-HC and MPC-BE, whose user may have given the key to something else. In any
// other player the filter takes it. A MPC under another name has it taken too, once all the same:
// the key goes no further than the hook.
static bool PlayerHasStatsKey()
{
	static const bool s_bHas = []() {
		wchar_t path[MAX_PATH] = {};
		GetModuleFileNameW(nullptr, path, MAX_PATH - 1);
		const wchar_t* slash = wcsrchr(path, L'\\');
		const wchar_t* name = slash ? slash + 1 : path;
		return !_wcsnicmp(name, L"mpc-hc", 6) || !_wcsnicmp(name, L"mpc-be", 6);
	}();
	return s_bHas;
}

// The key going down, and neither its repeats nor its release: those are swallowed with it.
static bool JustPressed(LPARAM lParam)
{
	return !(lParam & 0xC0000000);
}

LRESULT CALLBACK CMpcVideoRenderer::ToggleKeyProc(int code, WPARAM wParam, LPARAM lParam)
{
	CMpcVideoRenderer* pThis = g_pToggleKeyOwner;

	if (code == HC_ACTION && pThis && wParam) {
		const int vk = (int)wParam;

		// What is held with the key is only asked once a preset wants that key.
		int held = -1;
		for (int slot = 0; slot < PRESET_COUNT; slot++) {
			const int key = pThis->m_presetKeys[slot];
			if (!key || vk != (key & 0xFF)) {
				continue;
			}
			if (held < 0) {
				if (SomebodyIsTyping()) {
					break;
				}
				held = HeldKeys();
			}
			if ((vk | held) == key) {
				if (JustPressed(lParam)) {
					pThis->RecallPreset(slot);
				}
				return 1; // consumed, like the toggle key
			}
		}

		// The HDR curve's tune: its key with what is held, as a preset's. Pressed again while it
		// runs, it stops it (StartHdrTune). Before the toggle key, which answers whatever is held.
		const int tuneKey = pThis->m_Sets.iHdrCurveTuneKey;
		if (tuneKey && vk == (tuneKey & 0xFF) && !SomebodyIsTyping() && (vk | HeldKeys()) == tuneKey) {
			if (JustPressed(lParam)) {
				pThis->StartHdrTune(1);
			}
			return 1;
		}

		// The statistics, as MPC-HC has them, for a player that knows nothing of them. After the keys
		// above, which are somebody's choice.
		if (vk == 'J' && !PlayerHasStatsKey() && HeldKeys() == PRESETKEY_Ctrl && !SomebodyIsTyping()) {
			if (JustPressed(lParam)) {
				pThis->Flt_SetBool("statsEnable", !pThis->m_Sets.bShowStats);
			}
			return 1;
		}

		if (vk == pThis->m_Sets.iDlssNRToggleKey) {
			if (JustPressed(lParam)) {
				pThis->Flt_SetBool("dlssNR", !pThis->m_Sets.bDlssNR);
			}
			return 1; // consumed, so the player does not also act on it
		}
	}

	return CallNextHookEx(nullptr, code, wParam, lParam);
}

void CMpcVideoRenderer::ReadPresetKeys()
{
	for (int slot = 0; slot < PRESET_COUNT; slot++) {
		m_presetKeys[slot] = 0;
		GetPresetInfo(slot, nullptr, 0, &m_presetKeys[slot]);
	}
}

// A preset recalled by its key: applied as the page's Apply would, and kept as the
// settings in force so the next film starts with it.
void CMpcVideoRenderer::RecallPreset(int slot)
{
	Settings_t sets;
	if (S_OK != LoadPreset(slot, sets)) {
		return;
	}
	KeepOutOfPreset(sets, m_Sets);   // the statistics among them, up or not as they are

	// The name goes up before the settings go in. A film that is paused is drawn again
	// by the settings themselves and by nothing after: with the name posted afterwards
	// that picture went out without it, and the next recall showed the name of this
	// one -- or none, or the wrong one, as the redraws fell.
	wchar_t name[64] = {};
	GetPresetInfo(slot, name, (int)std::size(name), nullptr);
	// Under the renderer's lock, with its timer to take it down (PostNotice): the HDR curve's
	// tune posts notices from a thread of its own.
	PostNotice(name[0] ? std::format(L"Preset {}: {}", slot + 1, name) : std::format(L"Preset {}", slot + 1), 2500, false);
	SetSettings(sets);
	SaveSettings();

	// Paused, nothing draws the name unless asked.
	if (m_filterState != State_Running) {
		Redraw();
	}
}

void CALLBACK CMpcVideoRenderer::NoticeTimerProc(void* pParam, BOOLEAN)
{
	auto pThis = static_cast<CMpcVideoRenderer*>(pParam);
	if (pThis->m_filterState != State_Running) {
		pThis->Redraw();
	}
}

STDMETHODIMP CMpcVideoRenderer::SavePreset(int slot, const Settings_t& sets, LPCWSTR name, int vk)
{
	if (slot < 0 || slot >= PRESET_COUNT) {
		return E_INVALIDARG;
	}
	CRegKey key;
	if (ERROR_SUCCESS != key.Create(HKEY_CURRENT_USER, PresetKeyPath(slot).c_str())) {
		return E_FAIL;
	}
	WriteSettings(key, sets);
	key.SetDWORDValue(L"Saved", 1);
	key.Close();
	return SetPresetInfo(slot, name, vk);
}

STDMETHODIMP CMpcVideoRenderer::LoadPreset(int slot, Settings_t& sets)
{
	if (slot < 0 || slot >= PRESET_COUNT) {
		return E_INVALIDARG;
	}
	CRegKey key;
	DWORD saved = 0;
	if (ERROR_SUCCESS != key.Open(HKEY_CURRENT_USER, PresetKeyPath(slot).c_str(), KEY_READ)
			|| ERROR_SUCCESS != key.QueryDWORDValue(L"Saved", saved) || !saved) {
		return S_FALSE;   // nothing was ever saved here
	}
	sets.SetDefault();
	ReadSettings(key, sets);
	return S_OK;
}

STDMETHODIMP CMpcVideoRenderer::GetPresetInfo(int slot, LPWSTR name, int cchName, int* pVk)
{
	if (slot < 0 || slot >= PRESET_COUNT) {
		return E_INVALIDARG;
	}
	if (name && cchName > 0) {
		name[0] = 0;
	}
	if (pVk) {
		*pVk = 0;
	}
	CRegKey key;
	if (ERROR_SUCCESS != key.Open(HKEY_CURRENT_USER, PresetKeyPath(slot).c_str(), KEY_READ)) {
		return S_FALSE;
	}
	if (name && cchName > 0) {
		ULONG chars = (ULONG)cchName;
		if (ERROR_SUCCESS != key.QueryStringValue(L"Name", name, &chars)) {
			name[0] = 0;
		}
	}
	DWORD dw = 0;
	if (pVk && ERROR_SUCCESS == key.QueryDWORDValue(L"Key", dw)) {
		*pVk = (int)(dw & PRESETKEY_Mask);
	}
	DWORD saved = 0;
	return (ERROR_SUCCESS == key.QueryDWORDValue(L"Saved", saved) && saved) ? S_OK : S_FALSE;
}

STDMETHODIMP CMpcVideoRenderer::SetPresetInfo(int slot, LPCWSTR name, int vk)
{
	if (slot < 0 || slot >= PRESET_COUNT) {
		return E_INVALIDARG;
	}
	CRegKey key;
	if (ERROR_SUCCESS != key.Create(HKEY_CURRENT_USER, PresetKeyPath(slot).c_str())) {
		return E_FAIL;
	}
	key.SetStringValue(L"Name", name ? name : L"");
	key.SetDWORDValue(L"Key", (DWORD)(vk & PRESETKEY_Mask));
	key.Close();
	ReadPresetKeys();
	InstallToggleKeyHook();
	return S_OK;
}

void CMpcVideoRenderer::InstallToggleKeyHook()
{
	bool bAnyKey = m_Sets.iDlssNRToggleKey != 0 || m_Sets.iHdrCurveTuneKey != 0 || !PlayerHasStatsKey();
	for (const int vk : m_presetKeys) {
		bAnyKey = bAnyKey || vk != 0;
	}
	if (!bAnyKey) {
		RemoveToggleKeyHook();
		return;
	}

	// Keys arrive on the player's UI thread, which owns its main window -- not
	// necessarily the thread that called Init(). Hooking our own thread saw no
	// keystrokes at all, which is why the shortcut did nothing.
	HWND hTarget = m_hWndParentMain ? m_hWndParentMain
	             : (m_hWndParent ? m_hWndParent : m_hWndWindow);
	if (!hTarget) {
		return;
	}
	const DWORD dwThread = GetWindowThreadProcessId(hTarget, nullptr);
	if (!dwThread) {
		return;
	}
	if (m_hKeyboardHook && dwThread == m_dwHookedThread) {
		return;
	}

	RemoveToggleKeyHook();
	g_pToggleKeyOwner = this;
	m_hKeyboardHook = SetWindowsHookExW(WH_KEYBOARD, &CMpcVideoRenderer::ToggleKeyProc,
	                                    nullptr, dwThread);
	m_dwHookedThread = m_hKeyboardHook ? dwThread : 0;
	DLogIf(!m_hKeyboardHook, L"CMpcVideoRenderer::InstallToggleKeyHook() : failed on thread {}, error {}",
		dwThread, GetLastError());
}

void CMpcVideoRenderer::RemoveToggleKeyHook()
{
	if (m_hKeyboardHook) {
		UnhookWindowsHookEx(m_hKeyboardHook);
		m_hKeyboardHook = nullptr;
	}
	m_dwHookedThread = 0;
	if (g_pToggleKeyOwner == this) {
		g_pToggleKeyOwner = nullptr;
	}
}
