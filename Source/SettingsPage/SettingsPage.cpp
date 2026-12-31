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

#include "stdafx.h"
#include <commdlg.h>
#include "resource.h"
#include "Helper.h"
#include "../DX11Helper.h"
#include "../../Include/FilterInterfaces.h"
#include <uxtheme.h>
#include "SettingsPage.h"
#include "Greying.h"
#include "HostDialogTheme.h"
#include "../SettingsField.h"
#include "../HdrCurve.h"
#include "../ShippedPresets.h"
#include "../FrameGen/vfg/VfgGenerator.h"
#include "../FrameGen/rife/RifeGenerator.h"
#include "../FrameGen/ScreenRate.h"
#include "../DLSS/NgxRuntime.h"
#include "../DLSS/DlssNR.h"
#include "../DLSS/DlssSR.h"
#include <span>

#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "comctl32.lib")

// Combo boxes are addressed by window handle here rather than by dialog id,
// because the control is not a child of the page but of one of its sections.

static void Combo_AddData(HWND hCombo, LPCWSTR str, LONG_PTR data)
{
	if (!hCombo) {
		return;
	}
	const LRESULT index = SendMessageW(hCombo, CB_ADDSTRING, 0, (LPARAM)str);
	if (index != CB_ERR) {
		SendMessageW(hCombo, CB_SETITEMDATA, index, data);
	}
}

static LONG_PTR Combo_CurData(HWND hCombo)
{
	LRESULT value = hCombo ? SendMessageW(hCombo, CB_GETCURSEL, 0, 0) : CB_ERR;
	if (value != CB_ERR) {
		value = SendMessageW(hCombo, CB_GETITEMDATA, value, 0);
	}
	return value;
}

static void Combo_SelectData(HWND hCombo, LONG_PTR data)
{
	const LRESULT count = hCombo ? SendMessageW(hCombo, CB_GETCOUNT, 0, 0) : CB_ERR;
	for (LRESULT i = 0; count != CB_ERR && i < count; i++) {
		if (SendMessageW(hCombo, CB_GETITEMDATA, i, 0) == data) {
			SendMessageW(hCombo, CB_SETCURSEL, i, 0);
			break;
		}
	}
}

// The network strengths are stored x100 and shown as 1.00.
static std::wstring StrengthText(int value)
{
	return std::format(L"{:.2f}", (float)value / DLSSNR_STR_SCALE);
}

// The stabilizer is a plain 0..100, where 0 turns it off.
static std::wstring StabilizerText(int value)
{
	return value ? std::to_wstring(value) : std::wstring(L"Off");
}

// What Optical Flow divides the film's picture by, for every step that takes its motion; 1
// is the picture itself, 0 Auto, DLSSNR_FLOW_TWO_THIRDS two thirds of it. On the slider, 1/4, 1/3, 1/2,
// 2/3, Full and Auto from left to right: the fraction of the picture, which a bare 4 did
// not say. The notches are a table, since 2/3 came after the others and is saved as a
// value of its own: the order on the slider is not the order of the values.
static constexpr int s_FlowNotches[] = { 4, 3, 2, DLSSNR_FLOW_TWO_THIRDS, 1, DLSSNR_FLOW_AUTO };

static std::wstring FlowDividerText(int divider)
{
	if (divider == DLSSNR_FLOW_TWO_THIRDS) {
		return L"2/3";
	}
	return divider > 1 ? std::format(L"1/{}", divider) : std::wstring(divider ? L"Full" : L"Auto");
}

// DLSS 5 NR's working size, per cent of the picture's, and Auto at the right end as above.
static constexpr int s_ScaleNotches[] = { 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100, DLSSNR_SCALE_AUTO };
static_assert(s_ScaleNotches[0] == DLSSNR_SCALE_MIN && s_ScaleNotches[1] == DLSSNR_SCALE_MIN + DLSSNR_SCALE_STEP
	&& s_ScaleNotches[std::size(s_ScaleNotches) - 2] == DLSSNR_SCALE_MAX);

static std::wstring ScaleText(int value)
{
	return value == DLSSNR_SCALE_AUTO ? std::wstring(L"Auto") : std::format(L"{}%", value);
}

// A value's notch; for one that has none, written by hand in the registry, the nearest there is.
static int NotchPos(const std::span<const int> notches, const int value)
{
	const auto at = std::min_element(notches.begin(), notches.end(), [value](const int a, const int b) { return std::abs(a - value) < std::abs(b - value); });
	return (int)(at - notches.begin());
}

static int NotchAt(const std::span<const int> notches, const int pos)
{
	return notches[std::clamp(pos, 0, (int)notches.size() - 1)];
}

// The video delay goes both ways, so it says which.
static std::wstring DelayText(int ms)
{
	return ms ? std::format(L"{:+} ms", ms) : std::wstring(L"0 ms");
}

static std::wstring NumberText(int value)
{
	return std::to_wstring(value);
}

static std::wstring PercentText(int value)
{
	return std::format(L"{}%", value);
}

static std::wstring GrainText(int value)
{
	return value ? std::to_wstring(value) : L"Off";
}

static std::wstring PixelsText(int value)
{
	return std::format(L"{} px", value);
}

// ---------------------------------------------------------------- the controls
//
// The field each control shows and sets, one table a kind of control. SetControls and
// OnSectionMessage both walk them: written out in each, a pair missing in the first showed the
// wrong value, and one missing in the second did nothing. By hand in both are the controls
// that are more than a field: two boxes for the cadence slips, one list for the HDR output's
// two fields, the bit depth, the HDR curve's values and preset, and the keys.
//
// bEnables: the control decides whether others still serve.

struct Box {
	int id;
	BoolField field;
	bool bEnables;
};
static constexpr Box g_boxes[] = {
	{ IDC_CHECK1,                 BOOL_FIELD(bUseD3D11),            true  },
	{ IDC_CHECK2,                 BOOL_FIELD(bShowStats),           false },
	{ IDC_CHECK3,                 BOOL_FIELD(bDeintDouble),         false },
	{ IDC_CHECK4,                 BOOL_FIELD(VPFmts.bOther),        true  },
	{ IDC_CHECK5,                 BOOL_FIELD(bVPScaling),           true  },
	{ IDC_CHECK7,                 BOOL_FIELD(VPFmts.bNV12),         true  },
	{ IDC_CHECK8,                 BOOL_FIELD(VPFmts.bP01x),         true  },
	{ IDC_CHECK9,                 BOOL_FIELD(VPFmts.bYUY2),         true  },
	{ IDC_CHECK10,                BOOL_FIELD(bUseDither),           true  },
	{ IDC_DITHER_MOVING,          BOOL_FIELD(bDitherMoving),        false },
	{ IDC_DEBAND,                 BOOL_FIELD(bDeband),              true  },
	{ IDC_HIDE_LOGO,              BOOL_FIELD(bHideLogo),            true  },
	{ IDC_CHECK11,                BOOL_FIELD(bExclusiveFS),         false },
	{ IDC_CHECK13,                BOOL_FIELD(bAdjustPresentTime),   false },
	{ IDC_CHECK14,                BOOL_FIELD(bConvertToSdr),        true  },
	{ IDC_CHECK15,                BOOL_FIELD(bVBlankBeforePresent), false },
	{ IDC_CHECK16,                BOOL_FIELD(bReinitByDisplay),     false },
	{ IDC_CHECK17,                BOOL_FIELD(bDeintBlend),          false },
	{ IDC_CHECK18,                BOOL_FIELD(bHdrPreferDoVi),       false },
	{ IDC_CHECK19,                BOOL_FIELD(bVPRTXVideoHDR),       false },
	{ IDC_CHECK20,                BOOL_FIELD(bHdrLocalMeasurePeak), true  },
	{ IDC_SDR_PEAK_CUTS,          BOOL_FIELD(bSdrPeakSceneCuts),    false },
	{ IDC_DLSSNR_ENABLE,          BOOL_FIELD(bDlssNR),              true  },
	{ IDC_CHECK21,                BOOL_FIELD(bDlssNRAutoMask),      true  },   // Skin detail follows it
	{ IDC_CHECK23,                BOOL_FIELD(bDlssNRAfterUpscale),  true  },   // the cleaner's order follows it
	{ IDC_CHECK25,                BOOL_FIELD(bDlssSR),              true  },
	{ IDC_CHECK28,                BOOL_FIELD(bDlssSRDlaa),          false },
	{ IDC_DLAA_AFTER,             BOOL_FIELD(bDlaaAfterScaling),    true  },
	{ IDC_DLAA_AFTER_NR,          BOOL_FIELD(bDlaaAfterNR),         false },
	{ IDC_HDRCURVE_ENABLE,        BOOL_FIELD(bHdrCurve),            true  },
	{ IDC_CHECK29,                BOOL_FIELD(bUpscalingSmall),      true  },
	{ IDC_CHECK26,                BOOL_FIELD(bDlssRenderAhead),     true  },
	{ IDC_CHECK27,                BOOL_FIELD(bVPReplaceChroma),     true  },
	{ IDC_SWAPCHAIN_RENEW,        BOOL_FIELD(bSwapChainRenew),      false },
	{ IDC_MOTION_EDGE_AEGIS_HALF, BOOL_FIELD(bMotionEdgeAegisHalf), false },
};

// bPosition: the selected position is the value that gets saved, so the order of such a list
// must never change: it is what the registry holds. The others carry their value as item
// data and can be ordered freely (FillCombos).
struct List {
	int id;
	IntField field;
	bool bPosition;
	bool bEnables;
};
static constexpr List g_lists[] = {
	{ IDC_COMBO4,          INT_FIELD(iSwapEffect),             true,  false },
	{ IDC_COMBO6,          INT_FIELD(iResizeStats),            true,  false },
	{ IDC_COMBO7,          INT_FIELD(iHdrToggleDisplay),       true,  false },
	{ IDC_COMBO8,          INT_FIELD(iVPSuperRes),             true,  true  },   // the artifact removal steps aside for it
	{ IDC_COMBO9,          INT_FIELD(iVPDeinterlacing),        true,  true  },   // doubling the frame rate follows it
	{ IDC_SHARPEN,         INT_FIELD(iSharpen),                true,  true  },
	{ IDC_COMBO2,          INT_FIELD(iUpscaling),              false, false },
	{ IDC_COMBO3,          INT_FIELD(iDownscaling),            false, false },
	{ IDC_COMBO16,         INT_FIELD(iUpscalingSmall),         false, false },
	{ IDC_COMBO5,          INT_FIELD(iChromaScaling),          false, false },
	{ IDC_COMBO11,         INT_FIELD(iDlssNRStyle),            false, false },
	{ IDC_COMBO12,         INT_FIELD(iDlssNRPreset),           false, false },
	{ IDC_COMBO13,         INT_FIELD(iDlssNRToggleKey),        false, false },
	{ IDC_COMBO15,         INT_FIELD(iDlssSRPreset),           false, false },
	{ IDC_DLAA_PLACE,      INT_FIELD(iDlaaPlace),              false, true  },   // the order after DLSS 5 NR follows it
	{ IDC_DLAA_PRESET,     INT_FIELD(iDlaaPreset),             false, false },
	{ IDC_COMBO_DVTM,      INT_FIELD(iHdrDoviToneMappingType), false, false },
	{ IDC_COMBO_SDRTM,     INT_FIELD(iSdrToneMappingType),     false, true  },
	{ IDC_DEBLOCK,         INT_FIELD(iDeblock),                false, true  },
	{ IDC_FRAMEGEN,        INT_FIELD(iFrameGen),               false, true  },   // the hiccup boxes follow it
	{ IDC_FRAMEGEN_TARGET, INT_FIELD(iFrameGenTarget),         false, true  },   // the note beside it
	{ IDC_FRAMEGEN_VFG,    INT_FIELD(iFrameGenVfgQuality),     false, false },
	{ IDC_MOTION_DLSS,     INT_FIELD(iMotionSR),               false, false },
	{ IDC_MOTION_NR,       INT_FIELD(iMotionNR),               false, false },
	{ IDC_MOTION_DLAA,     INT_FIELD(iMotionDlaa),             false, false },
	{ IDC_MOTION_MADE,     INT_FIELD(iMotionMade),             false, true  },   // Edge Aegis follows it
};

// The sliders' ranges and tics are in the setting's own values, step being what one position
// is worth. bLive: applied as it is dragged, because it is set by eye or by ear with the film
// playing. The DLSS ones are not: a settings round-trip per pixel of travel would recreate
// state on every mouse move.
constexpr int kNoTic = INT_MIN;
struct Slider {
	int id;
	int idText;        // where its value is said, 0 for nowhere
	IntField field;
	int step;          // 0: the slider's own notches (Notches)
	int lo, hi, tic;
	int page;          // positions a click beside the thumb moves; 0: that and the arrow keys as they come
	std::wstring (*say)(int value);
	bool bLive;
	bool bEnables;
};
static constexpr Slider g_sliders[] = {
	{ IDC_SHARPEN_LEVEL,     IDC_SHARPEN_LEVEL_TEXT,     INT_FIELD(iSharpenLevel),         1, SHARPEN_LEVEL_MIN, SHARPEN_LEVEL_MAX, 1, 1, NumberText, false, false },
	{ IDC_DEBLOCK_LEVEL,     IDC_DEBLOCK_LEVEL_TEXT,     INT_FIELD(iDeblockLevel),         1, CLEAN_LEVEL_MIN, CLEAN_LEVEL_MAX, 1, 1, NumberText, false, false },
	{ IDC_DEBAND_LEVEL,      IDC_DEBAND_LEVEL_TEXT,      INT_FIELD(iDebandLevel),          1, CLEAN_LEVEL_MIN, CLEAN_LEVEL_MAX, 1, 1, NumberText, false, false },
	{ IDC_CLEAN_GRAIN,       IDC_CLEAN_GRAIN_TEXT,       INT_FIELD(iCleanGrain),           1, 0, CLEAN_LEVEL_MAX, 3, 1, GrainText, false, false },
	{ IDC_LOGO_MARGIN,       IDC_LOGO_MARGIN_TEXT,       INT_FIELD(iLogoMargin),           1, LOGO_MARGIN_MIN, LOGO_MARGIN_MAX, 1, 1, PixelsText, false, false },
	{ IDC_SLIDER1,           0,                          INT_FIELD(iHdrOsdBrightness),     1, 0, 2, 1, 0, nullptr, false, false },
	{ IDC_SLIDER2,           IDC_EDIT1,                  INT_FIELD(iSDRDisplayNits),       SDR_NITS_STEP, SDR_NITS_MIN, SDR_NITS_MAX, SDR_NITS_DEF, 5, NumberText, true, false },
	{ IDC_HDRCURVE_STRENGTH, IDC_HDRCURVE_STRENGTH_TEXT, INT_FIELD(iHdrCurveStrength),     1, HdrCurve::kStrengthMin, HdrCurve::kStrengthMax, HdrCurve::kStrengthDef, 10, PercentText, true, false },
	{ IDC_SLIDER8,           IDC_EDIT10,                 INT_FIELD(iVideoDelay),           VIDEO_DELAY_STEP, VIDEO_DELAY_MIN, VIDEO_DELAY_MAX, 0, 5, DelayText, true, false },
	{ IDC_SLIDER3,           IDC_EDIT3,                  INT_FIELD(iDlssNRIntensity),      1, DLSSNR_STR_MIN, DLSSNR_STR_MAX, DLSSNR_STR_DEF, 10, StrengthText, false, false },
	{ IDC_SLIDER4,           IDC_EDIT4,                  INT_FIELD(iDlssNRLocalTone),      1, DLSSNR_STR_MIN, DLSSNR_STR_MAX, DLSSNR_STR_DEF, 10, StrengthText, false, false },
	{ IDC_SLIDER5,           IDC_EDIT5,                  INT_FIELD(iDlssNRLocalStructure), 1, DLSSNR_STR_MIN, DLSSNR_STR_MAX, DLSSNR_STR_DEF, 10, StrengthText, false, false },
	{ IDC_SLIDER6,           IDC_EDIT6,                  INT_FIELD(iDlssNRSkinStructure),  1, DLSSNR_SKIN_MIN, DLSSNR_STR_MAX, DLSSNR_STR_DEF, 10, StrengthText, false, false },
	{ IDC_SLIDER7,           IDC_EDIT8,                  INT_FIELD(iDlssNRStabilizer),     1, DLSSNR_STAB_MIN, DLSSNR_STAB_MAX, kNoTic, 10, StabilizerText, false, true },
	{ IDC_SLIDER9,           IDC_EDIT11,                 INT_FIELD(iDlssNRWorkingScale),   0, s_ScaleNotches[0], DLSSNR_SCALE_AUTO, kNoTic, 1, ScaleText, false, false },
	{ IDC_SLIDER10,          IDC_EDIT12,                 INT_FIELD(iDlssNRFlowDivider),    0, s_FlowNotches[0], DLSSNR_FLOW_AUTO, kNoTic, 1, FlowDividerText, false, false },
};

static std::span<const int> Notches(const Slider& s)
{
	return s.id == IDC_SLIDER9 ? std::span<const int>(s_ScaleNotches) : std::span<const int>(s_FlowNotches);
}

static int SliderPos(const Slider& s, int value)
{
	return s.step ? value / s.step : NotchPos(Notches(s), value);
}

static int SliderValue(const Slider& s, int pos)
{
	return s.step ? pos * s.step : NotchAt(Notches(s), pos);
}

static HWND CreateHintWindow(HWND parent, int timePop)
{
	HWND hhint = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASS, nullptr,
		WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT,
		CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, parent, nullptr, nullptr, nullptr);

	::SetWindowPos(hhint, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
	SendMessageW(hhint, TTM_SETDELAYTIME, TTDT_AUTOPOP, MAKELONG(timePop, 0));
	SendMessageW(hhint, TTM_SETDELAYTIME, TTDT_INITIAL, MAKELONG(70, 0));
	SendMessageW(hhint, TTM_SETDELAYTIME, TTDT_RESHOW, MAKELONG(7, 0));

	// 470 pixels at 100 %. The text grows with the screen's scaling, and a width that does not makes a column
	// of three or four words of every hint on a television at 225 %.
	int dpi = 96;
	if (HDC hdc = ::GetDC(parent)) {
		dpi = GetDeviceCaps(hdc, LOGPIXELSX);
		::ReleaseDC(parent, hdc);
	}
	SendMessageW(hhint, TTM_SETMAXTIPWIDTH, 0, MulDiv(470, dpi, 96));
	return hhint;
}

// What the list on the left offers, in the order the picture goes through them.
static const struct {
	int section;
	int dialogId;
	const wchar_t* name;
} g_sections[] = {
	{ CVRSettingsPPage::SECTION_Source,  IDD_SECTION_SOURCE,  L"Source"       },
	{ CVRSettingsPPage::SECTION_Chroma,  IDD_SECTION_CHROMA,  L"Chroma"       },
	{ CVRSettingsPPage::SECTION_Scaling, IDD_SECTION_SCALING, L"Scaling"      },
	{ CVRSettingsPPage::SECTION_Detail,  IDD_SECTION_DETAIL,  L"Detail"       },
	{ CVRSettingsPPage::SECTION_DlssNR,  IDD_SECTION_DLSSNR,  L"DLSS 5 NR"    },
	{ CVRSettingsPPage::SECTION_Hdr,     IDD_SECTION_HDR,     L"HDR"          },
	{ CVRSettingsPPage::SECTION_HdrCurve, IDD_SECTION_HDRCURVE, L"HDR curve"  },
	{ CVRSettingsPPage::SECTION_FrameGen, IDD_SECTION_FRAMEGEN, L"Frame generation" },
	{ CVRSettingsPPage::SECTION_Present, IDD_SECTION_PRESENT, L"Presentation" },
	{ CVRSettingsPPage::SECTION_Presets, IDD_SECTION_PRESETS, L"Presets"      },
};


// Which section was being looked at when the page was last closed. It lives
// beside the settings but is not one of them: Settings_t is append-only and
// shared with upstream, and where the user had scrolled to is nobody's setting.
// The filter's own key (OPT_REGKEY_VIDEORENDERER in VideoRendererSettings.cpp).
static const wchar_t* const kRegKey = L"Software\\MPC-BE Filters\\MPC Video Renderer Plus";
static const wchar_t* const kRegSection = L"SettingsPageSection";

static int LastSectionLookedAt()
{
	DWORD value = 0;
	DWORD size = sizeof(value);
	if (RegGetValueW(HKEY_CURRENT_USER, kRegKey, kRegSection, RRF_RT_REG_DWORD,
			nullptr, &value, &size) == ERROR_SUCCESS) {
		return (int)value;
	}
	return 0;
}

static void RememberSection(int section)
{
	const DWORD value = (DWORD)section;
	RegSetKeyValueW(HKEY_CURRENT_USER, kRegKey, kRegSection, REG_DWORD, &value, sizeof(value));
}

// What each option does, then what it needs. A tooltip that has to be read twice is one nobody
// reads: the reasoning is in README-DLSS5.md. Where a list offers several methods, one line each:
// what it is for, and the GPU's time a picture on the RTX 4060, from the reference report
// (baseline/run_all_report.txt) and, for the frame generation, FG_BENCH.md. What greys an option
// is not said where the page greys it already.
static const struct { int id; const wchar_t* text; } g_hints[] = {
	// The page
	{ IDC_BUTTON1,
		L"Restores the default settings of every tab, and presets 8 to 10 as the filter ships them.\n"
		"Kept: the DLSS 5 NR tab, which has its own Default button, DLSS SR, the Picture cleaner, the "
		"HDR curve's tune key and presets 1 to 7." },

	// Source
	{ IDC_CHECK1,
		L"Renders with Direct3D 11 instead of Direct3D 9. Recommended: DLSS, the neural upscalers, "
		"sharpening, HDR output, frame generation and Render ahead need it.\n"
		"On Windows 7, the GPU video processor is not available with it." },
	{ IDC_COMBO1,
		L"Precision the renderer works in.\n"
		"Auto: 8-bit for 8-bit video, 10-bit above, 16-bit float for HDR output.\n"
		"DLSS 5 NR always works in 16-bit float. RTX Video HDR does not run in 8-bit." },
	{ IDC_STATIC1,
		L"Formats converted by the GPU's video processor. Hardware deinterlacing, Video Super "
		"Resolution and RTX Video HDR only work on formats ticked here.\n"
		"Unticked: converted and resized by the shaders, with the methods of the Chroma and Scaling "
		"tabs." },
	{ IDC_CHECK7,
		L"8-bit 4:2:0: most 8-bit video." },
	{ IDC_CHECK8,
		L"10 and 16-bit 4:2:0: 10-bit video, most HDR included." },
	{ IDC_CHECK9,
		L"8-bit 4:2:2." },
	{ IDC_CHECK4,
		L"Every other format the video processor accepts." },
	{ IDC_COMBO9,
		L"Deinterlacing by the GPU video processor, for the formats ticked in its box.\n"
		"With future frames: a workaround for some drivers, only if interlaced video judders." },
	{ IDC_CHECK3,
		L"Shows one picture per field: 50i plays as 50p instead of 25p. Smoother, with twice the "
		"pictures to process." },
	{ IDC_CHECK17,
		L"For interlaced 4:2:0 video converted by the shaders: blends the two fields, which hides the "
		"combing but softens the picture. No effect on progressive video." },

	// Chroma
	{ IDC_COMBO5,
		L"Rebuilds the colour at full resolution where the shaders convert the video: formats unticked "
		"on the Source tab, Dolby Vision, or with the box below.\n"
		"Best first, as measured on film. EWA Lanczos Sharp, the default, is recommended; RAVU-zoom is "
		"the best on animation.\n"
		"On 4:2:2 video or with Direct3D 9, Catmull-Rom replaces all but Bilinear and Nearest-neighbor." },
	{ IDC_CHECK27,
		L"The shaders rebuild the colour with the method above, and the video processor does the rest "
		"as usual. Better colour detail, most visible on 10-bit video.\n"
		"Progressive 4:2:0 and 4:2:2 video only." },

	// Scaling
	{ IDC_CHECK5,
		L"The GPU video processor resizes the picture instead of the Upscaling and Downscaling methods "
		"below. Faster, lower quality. Video Super Resolution needs it.\n"
		"DLSS SR, when on, still does the enlarging. A film played in Dolby Vision is always resized "
		"by the shaders." },
	{ IDC_COMBO8,
		L"The driver's Video Super Resolution (NVIDIA RTX, Intel): sharpens and cleans the picture as "
		"the video processor resizes it, for sources up to the chosen size.\n"
		"On those films, it replaces Deblocking and Debanding. After DLSS 5 NR or the Picture cleaner, "
		"it halves the colour resolution again.\n"
		"Needs Windows 10, the 64-bit filter and every format ticked on the Source tab." },
	{ IDC_COMBO2,
		L"Enlarges the picture where the shaders resize it. Best first, as measured on film.\n"
		"\n"
		"ArtCNN: also cleans grain and compression. 6.3 ms.\n"
		"Anime4K: made for animation. 1.6 ms.\n"
		"RAVU-zoom: good on any film. 3.1 ms.\n"
		"FSRCNNX 16: the most faithful on a clean film. 5.3 ms.\n"
		"FSRCNNX 8: close to it, lighter. 2.2 ms.\n"
		"The others: classic filters, under 1 ms.\n"
		"\n"
		"Times: GPU time from 1080p to 4K on an RTX 4060. AR: less ringing round edges." },
	{ IDC_CHECK29,
		L"Under 5% of enlargement, a neural upscaler costs as much as ever for no visible gain: the "
		"method below replaces it." },
	{ IDC_COMBO16,
		L"Method for enlargements under 5%. A classic filter is enough: Catmull-Rom, Lanczos or Jinc2m." },
	{ IDC_COMBO3,
		L"Reduces the picture where the shaders resize it. Best first, as measured on film: Lanczos and "
		"Spline36 are very close; Bicubic sharp adds contrast and rings the most." },
	{ IDC_CHECK25,
		L"NVIDIA DLSS Super Resolution (DLSS SR) enlarges the picture instead of the video processor or "
		"the Upscaling method, up to 4 times, and cleans grain and compression noise.\n"
		"1080p to 4K: 5.8 ms a picture on an RTX 4060.\n"
		"Not together with the Picture cleaner (Detail tab). Needs an RTX card, the 64-bit filter and "
		"nvngx_dlss.dll." },
	{ IDC_CHECK28,
		L"Also runs DLSS on a picture shown at its own size, to clean it: a 4K film on a 4K screen. "
		"Games call this DLAA. A picture larger than the screen is reduced first.\n"
		"4K: 4.4 ms a picture on an RTX 4060." },
	{ IDC_COMBO15,
		L"DLSS model used by DLSS SR. Auto: DLSS chooses it for the enlargement." },
	{ IDC_EDIT9,
		L"Path to nvngx_dlss.dll, or to its folder. Empty: looked for beside the filter, in its dlss "
		"folder, then one and two folders up." },
	{ IDC_BUTTON4,
		L"Browse for nvngx_dlss.dll." },

	// Detail
	{ IDC_SHARPEN,
		L"Sharpens the picture after the resizing.\n"
		"\n"
		"Adaptive-Sharpen: does not amplify grain. 4K 1.3 ms.\n"
		"Unsharp + Clamp: the least ringing on clean video. 4K 0.4 ms.\n"
		"AMD CAS: between the two. 4K 0.4 ms.\n"
		"\n"
		"Times: GPU time a picture on an RTX 4060." },
	{ IDC_SHARPEN_LEVEL,
		L"1 to 5, the same amount of sharpening with every method. 3 is recommended; 4 and 5 go beyond "
		"the original detail." },
	{ IDC_CHECK10,
		L"Adds a very fine noise so that skies and fades to black show no banding. Negligible cost: "
		"leave it on." },
	{ IDC_DITHER_MOVING,
		L"Moves that noise with every picture: gradients look smoother, with no fixed pattern. On a "
		"still picture, it can be seen moving up close." },
	{ IDC_DEBLOCK,
		L"Removes the blocks and flat patches that strong compression leaves.\n"
		"\n"
		"Neural Deblock: for every codec, HEVC, H.264 and AV1 included. Cleans best and keeps detail. "
		"1080p 3.0 ms, 4K 9.6 ms.\n"
		"Grid Deblock: for DVD, XviD and DivX. Only touches the edges of 8x8 blocks, and nothing where "
		"there are none. 1080p 0.3 ms, 4K 1.0 ms.\n"
		"PP7: softens the whole picture. 1080p 0.3 ms, 4K 1.1 ms.\n"
		"SPP: softens it more. 1080p 0.9 ms, 4K 3.4 ms.\n"
		"\n"
		"Times: GPU time a picture on an RTX 4060." },
	{ IDC_DEBLOCK_LEVEL,
		L"1 to 5, to match how damaged the video is. 3 suits most. With PP7 and SPP, higher levels also "
		"remove fine detail." },
	{ IDC_DEBAND,
		L"Smooths the steps that compression leaves in skies, walls and fades. Edges and detail are "
		"kept. Very light." },
	{ IDC_DEBAND_LEVEL,
		L"1 to 5. Raise it until the bands are gone; too high flattens soft shading." },
	{ IDC_CLEAN_GRAIN,
		L"Adds a fine film grain where Deblocking or Debanding left the picture too smooth, and nowhere "
		"else. Very light.\n"
		"1: barely visible. 3: about like RTX Video Super Resolution. 5: strong." },
	{ IDC_DLAA_AFTER,
		L"Cleans the picture with NVIDIA DLSS (DLAA), without resizing it: grain, compression noise, "
		"jagged edges.\n"
		"1080p 1.3 ms, 4K 4.4 ms a picture on an RTX 4060.\n"
		"Not together with DLSS SR (Scaling tab), whose DLL it uses. Needs an RTX card and the 64-bit "
		"filter." },
	{ IDC_DLAA_PLACE,
		L"After scaling, recommended: at the size shown. Cleans film grain best.\n"
		"Before scaling: at the film's own size. Lighter when the film is smaller than the screen." },
	{ IDC_DLAA_PRESET,
		L"DLSS model used by the Picture cleaner. Auto: DLSS chooses it." },
	{ IDC_DLAA_AFTER_NR,
		L"Runs the cleaner after DLSS 5 NR instead of before it. Only where both run on the same side "
		"of the resizing." },
	{ IDC_HIDE_LOGO,
		L"Hides a TV channel's logo. Each logo found is kept, and hidden again on later films of the "
		"same size.\n"
		"Progressive 4:2:0 video. Works with Video Super Resolution too." },
	{ IDC_LOGO_MARGIN,
		L"Pixels hidden round the logo. Raise it if a faint outline still shows; larger patches show on "
		"a detailed background. 1 is recommended." },
	{ IDC_LOGO_FIND,
		L"Looks for the logo on the film playing: found in about 15 seconds, hidden from about 30, best "
		"after two minutes. Takes effect at once, without Apply." },
	{ IDC_LOGO_FORGET,
		L"Forgets every logo kept, and stops hiding the one on screen." },
	{ IDC_LOGO_LIST,
		L"Logos kept for films of this size, the last used first. Auto: recognised by itself. Choose "
		"one to hide it now." },

	// DLSS 5 NR
	{ IDC_DLSSNR_ENABLE,
		L"NVIDIA's network rebuilds detail, texture and local contrast on every picture. It does not "
		"resize it.\n"
		"1080p 15 ms, 4K 61 ms a picture on an RTX 4060: see Working size.\n"
		"Needs nvngx_dlssnr.dll and several hundred MB of video memory." },
	{ IDC_CHECK23,
		L"Runs the network on the resized picture instead of the film's own. Much heavier when "
		"enlarging: from 1080p to 4K, four times the pixels." },
	{ IDC_COMBO13,
		L"Switches DLSS 5 NR on and off during playback. The player no longer receives this key." },
	{ IDC_EDIT7,
		L"Path to nvngx_dlssnr.dll, or to its folder. Empty: looked for beside the filter, in its dlss "
		"folder, then one and two folders up." },
	{ IDC_BUTTON2,
		L"Browse for nvngx_dlssnr.dll." },
	{ IDC_SLIDER7,
		L"Keeps the network's changes steady from one picture to the next, so that the picture does not "
		"shimmer. 100 is recommended; 0 turns it off." },
	{ IDC_COMBO11,
		L"Look the network aims for. Default is recommended; Natural and Cinematic are NVIDIA's other "
		"styles." },
	{ IDC_COMBO12,
		L"No effect with the current DLL, which holds a single network." },
	{ IDC_CHECK21,
		L"The network finds skin (faces, hands) by itself: Skin detail applies there, Detail everywhere "
		"else. Recommended." },
	{ IDC_SLIDER3,
		L"Overall strength of the effect. 1.00: the network's own result; above, its changes are "
		"amplified." },
	{ IDC_SLIDER4,
		L"Local contrast added by the network. Low values are recommended." },
	{ IDC_SLIDER5,
		L"Fine detail added by the network. Low values are recommended." },
	{ IDC_SLIDER6,
		L"Fine detail added on skin (faces, hands). Needs Auto mask." },
	{ IDC_SLIDER9,
		L"Size the network works at. Smaller is much faster: a 4K picture takes 61 ms at 100%, 15 ms at "
		"50%, on an RTX 4060. The picture keeps its own resolution.\n"
		"Auto, recommended: the largest size this card can keep up with, found in the film's first "
		"seconds (100% without Render ahead)." },
	{ IDC_BUTTON3,
		L"Restores the default tuning of this tab, of DLSS SR (Scaling tab) and of the Picture cleaner "
		"(Detail tab).\n"
		"Kept: what is switched on, where the cleaner runs, the toggle key and the DLL paths." },

	// HDR
	{ IDC_CHECK18,
		L"For files with both Dolby Vision and an HDR10 or HLG layer: plays the Dolby Vision layer. The "
		"shaders then do everything: no video processor, no Video Super Resolution.\n"
		"Off: plays the HDR10 or HLG layer." },
	{ IDC_COMBO10,
		L"Passthrough: HDR sent unchanged, the display tone maps it.\n"
		"Tone map: HDR fitted to the display's peak below. Spline and BT.2390 keep the brightness of "
		"ordinary white; ACES darkens it.\n"
		"Off (SDR): converted to SDR, as set on the right.\n"
		"HDR output needs an HDR display with Windows HDR on." },
	{ IDC_CHECK20,
		L"The tone mapping uses the peak brightness measured on the picture instead of the one the file "
		"gives. For files whose metadata is missing or wrong." },
	{ IDC_COMBO_DVTM,
		L"Tone mapping of Dolby Vision video.\n"
		"ST 2094-10: Dolby Vision's own curve, scene by scene.\n"
		"Same as HDR: the tone map chosen above." },
	{ IDC_EDIT_DISPLAYMAX,
		L"Your display's real peak brightness, in nits (100 to 10000). Used by the tone mapping and by "
		"the HDR curve's presets." },
	{ IDC_COMBO7,
		L"Lets the filter switch Windows HDR on when an HDR video starts. 'On/off' also switches it "
		"back off afterwards.\n"
		"RTX Video HDR does not switch it on: it needs Windows HDR on already." },
	{ IDC_SLIDER1,
		L"Brightness of subtitles, the player's messages and the statistics over an HDR picture: about "
		"100, 200 or 330 nits." },
	{ IDC_CHECK19,
		L"The NVIDIA driver turns SDR video into HDR. The statistics show a star (*) when it runs.\n"
		"Needs an RTX card, the 64-bit filter, RTX Video HDR on in the NVIDIA app, Windows HDR on, HDR "
		"output on Passthrough or a tone map, a bit depth other than 8-bit and a format ticked on the "
		"Source tab." },
	{ IDC_CHECK14,
		L"Converts HDR video to SDR when it is not output in HDR, so that it does not look washed out." },
	{ IDC_COMBO_SDRTM,
		L"Fixed: one curve for every video.\n"
		"Metadata: a curve made for the peak brightness the file gives.\n"
		"Measured: a curve made for the peak measured on the picture. Same as Metadata on HLG and "
		"Dolby Vision." },
	{ IDC_SLIDER2,
		L"Target brightness of that conversion, in nits (25 to 400). Applies as you drag." },
	{ IDC_SDR_PEAK_CUTS,
		L"The peak measured by Measured peak, or by the Measured method on the right, is smoothed over "
		"three seconds. Ticked, it starts over at each scene change, so that a bright new scene is not "
		"clipped.\n"
		"A flash or a fast fade can pass for a scene change." },

	// HDR curve
	{ IDC_HDRCURVE_ENABLE,
		L"Adjusts the brightness of HDR pictures: shadows, mid grey and highlights, each on its own. "
		"Hues are kept; subtitles and the statistics are untouched.\n"
		"With a peak cap, the display is told the new peak." },
	{ IDC_HDRCURVE_PRESET,
		L"Dark lift: brighter shadows, mid grey a little brighter.\n"
		"Highlight guard: softer highlights, capped at 1000 nits.\n"
		"Dark and bright: both.\n"
		"Bright room: brighter shadows and mid grey.\n"
		"Dark room: brighter shadows, darker mid grey, highlights capped at 800 nits.\n"
		"Punch: more contrast, highlights capped at 1200 nits.\n"
		"Custom: your own values." },
	{ IDC_HDRCURVE_NITS,
		L"Your display's real peak brightness, in nits: the same setting as on the HDR tab. The "
		"presets' highlights follow it." },
	{ IDC_HDRCURVE_STRENGTH,
		L"0%: no change. 100%: the curve as it is. 200%: twice as much. The peak cap does not follow "
		"it. Applies as you drag." },
	{ IDC_HDRCURVE_LIFT,
		L"Raises the shadows: 100 doubles the darkest parts, a negative value darkens them (-200 to "
		"200)." },
	{ IDC_HDRCURVE_RANGE,
		L"Where the shadow lift ends, in nits (1 to 100). Nothing brighter is changed by it." },
	{ IDC_HDRCURVE_MIDGREY,
		L"Above 203, a brighter picture; below, a darker one (100 to 500). The peak does not move." },
	{ IDC_HDRCURVE_START,
		L"From how many nits the highlights are softened instead of clipped by the display (100 to "
		"2000). 0: never." },
	{ IDC_HDRCURVE_ROLLOFF,
		L"How much the highlights are softened (10 to 200). At 100, the brightest reach the cap (1000 "
		"nits without one) and never pass it." },
	{ IDC_HDRCURVE_CAP,
		L"The brightest the picture may be, in nits (100 to 4000). 0: no cap." },
	{ IDC_HDRCURVE_TUNE_KEY,
		L"Tunes the curve to the film playing, towards the look of real HDR masters, and switches it "
		"on. Press it again to cancel.\n"
		"Needs HDR output. Set the display's peak first." },
	{ IDC_HDRCURVE_TUNE_MOD,
		L"Held with the key on the right: none, Ctrl, Shift, Alt or several of them." },

	// Frame generation
	{ IDC_FRAMEGEN,
		L"Smoother motion: makes pictures between the film's own.\n"
		"\n"
		"Auto: NVIDIA VFG where it runs, else OccFGv3.\n"
		"NVIDIA VFG: RTX 40 and later. Quality 4/5. 1080p 4.6 ms, 4K 6.2 ms.\n"
		"OccFGv3: any card, buildings and patterns too. Quality 4.5/5. 1080p 3.5 ms, 4K 4.1 ms.\n"
		"OccFGv2: any card, few trails. Quality 4/5. 1080p 2.9 ms, 4K 5.0 ms.\n"
		"OccFGv3 + RIFE: the best. Quality 5/5. 1080p 14.4 ms, 4K 15.4 ms. Faster with TensorRT.\n"
		"OccFGv2 + RIFE: as good, but not on buildings. Quality 4.5/5. 1080p 14.6 ms, 4K 17.4 ms.\n"
		"EchoFG: any card, the lightest. Quality 3/5. 1080p 0.5 ms, 4K 2.3 ms.\n"
		"RIFE: very strong cards only. Quality 4/5. 1080p 47 ms, 4K 48 ms.\n"
		"\n"
		"Times: GPU time a picture on an RTX 4060. A generator that is missing or too slow gives way "
		"to a lighter one. Needs Render ahead." },
	{ IDC_FRAMEGEN_VFG,
		L"NVIDIA VFG's model, for the frame generation and for the hiccups (Presentation tab).\n"
		"\n"
		"Low: 1080p 1.3 ms, 4K 2.9 ms.\n"
		"Medium, recommended: 1080p 4.6 ms, 4K 6.2 ms.\n"
		"High: 1080p 33 ms, for very strong cards only.\n"
		"\n"
		"Times: GPU time a picture on an RTX 4060. A model too slow gives way to the one below." },
	{ IDC_FRAMEGEN_TARGET,
		L"How many pictures are shown.\n"
		"\n"
		"Screen's own: one for every refresh, the screen left as it is. The smoothest.\n"
		"2x, 3x, 4x the film: one, two or three made between two of the film's, the screen left as it "
		"is. Fewer artifacts and less GPU, for screens of 120Hz and more: at 60Hz, 2x judders.\n"
		"24 to 240 fps: the screen is switched to that rate, or to a multiple of it, while the film "
		"plays, then put back.\n"
		"\n"
		"If the picture stutters, choose fewer." },
	{ IDC_FRAMEGEN_STATUS,
		L"VFG: the folder nvidia-vfx, beside the filter.\n"
		"RIFE: the folder RIFE, beside the filter.\n"
		"TensorRT: the folder onnxruntime_ep_nv_tensorrt_rtx, inside RIFE. Optional: makes RIFE faster "
		"on RTX cards.\n"
		"The Readme says where to download them." },
	{ IDC_SLIDER10,
		L"Size the motion between two pictures is measured at. Auto is recommended: Full costs up to "
		"six times more for no visible gain." },
	{ IDC_MOTION_DLSS,
		L"Motion given to DLSS SR as it enlarges.\n"
		"Auto (Camera), recommended: follows the camera, and what moves on its own.\n"
		"Raw: NVIDIA Optical Flow as measured. A still background shimmers more." },
	{ IDC_MOTION_NR,
		L"Motion given to DLSS 5 NR.\n"
		"Auto (Camera), recommended: less shimmer.\n"
		"Raw: NVIDIA Optical Flow as measured. The stabilizer always uses it." },
	{ IDC_MOTION_DLAA,
		L"Motion given to the Picture cleaner, and to DLSS SR where it enlarges nothing.\n"
		"Auto (Camera, strict), recommended: does not take grain for motion.\n"
		"Camera, Raw: as for DLSS SR." },
	{ IDC_MOTION_MADE,
		L"Motion the pictures of EchoFG, OccFGv2 and OccFGv3 are made on. NVIDIA VFG measures its own.\n"
		"Auto (Raw), recommended: NVIDIA Optical Flow, or EchoStorm where it does not run. 0.9 ms.\n"
		"Camera + raw, Edge Aegis: better edges under heavy grain. 3.1 ms.\n"
		"EchoStorm: EchoFG's own estimate. With Edge Aegis, cleaner edges for 1.5 ms more.\n"
		"Times: GPU time at 1080p on an RTX 4060." },
	{ IDC_MOTION_EDGE_AEGIS_HALF,
		L"On pictures wider than 2560 pixels, runs Edge Aegis at half size: the same quality for half "
		"the time (3.5 ms instead of 7.2 at 4K). Recommended." },

	// Presentation
	{ IDC_COMBO4,
		L"How pictures are handed to Windows. Discard is the older mode, for drivers that misbehave "
		"with Flip. HDR output always uses Flip." },
	{ IDC_CHECK11,
		L"Takes direct control of the display in fullscreen. Lower latency, but menus over the video "
		"may not show, and Alt+Tab is slower." },
	{ IDC_CHECK16,
		L"Restarts the rendering when the player moves to another screen. Only needed if the picture is "
		"wrong after that." },
	{ IDC_CHECK15,
		L"With Render ahead off: waits for the screen's next refresh before sending each picture. Adds "
		"up to one refresh of delay." },
	{ IDC_CHECK13,
		L"With Render ahead off: holds each picture until half a refresh before its time, instead of "
		"sending it as soon as it is drawn." },
	{ IDC_CHECK26,
		L"Prepares each picture in advance and shows it on the refresh closest to its time, however "
		"heavy the processing. Recommended.\n"
		"Needs the Flip swap effect." },
	{ IDC_GROUP_WORKAROUNDS,
		L"Fixes for what the screen or Windows impose on a film. They need Render ahead." },
	{ IDC_CADENCE_CUT,
		L"A 23.976 fps film on a 60Hz screen has a small hiccup every 8 seconds. Ticked, it waits for "
		"the next scene change, a few seconds at most, where it is not seen.\n"
		"Also for 29.97 and 59.94 fps, 120 and 144Hz screens, and 23.976 fps on 24Hz." },
	{ IDC_CADENCE_MADE,
		L"When no scene change comes in time, hides the hiccup with a frame made between the two "
		"pictures: by NVIDIA VFG where it runs, else OccFGv3, else EchoFG, whichever the card has time "
		"for." },
	{ IDC_SWAPCHAIN_RENEW,
		L"Works round a Windows bug: after a while at 23.976Hz, often half an hour, the film stutters "
		"about once a second until it is restarted. Ticked, the filter notices it and repairs it, for "
		"a few pictures lost. Recommended.\n"
		"Not in exclusive fullscreen." },
	{ IDC_CHECK2,
		L"Shows the formats, each processing step with its cost, and the timing over the picture. In "
		"MPC-HC, Ctrl+J does the same." },
	{ IDC_COMBO6,
		L"Whether the statistics keep their size or grow with the window." },
	{ IDC_SLIDER8,
		L"Delays the picture, for a sound that arrives late (through an amplifier, for one). Below "
		"zero, shows it earlier. It moves by whole refreshes of the screen. Applies as you drag." },
};


// CVRSettingsPPage

CVRSettingsPPage::CVRSettingsPPage(LPUNKNOWN lpunk, HRESULT* phr) :
	CBasePropertyPage(L"SettingsProp", lpunk, IDD_SETTINGSPAGE, IDS_SETTINGSPAGE_TITLE)
{
	DLog(L"CVRSettingsPPage()");
}

CVRSettingsPPage::~CVRSettingsPPage()
{
	DLog(L"~CVRSettingsPPage()");
}

INT_PTR CALLBACK CVRSettingsPPage::SectionProc(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	if (uMsg == WM_INITDIALOG) {
		::SetWindowLongPtrW(hDlg, GWLP_USERDATA, (LONG_PTR)lParam);
		return TRUE;
	}
	auto* page = (CVRSettingsPPage*)::GetWindowLongPtrW(hDlg, GWLP_USERDATA);
	if (const auto themed = HostDialogTheme::SectionMessage(hDlg, uMsg, wParam, lParam)) {
		return themed;
	}
	return page ? page->OnSectionMessage(hDlg, uMsg, wParam, lParam) : (INT_PTR)FALSE;
}

HWND CVRSettingsPPage::Item(int id) const
{
	for (HWND hSection : m_hSections) {
		if (hSection) {
			if (HWND hItem = ::GetDlgItem(hSection, id)) {
				return hItem;
			}
		}
	}
	return m_hwnd ? ::GetDlgItem(m_hwnd, id) : nullptr;
}

void CVRSettingsPPage::Enable(int id, BOOL bEnable) const
{
	if (HWND h = Item(id)) {
		::EnableWindow(h, bEnable);
	}
}

bool CVRSettingsPPage::Checked(int id) const
{
	HWND h = Item(id);
	return h && SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void CVRSettingsPPage::SetCheck(int id, bool bChecked) const
{
	if (HWND h = Item(id)) {
		SendMessageW(h, BM_SETCHECK, bChecked ? BST_CHECKED : BST_UNCHECKED, 0);
	}
}

LRESULT CVRSettingsPPage::Send(int id, UINT uMsg, WPARAM wParam, LPARAM lParam) const
{
	HWND h = Item(id);
	return h ? SendMessageW(h, uMsg, wParam, lParam) : 0;
}

void CVRSettingsPPage::SetText(int id, LPCWSTR text) const
{
	if (HWND h = Item(id)) {
		::SetWindowTextW(h, text);
	}
}

int CVRSettingsPPage::SectionOf(HWND hDlg) const
{
	for (int i = 0; i < SECTION_COUNT; i++) {
		if (m_hSections[i] == hDlg) {
			return i;
		}
	}
	return -1;
}

void CVRSettingsPPage::ShowSection(int section)
{
	m_iSection = section;
	// Called both ways: by the tab the user clicked, and by the page coming back to
	// the section it was left on. The second one has to move the tab itself.
	if (HWND hTabs = ::GetDlgItem(m_hwnd, IDC_SECTION_TABS)) {
		const int count = TabCtrl_GetItemCount(hTabs);
		for (int i = 0; i < count; i++) {
			TCITEMW item = {};
			item.mask = TCIF_PARAM;
			if (TabCtrl_GetItem(hTabs, i, &item) && (int)item.lParam == section) {
				if (TabCtrl_GetCurSel(hTabs) != i) {
					TabCtrl_SetCurSel(hTabs, i);
				}
				break;
			}
		}
	}
	for (int i = 0; i < SECTION_COUNT; i++) {
		if (m_hSections[i]) {
			::ShowWindow(m_hSections[i], (i == section) ? SW_SHOW : SW_HIDE);
		}
	}
}

HRESULT CVRSettingsPPage::OnConnect(IUnknown* pUnk)
{
	if (pUnk == nullptr) return E_POINTER;

	m_pVideoRenderer = pUnk;
	if (!m_pVideoRenderer) {
		return E_NOINTERFACE;
	}

	return S_OK;
}

HRESULT CVRSettingsPPage::OnDisconnect()
{
	if (m_pVideoRenderer == nullptr) {
		return E_UNEXPECTED;
	}

	if (m_SetsPP.iSDRDisplayNits != m_oldSDRDisplayNits || m_SetsPP.iVideoDelay != m_oldVideoDelay
			|| m_SetsPP.iHdrCurveStrength != m_oldHdrCurveStrength) {
		// OK or Apply was not pressed, and the nits, the video delay and the HDR curve's
		// strength apply as their sliders are dragged.
		m_pVideoRenderer->GetSettings(m_SetsPP);
		m_SetsPP.iSDRDisplayNits = m_oldSDRDisplayNits;
		m_SetsPP.iVideoDelay = m_oldVideoDelay;
		m_SetsPP.iHdrCurveStrength = m_oldHdrCurveStrength;
		m_pVideoRenderer->SetSettings(m_SetsPP);
	}

	m_pVideoRenderer.Release();

	return S_OK;
}

void CVRSettingsPPage::FillCombos()
{
	Send(IDC_COMBO6, CB_ADDSTRING, 0, (LPARAM)L"Fixed size");
	Send(IDC_COMBO6, CB_ADDSTRING, 0, (LPARAM)L"Grow with the window");

	Combo_AddData(Item(IDC_COMBO1), L"Auto",                0);
	Combo_AddData(Item(IDC_COMBO1), L"8-bit",               8);
	Combo_AddData(Item(IDC_COMBO1), L"10-bit",             10);
	Combo_AddData(Item(IDC_COMBO1), L"16-bit float",       16);

	Send(IDC_COMBO9, CB_ADDSTRING, 0, (LPARAM)L"Off");
	Send(IDC_COMBO9, CB_ADDSTRING, 0, (LPARAM)L"On");
	Send(IDC_COMBO9, CB_ADDSTRING, 0, (LPARAM)L"On, with future frames (workaround)");

	Send(IDC_COMBO8, CB_ADDSTRING, 0, (LPARAM)L"Off");
	Send(IDC_COMBO8, CB_ADDSTRING, 0, (LPARAM)L"SD sources");
	Send(IDC_COMBO8, CB_ADDSTRING, 0, (LPARAM)L"Up to 720p");
	Send(IDC_COMBO8, CB_ADDSTRING, 0, (LPARAM)L"Up to 1080p");
	Send(IDC_COMBO8, CB_ADDSTRING, 0, (LPARAM)L"Up to 1440p");

	Send(IDC_COMBO7, CB_ADDSTRING, 0, (LPARAM)L"Don't change");
	Send(IDC_COMBO7, CB_ADDSTRING, 0, (LPARAM)L"Turn on in fullscreen");
	Send(IDC_COMBO7, CB_ADDSTRING, 0, (LPARAM)L"Turn on");
	Send(IDC_COMBO7, CB_ADDSTRING, 0, (LPARAM)L"Turn on/off in fullscreen");
	Send(IDC_COMBO7, CB_ADDSTRING, 0, (LPARAM)L"Turn on/off");

	// Both lists are shown best first, as they measured on film (tools/dlssnr_probe,
	// playback_test --chroma and --tupscale, the tables in README-DLSS5.md): the
	// colour along the edges, then over the picture where two are a hundredth of a
	// decibel apart; the finest detail, on film with its grain and its compression.
	// The number each entry carries is what is saved, so the order can change without
	// moving anybody's setting.
	Combo_AddData(Item(IDC_COMBO5), L"EWA Lanczos Sharp",  CHROMA_EwaLanczosSharp);
	Combo_AddData(Item(IDC_COMBO5), L"EWA Ginseng",        CHROMA_EwaGinseng);
	Combo_AddData(Item(IDC_COMBO5), L"Jinc (EWA)",         CHROMA_Jinc);
	Combo_AddData(Item(IDC_COMBO5), L"EWA Lanczos4 Sharpest", CHROMA_EwaLanczos4Sharpest);
	Combo_AddData(Item(IDC_COMBO5), L"Catmull-Rom",        CHROMA_CatmullRom);
	Combo_AddData(Item(IDC_COMBO5), L"RAVU-zoom",          CHROMA_RAVU);
	Combo_AddData(Item(IDC_COMBO5), L"FSRCNNX 8 AR",       CHROMA_FSRCNNX8AR);
	Combo_AddData(Item(IDC_COMBO5), L"Bilinear",           CHROMA_Bilinear);
	Combo_AddData(Item(IDC_COMBO5), L"Nearest-neighbor",   CHROMA_Nearest);

	// The same list twice: the method, and the one that stands in for it on small
	// enlargements.
	for (const int id : { IDC_COMBO2, IDC_COMBO16 }) {
		Combo_AddData(Item(id), L"ArtCNN C4F16 DS",    UPSCALE_ArtCNN);
		Combo_AddData(Item(id), L"Anime4K CNN x2 M AR", UPSCALE_Anime4KAR);
		Combo_AddData(Item(id), L"RAVU-zoom",          UPSCALE_RAVUZoom);
		Combo_AddData(Item(id), L"FSRCNNX 16 AR",      UPSCALE_FSRCNNX16AR);
		Combo_AddData(Item(id), L"FSRCNNX 16",         UPSCALE_FSRCNNX16);
		Combo_AddData(Item(id), L"FSRCNNX 8 AR",       UPSCALE_FSRCNNX8AR);
		Combo_AddData(Item(id), L"FSRCNNX 8",          UPSCALE_FSRCNNX8);
		Combo_AddData(Item(id), L"Lanczos3",           UPSCALE_Lanczos3);
		Combo_AddData(Item(id), L"Catmull-Rom",        UPSCALE_CatmullRom);
		Combo_AddData(Item(id), L"Lanczos2",           UPSCALE_Lanczos2);
		Combo_AddData(Item(id), L"Mitchell-Netravali", UPSCALE_Mitchell);
		Combo_AddData(Item(id), L"Jinc2m",             UPSCALE_Jinc2);
		Combo_AddData(Item(id), L"Nearest-neighbor",   UPSCALE_Nearest);
	}

	// Best measured first (dlssnr_harness --tdownscale), and it carries its value as
	// item data so that order is free to change: it used to save the position it sat
	// on, which is why it could not be sorted before.
	Combo_AddData(Item(IDC_COMBO3), L"Lanczos",       DOWNSCALE_Lanczos);
	Combo_AddData(Item(IDC_COMBO3), L"Spline36",      DOWNSCALE_Spline36);
	Combo_AddData(Item(IDC_COMBO3), L"Bicubic sharp", DOWNSCALE_BicubicSharp);
	Combo_AddData(Item(IDC_COMBO3), L"Bicubic",       DOWNSCALE_Bicubic);
	Combo_AddData(Item(IDC_COMBO3), L"Bilinear",      DOWNSCALE_Bilinear);
	Combo_AddData(Item(IDC_COMBO3), L"Hamming",       DOWNSCALE_Hamming);
	Combo_AddData(Item(IDC_COMBO3), L"Box",           DOWNSCALE_Box);

	Send(IDC_COMBO4, CB_ADDSTRING, 0, (LPARAM)L"Discard (legacy)");
	Send(IDC_COMBO4, CB_ADDSTRING, 0, (LPARAM)L"Flip (recommended)");

	// In the order of the enum, so the position is the value.
	Send(IDC_SHARPEN, CB_ADDSTRING, 0, (LPARAM)L"Off");
	Send(IDC_SHARPEN, CB_ADDSTRING, 0, (LPARAM)L"Adaptive-Sharpen");
	Send(IDC_SHARPEN, CB_ADDSTRING, 0, (LPARAM)L"Unsharp + Clamp");
	Send(IDC_SHARPEN, CB_ADDSTRING, 0, (LPARAM)L"AMD CAS");

	Combo_AddData(Item(IDC_COMBO10), L"Off (SDR)", -1);
	Combo_AddData(Item(IDC_COMBO10), L"Passthrough", 0);
	Combo_AddData(Item(IDC_COMBO10), L"Tone map: Spline", 7);
	Combo_AddData(Item(IDC_COMBO10), L"Tone map: ACES", 1);
	Combo_AddData(Item(IDC_COMBO10), L"Tone map: Reinhard", 2);
	Combo_AddData(Item(IDC_COMBO10), L"Tone map: Hable", 3);
	Combo_AddData(Item(IDC_COMBO10), L"Tone map: Mobius", 4);
	Combo_AddData(Item(IDC_COMBO10), L"Tone map: BT.2390", 5);

	// Upstream 0.11's: 6 is ST 2094-10, 0 the method of the list above.
	Combo_AddData(Item(IDC_COMBO_DVTM), L"ST 2094-10", 6);
	Combo_AddData(Item(IDC_COMBO_DVTM), L"Same as HDR", 0);

	Combo_AddData(Item(IDC_COMBO_SDRTM), L"Fixed",    SDRTM_Fixed);
	Combo_AddData(Item(IDC_COMBO_SDRTM), L"Metadata", SDRTM_Metadata);
	Combo_AddData(Item(IDC_COMBO_SDRTM), L"Measured", SDRTM_Measured);

	// The frame generation: who makes the pictures, and the rates it may be held to.
	Combo_AddData(Item(IDC_FRAMEGEN), L"Off",                     FRAMEGEN_Off);
	Combo_AddData(Item(IDC_FRAMEGEN), L"Auto (VFG, else OccFGv3)", FRAMEGEN_Auto);
	Combo_AddData(Item(IDC_FRAMEGEN), L"NVIDIA VFG",              FRAMEGEN_Vfg);
	Combo_AddData(Item(IDC_FRAMEGEN), L"OccFGv3",                 FRAMEGEN_OccFGv3);
	Combo_AddData(Item(IDC_FRAMEGEN), L"OccFGv2",                 FRAMEGEN_OccFGv2);
	Combo_AddData(Item(IDC_FRAMEGEN), L"OccFGv3 + RIFE",          FRAMEGEN_Occ3Rife);
	Combo_AddData(Item(IDC_FRAMEGEN), L"OccFGv2 + RIFE",          FRAMEGEN_OccRife);
	Combo_AddData(Item(IDC_FRAMEGEN), L"EchoFG",                  FRAMEGEN_EchoFG);
	Combo_AddData(Item(IDC_FRAMEGEN), L"RIFE", FRAMEGEN_Rife);
	Combo_AddData(Item(IDC_FRAMEGEN_VFG), L"Low",                  FRAMEGEN_VFG_Low);
	Combo_AddData(Item(IDC_FRAMEGEN_VFG), L"Medium (recommended)", FRAMEGEN_VFG_Medium);
	Combo_AddData(Item(IDC_FRAMEGEN_VFG), L"High",                 FRAMEGEN_VFG_High);
	Combo_AddData(Item(IDC_FRAMEGEN_TARGET), L"Screen's own", FRAMEGEN_TARGET_Screen);
	for (int times = FRAMEGEN_TARGET_TIMES_MIN; times <= FRAMEGEN_TARGET_TIMES_MAX; times++) {
		Combo_AddData(Item(IDC_FRAMEGEN_TARGET), std::format(L"{}x the film", times).c_str(), times);
	}
	for (const int rate : { 24, 25, 30, 48, 50, 60, 72, 90, 100, 120, 144, 240 }) {
		Combo_AddData(Item(IDC_FRAMEGEN_TARGET), std::format(L"{} fps", rate).c_str(), rate);
	}
	// The motion vectors each step is given, Auto first with what it is, the value saved being
	// the item's data.
	Combo_AddData(Item(IDC_MOTION_DLSS), L"Auto (Camera)",            MOTION_VEC_Auto);
	Combo_AddData(Item(IDC_MOTION_DLSS), L"Raw",                      MOTION_VEC_Raw);
	Combo_AddData(Item(IDC_MOTION_NR),   L"Auto (Camera)",            MOTION_VEC_Auto);
	Combo_AddData(Item(IDC_MOTION_NR),   L"Raw",                      MOTION_VEC_Raw);
	Combo_AddData(Item(IDC_MOTION_DLAA), L"Auto (Camera, strict)",    MOTION_VEC_Auto);
	Combo_AddData(Item(IDC_MOTION_DLAA), L"Camera",                   MOTION_VEC_Camera);
	Combo_AddData(Item(IDC_MOTION_DLAA), L"Raw",                      MOTION_VEC_Raw);
	Combo_AddData(Item(IDC_MOTION_MADE), L"Auto (Raw)",               MOTION_MADE_Auto);
	Combo_AddData(Item(IDC_MOTION_MADE), L"Camera + raw, Edge Aegis", MOTION_MADE_Merged);
	Combo_AddData(Item(IDC_MOTION_MADE), L"EchoStorm",                MOTION_MADE_EchoStorm);
	Combo_AddData(Item(IDC_MOTION_MADE), L"EchoStorm, Edge Aegis",    MOTION_MADE_EchoStormAegis);

	// Veyra's presets, and the values as typed.
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Dark lift",       HdrCurve::DarkLift);
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Highlight guard", HdrCurve::HighlightGuard);
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Dark and bright", HdrCurve::DarkAndBright);
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Bright room",     HdrCurve::BrightRoom);
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Dark room",       HdrCurve::DarkRoom);
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Punch",           HdrCurve::Punch);
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Custom",          HdrCurve::Custom);
	FillTuneKeyCombos();

	Combo_AddData(Item(IDC_DEBLOCK), L"Off",                     DEBLOCK_Off);
	Combo_AddData(Item(IDC_DEBLOCK), L"Neural Deblock",          DEBLOCK_Net);
	Combo_AddData(Item(IDC_DEBLOCK), L"Grid Deblock (DVD, XviD, DivX)", DEBLOCK_Grid);
	Combo_AddData(Item(IDC_DEBLOCK), L"PP7 (soft)",              DEBLOCK_PP7);
	Combo_AddData(Item(IDC_DEBLOCK), L"SPP (soft)",              DEBLOCK_SPP);

	Combo_AddData(Item(IDC_COMBO11), L"Default",   DLSSNR_STYLE_Default);
	Combo_AddData(Item(IDC_COMBO11), L"Natural",   DLSSNR_STYLE_Natural);
	Combo_AddData(Item(IDC_COMBO11), L"Cinematic", DLSSNR_STYLE_Cinematic);

	for (int i = 0; i < DLSSNR_PRESET_COUNT; i++) {
		Combo_AddData(Item(IDC_COMBO12), std::format(L"Preset {}", i).c_str(), i);
	}


	// J and K are DLSS 4's models, L and M DLSS 4.5's.
	Combo_AddData(Item(IDC_COMBO15), L"Auto", DLSSSR_PRESET_DEF);
	Combo_AddData(Item(IDC_COMBO15), L"J (DLSS 4)", DLSSSR_PRESET_J);
	Combo_AddData(Item(IDC_COMBO15), L"K (DLSS 4)", DLSSSR_PRESET_J + 1);
	Combo_AddData(Item(IDC_COMBO15), L"L (DLSS 4.5)", DLSSSR_PRESET_J + 2);
	Combo_AddData(Item(IDC_COMBO15), L"M (DLSS 4.5)", DLSSSR_PRESET_M);
	// The Picture cleaner's own, the same models.
	Combo_AddData(Item(IDC_DLAA_PRESET), L"Auto", DLSSSR_PRESET_DEF);
	Combo_AddData(Item(IDC_DLAA_PRESET), L"J (DLSS 4)", DLSSSR_PRESET_J);
	Combo_AddData(Item(IDC_DLAA_PRESET), L"K (DLSS 4)", DLSSSR_PRESET_J + 1);
	Combo_AddData(Item(IDC_DLAA_PRESET), L"L (DLSS 4.5)", DLSSSR_PRESET_J + 2);
	Combo_AddData(Item(IDC_DLAA_PRESET), L"M (DLSS 4.5)", DLSSSR_PRESET_M);
	// In the order the picture meets them.
	Combo_AddData(Item(IDC_DLAA_PLACE), L"Before scaling", DLAA_PLACE_Before);
	Combo_AddData(Item(IDC_DLAA_PLACE), L"After scaling", DLAA_PLACE_After);

	// Keys that players rarely bind to anything destructive. The hook swallows
	// whichever one is chosen, so it must not be something the player needs.
	static const struct { const wchar_t* name; int vk; } dlssKeys[] = {
		{ L"None", 0 }, { L"Home", VK_HOME }, { L"End", VK_END },
		{ L"Insert", VK_INSERT }, { L"Delete", VK_DELETE },
		{ L"Page Up", VK_PRIOR }, { L"Page Down", VK_NEXT },
		{ L"Pause", VK_PAUSE }, { L"Scroll Lock", VK_SCROLL },
		{ L"F9", VK_F9 }, { L"F10", VK_F10 }, { L"F11", VK_F11 }, { L"F12", VK_F12 },
	};
	for (const auto& k : dlssKeys) {
		Combo_AddData(Item(IDC_COMBO13), k.name, k.vk);
	}

	// The sliders' ranges, by their two ends: one that goes below zero does not fit the two
	// words of TBM_SETRANGE. And the slider is told to redraw with it: for the video delay
	// zero is where it starts and where it is most often set, a position that has not changed
	// moves nothing, and the thumb stayed at the left end, where zero was in the range it was
	// made with.
	for (const auto& s : g_sliders) {
		Send(s.id, TBM_SETRANGEMIN, FALSE, SliderPos(s, s.lo));
		Send(s.id, TBM_SETRANGEMAX, TRUE, SliderPos(s, s.hi));
		if (s.tic != kNoTic) {
			Send(s.id, TBM_SETTIC, 0, SliderPos(s, s.tic));
		}
		if (s.page) {
			Send(s.id, TBM_SETLINESIZE, 0, 1);        // arrow keys, and a notch of the wheel
			Send(s.id, TBM_SETPAGESIZE, 0, s.page);   // clicks on the trackbar's channel
		}
	}
}

void CVRSettingsPPage::SetControls()
{
	for (const auto& b : g_boxes) {
		SetCheck(b.id, b.field(m_SetsPP));
	}
	for (const auto& l : g_lists) {
		if (l.bPosition) {
			Send(l.id, CB_SETCURSEL, l.field(m_SetsPP), 0);
		} else {
			Combo_SelectData(Item(l.id), l.field(m_SetsPP));
		}
	}
	for (const auto& s : g_sliders) {
		const int value = s.field(m_SetsPP);
		Send(s.id, TBM_SETPOS, TRUE, SliderPos(s, value));
		if (s.idText) {
			SetText(s.idText, s.say(value).c_str());
		}
	}

	// SR's and NR's lists offer no Camera, their Auto: a value set elsewhere shows as it.
	if (m_SetsPP.iMotionSR != MOTION_VEC_Raw) {
		Combo_SelectData(Item(IDC_MOTION_DLSS), MOTION_VEC_Auto);
	}
	if (m_SetsPP.iMotionNR != MOTION_VEC_Raw) {
		Combo_SelectData(Item(IDC_MOTION_NR), MOTION_VEC_Auto);
	}
	ShowFrameGenStatus();

	Combo_SelectData(Item(IDC_COMBO1), m_SetsPP.iTexFormat);

	if (m_SetsPP.bHdrPassthrough) {
		Combo_SelectData(Item(IDC_COMBO10), 0);
	} else if (m_SetsPP.bHdrLocalToneMapping) {
		Combo_SelectData(Item(IDC_COMBO10), m_SetsPP.iHdrLocalToneMappingType);
	} else {
		Combo_SelectData(Item(IDC_COMBO10), -1);
	}
	m_SetsPP.iHdrDisplayMaxNits = discard<int>(m_SetsPP.iHdrDisplayMaxNits, HDR_NITS_DEF, HDR_NITS_MIN, HDR_NITS_MAX);
	SetText(IDC_EDIT_DISPLAYMAX, std::to_wstring(m_SetsPP.iHdrDisplayMaxNits).c_str());

	Combo_SelectData(Item(IDC_HDRCURVE_PRESET), m_SetsPP.iHdrCurvePreset);
	ShowHdrCurveValues();
	Combo_SelectData(Item(IDC_HDRCURVE_TUNE_KEY), m_SetsPP.iHdrCurveTuneKey & 0xFF);
	Combo_SelectData(Item(IDC_HDRCURVE_TUNE_MOD), m_SetsPP.iHdrCurveTuneKey & ~0xFF);

	SetCheck(IDC_CADENCE_CUT, m_SetsPP.iCadenceSlips != CADENCE_SLIPS_Off);
	SetCheck(IDC_CADENCE_MADE, m_SetsPP.iCadenceSlips == CADENCE_SLIPS_OnCutOrMade);

	SetText(IDC_EDIT7, m_SetsPP.szDlssNRDllPath);
	SetText(IDC_EDIT9, m_SetsPP.szDlssSRDllPath);
}

void CVRSettingsPPage::EnableControls()
{
	if (!IsWindows8OrGreater()) { // Windows 7: no Direct3D 11 video processor
		const BOOL bEnable = !m_SetsPP.bUseD3D11;
		for (const int id : { IDC_STATIC1, IDC_STATIC2, IDC_CHECK7, IDC_CHECK8, IDC_CHECK9,
				IDC_CHECK4, IDC_CHECK5, IDC_STATIC3, IDC_COMBO4 }) {
			Enable(id, bEnable);
		}
	}
	else if (IsWindows10OrGreater()) {
		const BOOL bEnable = m_SetsPP.bUseD3D11;
		for (const int id : { IDC_COMBO10, IDC_STATIC5, IDC_COMBO7, IDC_STATIC6, IDC_SLIDER1 }) {
			Enable(id, bEnable);
		}
		// Super Resolution is settled below, with the rest of what the processor is
		// really doing: asking for it is not enough to make it happen.
#ifdef _WIN64
		Enable(IDC_CHECK19, bEnable && (m_SetsPP.bHdrPassthrough || m_SetsPP.bHdrLocalToneMapping));
#endif
	}

	// Doubling the frame rate is the hardware deinterlacing's: Off, nothing doubles it.
	Enable(IDC_CHECK3, m_SetsPP.iVPDeinterlacing != DEINT_Disable && (IsWindows8OrGreater() || !m_SetsPP.bUseD3D11));

	Enable(IDC_STATIC8, m_SetsPP.bConvertToSdr);
	Enable(IDC_EDIT1, m_SetsPP.bConvertToSdr);
	Enable(IDC_SLIDER2, m_SetsPP.bConvertToSdr);
	Enable(IDC_STATIC_SDRTM, m_SetsPP.bConvertToSdr);
	Enable(IDC_COMBO_SDRTM, m_SetsPP.bConvertToSdr);
	for (const int id : { IDC_STATIC100, IDC_EDIT_DISPLAYMAX, IDC_STATIC_DISPLAYMAX_UNIT }) {
		Enable(id, m_SetsPP.bHdrLocalToneMapping);
	}
	// The Dolby Vision method and the measured peak qualify a tone mapping, as upstream has it.
	{
		const BOOL bLocal = m_SetsPP.bUseD3D11 && m_SetsPP.bHdrLocalToneMapping && IsWindows10OrGreater();
		for (const int id : { IDC_CHECK20, IDC_STATIC_DVTM, IDC_COMBO_DVTM }) {
			Enable(id, bLocal);
		}
		// The start over at a scene cut serves both measurements: the tone mapping's, and
		// the conversion to SDR's, which Direct3D 9 has as well.
		Enable(IDC_SDR_PEAK_CUTS, (bLocal && m_SetsPP.bHdrLocalMeasurePeak)
			|| (m_SetsPP.bConvertToSdr && m_SetsPP.iSdrToneMappingType == SDRTM_Measured));
	}
	// Moving the dither's pattern is the Direct3D 11 final pass's.
	Enable(IDC_DITHER_MOVING, m_SetsPP.bUseD3D11 && m_SetsPP.bUseDither);

	// The ones that decide each other, worked out in Greying.h so the bench can put
	// the same question to them without a film and without a page.
	const Greying grey = GreyingFor(m_SetsPP, IsWindows8OrGreater() != FALSE,
		IsWindows10OrGreater() != FALSE, m_bDoViByShaders);
	Enable(IDC_CHECK5, grey.bVPResizingBox);
	Enable(IDC_STATIC40, grey.bChromaList);
	Enable(IDC_COMBO5, grey.bChromaList);
	Enable(IDC_STATIC39, grey.bUpscalingList);
	Enable(IDC_COMBO2, grey.bUpscalingList);
	// The stand-in follows the list it stands in for, and its own box.
	Enable(IDC_CHECK29, grey.bUpscalingList);
	Enable(IDC_STATIC_SMALL_NOTE, grey.bUpscalingList);
	Enable(IDC_COMBO16, grey.bUpscalingList && m_SetsPP.bUpscalingSmall);
	Enable(IDC_STATIC41, grey.bDownscalingList);
	Enable(IDC_COMBO3, grey.bDownscalingList);
	Enable(IDC_STATIC7, grey.bSuperRes);
	Enable(IDC_COMBO8, grey.bSuperRes);

	// The sharpening pass is a Direct3D 11 one, and its intensity says nothing
	// while no method is chosen.
	Enable(IDC_STATIC_SHARPEN, m_SetsPP.bUseD3D11);
	Enable(IDC_SHARPEN, m_SetsPP.bUseD3D11);
	const BOOL bSharpLevel = m_SetsPP.bUseD3D11 && m_SetsPP.iSharpen != SHARPEN_Disabled;
	Enable(IDC_STATIC_SHARPEN_LEVEL, bSharpLevel);
	Enable(IDC_SHARPEN_LEVEL, bSharpLevel);
	Enable(IDC_SHARPEN_LEVEL_TEXT, bSharpLevel);

	// The artifact removal follows Greying.h, each level its own box; the line under
	// them says why they are grey when they are.
	Enable(IDC_STATIC_DEBLOCK, grey.bCleaning);
	Enable(IDC_DEBLOCK, grey.bCleaning);
	Enable(IDC_DEBAND, grey.bCleaning);
	const BOOL bDeblockLevel = grey.bCleaning && m_SetsPP.iDeblock != DEBLOCK_Off;
	const BOOL bDebandLevel = grey.bCleaning && m_SetsPP.bDeband;
	for (const int id : { IDC_STATIC_DEBLOCK_LEVEL, IDC_DEBLOCK_LEVEL, IDC_DEBLOCK_LEVEL_TEXT }) {
		Enable(id, bDeblockLevel);
	}
	for (const int id : { IDC_DEBAND_LEVEL, IDC_DEBAND_LEVEL_TEXT }) {
		Enable(id, bDebandLevel);
	}
	for (const int id : { IDC_STATIC_CLEAN_GRAIN, IDC_CLEAN_GRAIN, IDC_CLEAN_GRAIN_TEXT }) {
		Enable(id, grey.bCleaning && (m_SetsPP.iDeblock != DEBLOCK_Off || m_SetsPP.bDeband));
	}
	SetText(IDC_STATIC_CLEAN_NOTE,
		!grey.bCleaning ? L"Needs Direct3D 11."
		: (grey.bSuperRes && m_SetsPP.iVPSuperRes != SUPERRES_Disable) ? L"Progressive video. Not on films Video Super Resolution takes."
		: L"Progressive video only.");
	for (const int id : { IDC_HIDE_LOGO, IDC_LOGO_FIND, IDC_LOGO_FORGET, IDC_LOGO_STATUS, IDC_STATIC_LOGO_LIST, IDC_LOGO_LIST }) {
		Enable(id, grey.bLogo);
	}
	for (const int id : { IDC_STATIC_LOGO_MARGIN, IDC_LOGO_MARGIN, IDC_LOGO_MARGIN_TEXT }) {
		Enable(id, grey.bLogo && m_SetsPP.bHideLogo);
	}

	// Render ahead and the chroma replacement belong to the Direct3D 11 processor.
	Enable(IDC_CHECK26, m_SetsPP.bUseD3D11);
	Enable(IDC_CHECK27, m_SetsPP.bUseD3D11);
	// Upstream's two ways of timing Present, which render ahead does not use: it never
	// waits for a vertical blank, and holds what it does not schedule to its time.
	const BOOL bUpstreamTiming = !(m_SetsPP.bUseD3D11 && m_SetsPP.bDlssRenderAhead);
	Enable(IDC_CHECK15, bUpstreamTiming);
	Enable(IDC_CHECK13, bUpstreamTiming);
	// The workarounds are render ahead's: its schedule places the cadence's hiccup and
	// sees the pictures Windows holds back.
	Enable(IDC_GROUP_WORKAROUNDS, !bUpstreamTiming);
	// With the frame generation on, the pictures made take the hiccups up.
	Enable(IDC_CADENCE_CUT, grey.bCadenceSlips);
	Enable(IDC_CADENCE_MADE, grey.bCadenceSlips && m_SetsPP.iCadenceSlips != CADENCE_SLIPS_Off);
	for (const int id : { IDC_FRAMEGEN_GROUP, IDC_STATIC_FRAMEGEN, IDC_FRAMEGEN, IDC_FRAMEGEN_STATUS, IDC_STATIC_FRAMEGEN_NOTE }) {
		Enable(id, grey.bFrameGenList);
	}
	// VFG's model where VFG may make the pictures, the hiccups' included; the 32-bit filter has
	// no VFG.
#ifdef _WIN64
	const bool bVfgModel = grey.bFrameGenVfg;
#else
	const bool bVfgModel = false;
#endif
	for (const int id : { IDC_STATIC_FRAMEGEN_VFG, IDC_FRAMEGEN_VFG }) {
		Enable(id, bVfgModel);
	}
	for (const int id : { IDC_STATIC_FRAMEGEN_TARGET, IDC_FRAMEGEN_TARGET, IDC_FRAMEGEN_TARGET_NOTE }) {
		Enable(id, grey.bFrameGenTarget);
	}
	ShowFrameGenTarget();
	// The motion vectors, each list with the step that takes them.
	for (const int id : { IDC_STATIC_MOTION_DLSS, IDC_MOTION_DLSS }) {
		Enable(id, grey.bMotionSR);
	}
	for (const int id : { IDC_STATIC_MOTION_NR, IDC_MOTION_NR }) {
		Enable(id, grey.bMotionNR);
	}
	for (const int id : { IDC_STATIC_MOTION_DLAA, IDC_MOTION_DLAA }) {
		Enable(id, grey.bMotionDlaa);
	}
	for (const int id : { IDC_STATIC_MOTION_MADE, IDC_MOTION_MADE }) {
		Enable(id, grey.bMotionMade);
	}
	Enable(IDC_MOTION_EDGE_AEGIS_HALF, grey.bMotionEdgeAegisHalf);
	for (const int id : { IDC_MOTION_GROUP, IDC_STATIC_FLOW_DIVIDER, IDC_SLIDER10, IDC_EDIT12, IDC_STATIC_MOTION_NOTE }) {
		Enable(id, grey.bMotionResolution);
	}
	Enable(IDC_SWAPCHAIN_RENEW, !bUpstreamTiming);

	// DLSS. The path boxes stay live even when the feature is off, so a wrong path
	// can be fixed without enabling it first.
	const BOOL bD3D11 = m_SetsPP.bUseD3D11;
	const BOOL bNROn  = bD3D11 && m_SetsPP.bDlssNR;
	for (const int id : { IDC_DLSSNR_ENABLE, IDC_STATIC27, IDC_EDIT7, IDC_DLSSNR_DLL_FOUND, IDC_BUTTON2, IDC_STATIC29, IDC_COMBO13 }) {
		Enable(id, bD3D11);
	}
	for (const int id : { IDC_CHECK21, IDC_CHECK23, IDC_COMBO11, IDC_COMBO12,
			IDC_SLIDER3, IDC_SLIDER4, IDC_SLIDER5, IDC_SLIDER6,
			IDC_EDIT3, IDC_EDIT4, IDC_EDIT5, IDC_EDIT6,
			IDC_STATIC21, IDC_STATIC22, IDC_STATIC23, IDC_STATIC24, IDC_STATIC25, IDC_STATIC26,
			IDC_STATIC30, IDC_BUTTON3, IDC_STATIC_DLSSNR_SCALE, IDC_SLIDER9, IDC_EDIT11 }) {
		Enable(id, bNROn);
	}
	// Skin detail is where the auto mask finds skin: without it, nowhere.
	for (const int id : { IDC_STATIC26, IDC_SLIDER6, IDC_EDIT6 }) {
		Enable(id, bNROn && m_SetsPP.bDlssNRAutoMask);
	}
	// The stabilizer works after the network, whatever its own history does. Its motion, and
	// the network's vectors, are the Motion vectors group's, on the frame generation's tab.
	for (const int id : { IDC_STATIC31, IDC_STATIC32, IDC_SLIDER7, IDC_EDIT8, IDC_STATIC_DLSSNR_MOTION }) {
		Enable(id, bNROn);
	}

	// DLSS Super Resolution does not depend on DLSS 5 NR: another DLL, another session.
	// It and the DLAA Picture cleaner on the Detail tab are one or the other (Greying.h).
	for (const int id : { IDC_STATIC35, IDC_STATIC37, IDC_EDIT9, IDC_DLSSSR_DLL_FOUND, IDC_BUTTON4 }) {
		Enable(id, bD3D11);
	}
	Enable(IDC_CHECK25, grey.bDlssSRBox);
	for (const int id : { IDC_CHECK28, IDC_STATIC_DLAA_NOTE }) {
		Enable(id, grey.bDlssSRDlaaBox);
	}
	for (const int id : { IDC_STATIC36, IDC_COMBO15 }) {
		Enable(id, grey.bDlssPresetList);
	}
	for (const int id : { IDC_CARD_DLAA, IDC_DLAA_AFTER }) {
		Enable(id, grey.bDlaaAfterBox);
	}
	Enable(IDC_DLAA_PLACE, grey.bDlaaPlaceList);
	for (const int id : { IDC_STATIC_DLAA_PRESET, IDC_DLAA_PRESET }) {
		Enable(id, grey.bDlaaPresetList);
	}
	Enable(IDC_DLAA_AFTER_NR, grey.bDlaaAfterNRBox);

	// The HDR curve (Greying.h): its box with Direct3D 11 on Windows 10, the rest with the box.
	// The display's peak is the HDR tab's too, greyed there in passthrough, where the curve
	// still uses it: here it follows the curve's box.
	Enable(IDC_HDRCURVE_ENABLE, grey.bHdrCurveBox);
	for (const int id : { IDC_STATIC_HDRCURVE_PRESET, IDC_HDRCURVE_PRESET, IDC_STATIC_HDRCURVE_STRENGTH,
			IDC_HDRCURVE_STRENGTH, IDC_HDRCURVE_STRENGTH_TEXT, IDC_STATIC_HDRCURVE_NITS, IDC_HDRCURVE_NITS, IDC_CARD_HDRCURVE_VALUES,
			IDC_STATIC_HDRCURVE_LIFT, IDC_HDRCURVE_LIFT, IDC_STATIC_HDRCURVE_RANGE, IDC_HDRCURVE_RANGE,
			IDC_STATIC_HDRCURVE_MIDGREY, IDC_HDRCURVE_MIDGREY, IDC_STATIC_HDRCURVE_START, IDC_HDRCURVE_START,
			IDC_STATIC_HDRCURVE_ROLLOFF, IDC_HDRCURVE_ROLLOFF, IDC_STATIC_HDRCURVE_CAP, IDC_HDRCURVE_CAP }) {
		Enable(id, grey.bHdrCurveValues);
	}
	// The tune switches the curve on itself: its key follows the curve's box, not its tick.
	for (const int id : { IDC_CARD_HDRCURVE_TUNE, IDC_STATIC_HDRCURVE_TUNEKEY, IDC_HDRCURVE_TUNE_MOD, IDC_HDRCURVE_TUNE_KEY,
			IDC_STATIC_HDRCURVE_TUNE_NOTE }) {
		Enable(id, grey.bHdrCurveBox);
	}
}

void CVRSettingsPPage::ShowHdrCurveValues()
{
	const HdrCurve::Values v = HdrCurve::BaseValues(m_SetsPP.iHdrCurvePreset, HdrCurve::ValuesOf(m_SetsPP),
		m_SetsPP.iHdrDisplayMaxNits);
	m_bFillingCurve = true;
	SetText(IDC_HDRCURVE_LIFT,    std::to_wstring(v.liftEv100).c_str());
	SetText(IDC_HDRCURVE_RANGE,   std::to_wstring(v.rangeNits).c_str());
	SetText(IDC_HDRCURVE_MIDGREY, std::to_wstring(v.midGreyNits).c_str());
	SetText(IDC_HDRCURVE_START,   std::to_wstring(v.startNits).c_str());
	SetText(IDC_HDRCURVE_ROLLOFF, std::to_wstring(v.rollOffPercent).c_str());
	SetText(IDC_HDRCURVE_CAP,     std::to_wstring(v.capNits).c_str());
	m_bFillingCurve = false;
}

HRESULT CVRSettingsPPage::OnActivate()
{
	// set m_hWnd for CWindow
	m_hWnd = m_hwnd;

	m_pVideoRenderer->GetSettings(m_SetsPP);
	m_oldSDRDisplayNits = m_SetsPP.iSDRDisplayNits;
	m_oldVideoDelay = m_SetsPP.iVideoDelay;
	m_oldHdrCurveStrength = m_SetsPP.iHdrCurveStrength;
	m_bDlssNRSeen = m_SetsPP.bDlssNR;
	SeeCurve(m_SetsPP);
	m_bDoViByShaders = (m_pVideoRenderer->GetVideoProcessorUse() & VPUSE_DoViByShaders) != 0;

	HWND hTabs = ::GetDlgItem(m_hwnd, IDC_SECTION_TABS);
	if (hTabs) {
		SetWindowSubclass(hTabs, HostDialogTheme::PaintTabs, 1, 0);
	}

	int tab = 0;
	for (const auto& s : g_sections) {
#ifndef _WIN64
		if (s.section == SECTION_DlssNR) {
			continue; // the snippet is x64 only, and so is its section
		}
#endif
		HWND hSection = CreateDialogParamW(g_hInst, MAKEINTRESOURCEW(s.dialogId),
			m_hwnd, SectionProc, (LPARAM)this);
		if (!hSection) {
			continue;
		}
		m_hSections[s.section] = hSection;
		// Without this the child dialog paints its own flat grey over the tab's
		// background, and the page reads as a dialog stuck on top of a tab control
		// rather than as its page.
		EnableThemeDialogTexture(hSection, ETDT_ENABLETAB);
		if (hTabs) {
			TCITEMW item = {};
			item.mask = TCIF_TEXT | TCIF_PARAM;
			item.pszText = (LPWSTR)s.name;
			// The section, not the tab's position: on x86 the DLSS tab is not there
			// at all and the two stop agreeing.
			item.lParam = s.section;
			TabCtrl_InsertItem(hTabs, tab++, &item);
		}
	}

	// Where the pages go, asked of the tab control itself so nothing here has to
	// know how tall a row of tabs is in the host's font or at the host's scaling --
	// and asked only now, because an empty tab control has no row to leave room for
	// and hands back very nearly the rectangle it was given.
	if (hTabs) {
		RECT rcContent = {};
		::GetWindowRect(hTabs, &rcContent);
		::MapWindowPoints(nullptr, m_hwnd, (POINT*)&rcContent, 2);
		TabCtrl_AdjustRect(hTabs, FALSE, &rcContent);
		for (HWND hSection : m_hSections) {
			if (hSection) {
				::SetWindowPos(hSection, HWND_TOP, rcContent.left, rcContent.top,
					rcContent.right - rcContent.left, rcContent.bottom - rcContent.top,
					SWP_NOACTIVATE);
			}
		}
	}

	if (!IsWindows7SP1OrGreater()) {
		Enable(IDC_CHECK1, FALSE);
		m_SetsPP.bUseD3D11 = false;
	}
	if (!IsWindows10OrGreater()) {
		for (const int id : { IDC_COMBO10, IDC_STATIC5, IDC_COMBO7, IDC_STATIC6,
				IDC_SLIDER1, IDC_STATIC7, IDC_COMBO8, IDC_CHECK19,
				IDC_CHECK20, IDC_STATIC_DVTM, IDC_COMBO_DVTM }) {
			Enable(id, FALSE);
		}
	}
#ifndef _WIN64
	for (const int id : { IDC_STATIC7, IDC_COMBO8, IDC_CHECK19 }) {
		Enable(id, FALSE);
	}
#endif

	FillCombos();

	ShowDlssStatuses();
	ShowDllsFound();
	ShowLogoStatus();

	SetControls();
	EnableControls();
	ShowPresets();
	SetDlgItemTextW(IDC_EDIT2, GetNameAndVersion());

	{
		int wanted = LastSectionLookedAt();
		if (wanted < 0 || wanted >= SECTION_COUNT || !m_hSections[wanted]) {
			wanted = SECTION_Source;
		}
		ShowSection(wanted);   // which moves the tab to match
	}

	for (const auto& hint : g_hints) {
		AddHint(hint.id, hint.text, (UINT_PTR)&hint);
	}

	// Nothing tells this page that the renderer moved under it, and the toggle key
	// can switch DLSS 5 NR while it is open.
	SetTimer(kRefreshTimer, 500);

	// From here on an edit is the user's: SetDirty does nothing before this, so
	// filling the controls in above does not light the Apply button.
	m_bActivated = true;

	return S_OK;
}

HRESULT CVRSettingsPPage::OnDeactivate()
{
	KillTimer(kRefreshTimer);
	KillTimer(kDllTimer);
	RememberSection(m_iSection);

	// The page's dialog is destroyed right after this, and its children with it.
	// Forgetting them here is what stops a later activation from adding tooltips to
	// a dead window and quietly losing every hint.
	for (HWND& hSection : m_hSections) {
		if (hSection) {
			::DestroyWindow(hSection);
			hSection = nullptr;
		}
	}
	if (m_hHint) {
		::DestroyWindow(m_hHint);
		m_hHint = nullptr;
	}
	m_bActivated = false;

	return S_OK;
}

INT_PTR CVRSettingsPPage::OnReceiveMessage(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	if (uMsg == WM_NOTIFY) {
		const auto* nm = (const NMHDR*)lParam;
		if (nm->idFrom == IDC_SECTION_TABS && nm->code == TCN_SELCHANGE) {
			TCITEMW item = {};
			item.mask = TCIF_PARAM;
			const int at = TabCtrl_GetCurSel(nm->hwndFrom);
			if (at >= 0 && TabCtrl_GetItem(nm->hwndFrom, at, &item)) {
				ShowSection((int)item.lParam);
			}
			return (INT_PTR)TRUE;
		}
	}

	if (uMsg == WM_TIMER && wParam == kDllTimer) {
		KillTimer(kDllTimer);
		ShowDllsFound();
		return (INT_PTR)TRUE;
	}

	if ((uMsg == WM_TIMER && wParam == kRefreshTimer || uMsg == WM_SHOWWINDOW && wParam) && m_pVideoRenderer) {
		// Two things about the renderer still move the page: the toggle key, which can
		// switch DLSS 5 NR while this is open, and a film that turns out to be Dolby
		// Vision, which takes the processor out of the chain. Nothing else -- the rest
		// of the greying follows the settings.
		Settings_t current;
		m_pVideoRenderer->GetSettings(current);
		const bool bDoVi = (m_pVideoRenderer->GetVideoProcessorUse() & VPUSE_DoViByShaders) != 0;
		// Only a change the page did not make is the toggle key's: comparing against
		// what the page holds would undo a tick that has not been applied yet.
		const bool bToggled = (current.bDlssNR != m_bDlssNRSeen);
		// The HDR curve's tune key sets the curve while the page is open: what it found is
		// shown, and an Apply or a Cancel no longer puts the page's older copy back over it.
		const bool bTuned = !SameCurve(current, m_curveSeen);
		if (bToggled || bTuned || bDoVi != m_bDoViByShaders || uMsg == WM_SHOWWINDOW) {
			m_bDoViByShaders = bDoVi;
			if (bToggled) {
				m_bDlssNRSeen = current.bDlssNR;
				m_SetsPP.bDlssNR = current.bDlssNR;
				SetCheck(IDC_DLSSNR_ENABLE, m_SetsPP.bDlssNR);
			}
			if (bTuned) {
				SeeCurve(current);
				m_SetsPP.bHdrCurve = current.bHdrCurve;
				m_SetsPP.iHdrCurvePreset = current.iHdrCurvePreset;
				m_SetsPP.iHdrCurveStrength = current.iHdrCurveStrength;
				m_oldHdrCurveStrength = current.iHdrCurveStrength;
				HdrCurve::StoreValues(m_SetsPP, HdrCurve::ValuesOf(current));
				SetCheck(IDC_HDRCURVE_ENABLE, m_SetsPP.bHdrCurve);
				Combo_SelectData(Item(IDC_HDRCURVE_PRESET), m_SetsPP.iHdrCurvePreset);
				Send(IDC_HDRCURVE_STRENGTH, TBM_SETPOS, TRUE, m_SetsPP.iHdrCurveStrength);
				SetText(IDC_HDRCURVE_STRENGTH_TEXT, PercentText(m_SetsPP.iHdrCurveStrength).c_str());
				ShowHdrCurveValues();
			}
			EnableControls();
		}
		// What hiding the logo is doing: it moves as the film plays.
		if (uMsg == WM_TIMER) {
			ShowLogoStatus();
		}
	}

	if (uMsg == WM_COMMAND) {
		const int nID = LOWORD(wParam);
		const int action = HIWORD(wParam);

		if (action == BN_CLICKED && nID == IDC_BUTTON1) {
			// Back to the defaults, except the DLSS tuning, which has its own button
			// in its own section -- the same split the two old pages had.
			Settings_t defaults;
			CopyDlssSettings(defaults, m_SetsPP);
			defaults.iHdrCurveTuneKey = m_SetsPP.iHdrCurveTuneKey; // a key, as the toggle's is kept
			m_SetsPP = defaults;
			SetControls();
			EnableControls();
			ShowShippedPresets();
			SetDirty();
			return (INT_PTR)1;
		}
	}

	return CBasePropertyPage::OnReceiveMessage(hwnd, uMsg, wParam, lParam);
}

INT_PTR CVRSettingsPPage::OnSectionMessage(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	if (uMsg == WM_COMMAND) {
		const int nID = LOWORD(wParam);
		const int action = HIWORD(wParam);

		if (OnPresetCommand(nID, action)) {
			return (INT_PTR)1;
		}

		// The logo's two buttons act at once, as the preset buttons do: the analysis needs
		// the film playing, not the page closed.
		if (action == BN_CLICKED && nID == IDC_LOGO_FIND) {
			HideLogoNow();
			if (CComQIPtr<IExFilterConfig> pIExFilterConfig = m_pVideoRenderer.p) {
				pIExFilterConfig->Flt_SetBool("cmd_findLogo", true);
			}
			ShowLogoStatus();
			return (INT_PTR)1;
		}
		// A logo of the list, taken at once for the film playing; Auto gives it back
		// to the recognition.
		if (action == CBN_SELCHANGE && nID == IDC_LOGO_LIST) {
			const int sel = (int)Send(IDC_LOGO_LIST, CB_GETCURSEL);
			if (sel > 0) {
				HideLogoNow();
			}
			if (CComQIPtr<IExFilterConfig> pIExFilterConfig = m_pVideoRenderer.p) {
				pIExFilterConfig->Flt_SetInt("logoChoice", std::max(sel, 0));
			}
			m_strLogoMoved.clear();
			ShowLogoStatus();
			return (INT_PTR)1;
		}
		if (action == BN_CLICKED && nID == IDC_LOGO_FORGET) {
			if (::MessageBoxW(m_hWnd, L"Forget every logo kept, and stop hiding the one on screen?",
					L"Channel logo", MB_YESNO | MB_ICONQUESTION) == IDYES) {
				if (CComQIPtr<IExFilterConfig> pIExFilterConfig = m_pVideoRenderer.p) {
					pIExFilterConfig->Flt_SetBool("cmd_forgetLogos", true);
				}
				ShowLogoStatus();
			}
			return (INT_PTR)1;
		}

		if (action == BN_CLICKED && (nID == IDC_CADENCE_CUT || nID == IDC_CADENCE_MADE)) {
			// Two boxes for the one setting: off, on a change of shot, or that and else a frame made.
			const int value = !Checked(IDC_CADENCE_CUT) ? CADENCE_SLIPS_Off
				: Checked(IDC_CADENCE_MADE) ? CADENCE_SLIPS_OnCutOrMade : CADENCE_SLIPS_OnCut;
			if (value != m_SetsPP.iCadenceSlips) {
				m_SetsPP.iCadenceSlips = value;
				SetDirty();
			}
			EnableControls();
			return (INT_PTR)1;
		}

		if (action == BN_CLICKED) {
			for (const auto& b : g_boxes) {
				if (nID == b.id) {
					b.field(m_SetsPP) = Checked(b.id);
					if (b.bEnables) {
						EnableControls();
					}
					SetDirty();
					return (INT_PTR)1;
				}
			}

			if (nID == IDC_BUTTON2 || nID == IDC_BUTTON4) {
				const bool bSR = (nID == IDC_BUTTON4);
				wchar_t* target = bSR ? m_SetsPP.szDlssSRDllPath : m_SetsPP.szDlssNRDllPath;
				wchar_t path[MAX_PATH] = {};
				wcscpy_s(path, target);

				OPENFILENAMEW ofn = {};
				ofn.lStructSize = sizeof(ofn);
				ofn.hwndOwner   = hDlg;
				ofn.lpstrFilter = bSR
					? L"DLSS Super Resolution\0nvngx_dlss.dll\0DLL files (*.dll)\0*.dll\0All files (*.*)\0*.*\0\0"
					: L"DLSS 5 NR\0nvngx_dlssnr.dll;nvngx*.dll\0DLL files (*.dll)\0*.dll\0All files (*.*)\0*.*\0\0";
				ofn.lpstrFile   = path;
				ofn.nMaxFile    = (DWORD)std::size(path);
				ofn.lpstrTitle  = bSR ? L"Select nvngx_dlss.dll" : L"Select nvngx_dlssnr.dll";
				ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

				if (GetOpenFileNameW(&ofn)) {
					wcscpy_s(target, MAX_PATH, path);
					SetText(bSR ? IDC_EDIT9 : IDC_EDIT7, target);
					SetDirty();
				}
				return (INT_PTR)1;
			}

			if (nID == IDC_BUTTON3) {
				// Back to the default DLSS tuning. Whether DLSS is on, its key and
				// where the DLL lives are not tuning, so they stay as they are.
				Settings_t defaults;
				defaults.bDlssNR = m_SetsPP.bDlssNR;
				defaults.iDlssNRToggleKey = m_SetsPP.iDlssNRToggleKey;
				wcscpy_s(defaults.szDlssNRDllPath, m_SetsPP.szDlssNRDllPath);
				defaults.bDlssSR = m_SetsPP.bDlssSR;
				defaults.bDlaaAfterScaling = m_SetsPP.bDlaaAfterScaling;
				defaults.iDlaaPlace = m_SetsPP.iDlaaPlace;   // where it runs is not tuning either
				wcscpy_s(defaults.szDlssSRDllPath, m_SetsPP.szDlssSRDllPath);
				CopyDlssSettings(m_SetsPP, defaults);
				SetControls();
				EnableControls();
				SetDirty();
				return (INT_PTR)1;
			}
		}

		if (action == EN_CHANGE) {
			// The display's peak, in two boxes for the one setting: the HDR tab's and the
			// HDR curve's, each written into the other. Kept as it is typed while it is within
			// its range, so that a preset's values follow it at once; read again on Apply.
			if (nID == IDC_EDIT_DISPLAYMAX || nID == IDC_HDRCURVE_NITS) {
				if (!m_bSyncingNits) {
					wchar_t text[16] = {};
					if (HWND h = Item(nID)) {
						::GetWindowTextW(h, text, (int)std::size(text));
					}
					m_bSyncingNits = true;
					SetText(nID == IDC_EDIT_DISPLAYMAX ? IDC_HDRCURVE_NITS : IDC_EDIT_DISPLAYMAX, text);
					m_bSyncingNits = false;
					const int nits = _wtoi(text);
					if (nits >= HDR_NITS_MIN && nits <= HDR_NITS_MAX && nits != m_SetsPP.iHdrDisplayMaxNits) {
						m_SetsPP.iHdrDisplayMaxNits = nits;
						ShowHdrCurveValues();
					}
					SetDirty();
				}
				return (INT_PTR)1;
			}
			// The HDR curve's values, kept as they are typed while they are within their
			// range (a roll-off's start and a cap may also be 0, none). Typing one makes the
			// preset Custom, the others staying as the preset had them on this display.
			{
				using HdrCurve::Values;
				const struct { int id; int lo, hi; bool bZero; int Values::* field; } curveValues[] = {
					{ IDC_HDRCURVE_LIFT,    HdrCurve::kLiftMin,  HdrCurve::kLiftMax,  false, &Values::liftEv100      },
					{ IDC_HDRCURVE_RANGE,   HdrCurve::kRangeMin, HdrCurve::kRangeMax, false, &Values::rangeNits      },
					{ IDC_HDRCURVE_MIDGREY, HdrCurve::kMidMin,   HdrCurve::kMidMax,   false, &Values::midGreyNits    },
					{ IDC_HDRCURVE_START,   HdrCurve::kStartMin, HdrCurve::kStartMax, true,  &Values::startNits      },
					{ IDC_HDRCURVE_ROLLOFF, HdrCurve::kRollMin,  HdrCurve::kRollMax,  false, &Values::rollOffPercent },
					{ IDC_HDRCURVE_CAP,     HdrCurve::kCapMin,   HdrCurve::kCapMax,   true,  &Values::capNits        },
				};
				for (const auto& c : curveValues) {
					if (nID != c.id) {
						continue;
					}
					if (m_bFillingCurve) {
						return (INT_PTR)1;
					}
					wchar_t text[16] = {};
					if (HWND h = Item(nID)) {
						::GetWindowTextW(h, text, (int)std::size(text));
					}
					wchar_t* end = nullptr;
					const long value = wcstol(text, &end, 10);
					if (end != text && *end == L'\0' && ((value >= c.lo && value <= c.hi) || (c.bZero && value == 0))) {
						Values v = HdrCurve::BaseValues(m_SetsPP.iHdrCurvePreset, HdrCurve::ValuesOf(m_SetsPP),
							m_SetsPP.iHdrDisplayMaxNits);
						v.*c.field = (int)value;
						HdrCurve::StoreValues(m_SetsPP, v);
						if (m_SetsPP.iHdrCurvePreset != HdrCurve::Custom) {
							m_SetsPP.iHdrCurvePreset = HdrCurve::Custom;
							Combo_SelectData(Item(IDC_HDRCURVE_PRESET), HdrCurve::Custom);
						}
						SetDirty();
					}
					return (INT_PTR)1;
				}
			}
			if (nID == IDC_EDIT7 || nID == IDC_EDIT9) {
				// SetControls fills the box too; only a real edit makes it dirty.
				wchar_t* target = (nID == IDC_EDIT9) ? m_SetsPP.szDlssSRDllPath : m_SetsPP.szDlssNRDllPath;
				wchar_t path[MAX_PATH] = {};
				if (HWND h = Item(nID)) {
					::GetWindowTextW(h, path, (int)std::size(path));
				}
				if (wcscmp(path, target)) {
					wcscpy_s(target, MAX_PATH, path);
					SetDirty();
				}
				// Looked for once the typing pauses: a path half typed may name a server that
				// is not there, which Windows takes seconds to say.
				SetTimer(kDllTimer, 400);
				return (INT_PTR)1;
			}
		}

		if (action == CBN_SELCHANGE) {
			// The HDR curve's tune key: one key, one job, as a preset's. The DLSS toggle takes
			// its key whatever is held with it, so the bare key is all it needs to clash.
			if (nID == IDC_HDRCURVE_TUNE_KEY || nID == IDC_HDRCURVE_TUNE_MOD) {
				const int key = TuneKeyShown();
				std::wstring taken;
				if (key && (key & 0xFF) == m_SetsPP.iDlssNRToggleKey) {
					taken = L"the DLSS 5 NR toggle";
				}
				for (int slot = 0; key && slot < PRESET_COUNT; slot++) {
					if (PresetKeyShown(slot) == key) {
						taken = std::format(L"preset {}", slot + 1);
					}
				}
				if (!taken.empty()) {
					MessageBoxW(std::format(L"This shortcut is already used by {}.", taken).c_str(), L"HDR curve", MB_OK | MB_ICONINFORMATION);
					Combo_SelectData(Item(IDC_HDRCURVE_TUNE_KEY), 0);
				}
				if (TuneKeyShown() != m_SetsPP.iHdrCurveTuneKey) {
					m_SetsPP.iHdrCurveTuneKey = TuneKeyShown();
					SetDirty();
				}
				return (INT_PTR)1;
			}
			if (nID == IDC_COMBO13) {
				const int vk = (int)Combo_CurData(Item(IDC_COMBO13));
				if (vk && vk == (TuneKeyShown() & 0xFF)) {
					MessageBoxW(L"This key is already used by the HDR curve's tune.", L"DLSS 5 NR", MB_OK | MB_ICONINFORMATION);
					Combo_SelectData(Item(IDC_COMBO13), 0);
				}
			}

			for (const auto& l : g_lists) {
				if (nID == l.id) {
					const int value = l.bPosition ? (int)Send(l.id, CB_GETCURSEL) : (int)Combo_CurData(Item(l.id));
					if (value != l.field(m_SetsPP)) {
						l.field(m_SetsPP) = value;
						SetDirty();
						if (l.bEnables) {
							EnableControls();
						}
					}
					return (INT_PTR)1;
				}
			}

			// A preset shows its values on this display; Custom keeps those the list showed,
			// to be edited from there.
			if (nID == IDC_HDRCURVE_PRESET) {
				const int value = (int)Combo_CurData(Item(IDC_HDRCURVE_PRESET));
				if (value != m_SetsPP.iHdrCurvePreset && value >= HdrCurve::Custom && value < HdrCurve::PresetCount) {
					if (value == HdrCurve::Custom) {
						HdrCurve::StoreValues(m_SetsPP, HdrCurve::BaseValues(m_SetsPP.iHdrCurvePreset,
							HdrCurve::ValuesOf(m_SetsPP), m_SetsPP.iHdrDisplayMaxNits));
					}
					m_SetsPP.iHdrCurvePreset = value;
					ShowHdrCurveValues();
					SetDirty();
				}
				return (INT_PTR)1;
			}

			if (nID == IDC_COMBO1) {
				const int value = (int)Combo_CurData(Item(IDC_COMBO1));
				if (value != m_SetsPP.iTexFormat) {
					m_SetsPP.iTexFormat = value;
					SetDirty();
#ifdef _WIN64
					Enable(IDC_CHECK19, m_SetsPP.bUseD3D11 && (m_SetsPP.bHdrPassthrough || m_SetsPP.bHdrLocalToneMapping)
						&& m_SetsPP.iTexFormat != TEXFMT_8INT);
#endif
				}
				return (INT_PTR)1;
			}

			if (nID == IDC_COMBO10) {
				// One list for two fields: passthrough, or a local tone mapping of a
				// given kind. By item data: Spline is 7, after a 6 that is Dolby Vision's.
				if (Send(IDC_COMBO10, CB_GETCURSEL) == CB_ERR) {
					return (INT_PTR)1;
				}
				const int value = (int)Combo_CurData(Item(IDC_COMBO10));
				m_SetsPP.bHdrPassthrough = (value == 0);
				m_SetsPP.bHdrLocalToneMapping = (value > 0);
				if (value > 0) {
					m_SetsPP.iHdrLocalToneMappingType = value;
				}
				SetDirty();
				EnableControls();
				return (INT_PTR)1;
			}
		}
	}
	else if (uMsg == WM_HSCROLL) {
		const HWND hCtrl = (HWND)lParam;

		for (const auto& s : g_sliders) {
			if (hCtrl != Item(s.id)) {
				continue;
			}
			const int value = SliderValue(s, (int)Send(s.id, TBM_GETPOS));
			if (value != s.field(m_SetsPP)) {
				s.field(m_SetsPP) = value;
				if (s.idText) {
					SetText(s.idText, s.say(value).c_str());
				}
				if (s.bEnables) {
					EnableControls();
				}
				SetDirty();
				if (s.bLive) {
					// That field alone, on what the renderer has: the rest of the page waits for Apply.
					Settings_t sets;
					m_pVideoRenderer->GetSettings(sets);
					s.field(sets) = value;
					m_pVideoRenderer->SetSettings(sets);
					if (s.id == IDC_HDRCURVE_STRENGTH) {
						m_curveSeen.iHdrCurveStrength = value; // the page's change, not a tune's
					}
				}
			}
			return (INT_PTR)1;
		}
	}

	return (INT_PTR)FALSE;
}

// ---------------------------------------------------------------- presets
//
// A preset is a whole Settings_t kept by the renderer under a key of its own. The
// page only shows the ten rows and passes the buttons on: Save hands over what
// the page is showing, Load takes it back into the page and leaves Apply to the user,
// so that nothing changes on screen before they have seen what they loaded.

// Keys a player is unlikely to need back. The hook swallows whichever is chosen.
static const struct { const wchar_t* name; int vk; } g_presetKeys[] = {
	{ L"None", 0 },
	{ L"F1", VK_F1 }, { L"F2", VK_F2 }, { L"F3", VK_F3 }, { L"F4", VK_F4 },
	{ L"F5", VK_F5 }, { L"F6", VK_F6 }, { L"F7", VK_F7 }, { L"F8", VK_F8 },
	{ L"F9", VK_F9 }, { L"F10", VK_F10 }, { L"F11", VK_F11 }, { L"F12", VK_F12 },
	{ L"Numpad 0", VK_NUMPAD0 }, { L"Numpad 1", VK_NUMPAD1 }, { L"Numpad 2", VK_NUMPAD2 },
	{ L"Numpad 3", VK_NUMPAD3 }, { L"Numpad 4", VK_NUMPAD4 }, { L"Numpad 5", VK_NUMPAD5 },
	{ L"Numpad 6", VK_NUMPAD6 }, { L"Numpad 7", VK_NUMPAD7 }, { L"Numpad 8", VK_NUMPAD8 },
	{ L"Numpad 9", VK_NUMPAD9 },
	{ L"Home", VK_HOME }, { L"End", VK_END }, { L"Insert", VK_INSERT }, { L"Delete", VK_DELETE },
	{ L"Page Up", VK_PRIOR }, { L"Page Down", VK_NEXT }, { L"Pause", VK_PAUSE }, { L"Scroll Lock", VK_SCROLL },
};

// What may be held with the key. Ctrl+1 and Shift+1 are two keys to the hook, so
// ten presets fit on the digits without taking a single one from the player.
static const struct { const wchar_t* name; int held; } g_presetHeld[] = {
	{ L"None", 0 },
	{ L"Ctrl", PRESETKEY_Ctrl }, { L"Shift", PRESETKEY_Shift }, { L"Alt", PRESETKEY_Alt },
	{ L"Ctrl + Shift", PRESETKEY_Ctrl | PRESETKEY_Shift }, { L"Ctrl + Alt", PRESETKEY_Ctrl | PRESETKEY_Alt },
	{ L"Shift + Alt", PRESETKEY_Shift | PRESETKEY_Alt },
	{ L"Ctrl + Shift + Alt", PRESETKEY_Ctrl | PRESETKEY_Shift | PRESETKEY_Alt },
};

// Tags for the tooltips of the 50 controls: unique, and not window handles.
static const char g_presetTags[PRESET_COUNT * 5] = {};

// The key a row is showing, with what is held: nothing held counts without a key.
int CVRSettingsPPage::PresetKeyShown(int slot)
{
	const int vk = (int)Combo_CurData(Item(IDC_PRESET_KEY1 + slot));
	return vk ? (vk | (int)Combo_CurData(Item(IDC_PRESET_MOD1 + slot))) : 0;
}

// The HDR curve's tune key takes the presets' keys and what may be held with them.
void CVRSettingsPPage::FillTuneKeyCombos()
{
	for (const auto& k : g_presetKeys) {
		Combo_AddData(Item(IDC_HDRCURVE_TUNE_KEY), k.name, k.vk);
	}
	for (const auto& h : g_presetHeld) {
		Combo_AddData(Item(IDC_HDRCURVE_TUNE_MOD), h.name, h.held);
	}
}

int CVRSettingsPPage::TuneKeyShown()
{
	const int vk = (int)Combo_CurData(Item(IDC_HDRCURVE_TUNE_KEY));
	return vk ? (vk | (int)Combo_CurData(Item(IDC_HDRCURVE_TUNE_MOD))) : 0;
}

bool CVRSettingsPPage::SameCurve(const Settings_t& a, const Settings_t& b)
{
	return a.bHdrCurve == b.bHdrCurve && a.iHdrCurvePreset == b.iHdrCurvePreset && a.iHdrCurveStrength == b.iHdrCurveStrength
		&& HdrCurve::ValuesOf(a) == HdrCurve::ValuesOf(b);
}

void CVRSettingsPPage::SeeCurve(const Settings_t& from)
{
	m_curveSeen.bHdrCurve = from.bHdrCurve;
	m_curveSeen.iHdrCurvePreset = from.iHdrCurvePreset;
	m_curveSeen.iHdrCurveStrength = from.iHdrCurveStrength;
	HdrCurve::StoreValues(m_curveSeen, HdrCurve::ValuesOf(from));
}

// What the frame generation takes from beside the filter, none of it in the filter's own zip:
// whether each is where the renderer looks for it. And NVIDIA VFG, whether the card the page is on is
// one it is made for: on another, there is nothing to install.
void CVRSettingsPPage::ShowFrameGenStatus()
{
#ifdef _WIN64
	const auto Said = [](const std::wstring& dir) { return dir.empty() ? L"Missing" : L"Detected"; };
	const std::wstring rife = CRifeGenerator::FindRuntime();
	CComPtr<IDXGIFactory1> pFactory;
	CComPtr<IDXGIAdapter> pAdapter;
	if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&pFactory)))) {
		GetAdapter(m_hWnd, pFactory, &pAdapter);
	}
	SetText(IDC_FRAMEGEN_STATUS, std::format(L"Installed libraries:\nVFG: {} / RIFE: {} / TensorRT: {}",
		pAdapter && !CVfgGenerator::TakesGpu(pAdapter) ? L"GPU not compatible" : Said(CVfgGenerator::FindRuntime()), Said(rife),
		Said(CRifeGenerator::FindTensorRT(rife.empty() ? NgxRuntime::ModuleDir() + L"\\RIFE" : rife))).c_str());
#else
	SetText(IDC_FRAMEGEN_STATUS, L"VFG and RIFE: in the 64-bit filter only.");
#endif
}

// What the target asks of the screen the page is on.
void CVRSettingsPPage::ShowFrameGenTarget()
{
	std::wstring text;
	MONITORINFOEXW mi = {};
	mi.cbSize = sizeof(mi);
	GetMonitorInfoW(MonitorFromWindow(m_hWnd, MONITOR_DEFAULTTONEAREST), &mi);
	if (FrameGenTimes(m_SetsPP.iFrameGenTarget)) {
		DEVMODEW now = {};
		now.dmSize = sizeof(now);
		text = EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &now) && now.dmDisplayFrequency > 1
			? std::format(L"the screen stays at {}Hz", now.dmDisplayFrequency) : std::wstring(L"the screen left as it is");
	} else if (m_SetsPP.iFrameGenTarget > 0) {
		const int hz = ScreenRate::PickFor(mi.szDevice, m_SetsPP.iFrameGenTarget);
		text = !hz ? std::wstring(L"not on this screen: its own")
			: hz == m_SetsPP.iFrameGenTarget ? std::format(L"the screen at {}Hz", hz)
			: std::format(L"the screen at {}Hz, {} refreshes each", hz, hz / m_SetsPP.iFrameGenTarget);
	}
	SetText(IDC_FRAMEGEN_TARGET_NOTE, text.c_str());
}

std::wstring CVRSettingsPPage::FilterText(const char* field) const
{
	std::wstring text;
	if (CComQIPtr<IExFilterConfig> pIExFilterConfig = m_pVideoRenderer.p) {
		LPWSTR pstr = nullptr;
		if (S_OK == pIExFilterConfig->Flt_GetString(field, &pstr, nullptr) && pstr) {
			text = pstr;
			CoTaskMemFree(pstr);
		}
	}
	return text;
}

// Whether each DLSS session actually came up, and why not if it did not.
void CVRSettingsPPage::ShowDlssStatuses()
{
	const struct { const char* field; int id; } statuses[] = {
		{ "dlssStatus",   IDC_STATIC28 },
		{ "dlssSRStatus", IDC_STATIC38 },
	};
	for (const auto& s : statuses) {
		const std::wstring status = FilterText(s.field);
		SetText(s.id, status.empty() ? L"" : (L"Status: " + status).c_str());
	}
}

// Whether a session would find its DLL, from the path as the box shows it. That it runs is the
// status line's to say, once the session has been asked for.
void CVRSettingsPPage::ShowDllsFound()
{
#ifdef _WIN64
	SetText(IDC_DLSSNR_DLL_FOUND, !CDlssNR::LocateDll(m_SetsPP.szDlssNRDllPath).empty() ? L"Detected" : L"Missing");
	SetText(IDC_DLSSSR_DLL_FOUND, CDlssSR::DllFound(m_SetsPP.szDlssSRDllPath) ? L"Detected" : L"Missing");
#endif
}

void CVRSettingsPPage::ShowLogoStatus()
{
	const std::wstring status = FilterText("logoStatus");
	SetText(IDC_LOGO_STATUS, status.empty() ? L"" : (L"Logo: " + status).c_str());

	// The list changes only with what the logo's hiding is doing: read again when the
	// status says something else, its percentages and sizes aside.
	std::wstring moved = status;
	std::erase_if(moved, [](wchar_t c) { return iswdigit(c) != 0; });
	if (moved != m_strLogoMoved || Send(IDC_LOGO_LIST, CB_GETCOUNT) <= 0) {
		if (ShowLogoList()) {
			m_strLogoMoved = moved;
		}
	}
}

bool CVRSettingsPPage::ShowLogoList()
{
	if (!Item(IDC_LOGO_LIST) || Send(IDC_LOGO_LIST, CB_GETDROPPEDSTATE)) {
		return false;   // not under the mouse of someone choosing
	}
	const std::wstring list = FilterText("logoList");
	int choice = 0;
	if (CComQIPtr<IExFilterConfig> pIExFilterConfig = m_pVideoRenderer.p) {
		if (FAILED(pIExFilterConfig->Flt_GetInt("logoChoice", &choice))) {
			choice = 0;
		}
	}
	if (list != m_strLogoList || Send(IDC_LOGO_LIST, CB_GETCOUNT) <= 0) {
		m_strLogoList = list;
		Send(IDC_LOGO_LIST, CB_RESETCONTENT);
		Send(IDC_LOGO_LIST, CB_ADDSTRING, 0, (LPARAM)L"Auto");
		for (size_t a = 0; a < list.size();) {
			const size_t b = list.find(L'\n', a);
			const std::wstring name = list.substr(a, b == std::wstring::npos ? std::wstring::npos : b - a);
			if (!name.empty()) {
				Send(IDC_LOGO_LIST, CB_ADDSTRING, 0, (LPARAM)name.c_str());
			}
			if (b == std::wstring::npos) {
				break;
			}
			a = b + 1;
		}
	}
	const int count = (int)Send(IDC_LOGO_LIST, CB_GETCOUNT);
	Send(IDC_LOGO_LIST, CB_SETCURSEL, std::clamp(choice, 0, std::max(count - 1, 0)));
	return true;
}

void CVRSettingsPPage::HideLogoNow()
{
	m_SetsPP.bHideLogo = true;
	SetCheck(IDC_HIDE_LOGO, true);
	Settings_t current;
	m_pVideoRenderer->GetSettings(current);
	if (!current.bHideLogo) {
		current.bHideLogo = true;
		m_pVideoRenderer->SetSettings(current);
		m_pVideoRenderer->SaveSettings();
	}
	EnableControls();
}

void CVRSettingsPPage::ShowPresets()
{
	for (int slot = 0; slot < PRESET_COUNT; slot++) {
		HWND hKey = Item(IDC_PRESET_KEY1 + slot);
		HWND hHeld = Item(IDC_PRESET_MOD1 + slot);
		if (!hKey || !hHeld) {
			return;   // the section is not there
		}
		SendMessageW(hKey, CB_RESETCONTENT, 0, 0);
		for (const auto& k : g_presetKeys) {
			Combo_AddData(hKey, k.name, k.vk);
		}
		// Digits and letters, whose virtual key is their own character.
		for (wchar_t c = L'0'; c <= L'Z'; c = (c == L'9') ? L'A' : c + 1) {
			const wchar_t text[2] = { c, 0 };
			Combo_AddData(hKey, text, c);
		}
		SendMessageW(hHeld, CB_RESETCONTENT, 0, 0);
		for (const auto& h : g_presetHeld) {
			Combo_AddData(hHeld, h.name, h.held);
		}
		wchar_t name[64] = {};
		int vk = 0;
		const HRESULT hr = m_pVideoRenderer->GetPresetInfo(slot, name, (int)std::size(name), &vk);
		SetText(IDC_PRESET_NAME1 + slot, name);
		Send(IDC_PRESET_NAME1 + slot, EM_SETLIMITTEXT, std::size(name) - 1, 0);
		Combo_SelectData(hKey, vk & 0xFF);
		Combo_SelectData(hHeld, vk & ~0xFF);
		Enable(IDC_PRESET_LOAD1 + slot, hr == S_OK);

		AddHint(IDC_PRESET_NAME1 + slot, L"Name of this preset, shown briefly on the picture when its shortcut is used.", (UINT_PTR)&g_presetTags[slot * 5]);
		AddHint(IDC_PRESET_MOD1 + slot, L"Held with the key on the right, as in Ctrl+1. None: the key alone.", (UINT_PTR)&g_presetTags[slot * 5 + 4]);
		AddHint(IDC_PRESET_KEY1 + slot, L"Applies this preset during playback. The player no longer receives this shortcut, "
			"except while you type in a text box.\n"
			"The picture blinks if the preset changes the bit depth. Direct3D 11 or 9 changes at the "
			"next film.", (UINT_PTR)&g_presetTags[slot * 5 + 1]);
		AddHint(IDC_PRESET_SAVE1 + slot, L"Stores the settings of the page in this preset, applied or not. Takes effect at "
			"once, without Apply.", (UINT_PTR)&g_presetTags[slot * 5 + 2]);
		AddHint(IDC_PRESET_LOAD1 + slot, L"Puts this preset back into the page. Nothing changes until you click Apply.", (UINT_PTR)&g_presetTags[slot * 5 + 3]);
	}
}

bool CVRSettingsPPage::OnPresetCommand(int nID, int action)
{
	const auto Row = [nID](int first) { return (nID >= first && nID < first + PRESET_COUNT) ? nID - first : -1; };
	const auto NameOf = [this](int slot, wchar_t* name, int count) {
		name[0] = 0;
		if (HWND h = Item(IDC_PRESET_NAME1 + slot)) {
			::GetWindowTextW(h, name, count);
		}
	};

	if (int slot = Row(IDC_PRESET_NAME1); slot >= 0) {
		if (action == EN_CHANGE) {
			SetDirty();
		}
		return true;
	}

	if (int slot = (std::max)(Row(IDC_PRESET_KEY1), Row(IDC_PRESET_MOD1)); slot >= 0) {
		if (action != CBN_SELCHANGE) {
			return true;
		}
		// One key, one job: the hook can only do one thing with it. The toggle key
		// answers whatever is held, so it is only the bare key that it takes.
		const int key = PresetKeyShown(slot);
		std::wstring taken;
		if (key && key == m_SetsPP.iDlssNRToggleKey) {
			taken = L"the DLSS 5 NR toggle";
		}
		if (key && key == TuneKeyShown()) {
			taken = L"the HDR curve's tune";
		}
		for (int other = 0; key && other < PRESET_COUNT; other++) {
			if (other != slot && PresetKeyShown(other) == key) {
				taken = std::format(L"preset {}", other + 1);
			}
		}
		if (!taken.empty()) {
			MessageBoxW(std::format(L"This shortcut is already used by {}.", taken).c_str(), L"Presets", MB_OK | MB_ICONINFORMATION);
			Combo_SelectData(Item(IDC_PRESET_KEY1 + slot), 0);
		}
		SetDirty();
		return true;
	}

	if (int slot = Row(IDC_PRESET_SAVE1); slot >= 0) {
		if (action == BN_CLICKED) {
			// The one box whose value is only read on Apply.
			Settings_t sets = m_SetsPP;
			wchar_t text[16] = {};
			if (HWND h = Item(IDC_EDIT_DISPLAYMAX)) {
				::GetWindowTextW(h, text, (int)std::size(text));
				const int nits = _wtoi(text);
				if (nits >= HDR_NITS_MIN && nits <= HDR_NITS_MAX) {
					sets.iHdrDisplayMaxNits = nits;
				}
			}
			wchar_t name[64] = {};
			NameOf(slot, name, (int)std::size(name));
			if (SUCCEEDED(m_pVideoRenderer->SavePreset(slot, sets, name, PresetKeyShown(slot)))) {
				Enable(IDC_PRESET_LOAD1 + slot, TRUE);
				m_shipPending &= ~(1u << slot);
			}
		}
		return true;
	}

	if (int slot = Row(IDC_PRESET_LOAD1); slot >= 0) {
		if (action == BN_CLICKED) {
			Settings_t sets;
			// One Default has put back and Apply not yet written is the one its row shows.
			const ShippedPresets::Preset* pShipped = (m_shipPending & (1u << slot)) ? ShippedPresets::InSlot(slot) : nullptr;
			if (pShipped) {
				sets = ShippedPresets::SettingsOf(*pShipped);
			}
			if (pShipped || S_OK == m_pVideoRenderer->LoadPreset(slot, sets)) {
				// What belongs to the installation, the room and the screen stays as
				// the page has it (KeepOutOfPreset), as when a preset's key recalls it.
				KeepOutOfPreset(sets, m_SetsPP);
				m_SetsPP = sets;
				SetControls();
				EnableControls();
				SetDirty();
			}
		}
		return true;
	}
	return false;
}

// The names and keys are the page's to edit like anything else, so they go in with
// Apply; what a preset holds went in when Save was pressed.
void CVRSettingsPPage::ApplyPresetNames()
{
	for (int slot = 0; slot < PRESET_COUNT; slot++) {
		HWND hName = Item(IDC_PRESET_NAME1 + slot);
		HWND hKey = Item(IDC_PRESET_KEY1 + slot);
		if (!hName || !hKey) {
			return;
		}
		wchar_t name[64] = {};
		::GetWindowTextW(hName, name, (int)std::size(name));
		m_pVideoRenderer->SetPresetInfo(slot, name, PresetKeyShown(slot));
	}
}

// Default's side of the presets the filter comes with: their names and keys in their rows,
// a key that another row, the DLSS 5 NR toggle or the HDR curve's tune already takes shown as
// None, as choosing it in the list would have it. What they hold goes in with Apply.
void CVRSettingsPPage::ShowShippedPresets()
{
	for (const auto& p : ShippedPresets::kPresets) {
		if (!Item(IDC_PRESET_NAME1 + p.slot) || !Item(IDC_PRESET_KEY1 + p.slot)) {
			return;   // the section is not there
		}
		int key = p.key;
		for (int other = 0; other < PRESET_COUNT; other++) {
			if (other != p.slot && PresetKeyShown(other) == key) {
				key = 0;
			}
		}
		if (key == m_SetsPP.iDlssNRToggleKey || key == TuneKeyShown()) {
			key = 0;
		}
		SetText(IDC_PRESET_NAME1 + p.slot, p.name);
		Combo_SelectData(Item(IDC_PRESET_KEY1 + p.slot), key & 0xFF);
		Combo_SelectData(Item(IDC_PRESET_MOD1 + p.slot), key & ~0xFF);
		m_shipPending |= 1u << p.slot;
	}
}

HRESULT CVRSettingsPPage::OnApplyChanges()
{
	BOOL translated = FALSE;
	int displayMaxNits = 0;
	if (HWND h = Item(IDC_EDIT_DISPLAYMAX)) {
		wchar_t text[16] = {};
		::GetWindowTextW(h, text, (int)std::size(text));
		translated = (text[0] != L'\0');
		displayMaxNits = _wtoi(text);
	}
	// Both ends are allowed, as the message says and as the registry reads it back.
	if (!translated || displayMaxNits < HDR_NITS_MIN || displayMaxNits > HDR_NITS_MAX) {
		MessageBoxW(L"Display peak brightness (HDR and HDR curve tabs): enter a number from 100 to 10000 nits.", L"MPCVR-Plus",
			MB_OK | MB_ICONERROR);
	}
	else {
		m_SetsPP.iHdrDisplayMaxNits = displayMaxNits;
	}

	// The DLL paths are free text; an empty box means "locate it automatically".
	if (HWND h = Item(IDC_EDIT7)) {
		::GetWindowTextW(h, m_SetsPP.szDlssNRDllPath, (int)std::size(m_SetsPP.szDlssNRDllPath));
	}
	if (HWND h = Item(IDC_EDIT9)) {
		::GetWindowTextW(h, m_SetsPP.szDlssSRDllPath, (int)std::size(m_SetsPP.szDlssSRDllPath));
	}

	m_pVideoRenderer->SetSettings(m_SetsPP);
	m_pVideoRenderer->SaveSettings();
	if (m_shipPending) {
		if (CComQIPtr<IExFilterConfig> pIExFilterConfig = m_pVideoRenderer.p) {
			pIExFilterConfig->Flt_SetInt("cmd_shipPresets", (int)m_shipPending);
		}
		for (const auto& p : ShippedPresets::kPresets) {
			if (m_shipPending & (1u << p.slot)) {
				Enable(IDC_PRESET_LOAD1 + p.slot, TRUE);
			}
		}
		m_shipPending = 0;
	}
	ApplyPresetNames();

	m_oldSDRDisplayNits = m_SetsPP.iSDRDisplayNits;
	m_oldVideoDelay = m_SetsPP.iVideoDelay;
	m_oldHdrCurveStrength = m_SetsPP.iHdrCurveStrength;
	m_bDlssNRSeen = m_SetsPP.bDlssNR;
	SeeCurve(m_SetsPP);

	ShowHdrCurveValues(); // a value typed out of its range shows the one kept
	EnableControls(); // what was just applied decides part of the greying

	ShowDlssStatuses(); // and whether the DLSS sessions came up with it

	return S_OK;
}

void CVRSettingsPPage::AddHint(int id, LPCWSTR text, UINT_PTR tag)
{
	HWND hItem = Item(id);
	if (!hItem) {
		return;
	}
	if (!m_hHint) {
		m_hHint = CreateHintWindow(m_Dlg, 30000);   // the longest takes most of that to read
	}
	const HWND hParent = ::GetParent(hItem);

	// Not sizeof(TOOLINFOW): that includes lpReserved, and a comctl32 that predates
	// it refuses the whole call rather than ignore the tail -- silently, which is how
	// a page ends up with every tooltip missing and nothing to show for it.
	TOOLINFOW ti = { TTTOOLINFOW_V2_SIZE };
	ti.uFlags = TTF_SUBCLASS | TTF_IDISHWND;
	ti.hwnd = hParent;
	ti.uId = (UINT_PTR)hItem;
	ti.lpszText = const_cast<LPWSTR>(text);
	SendMessageW(m_hHint, TTM_ADDTOOLW, 0, (LPARAM)&ti);

	// A greyed control is given no mouse at all, so the tool above never fires for
	// one -- and a greyed control is exactly the one whose tip says why it is greyed.
	// The same text goes in a second time as a rectangle on the dialog, which does
	// get the mouse there. The two cannot both fire: whichever of the control and the
	// dialog is being given the mouse is the one holding a tool under the pointer.
	//
	// uId only has to be unique among the tools on this dialog, and the tools above
	// have taken the window handles. The address of the hint's own row in the table
	// is unique, outlives the page, and is not a window handle.
	RECT rc = {};
	::GetWindowRect(hItem, &rc);
	::MapWindowPoints(nullptr, hParent, (POINT*)&rc, 2);
	TOOLINFOW area = { TTTOOLINFOW_V2_SIZE };
	area.uFlags = TTF_SUBCLASS;
	area.hwnd = hParent;
	area.uId = tag;
	area.rect = rc;
	area.lpszText = const_cast<LPWSTR>(text);
	SendMessageW(m_hHint, TTM_ADDTOOLW, 0, (LPARAM)&area);
}
