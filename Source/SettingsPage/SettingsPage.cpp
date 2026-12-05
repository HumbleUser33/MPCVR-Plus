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
#include "../../Include/FilterInterfaces.h"
#include <uxtheme.h>
#include "SettingsPage.h"
#include "Greying.h"
#include "HostDialogTheme.h"
#include "../HdrCurve.h"
#include "../FrameGen/vfg/VfgGenerator.h"
#include "../FrameGen/ScreenRate.h"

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

static int FlowDividerPos(int divider)
{
	for (int pos = 0; pos < (int)std::size(s_FlowNotches); pos++) {
		if (s_FlowNotches[pos] == divider) {
			return pos;
		}
	}
	return (int)std::size(s_FlowNotches) - 1;   // Auto
}

static int FlowDividerAt(int pos)
{
	return s_FlowNotches[std::clamp(pos, 0, (int)std::size(s_FlowNotches) - 1)];
}

// DLSS 5 NR's working size, per cent of the picture's.
static std::wstring ScaleText(int value)
{
	return std::format(L"{}%", value);
}

// The video delay goes both ways, so it says which.
static std::wstring DelayText(int ms)
{
	return ms ? std::format(L"{:+} ms", ms) : std::wstring(L"0 ms");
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
	SendMessageW(hhint, TTM_SETMAXTIPWIDTH, 0, 470);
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
// The filter's own key (OPT_REGKEY_VIDEORENDERER in VideoRenderer.cpp).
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

// What each option does, when it applies and what it needs. The measurements and the
// reasoning are in README-DLSS5.md; a tooltip that has to be read twice is one nobody reads,
// and one that quotes a measurement goes out of date with the next driver.
static const struct { int id; const wchar_t* text; } g_hints[] = {
	// The page
	{ IDC_BUTTON1,
		L"Restores the default settings of every tab, except the DLSS settings (the DLSS 5 NR tab "
		"has its own Default button) and the presets.\n"
		"The video delay is reset too." },

	// Source
	{ IDC_CHECK1,
		L"Renders with Direct3D 11 instead of Direct3D 9.\n"
		"Required by most MPCVR-Plus features: DLSS, the neural upscalers, the chroma "
		"replacement, sharpening, HDR output and Render ahead.\n"
		"Windows 7 SP1 or later. On Windows 7, the GPU video processor is not available with "
		"Direct3D 11." },
	{ IDC_COMBO1,
		L"Bit depth of the pictures the renderer works on.\n"
		"Auto: 16-bit float for HDR output (HDR video sent in HDR, and RTX Video HDR), 10-bit for "
		"other sources above 8 bits, 8-bit otherwise.\n"
		"DLSS 5 NR always works in 16-bit float, whatever is chosen here. RTX Video HDR does not "
		"run in 8-bit." },
	{ IDC_STATIC1,
		L"Video converted by the GPU's hardware video processor.\n"
		"Hardware deinterlacing, RTX Video Super Resolution and RTX Video HDR only work on "
		"formats ticked here.\n"
		"If disabled, video is converted and resized by the shaders, with the methods chosen in "
		"the Chroma and Scaling tabs." },
	{ IDC_CHECK7,
		L"8-bit 4:2:0: most 8-bit video." },
	{ IDC_CHECK8,
		L"10 and 16-bit 4:2:0: 10-bit video, including most HDR video." },
	{ IDC_CHECK9,
		L"8-bit 4:2:2." },
	{ IDC_CHECK4,
		L"Every other format the video processor accepts. Unticked, they are converted by the "
		"shaders." },
	{ IDC_COMBO9,
		L"Deinterlacing of interlaced video by the GPU video processor.\n"
		"Only for interlaced sources in a format the processor converts (see GPU video "
		"processor).\n"
		"'With future frames' is a workaround for some drivers: try it only if interlaced video "
		"judders." },
	{ IDC_CHECK3,
		L"Shows one picture per field: 50i plays as 50p instead of 25p, for smoother motion, with "
		"twice the pictures to process.\n"
		"Needs hardware deinterlacing on, and an interlaced source converted by the video "
		"processor." },
	{ IDC_CHECK17,
		L"For an interlaced 4:2:0 source converted by the shaders (its format unticked above, or "
		"Dolby Vision): blends the two fields instead of showing combing. Softer, but no combing.\n"
		"Progressive video is not affected." },

	// Chroma
	{ IDC_COMBO5,
		L"Rebuilds the colour (chroma) from 4:2:0 and 4:2:2 video to full resolution.\n"
		"Used when the shaders convert the picture: formats unticked in Source, Dolby Vision, or "
		"with the replacement below. Greyed while the video processor converts every format.\n"
		"Listed from best to simplest, as they measured on film along the edges, where colour "
		"bleeds. EWA Lanczos Sharp, the default, EWA Ginseng and Jinc are within a few hundredths "
		"of a decibel of one another; EWA Lanczos4 Sharpest keeps more colour overall and less at "
		"the edges; RAVU-zoom is the one for drawn lines.\n"
		"All but Catmull-Rom, Bilinear and Nearest-neighbor need Direct3D 11 and 4:2:0 video; "
		"Catmull-Rom is used otherwise." },
	{ IDC_CHECK27,
		L"The shaders rebuild the colour with the method above, then hand the video processor a "
		"full-resolution (4:4:4) picture, which it goes on converting and resizing. Better colour "
		"detail, most visible on 10-bit video.\n"
		"Progressive 4:2:0 and 4:2:2 video only. Direct3D 11.\n"
		"Not compatible with RTX Video Super Resolution, which the driver does not apply to 4:4:4 "
		"pictures." },

	// Scaling
	{ IDC_CHECK5,
		L"The GPU video processor resizes the picture instead of the shaders: fast, but lower "
		"quality than the Upscaling and Downscaling methods, which are then greyed.\n"
		"Required for Video Super Resolution.\n"
		"With DLSS 5 NR on, the processor enlarges what the network outputs. DLSS Super "
		"Resolution, when on, does the enlarging instead.\n"
		"Greyed while a Dolby Vision video plays: the shaders then process the whole picture. "
		"Leave 'Prefer Dolby Vision over PQ and HLG' (HDR tab) off to keep the video processor on "
		"files that also carry an HDR10 layer." },
	{ IDC_COMBO8,
		L"Asks the graphics driver to sharpen the picture with its Video Super Resolution (NVIDIA "
		"RTX, or Intel UHD 610 and later) while the video processor enlarges it, for sources up "
		"to the chosen size.\n"
		"Needs 'Use the video processor for resizing', every format ticked in Source, Windows 10, "
		"Direct3D 11 and the 64-bit filter.\n"
		"Greyed while DLSS Super Resolution or the chroma replacement (Chroma tab) is on: the "
		"driver does not process the 4:4:4 picture the replacement produces.\n"
		"With DLSS 5 NR on, it applies after the network and halves the colour resolution again: "
		"choose Off to keep full colour." },
	{ IDC_COMBO2,
		L"Enlarges the picture when the shaders do the resizing. Greyed while the video processor "
		"resizes or DLSS Super Resolution is on.\n"
		"Listed from best to simplest. ArtCNN, RAVU-zoom and FSRCNNX are neural upscalers: "
		"sharper but much heavier, Direct3D 11 only (Catmull-Rom otherwise). ArtCNN also reduces "
		"noise. 'AR' versions limit ringing (halos around edges).\n"
		"A neural upscaler costs the same at any enlargement, even a tiny one: see the option "
		"below." },
	{ IDC_CHECK29,
		L"Uses the method chosen below when the picture grows by less than 5 % on both sides, for "
		"example a slightly cropped 4K film on a 4K screen. A neural upscaler costs as much there "
		"as for a large enlargement, for no visible gain.\n"
		"The statistics show which method is really in use." },
	{ IDC_COMBO16,
		L"Method used for enlargements under 5 %. A classic filter (Catmull-Rom, Lanczos, Jinc2m) "
		"is enough at that size." },
	{ IDC_COMBO3,
		L"Reduces the picture when the shaders do the resizing. Greyed while the video processor "
		"resizes.\n"
		"Listed from best to simplest. The first three are close: Spline36 shows the least "
		"ringing, Bicubic sharp the most contrast, Lanczos is in between." },
	{ IDC_CHECK25,
		L"Enlarges the picture with NVIDIA DLSS Super Resolution. It takes over the enlarging from "
		"the video processor and the Upscaling method.\n"
		"It also cleans grain and compression noise.\n"
		"Runs only when the picture is enlarged, up to 4 times; the Upscaling method finishes "
		"larger enlargements.\n"
		"Needs an NVIDIA RTX card, the 64-bit filter, Direct3D 11 and nvngx_dlss.dll. Works with "
		"or without DLSS 5 NR.\n"
		"Experimental: moving subjects can still shimmer on grainy film." },
	{ IDC_CHECK28,
		L"Also runs DLSS when the picture is already shown at its own size (for example a 4K film "
		"on a 4K screen), to clean it without enlarging it. Games call this DLAA.\n"
		"A picture that is shrunk (a 4K film on a 1440p screen) is first brought to the screen's "
		"size by the Downscaling method, and DLSS then runs on it the same way.\n"
		"Costs a full DLSS pass at the output size, which at 4K needs a high-end card: watch "
		"'skipped' and the sync offset in the statistics.\n"
		"Needs 'Use DLSS Super Resolution'." },
	{ IDC_STATIC_DLAA_AFTER_NOTE,
		L"'Apply DLAA after scaling' was here. It is the Picture cleaner now, on the Detail tab, "
		"before or after the resizing, with a preset of its own." },
	{ IDC_COMBO15,
		L"Which DLSS model DLSS Super Resolution runs. Automatic lets DLSS choose for the "
		"enlargement ratio.\n"
		"The Picture cleaner on the Detail tab has its own." },
	{ IDC_EDIT9,
		L"Path to nvngx_dlss.dll, or to its folder (the file must keep this name). Leave empty to "
		"search next to the filter, then one and two folders up." },
	{ IDC_BUTTON4,
		L"Browse for nvngx_dlss.dll." },

	// Detail
	{ IDC_SHARPEN,
		L"Sharpens the picture after resizing, also applies to native screen resolution videos.\n"
		"Adaptive-Sharpen does not amplify grain, but is heavier.\n"
		"Unsharp + Clamp is lighter and shows less ringing on clean video.\n"
		"AMD CAS (FidelityFX contrast adaptive sharpening) sits between the two, nearly as light.\n"
		"Direct3D 11." },
	{ IDC_SHARPEN_LEVEL,
		L"Strength from 1 to 5, the same for every method. 3 is recommended; 4 and 5 sharpen "
		"beyond the original detail." },
	{ IDC_CHECK10,
		L"Adds a very fine noise before output so that smooth gradients (skies, fades to black) "
		"don't show banding.\n"
		"Negligible cost: leave it on." },
	{ IDC_DITHER_MOVING,
		L"Moves that noise every picture instead of leaving it in place. The eye averages "
		"several pictures, so a gradient then looks smoother still, with no fixed pattern; on a "
		"still picture the noise can be seen to move up close.\n"
		"Direct3D 11. Off by default." },
	{ IDC_DEBLOCK,
		L"Removes the 8x8 blocks and the ringing that strong compression leaves (DVDs, standard-"
		"definition TV, XviD and DivX files), on the decoded picture before it is converted or resized.\n"
		"PP7 is light. SPP takes the blocks out further and keeps more of the picture, for about "
		"three times the GPU time: for a powerful card.\n"
		"On clean video it only softens fine texture: leave it off for Blu-ray and good encodes.\n"
		"Progressive video, Direct3D 11. Not with RTX Video Super Resolution, which cleans the "
		"picture itself." },
	{ IDC_DEBLOCK_LEVEL,
		L"Strength from 1 to 5: match it to how damaged the source is. Higher levels remove "
		"stronger blocks, and more fine detail with them." },
	{ IDC_DEBAND,
		L"Smooths the steps that compression leaves in skies, walls and fades, on the decoded "
		"picture before it is converted or resized. Only differences of a few levels are smoothed: "
		"edges and detail are kept.\n"
		"Progressive video, Direct3D 11. Not with RTX Video Super Resolution, which cleans the "
		"picture itself." },
	{ IDC_DEBAND_LEVEL,
		L"Strength from 1 to 5. Raise it until the bands are gone; too high flattens soft "
		"shading." },
	{ IDC_DLAA_AFTER,
		L"Runs NVIDIA DLSS in its DLAA mode on the picture to clean it: grain, compression noise "
		"and jagged edges, steadied from one picture to the next by the motion. It resizes nothing.\n"
		"GPU heavy: a full DLSS pass on every picture, at the size chosen beside it. Watch "
		"'skipped' and the sync offset in the statistics.\n"
		"One or the other with 'Use DLSS Super Resolution' (Scaling tab), which cleans as it "
		"enlarges. Uses its DLL. Needs an NVIDIA RTX card, the 64-bit filter and Direct3D 11.\n"
		"Experimental: a heavily grained film keeps some of its grain." },
	{ IDC_DLAA_PLACE,
		L"Where the Picture cleaner runs.\n"
		"After scaling, recommended: on the picture once it has been resized, whoever resized it "
		"(the Upscaling or Downscaling method, an mpv prescaler, or the video processor with or "
		"without RTX Video Super Resolution), at the size it is shown at. It cleaned film grain "
		"best there; at 4K it needs a high-end card.\n"
		"Before scaling: on the film at its own size, so that what enlarges it enlarges a clean "
		"picture. Lighter when the film is smaller than the screen. The video processor, when it "
		"resizes, does so after it." },
	{ IDC_DLAA_PRESET,
		L"Which DLSS model the Picture cleaner runs, apart from DLSS Super Resolution's. "
		"Automatic lets DLSS choose; the statistics name the model it chose." },
	{ IDC_DLAA_AFTER_NR,
		L"Where DLSS 5 NR runs on the same side of the resizing as the Picture cleaner (after it "
		"with 'Apply after upscaling' on the DLSS 5 NR tab, before it otherwise), puts the cleaner "
		"after the network instead of before it.\n"
		"Where they run on different sides, the order is already set." },
	{ IDC_HIDE_LOGO,
		L"Hides a TV channel's logo: worked out from under it where it is see-through, filled in "
		"from round it where it is opaque. Each logo found is kept, and hidden again on the next "
		"films of the same size.\n"
		"Progressive video, Direct3D 11. Stays on with RTX Video Super Resolution, which does not "
		"hide logos." },
	{ IDC_LOGO_MARGIN,
		L"Pixels round the logo worked with it, for an edge the encoder smeared: raise it if a "
		"faint outline of the logo still shows. Each pixel more makes the patch filled in larger, "
		"which shows on a detailed background: 1 is recommended." },
	{ IDC_LOGO_FIND,
		L"Looks for the logo on the film playing: about 15 seconds of the film to find it, and it is "
		"hidden from about 30; it gets better over the next minute and a half. Ticks the box and "
		"takes effect at once, with no Apply. The logo must stay put." },
	{ IDC_LOGO_FORGET,
		L"Forgets every logo kept, and stops hiding the one on screen." },
	{ IDC_LOGO_LIST,
		L"The logos kept for pictures the size of the film playing, by their size and where they "
		"sit, the last used first. Automatic: the one on screen is recognised by itself, or found "
		"with Find the logo. Choose one to hide it now if it was not recognised: it ticks the box "
		"and takes effect at once, with no Apply, for the film playing." },

	// DLSS 5 NR
	{ IDC_DLSSNR_ENABLE,
		L"Runs NVIDIA DLSS 5 neural rendering on every picture: the network rebuilds detail, "
		"texture and local contrast, in the style chosen on the right.\n"
		"It works at the source's size, before resizing (unless 'Apply after upscaling'); the "
		"resizing is unchanged and happens afterwards.\n"
		"Needs an NVIDIA RTX card, Direct3D 11, the 64-bit filter and nvngx_dlssnr.dll. Uses "
		"16-bit processing and several hundred MB of video memory." },
	{ IDC_CHECK23,
		L"Runs the network on the enlarged video instead of its native resolution. Much heavier: "
		"from 1080p to 4K that is four times the pixels." },
	{ IDC_COMBO13,
		L"Key that switches DLSS 5 NR on and off during playback.\n"
		"The filter captures this key, so choose one the player doesn't need. None: no shortcut." },
	{ IDC_EDIT7,
		L"Path to nvngx_dlssnr.dll. Leave empty to search next to the filter, then one and two "
		"folders up." },
	{ IDC_BUTTON2,
		L"Browse for nvngx_dlssnr.dll." },
	{ IDC_SLIDER7,
		L"Steadies the network's changes over time, so the picture doesn't shimmer from one frame "
		"to the next, without delaying the video.\n"
		"It follows the motion NVIDIA Optical Flow measures, raw, which the Frame generation tab's "
		"Motion vectors set.\n"
		"100 is recommended. 0 turns the stabilizer off; the network keeps its motion vectors." },
	{ IDC_SLIDER10,
		L"Resolution at which the motion is measured: by NVIDIA Optical Flow, once a picture, for "
		"every step that follows it -- DLSS 5 NR (its network and its stabilizer), DLSS Super "
		"Resolution, the DLAA Picture cleaner and EchoFG; by NVIDIA VFG, its own; and by EchoStorm, on "
		"the two pictures EchoFG makes one between. 1/4, 1/3, 1/2 or 2/3 of the film's picture, or "
		"Full size.\n"
		"Auto, the default, gives each what it was tuned with: Optical Flow about 540 lines, half "
		"size for a 1080p film, a quarter for a 4K one. Full size costs about twice as much at 1080p and six "
		"times at 4K, and measured at most 0.1 dB better for EchoFG on a film and no better for "
		"DLSS Super Resolution.\n"
		"NVIDIA VFG has 540 lines at Auto. On a film at 1080p its medium model made 38.3 dB on 270 "
		"lines for 1.9 ms of GPU a picture, 38.6 on 360 for 2.4, 38.85 on 540 for 4.5 and 38.9 on "
		"1080 for 14; its low model 37.9 for 0.8, 38.1 for 0.9, 38.4 for 1.2 and 38.6 for 3.5. Its "
		"high model has one size.\n"
		"EchoStorm works at the size of the pictures made, half of it or a quarter, whichever has at "
		"least the lines asked for; at Auto the pictures' size up to 2560 pixels wide and half above. "
		"On a film EchoFG made 38.18, 38.16 and 38.09 dB at the three at 1080p, for 1.3, 0.8 and 0.5 "
		"ms a pair; at 4K 38.41, 38.44 and 38.43, for 4.6, 1.8 and 1.3 ms." },
	{ IDC_MOTION_DLSS,
		L"The motion vectors DLSS 5 NR's network and DLSS Super Resolution are given.\n"
		"Cleaned, recommended: each block is drawn to the picture's global motion where it lies "
		"within its noise, and the moving ones are steadied, so a still background stays still and "
		"a moving subject does not shimmer. Camera: the same, the global motion found on frames "
		"blurred first and as a camera moves -- a translation, a zoom and a rotation; under DLSS "
		"Super Resolution on grained film the pans 0.5 to 0.8 dB better, a still picture under old "
		"film grain a little grainier, and DLSS 5 NR the same either way. "
		"Raw: NVIDIA Optical Flow as it comes; under DLSS Super Resolution a still background "
		"shimmered half as much again, and a moving subject six times as much.\n"
		"The DLAA Picture cleaner always takes Camera, strict: a block keeps a motion of its own "
		"only where that matches the pictures at least twice as well as the camera's. While it "
		"runs every step given cleaned vectors gets those, the motion being measured once.\n"
		"On a change of shot all leave the picture, so that DLSS Super Resolution forgets the "
		"shot before." },
	{ IDC_MOTION_MADE,
		L"What the pictures EchoFG makes stand on, for the frame generation and the 60Hz "
		"hiccups alike. NVIDIA VFG measures its own.\n"
		"Auto, recommended: NVIDIA Optical Flow as it comes where it runs, EchoStorm elsewhere. "
		"Against the pictures truly between two on a film, EchoFG made 38.3 dB on Optical Flow, "
		"38.2 on EchoStorm and 37.4 on Optical Flow cleaned, camera or not: the cleaning "
		"that steadies DLSS draws moving things to the motion of the whole, and a picture made half "
		"way shows it.\n"
		"Camera + raw, Edge Aegis: the camera field, given Optical Flow's raw vector a pixel at a time "
		"where it matches the picture before better, then Edge Aegis checking it against Optical "
		"Flow's vectors the other way round. Under heavy film grain it was level with Optical Flow "
		"raw over the whole picture (34.57 dB at 1080p, 34.74 against 34.82 at 4K) and better along "
		"the edges, where a pan brings new picture in (34.21 against 33.80, and 34.47 against 34.30); "
		"on clean film 0.18 dB below it. It costs 3.1 ms a picture of the film at 1080p on an RTX "
		"4060 where Optical Flow raw takes 0.9, and 6.5 at 4K with Edge Aegis at half resolution." },
	{ IDC_MOTION_EDGE_AEGIS,
		L"Veyra's Edge Aegis, on EchoStorm's vectors: each one refined along the edges by matching "
		"the two pictures again, checked against the vectors EchoStorm measures the other way round, "
		"and filled from its neighbours where it still does not hold. For the frame generation and "
		"the 60Hz hiccups alike.\n"
		"On scenes whose motion is known it brought EchoStorm's error from 2.07 to 1.86 pixels. On a "
		"film EchoFG made 38.12 dB with it and 38.18 without at 1080p. It costs EchoStorm once more, "
		"backward, and 1.5 ms at 1080p on an RTX 4060. Off is recommended.\n"
		"EchoFG's Camera + raw always runs it, on Optical Flow's vectors." },
	{ IDC_MOTION_EDGE_AEGIS_HALF,
		L"Edge Aegis on a picture more than 2560 pixels wide at half its size each way, the vectors "
		"brought back, on EchoStorm's or under Camera + raw. On EchoStorm's, on a film at 4K EchoFG "
		"made 38.36 dB, against 38.20 with Edge Aegis at the picture's size and 38.35 without it, for "
		"2.1 ms on an RTX 4060 where the picture's size took 6.1; under Camera + raw the same picture "
		"for 3.5 ms where it took 7.2. Recommended." },
	{ IDC_COMBO11,
		L"The look the network aims for. Default is recommended; Natural and Cinematic are "
		"NVIDIA's other styles." },
	{ IDC_COMBO12,
		L"Network variant. The current DLL contains a single network, so every preset gives the "
		"same result." },
	{ IDC_CHECK21,
		L"Lets the network find skin (faces, hands) by itself, so that Skin detail applies there "
		"and Detail everywhere else.\n"
		"Off: the whole picture is treated alike, and Skin detail has no effect.\n"
		"Recommended: on." },
	{ IDC_SLIDER3,
		L"Overall strength of the effect, from 0 (none) to 2.00. 1.00 is the network's own result; "
		"above it, its changes are amplified." },
	{ IDC_SLIDER4,
		L"Local contrast added by the network. Keeping it low is recommended." },
	{ IDC_SLIDER5,
		L"Fine detail added by the network. Keeping it low is recommended." },
	{ IDC_SLIDER6,
		L"Fine detail added on skin (faces, hands), which Auto mask finds, set apart from Detail. "
		"From -1.00 to 2.00.\n"
		"No effect while Auto mask is off." },
	{ IDC_SLIDER9,
		L"Size at which the network works, as a percentage of the picture. Its cost follows the "
		"number of pixels: lower is much faster, useful for 4K video on mid-range GPUs.\n"
		"The picture itself keeps its native lossless resolution, only DLSS 5 NR is at lower "
		"resolution." },
	{ IDC_BUTTON3,
		L"Restores the recommended DLSS settings. Kept as they are: whether DLSS 5 NR and DLSS SR "
		"are on, the toggle key, the DLL paths and the working size.\n"
		"Also resets the DLSS SR preset and DLAA (Scaling tab), and the Picture cleaner's preset "
		"and its order with DLSS 5 NR (Detail tab)." },

	// HDR
	{ IDC_CHECK18,
		L"For files that carry both Dolby Vision and an HDR10 (PQ) or HLG layer: adapts the Dolby "
		"Vision layer to the output.\n"
		"Dolby Vision is processed entirely by the shaders, without the GPU video processor => no "
		"hardware resizing, no RTX Video Super Resolution.\n"
		"Off: the HDR10 or HLG layer is played." },
	{ IDC_COMBO10,
		L"How HDR video is output.\n"
		"Passthrough: sent unchanged to the HDR display, which does the tone mapping.\n"
		"Tone map: the renderer adapts the picture to your display's peak brightness (box on the "
		"right) and outputs HDR.\n"
		"Spline: the curve of the SDR conversion's Metadata method, brought to your display's "
		"peak.\n"
		"Off: the video is output in SDR (see the box on the right of this tab).\n"
		"Needs Windows 10, Direct3D 11 and an HDR display with Windows HDR on, or allowed to "
		"switch on below.\n"
		"RTX Video HDR needs Passthrough or a tone map method." },
	{ IDC_CHECK20,
		L"The tone mapping takes the peak brightness from each picture, measured by the GPU and "
		"smoothed over a few seconds, instead of the one written in the file (MaxCLL). For files "
		"whose metadata is missing or wrong.\n"
		"Applies to every tone map method. Available while one is chosen. The statistics show "
		"the peak measured and the peak used." },
	{ IDC_COMBO_DVTM,
		L"How Dolby Vision video with dynamic metadata is tone mapped.\n"
		"ST 2094-10: Dolby Vision's own curve, scene by scene, from the video's metadata.\n"
		"Same as HDR: the method chosen above.\n"
		"Available while a tone map method is chosen." },
	{ IDC_EDIT_DISPLAYMAX,
		L"Your display's real peak brightness in nits (100 to 10000), used by the tone mapping "
		"methods, and by the HDR curve's presets (HDR curve tab, where the same value can be "
		"set in passthrough).\n"
		"Available while a tone mapping method is chosen." },
	{ IDC_COMBO7,
		L"Whether the filter may switch Windows HDR mode on by itself when HDR video (or RTX Video "
		"HDR) starts: only in fullscreen, or always. 'On/off' also switches it back off "
		"afterwards.\n"
		"Needs Windows 10 and Direct3D 11." },
	{ IDC_SLIDER1,
		L"How bright subtitles, the player's messages and the statistics are drawn over an HDR "
		"picture: about 100, 200 or 330 nits from left to right." },
	{ IDC_CHECK19,
		L"The NVIDIA driver turns SDR video into HDR.\n"
		"Needs HDR output set to Passthrough or a tone map method, an HDR display with Windows "
		"HDR on, an NVIDIA RTX card, the 64-bit filter, Direct3D 11, a bit depth other than "
		"8-bit (Source tab), and a format converted by the video processor. Applies to SDR "
		"video only.\n"
		"The driver applies it only while the NVIDIA app has RTX Video HDR on, as bright as "
		"the app's peak. The statistics show a star (*) when it is really running, what the "
		"app is set to, and the peak the driver wrote." },
	{ IDC_CHECK14,
		L"When HDR video is not output in HDR (SDR display, Windows HDR off, or HDR output set to "
		"Off), converts it to SDR so that it doesn't look washed out." },
	{ IDC_COMBO_SDRTM,
		L"How HDR video is converted to SDR.\n"
		"Fixed: one curve for every video.\n"
		"Metadata: a curve made for the video's peak brightness (MaxCLL, else the mastering "
		"display's peak, else 1000 nits) and the SDR brightness below.\n"
		"Measured: the same curve, from the peak of each picture, measured by the GPU and "
		"smoothed over a few seconds. Where the shaders convert the picture rather than the "
		"video processor (Dolby Vision, for one), it works as Metadata.\n"
		"Available while Convert to SDR is on." },
	{ IDC_SLIDER2,
		L"Target brightness of that conversion, in nits (25 to 400). Applies while you drag, so "
		"you can judge it on the picture." },
	{ IDC_SDR_PEAK_CUTS,
		L"The measured peak (Measured peak, beside it, and the Measured method of the conversion "
		"to SDR, on the right) is smoothed over three seconds so that the picture does not pump. With this, a "
		"jump in the picture's mean brightness is taken for a scene cut and the smoothing starts "
		"over: the new scene's peak is used from its first picture instead of after about 60, and "
		"its highlights are not clipped meanwhile. A flash or a fast fade can be taken for a cut "
		"too.\n"
		"Available while one of the two is in use. Not carried by the presets." },

	// HDR curve
	{ IDC_HDRCURVE_ENABLE,
		L"A curve on the light of every picture sent to the display in HDR: HDR10, HDR10+, Dolby "
		"Vision, and SDR video turned into HDR by RTX Video HDR. It raises the shadows without "
		"touching the highlights, moves the mid grey with the peak kept where it is, and softens "
		"and caps the highlights. The three colours of a pixel get the same gain, so colours keep "
		"their hue.\n"
		"Applies last, after the tone mapping, before sharpening. Subtitles and the OSD are not "
		"touched. With a peak cap, the HDR10 metadata sent to the display says the cap instead of "
		"a higher peak of the film's, so that the display does not compress the highlights again.\n"
		"Needs Direct3D 11 and HDR output. The curve and the presets come from Veyra." },
	{ IDC_HDRCURVE_PRESET,
		L"Ready-made curves, written for a 1000-nit display and scaled to the display's peak "
		"below: where the highlights roll off and the cap follow it.\n"
		"Dark lift: shadows raised, mid grey a little brighter.\n"
		"Highlight guard: highlights softened from 450 nits, capped at 1000.\n"
		"Dark and bright: both.\n"
		"Bright room: shadows and mid grey raised for a lit room.\n"
		"Dark room: a darker mid grey, highlights softened and capped at 800.\n"
		"Punch: a darker mid grey, for more contrast, highlights softened.\n"
		"Custom: the values on the right, as typed." },
	{ IDC_HDRCURVE_NITS,
		L"Your display's real peak brightness, in nits (100 to 10000): the same setting as Nits on "
		"the HDR tab, which is greyed there in passthrough while the curve still uses it.\n"
		"The presets' roll-off and cap follow it: written for 1000 nits, they are scaled by this "
		"value over 1000. The shadows and the mid grey do not change with it." },
	{ IDC_HDRCURVE_STRENGTH,
		L"How much of the curve is applied: 0 % changes nothing, 100 % is the preset or the values "
		"as they are, 200 % twice as much. The peak cap does not follow it." },
	{ IDC_HDRCURVE_LIFT,
		L"How much the shadows are raised, in hundredths of an exposure value: 100 doubles the "
		"darkest parts. -200 to 200; negative darkens them. 0: no change." },
	{ IDC_HDRCURVE_RANGE,
		L"Up to how many nits the shadow lift reaches: it is strongest at black and fades out "
		"here (1 to 100). Nothing brighter is touched by it." },
	{ IDC_HDRCURVE_MIDGREY,
		L"Where the mid grey goes, in nits: 203 (the HDR reference white) changes nothing, more "
		"brightens the picture and less darkens it, the peak staying where it is (100 to 500)." },
	{ IDC_HDRCURVE_START,
		L"From how many nits the highlights are softened, instead of being clipped by the display "
		"(100 to 2000). 0: no softening." },
	{ IDC_HDRCURVE_ROLLOFF,
		L"How soft the highlights' roll-off is: at 100 % the brightest highlights reach the peak "
		"cap (or 1000 nits) and never pass it; more lets them come closer to it sooner, less "
		"keeps them further under it (10 to 200)." },
	{ IDC_HDRCURVE_CAP,
		L"The brightest the picture may be, in nits (100 to 4000), with no colour above it. "
		"0: no cap." },
	{ IDC_HDRCURVE_TUNE_KEY,
		L"A key that tunes the curve to the film playing, with what is held with it.\n"
		"The film pauses, the picture goes to 16 places spread over it -- 30 s at most, usually "
		"4 to 15 -- and comes back to the picture it was on, playing again if it was. At each "
		"place the light the curve receives is measured, RTX Video HDR's included. The values "
		"found bring the film towards real HDR masters: the shadows raised where they sit "
		"deeper than a master's under the picture's average (one EV at most), the mid grey moved "
		"only where the whole film is far darker or brighter than a master (half an EV at most), "
		"and the highlights rolled off under the display's peak where they do not fit it.\n"
		"They are kept as the Custom values, at 100 %, as a preset's key keeps its preset. "
		"Pressed again during it, it stops and changes nothing. Needs HDR output.\n"
		"Set the display's peak above first: the roll-off and the cap follow it." },
	{ IDC_HDRCURVE_TUNE_MOD,
		L"What is held with the tune's key: none, Ctrl, Shift, Alt or two of them." },

	// Presentation
	{ IDC_COMBO4,
		L"How pictures are handed to Windows.\n"
		"Flip: the modern, lower-latency mode. Render ahead needs it to time each picture to a "
		"screen refresh.\n"
		"Discard: the older mode, for drivers that misbehave with Flip.\n"
		"HDR output always uses Flip." },
	{ IDC_CHECK11,
		L"In fullscreen, takes direct control of the display instead of going through the Windows "
		"desktop. Lower latency, but menus and windows drawn over the video may not show, and "
		"Alt+Tab is slower." },
	{ IDC_CHECK15,
		L"Upstream's timing, for Render ahead off: waits for the screen's next refresh before "
		"sending each picture. Adds up to a refresh of delay.\n"
		"Render ahead never waits for it." },
	{ IDC_CHECK13,
		L"Upstream's timing, for Render ahead off: holds each picture until half a refresh "
		"before its time on the audio clock, instead of sending it as soon as it is drawn.\n"
		"Render ahead always holds the pictures it does not schedule this way." },
	{ IDC_CHECK16,
		L"Recreates the Direct3D device when the player window moves to another screen. Only "
		"needed if the picture is wrong after moving the player between monitors." },
	{ IDC_CHECK26,
		L"Prepares each picture in advance and shows it on the screen refresh closest to its time "
		"on the audio clock, whatever the processing costs (DLSS, neural upscalers, Super "
		"Resolution). Without it a picture reaches the screen a refresh or two after its time.\n"
		"The statistics then show 'scheduled', and how many pictures were repeated or dropped.\n"
		"Needs Direct3D 11 and the Flip swap effect (always used for HDR)." },
	{ IDC_GROUP_WORKAROUNDS,
		L"Fixes for what the screen or Windows impose on a film, beyond the renderer's own timing. "
		"They need Render ahead." },
	{ IDC_CADENCE_CUT,
		L"A 23.976 fps film cannot be shared out evenly on a 60Hz screen: every 8 seconds two "
		"pictures in a row stay three refreshes instead of three then two, a small hiccup in the "
		"motion. 29.97 and 59.94 fps do the same every 17 seconds. No renderer can avoid it, only "
		"choose where it goes.\n"
		"Ticked, it waits for the next change of shot, a few seconds at most, and puts the hiccup "
		"there, where it is not seen; a picture is then never more than about 13 ms off its time.\n"
		"It only runs where hiccups come that often: 23.976, 29.97 and 59.94 fps on a 60Hz screen "
		"(and on 120 or 144Hz), a 23.976 fps film on a 24Hz screen and 24 fps on 23.976Hz (one "
		"every 42 seconds). Anywhere else -- 24 fps on 60Hz, 25 on 50Hz, a film at the screen's own "
		"rate -- nothing is copied or measured, and the hiccup that a drift of the clocks brings "
		"once an hour or so goes where it falls." },
	{ IDC_CADENCE_MADE,
		L"When no change of shot comes in time, the hiccup's extra refresh shows a frame "
		"interpolated between the two pictures (EchoFG) instead of holding one, on the motion the "
		"Frame generation tab's Motion vectors give it: what EchoFG stands on, Edge Aegis and the "
		"resolution.\n"
		"It costs the GPU about as much as a picture, once every few seconds, and asks for each "
		"picture earlier while it waits. A frame not ready in time falls back to the plain hiccup. "
		"Needs Direct3D feature level 11_1." },
	{ IDC_FRAMEGEN,
		L"Every refresh of the screen shows the film as it is at that refresh's own moment, a "
		"picture made between the two drawn around it: a film at 24 fps on a 60Hz screen moves "
		"evenly, without the 3:2 cadence's judder, and no hiccup is left to place.\n"
		"Auto: NVIDIA VFG where its runtime is installed and the GPU takes it (RTX 40 and later), "
		"EchoFG elsewhere. NVIDIA VFG: VFG alone, nothing where it cannot run. EchoFG: on any card.\n"
		"Nothing is made across a change of shot. A picture with no time to be made shows the drawn "
		"picture nearer it, and when that comes too often the renderer takes VFG's model below, then "
		"EchoFG. Each picture is asked for a frame earlier. Needs Direct3D 11 and render ahead.\n"
		"Where the film and the screen nearly fit -- 23.976 fps on 60 or 120Hz, 29.97 on 60 -- the "
		"drawn pictures keep refreshes of their own, and the hiccup the two rates owe is "
		"interpolated: the film shown 2% slower over half a second or so. On a screen at the film's "
		"own rate every refresh already has its picture, and only that hiccup is made." },
	{ IDC_FRAMEGEN_VFG,
		L"NVIDIA VFG's model. Against the pictures truly between two of a film at 1080p, on an "
		"RTX 4060: low 38.44 dB for 1.1 ms of GPU a picture, medium 38.85 for 4.4 ms, high 38.93 "
		"for 31.6 ms, and 45 at 3840x1600. A 24 fps film at 60Hz takes two pictures every 42 ms: "
		"the high model is too slow for it there.\n"
		"When the model asked for is too slow, the renderer takes the one below, then EchoFG, and "
		"the statistics say so. Another model is loaded while EchoFG makes the pictures." },
	{ IDC_FRAMEGEN_TARGET,
		L"The pictures a second the frame generation shows. The screen is put in that rate as the "
		"film starts -- 60 fps is 60Hz, 120 fps 120Hz -- and back three seconds after it is closed; "
		"a player that asks for a display mode of its own meanwhile is given this rate instead.\n"
		"A screen without that rate is put in its slowest multiple, each picture held as many "
		"refreshes, and left as it is when it has none. A film faster than the target leaves the "
		"screen alone.\n"
		"Too much for the GPU, and the picture stutters: choose a lower one. Screen's own: the "
		"screen is left as it is, and every refresh has its picture." },
	{ IDC_SWAPCHAIN_RENEW,
		L"A bug in Windows, not in the renderer nor in the NVIDIA driver: after a while at "
		"23.976Hz (often half an hour), Windows' graphics kernel loses its count of the screen's "
		"refreshes and holds every picture to 1/23 s. The film then stutters about once a second "
		"until it is restarted.\n"
		"Ticked, the renderer notices pictures shown late although they were ready, and rebuilds "
		"its swap chain, which clears it: a few pictures lost once. Unticked, the stutter stays as "
		"Windows leaves it." },
	{ IDC_CHECK2,
		L"Shows the renderer's statistics over the picture: formats, processing steps and their "
		"cost, sync offset.\n"
		"In MPC-HC, Ctrl+J shows or hides them." },
	{ IDC_COMBO6,
		L"Whether the statistics keep a fixed size or grow with the window." },
	{ IDC_SLIDER8,
		L"Shows every picture later (positive) or earlier (negative) than its time, to match a "
		"sound that arrives late, for example through an amplifier that delays it.\n"
		"The picture moves by whole screen refreshes: the statistics show where it really is.\n"
		"Applies while you drag. Not changed by presets." },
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

	// Both lists are shown best first, as they measured on ten film references
	// brought from 1080p to 4K (tools/dlssnr_probe, --tchroma and --tupscale, the
	// tables in README-DLSS5.md). The number each entry carries is what is saved, so
	// the order can change without moving anybody's setting.
	Combo_AddData(Item(IDC_COMBO5), L"EWA Lanczos Sharp",  CHROMA_EwaLanczosSharp);
	Combo_AddData(Item(IDC_COMBO5), L"EWA Ginseng",        CHROMA_EwaGinseng);
	Combo_AddData(Item(IDC_COMBO5), L"Jinc (EWA)",         CHROMA_Jinc);
	Combo_AddData(Item(IDC_COMBO5), L"RAVU-zoom",          CHROMA_RAVU);
	Combo_AddData(Item(IDC_COMBO5), L"EWA Lanczos4 Sharpest", CHROMA_EwaLanczos4Sharpest);
	Combo_AddData(Item(IDC_COMBO5), L"Catmull-Rom",        CHROMA_CatmullRom);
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
		Combo_AddData(Item(id), L"FSRCNNX 8 AR",       UPSCALE_FSRCNNX8AR);
		Combo_AddData(Item(id), L"FSRCNNX 16",         UPSCALE_FSRCNNX16);
		Combo_AddData(Item(id), L"FSRCNNX 8",          UPSCALE_FSRCNNX8);
		Combo_AddData(Item(id), L"Catmull-Rom",        UPSCALE_CatmullRom);
		Combo_AddData(Item(id), L"Lanczos2",           UPSCALE_Lanczos2);
		Combo_AddData(Item(id), L"Mitchell-Netravali", UPSCALE_Mitchell);
		Combo_AddData(Item(id), L"Lanczos3",           UPSCALE_Lanczos3);
		Combo_AddData(Item(id), L"Jinc2m",             UPSCALE_Jinc2);
		Combo_AddData(Item(id), L"Nearest-neighbor",   UPSCALE_Nearest);
	}

	// Best measured first (dlssnr_harness --tdownscale), and it carries its value as
	// item data so that order is free to change: it used to save the position it sat
	// on, which is why it could not be sorted before.
	Combo_AddData(Item(IDC_COMBO3), L"Lanczos",       DOWNSCALE_Lanczos);
	Combo_AddData(Item(IDC_COMBO3), L"Bicubic sharp", DOWNSCALE_BicubicSharp);
	Combo_AddData(Item(IDC_COMBO3), L"Spline36",      DOWNSCALE_Spline36);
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
	Combo_AddData(Item(IDC_COMBO10), L"Tone map: ACES", 1);
	Combo_AddData(Item(IDC_COMBO10), L"Tone map: Reinhard", 2);
	Combo_AddData(Item(IDC_COMBO10), L"Tone map: Hable", 3);
	Combo_AddData(Item(IDC_COMBO10), L"Tone map: Mobius", 4);
	Combo_AddData(Item(IDC_COMBO10), L"Tone map: BT.2390", 5);
	Combo_AddData(Item(IDC_COMBO10), L"Tone map: Spline", 7);

	// Upstream 0.11's: 6 is ST 2094-10, 0 the method of the list above.
	Combo_AddData(Item(IDC_COMBO_DVTM), L"ST 2094-10", 6);
	Combo_AddData(Item(IDC_COMBO_DVTM), L"Same as HDR", 0);

	Combo_AddData(Item(IDC_COMBO_SDRTM), L"Fixed",    SDRTM_Fixed);
	Combo_AddData(Item(IDC_COMBO_SDRTM), L"Metadata", SDRTM_Metadata);
	Combo_AddData(Item(IDC_COMBO_SDRTM), L"Measured", SDRTM_Measured);

	// The frame generation: who makes the pictures, and the rates it may be held to.
	Combo_AddData(Item(IDC_FRAMEGEN), L"Off",                     FRAMEGEN_Off);
	Combo_AddData(Item(IDC_FRAMEGEN), L"Auto (VFG, else EchoFG)", FRAMEGEN_Auto);
	Combo_AddData(Item(IDC_FRAMEGEN), L"NVIDIA VFG",              FRAMEGEN_Vfg);
	Combo_AddData(Item(IDC_FRAMEGEN), L"EchoFG",                  FRAMEGEN_EchoFG);
	Combo_AddData(Item(IDC_FRAMEGEN_VFG), L"Low",                  FRAMEGEN_VFG_Low);
	Combo_AddData(Item(IDC_FRAMEGEN_VFG), L"Medium (recommended)", FRAMEGEN_VFG_Medium);
	Combo_AddData(Item(IDC_FRAMEGEN_VFG), L"High",                 FRAMEGEN_VFG_High);
	Combo_AddData(Item(IDC_FRAMEGEN_TARGET), L"Screen's own", FRAMEGEN_TARGET_Screen);
	for (const int rate : { 24, 25, 30, 48, 50, 60, 72, 90, 100, 120, 144, 240 }) {
		Combo_AddData(Item(IDC_FRAMEGEN_TARGET), std::format(L"{} fps", rate).c_str(), rate);
	}
	// The motion vectors: what DLSS is given, what EchoFG's pictures stand on.
	// Each list in the order of its entries' kinship, the value saved being the item's data.
	Combo_AddData(Item(IDC_MOTION_DLSS), L"Cleaned",                            MOTION_DLSS_Cleaned);
	Combo_AddData(Item(IDC_MOTION_DLSS), L"Camera",                             MOTION_DLSS_Camera);
	Combo_AddData(Item(IDC_MOTION_DLSS), L"Raw",                                MOTION_DLSS_Raw);
	Combo_AddData(Item(IDC_MOTION_MADE), L"Auto (Optical Flow, else EchoStorm)", MOTION_MADE_Auto);
	Combo_AddData(Item(IDC_MOTION_MADE), L"Optical Flow, raw",                  MOTION_MADE_OpticalFlow);
	Combo_AddData(Item(IDC_MOTION_MADE), L"Optical Flow, cleaned",              MOTION_MADE_Cleaned);
	Combo_AddData(Item(IDC_MOTION_MADE), L"Optical Flow, camera",               MOTION_MADE_Camera);
	Combo_AddData(Item(IDC_MOTION_MADE), L"Camera + raw, Edge Aegis",           MOTION_MADE_Merged);
	Combo_AddData(Item(IDC_MOTION_MADE), L"EchoStorm",                          MOTION_MADE_EchoStorm);

	// Veyra's presets, and the values as typed.
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Dark lift",       HdrCurve::DarkLift);
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Highlight guard", HdrCurve::HighlightGuard);
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Dark and bright", HdrCurve::DarkAndBright);
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Bright room",     HdrCurve::BrightRoom);
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Dark room",       HdrCurve::DarkRoom);
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Punch",           HdrCurve::Punch);
	Combo_AddData(Item(IDC_HDRCURVE_PRESET), L"Custom",          HdrCurve::Custom);
	Send(IDC_HDRCURVE_STRENGTH, TBM_SETRANGE, 0, MAKELONG(HdrCurve::kStrengthMin, HdrCurve::kStrengthMax));
	Send(IDC_HDRCURVE_STRENGTH, TBM_SETTIC, 0, HdrCurve::kStrengthDef);
	// One per cent a key or a notch of the wheel, ten a click beside the thumb.
	Send(IDC_HDRCURVE_STRENGTH, TBM_SETLINESIZE, 0, 1);
	Send(IDC_HDRCURVE_STRENGTH, TBM_SETPAGESIZE, 0, 10);
	FillTuneKeyCombos();

	Combo_AddData(Item(IDC_DEBLOCK), L"Off",                     DEBLOCK_Off);
	Combo_AddData(Item(IDC_DEBLOCK), L"PP7 (light)",             DEBLOCK_PP7);
	Combo_AddData(Item(IDC_DEBLOCK), L"SPP (for a powerful GPU)", DEBLOCK_SPP);

	Combo_AddData(Item(IDC_COMBO11), L"Default",   DLSSNR_STYLE_Default);
	Combo_AddData(Item(IDC_COMBO11), L"Natural",   DLSSNR_STYLE_Natural);
	Combo_AddData(Item(IDC_COMBO11), L"Cinematic", DLSSNR_STYLE_Cinematic);

	for (int i = 0; i < DLSSNR_PRESET_COUNT; i++) {
		Combo_AddData(Item(IDC_COMBO12), std::format(L"Preset {}", i).c_str(), i);
	}


	// J and K are DLSS 4's models, L and M DLSS 4.5's.
	Combo_AddData(Item(IDC_COMBO15), L"Automatic", DLSSSR_PRESET_DEF);
	Combo_AddData(Item(IDC_COMBO15), L"J (DLSS 4)", DLSSSR_PRESET_J);
	Combo_AddData(Item(IDC_COMBO15), L"K (DLSS 4)", DLSSSR_PRESET_J + 1);
	Combo_AddData(Item(IDC_COMBO15), L"L (DLSS 4.5)", DLSSSR_PRESET_J + 2);
	Combo_AddData(Item(IDC_COMBO15), L"M (DLSS 4.5)", DLSSSR_PRESET_M);
	// The Picture cleaner's own, the same models.
	Combo_AddData(Item(IDC_DLAA_PRESET), L"Automatic", DLSSSR_PRESET_DEF);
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

	// Sliders and their ranges.
	Send(IDC_SHARPEN_LEVEL, TBM_SETRANGE, 0, MAKELONG(SHARPEN_LEVEL_MIN, SHARPEN_LEVEL_MAX));
	Send(IDC_SHARPEN_LEVEL, TBM_SETTIC, 0, 1);
	Send(IDC_SHARPEN_LEVEL, TBM_SETLINESIZE, 0, 1);
	Send(IDC_SHARPEN_LEVEL, TBM_SETPAGESIZE, 0, 1);
	Send(IDC_LOGO_MARGIN, TBM_SETRANGE, 0, MAKELONG(LOGO_MARGIN_MIN, LOGO_MARGIN_MAX));
	Send(IDC_LOGO_MARGIN, TBM_SETTIC, 0, 1);
	Send(IDC_LOGO_MARGIN, TBM_SETLINESIZE, 0, 1);
	Send(IDC_LOGO_MARGIN, TBM_SETPAGESIZE, 0, 1);
	for (const int id : { IDC_DEBLOCK_LEVEL, IDC_DEBAND_LEVEL }) {
		Send(id, TBM_SETRANGE, 0, MAKELONG(CLEAN_LEVEL_MIN, CLEAN_LEVEL_MAX));
		Send(id, TBM_SETTIC, 0, 1);
		Send(id, TBM_SETLINESIZE, 0, 1);
		Send(id, TBM_SETPAGESIZE, 0, 1);
	}

	Send(IDC_SLIDER1, TBM_SETRANGE, 0, MAKELONG(0, 2));
	Send(IDC_SLIDER1, TBM_SETTIC, 0, 1);

	Send(IDC_SLIDER2, TBM_SETRANGE, 0, MAKELONG(SDR_NITS_MIN / SDR_NITS_STEP, SDR_NITS_MAX / SDR_NITS_STEP));
	Send(IDC_SLIDER2, TBM_SETTIC, 0, SDR_NITS_DEF / SDR_NITS_STEP);
	Send(IDC_SLIDER2, TBM_SETLINESIZE, 0, 1); // arrow keys
	Send(IDC_SLIDER2, TBM_SETPAGESIZE, 0, 5); // clicks on the trackbar's channel

	for (const int id : { IDC_SLIDER3, IDC_SLIDER4, IDC_SLIDER5, IDC_SLIDER6 }) {
		const int minimum = (id == IDC_SLIDER6) ? DLSSNR_SKIN_MIN : DLSSNR_STR_MIN;
		Send(id, TBM_SETRANGE, 0, MAKELONG(minimum, DLSSNR_STR_MAX));
		Send(id, TBM_SETTIC, 0, DLSSNR_STR_DEF);
		Send(id, TBM_SETLINESIZE, 0, 1);
		Send(id, TBM_SETPAGESIZE, 0, 10);
	}
	Send(IDC_SLIDER7, TBM_SETRANGE, 0, MAKELONG(DLSSNR_STAB_MIN, DLSSNR_STAB_MAX));
	Send(IDC_SLIDER7, TBM_SETLINESIZE, 0, 1);
	Send(IDC_SLIDER7, TBM_SETPAGESIZE, 0, 10);
	// 1/4, 1/3, 1/2, 2/3, Full and Auto from left to right (s_FlowNotches).
	Send(IDC_SLIDER10, TBM_SETRANGE, 0, MAKELONG(0, FlowDividerPos(DLSSNR_FLOW_AUTO)));
	Send(IDC_SLIDER10, TBM_SETLINESIZE, 0, 1);
	Send(IDC_SLIDER10, TBM_SETPAGESIZE, 0, 1);
	// In steps of the slider's: the positions are the steps.
	Send(IDC_SLIDER9, TBM_SETRANGE, 0, MAKELONG(DLSSNR_SCALE_MIN / DLSSNR_SCALE_STEP, DLSSNR_SCALE_MAX / DLSSNR_SCALE_STEP));
	Send(IDC_SLIDER9, TBM_SETLINESIZE, 0, 1);
	Send(IDC_SLIDER9, TBM_SETPAGESIZE, 0, 1);

	// A range that goes below zero does not fit the two words of TBM_SETRANGE. And
	// the slider is told to redraw with it: zero is where it starts and where it is
	// most often set, a position that has not changed moves nothing, and the thumb
	// stayed at the left end, where zero was in the range it was made with.
	Send(IDC_SLIDER8, TBM_SETRANGEMIN, FALSE, VIDEO_DELAY_MIN / VIDEO_DELAY_STEP);
	Send(IDC_SLIDER8, TBM_SETRANGEMAX, TRUE, VIDEO_DELAY_MAX / VIDEO_DELAY_STEP);
	Send(IDC_SLIDER8, TBM_SETTIC, 0, 0);
	Send(IDC_SLIDER8, TBM_SETLINESIZE, 0, 1);
	Send(IDC_SLIDER8, TBM_SETPAGESIZE, 0, 5);
}

void CVRSettingsPPage::SetControls()
{
	SetCheck(IDC_CHECK1,  m_SetsPP.bUseD3D11);
	SetCheck(IDC_CHECK2,  m_SetsPP.bShowStats);
	Combo_SelectData(Item(IDC_COMBO1), m_SetsPP.iTexFormat);

	SetCheck(IDC_CHECK7,  m_SetsPP.VPFmts.bNV12);
	SetCheck(IDC_CHECK8,  m_SetsPP.VPFmts.bP01x);
	SetCheck(IDC_CHECK9,  m_SetsPP.VPFmts.bYUY2);
	SetCheck(IDC_CHECK4,  m_SetsPP.VPFmts.bOther);
	Send(IDC_COMBO9, CB_SETCURSEL, m_SetsPP.iVPDeinterlacing, 0);
	SetCheck(IDC_CHECK3,  m_SetsPP.bDeintDouble);
	SetCheck(IDC_CHECK17, m_SetsPP.bDeintBlend);

	SetCheck(IDC_CHECK5,  m_SetsPP.bVPScaling);
	Send(IDC_COMBO8, CB_SETCURSEL, m_SetsPP.iVPSuperRes, 0);
	Combo_SelectData(Item(IDC_COMBO2), m_SetsPP.iUpscaling);
	SetCheck(IDC_CHECK29, m_SetsPP.bUpscalingSmall);
	Combo_SelectData(Item(IDC_COMBO16), m_SetsPP.iUpscalingSmall);
	Combo_SelectData(Item(IDC_COMBO3), m_SetsPP.iDownscaling);

	Combo_SelectData(Item(IDC_COMBO5), m_SetsPP.iChromaScaling);
	SetCheck(IDC_CHECK27, m_SetsPP.bVPReplaceChroma);

	Send(IDC_SHARPEN, CB_SETCURSEL, m_SetsPP.iSharpen, 0);
	Send(IDC_SHARPEN_LEVEL, TBM_SETPOS, 1, m_SetsPP.iSharpenLevel);
	SetText(IDC_SHARPEN_LEVEL_TEXT, std::to_wstring(m_SetsPP.iSharpenLevel).c_str());
	SetCheck(IDC_CHECK10, m_SetsPP.bUseDither);
	SetCheck(IDC_DITHER_MOVING, m_SetsPP.bDitherMoving);
	Combo_SelectData(Item(IDC_DEBLOCK), m_SetsPP.iDeblock);
	Send(IDC_DEBLOCK_LEVEL, TBM_SETPOS, 1, m_SetsPP.iDeblockLevel);
	SetText(IDC_DEBLOCK_LEVEL_TEXT, std::to_wstring(m_SetsPP.iDeblockLevel).c_str());
	SetCheck(IDC_DEBAND, m_SetsPP.bDeband);
	SetCheck(IDC_HIDE_LOGO, m_SetsPP.bHideLogo);
	Send(IDC_LOGO_MARGIN, TBM_SETPOS, 1, m_SetsPP.iLogoMargin);
	SetText(IDC_LOGO_MARGIN_TEXT, std::format(L"{} px", m_SetsPP.iLogoMargin).c_str());
	Send(IDC_DEBAND_LEVEL, TBM_SETPOS, 1, m_SetsPP.iDebandLevel);
	SetText(IDC_DEBAND_LEVEL_TEXT, std::to_wstring(m_SetsPP.iDebandLevel).c_str());

	if (m_SetsPP.bHdrPassthrough) {
		Combo_SelectData(Item(IDC_COMBO10), 0);
	} else if (m_SetsPP.bHdrLocalToneMapping) {
		Combo_SelectData(Item(IDC_COMBO10), m_SetsPP.iHdrLocalToneMappingType);
	} else {
		Combo_SelectData(Item(IDC_COMBO10), -1);
	}
	SetCheck(IDC_CHECK20, m_SetsPP.bHdrLocalMeasurePeak);
	Combo_SelectData(Item(IDC_COMBO_DVTM), m_SetsPP.iHdrDoviToneMappingType);
	SetCheck(IDC_CHECK18, m_SetsPP.bHdrPreferDoVi);
	SetCheck(IDC_CHECK14, m_SetsPP.bConvertToSdr);
	Combo_SelectData(Item(IDC_COMBO_SDRTM), m_SetsPP.iSdrToneMappingType);
	SetCheck(IDC_SDR_PEAK_CUTS, m_SetsPP.bSdrPeakSceneCuts);
	SetCheck(IDC_CHECK19, m_SetsPP.bVPRTXVideoHDR);
	Send(IDC_COMBO7, CB_SETCURSEL, m_SetsPP.iHdrToggleDisplay, 0);
	Send(IDC_SLIDER1, TBM_SETPOS, 1, m_SetsPP.iHdrOsdBrightness);
	Send(IDC_SLIDER2, TBM_SETPOS, 1, m_SetsPP.iSDRDisplayNits / SDR_NITS_STEP);
	SetText(IDC_EDIT1, std::to_wstring(m_SetsPP.iSDRDisplayNits).c_str());
	m_SetsPP.iHdrDisplayMaxNits = discard<int>(m_SetsPP.iHdrDisplayMaxNits, HDR_NITS_DEF, HDR_NITS_MIN, HDR_NITS_MAX);
	SetText(IDC_EDIT_DISPLAYMAX, std::to_wstring(m_SetsPP.iHdrDisplayMaxNits).c_str());

	SetCheck(IDC_HDRCURVE_ENABLE, m_SetsPP.bHdrCurve);
	Combo_SelectData(Item(IDC_HDRCURVE_PRESET), m_SetsPP.iHdrCurvePreset);
	Send(IDC_HDRCURVE_STRENGTH, TBM_SETPOS, TRUE, m_SetsPP.iHdrCurveStrength);
	SetText(IDC_HDRCURVE_STRENGTH_TEXT, std::format(L"{} %", m_SetsPP.iHdrCurveStrength).c_str());
	ShowHdrCurveValues();
	Combo_SelectData(Item(IDC_HDRCURVE_TUNE_KEY), m_SetsPP.iHdrCurveTuneKey & 0xFF);
	Combo_SelectData(Item(IDC_HDRCURVE_TUNE_MOD), m_SetsPP.iHdrCurveTuneKey & ~0xFF);

	Send(IDC_COMBO4, CB_SETCURSEL, m_SetsPP.iSwapEffect, 0);
	SetCheck(IDC_CHECK11, m_SetsPP.bExclusiveFS);
	SetCheck(IDC_CHECK15, m_SetsPP.bVBlankBeforePresent);
	SetCheck(IDC_CHECK13, m_SetsPP.bAdjustPresentTime);
	SetCheck(IDC_CHECK16, m_SetsPP.bReinitByDisplay);
	SetCheck(IDC_CHECK26, m_SetsPP.bDlssRenderAhead);
	SetCheck(IDC_CADENCE_CUT, m_SetsPP.iCadenceSlips != CADENCE_SLIPS_Off);
	SetCheck(IDC_CADENCE_MADE, m_SetsPP.iCadenceSlips == CADENCE_SLIPS_OnCutOrMade);
	SetCheck(IDC_SWAPCHAIN_RENEW, m_SetsPP.bSwapChainRenew);
	Combo_SelectData(Item(IDC_FRAMEGEN), m_SetsPP.iFrameGen);
	Combo_SelectData(Item(IDC_FRAMEGEN_VFG), m_SetsPP.iFrameGenVfgQuality);
	Combo_SelectData(Item(IDC_FRAMEGEN_TARGET), m_SetsPP.iFrameGenTarget);
	ShowFrameGenStatus();
	Combo_SelectData(Item(IDC_MOTION_DLSS), m_SetsPP.iMotionDlss);
	Combo_SelectData(Item(IDC_MOTION_MADE), m_SetsPP.iMotionMade);
	SetCheck(IDC_MOTION_EDGE_AEGIS, m_SetsPP.bMotionEdgeAegis);
	SetCheck(IDC_MOTION_EDGE_AEGIS_HALF, m_SetsPP.bMotionEdgeAegisHalf);
	Send(IDC_COMBO6, CB_SETCURSEL, m_SetsPP.iResizeStats, 0);
	Send(IDC_SLIDER8, TBM_SETPOS, TRUE, (LPARAM)(m_SetsPP.iVideoDelay / VIDEO_DELAY_STEP));
	SetText(IDC_EDIT10, DelayText(m_SetsPP.iVideoDelay).c_str());

	SetCheck(IDC_DLSSNR_ENABLE, m_SetsPP.bDlssNR);
	SetCheck(IDC_CHECK21, m_SetsPP.bDlssNRAutoMask);
	SetCheck(IDC_CHECK23, m_SetsPP.bDlssNRAfterUpscale);
	Combo_SelectData(Item(IDC_COMBO11), m_SetsPP.iDlssNRStyle);
	Combo_SelectData(Item(IDC_COMBO12), m_SetsPP.iDlssNRPreset);
	Combo_SelectData(Item(IDC_COMBO13), m_SetsPP.iDlssNRToggleKey);

	const struct { int idSlider; int idEdit; int value; bool bStrength; } sliders[] = {
		{ IDC_SLIDER3, IDC_EDIT3, m_SetsPP.iDlssNRIntensity,      true  },
		{ IDC_SLIDER4, IDC_EDIT4, m_SetsPP.iDlssNRLocalTone,      true  },
		{ IDC_SLIDER5, IDC_EDIT5, m_SetsPP.iDlssNRLocalStructure, true  },
		{ IDC_SLIDER6, IDC_EDIT6, m_SetsPP.iDlssNRSkinStructure,  true  },
		{ IDC_SLIDER7, IDC_EDIT8, m_SetsPP.iDlssNRStabilizer,     false },
	};
	for (const auto& s : sliders) {
		Send(s.idSlider, TBM_SETPOS, TRUE, (LPARAM)s.value);
		SetText(s.idEdit, (s.bStrength ? StrengthText(s.value) : StabilizerText(s.value)).c_str());
	}
	Send(IDC_SLIDER10, TBM_SETPOS, TRUE, (LPARAM)FlowDividerPos(m_SetsPP.iDlssNRFlowDivider));
	SetText(IDC_EDIT12, FlowDividerText(m_SetsPP.iDlssNRFlowDivider).c_str());
	Send(IDC_SLIDER9, TBM_SETPOS, TRUE, (LPARAM)(m_SetsPP.iDlssNRWorkingScale / DLSSNR_SCALE_STEP));
	SetText(IDC_EDIT11, ScaleText(m_SetsPP.iDlssNRWorkingScale).c_str());
	SetText(IDC_EDIT7, m_SetsPP.szDlssNRDllPath);

	SetCheck(IDC_CHECK25, m_SetsPP.bDlssSR);
	SetCheck(IDC_CHECK28, m_SetsPP.bDlssSRDlaa);
	Combo_SelectData(Item(IDC_COMBO15), m_SetsPP.iDlssSRPreset);
	SetText(IDC_EDIT9, m_SetsPP.szDlssSRDllPath);
	SetCheck(IDC_DLAA_AFTER, m_SetsPP.bDlaaAfterScaling);
	Combo_SelectData(Item(IDC_DLAA_PLACE), m_SetsPP.iDlaaPlace);
	Combo_SelectData(Item(IDC_DLAA_PRESET), m_SetsPP.iDlaaPreset);
	SetCheck(IDC_DLAA_AFTER_NR, m_SetsPP.bDlaaAfterNR);
}

void CVRSettingsPPage::EnableControls()
{
	if (!IsWindows8OrGreater()) { // Windows 7: no Direct3D 11 video processor
		const BOOL bEnable = !m_SetsPP.bUseD3D11;
		for (const int id : { IDC_STATIC1, IDC_STATIC2, IDC_CHECK7, IDC_CHECK8, IDC_CHECK9,
				IDC_CHECK4, IDC_CHECK3, IDC_CHECK5, IDC_STATIC3, IDC_COMBO4 }) {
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

	Enable(IDC_STATIC8, m_SetsPP.bConvertToSdr);
	Enable(IDC_EDIT1, m_SetsPP.bConvertToSdr);
	Enable(IDC_SLIDER2, m_SetsPP.bConvertToSdr);
	Enable(IDC_STATIC_SDRTM, m_SetsPP.bConvertToSdr);
	Enable(IDC_COMBO_SDRTM, m_SetsPP.bConvertToSdr);
	Enable(IDC_EDIT_DISPLAYMAX, m_SetsPP.bHdrLocalToneMapping);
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
	SetText(IDC_STATIC_CLEAN_NOTE,
		grey.bCleaning ? L"On the decoded video, before it is converted or resized."
		: !m_SetsPP.bUseD3D11 ? L"Needs Direct3D 11."
		: L"Left to RTX Video Super Resolution, which cleans the picture itself.");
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
	// With the frame generation on, every refresh has its own picture and no hiccup is left.
	Enable(IDC_CADENCE_CUT, grey.bCadenceSlips);
	Enable(IDC_CADENCE_MADE, grey.bCadenceSlips && m_SetsPP.iCadenceSlips != CADENCE_SLIPS_Off);
	for (const int id : { IDC_FRAMEGEN_GROUP, IDC_STATIC_FRAMEGEN, IDC_FRAMEGEN, IDC_FRAMEGEN_STATUS, IDC_STATIC_FRAMEGEN_NOTE }) {
		Enable(id, grey.bFrameGenList);
	}
	// VFG's model with a list that may ask for VFG; the 32-bit filter has no VFG.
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
	// The motion vectors, with what takes them.
	for (const int id : { IDC_STATIC_MOTION_DLSS, IDC_MOTION_DLSS }) {
		Enable(id, grey.bMotionDlss);
	}
	for (const int id : { IDC_STATIC_MOTION_MADE, IDC_MOTION_MADE }) {
		Enable(id, grey.bMotionMade);
	}
	Enable(IDC_MOTION_EDGE_AEGIS, grey.bMotionEdgeAegis);
	Enable(IDC_MOTION_EDGE_AEGIS_HALF, grey.bMotionEdgeAegisHalf);
	for (const int id : { IDC_MOTION_GROUP, IDC_STATIC_FLOW_DIVIDER, IDC_SLIDER10, IDC_EDIT12, IDC_STATIC_MOTION_NOTE }) {
		Enable(id, grey.bMotionResolution);
	}
	Enable(IDC_SWAPCHAIN_RENEW, !bUpstreamTiming);

	// DLSS. The path boxes stay live even when the feature is off, so a wrong path
	// can be fixed without enabling it first.
	const BOOL bD3D11 = m_SetsPP.bUseD3D11;
	const BOOL bNROn  = bD3D11 && m_SetsPP.bDlssNR;
	for (const int id : { IDC_DLSSNR_ENABLE, IDC_STATIC27, IDC_EDIT7, IDC_BUTTON2, IDC_STATIC29, IDC_COMBO13 }) {
		Enable(id, bD3D11);
	}
	for (const int id : { IDC_CHECK21, IDC_CHECK23, IDC_COMBO11, IDC_COMBO12,
			IDC_SLIDER3, IDC_SLIDER4, IDC_SLIDER5, IDC_SLIDER6,
			IDC_EDIT3, IDC_EDIT4, IDC_EDIT5, IDC_EDIT6,
			IDC_STATIC21, IDC_STATIC22, IDC_STATIC23, IDC_STATIC24, IDC_STATIC25, IDC_STATIC26,
			IDC_STATIC30, IDC_BUTTON3, IDC_STATIC_DLSSNR_SCALE, IDC_SLIDER9, IDC_EDIT11 }) {
		Enable(id, bNROn);
	}
	// The stabilizer works after the network, whatever its own history does. Its motion, and
	// the network's vectors, are the Motion vectors group's, on the frame generation's tab.
	for (const int id : { IDC_STATIC31, IDC_STATIC32, IDC_SLIDER7, IDC_EDIT8, IDC_STATIC_DLSSNR_MOTION }) {
		Enable(id, bNROn);
	}

	// DLSS Super Resolution does not depend on DLSS 5 NR: another DLL, another session.
	// It and the DLAA Picture cleaner on the Detail tab are one or the other (Greying.h).
	for (const int id : { IDC_STATIC35, IDC_STATIC37, IDC_EDIT9, IDC_BUTTON4 }) {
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
	// The display's peak is the HDR tab's Nits, greyed there in passthrough, where the curve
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

	// Show whether each DLSS session actually came up, and why not if it did not.
	{
		const struct { const char* field; int id; } statuses[] = {
			{ "dlssStatus",   IDC_STATIC28 },
			{ "dlssSRStatus", IDC_STATIC38 },
		};
		for (const auto& s : statuses) {
			std::wstring status;
			if (CComQIPtr<IExFilterConfig> pIExFilterConfig = m_pVideoRenderer.p) {
				LPWSTR pstr = nullptr;
				if (S_OK == pIExFilterConfig->Flt_GetString(s.field, &pstr, nullptr) && pstr) {
					status = pstr;
					CoTaskMemFree(pstr);
				}
			}
			SetText(s.id, status.empty() ? L"" : (L"Status: " + status).c_str());
		}
	}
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
				SetText(IDC_HDRCURVE_STRENGTH_TEXT, std::format(L"{} %", m_SetsPP.iHdrCurveStrength).c_str());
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
		// A logo of the list, taken at once for the film playing; Automatic gives it back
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
			// bEnables: the box decides whether other controls still serve.
			const struct { int id; bool* pValue; bool bEnables; } checks[] = {
				{ IDC_CHECK1,  &m_SetsPP.bUseD3D11,            true  },
				{ IDC_CHECK2,  &m_SetsPP.bShowStats,           false },
				{ IDC_CHECK3,  &m_SetsPP.bDeintDouble,         false },
				{ IDC_CHECK4,  &m_SetsPP.VPFmts.bOther,        true  },
				{ IDC_CHECK5,  &m_SetsPP.bVPScaling,           true  },
				{ IDC_CHECK7,  &m_SetsPP.VPFmts.bNV12,         true  },
				{ IDC_CHECK8,  &m_SetsPP.VPFmts.bP01x,         true  },
				{ IDC_CHECK9,  &m_SetsPP.VPFmts.bYUY2,         true  },
				{ IDC_CHECK10, &m_SetsPP.bUseDither,           true  },
				{ IDC_DITHER_MOVING, &m_SetsPP.bDitherMoving,  false },
				{ IDC_DEBAND,  &m_SetsPP.bDeband,              true  },
				{ IDC_HIDE_LOGO, &m_SetsPP.bHideLogo,          true  },
				{ IDC_CHECK11, &m_SetsPP.bExclusiveFS,         false },
				{ IDC_CHECK13, &m_SetsPP.bAdjustPresentTime,   false },
				{ IDC_CHECK14, &m_SetsPP.bConvertToSdr,        true  },
				{ IDC_CHECK15, &m_SetsPP.bVBlankBeforePresent, false },
				{ IDC_CHECK16, &m_SetsPP.bReinitByDisplay,     false },
				{ IDC_CHECK17, &m_SetsPP.bDeintBlend,          false },
				{ IDC_CHECK18, &m_SetsPP.bHdrPreferDoVi,       false },
				{ IDC_CHECK19, &m_SetsPP.bVPRTXVideoHDR,       false },
				{ IDC_CHECK20, &m_SetsPP.bHdrLocalMeasurePeak, true  },
				{ IDC_SDR_PEAK_CUTS, &m_SetsPP.bSdrPeakSceneCuts, false },
				{ IDC_DLSSNR_ENABLE, &m_SetsPP.bDlssNR,        true  },
				{ IDC_CHECK21, &m_SetsPP.bDlssNRAutoMask,      false },
				{ IDC_CHECK23, &m_SetsPP.bDlssNRAfterUpscale,  true  },   // the cleaner's order follows it
				{ IDC_CHECK25, &m_SetsPP.bDlssSR,              true  },
				{ IDC_CHECK28, &m_SetsPP.bDlssSRDlaa,          false },
				{ IDC_DLAA_AFTER, &m_SetsPP.bDlaaAfterScaling, true  },
				{ IDC_DLAA_AFTER_NR, &m_SetsPP.bDlaaAfterNR,   false },
				{ IDC_HDRCURVE_ENABLE, &m_SetsPP.bHdrCurve,    true  },
				{ IDC_CHECK29, &m_SetsPP.bUpscalingSmall,      true  },
				{ IDC_CHECK26, &m_SetsPP.bDlssRenderAhead,     true  },
				{ IDC_CHECK27, &m_SetsPP.bVPReplaceChroma,     true  },
				{ IDC_SWAPCHAIN_RENEW, &m_SetsPP.bSwapChainRenew, false },
				{ IDC_MOTION_EDGE_AEGIS, &m_SetsPP.bMotionEdgeAegis, true },   // its half resolution follows it
				{ IDC_MOTION_EDGE_AEGIS_HALF, &m_SetsPP.bMotionEdgeAegisHalf, false },
			};
			for (const auto& c : checks) {
				if (nID == c.id) {
					*c.pValue = Checked(c.id);
					if (c.bEnables) {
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
				// Nor is the working size: it is what the card can carry.
				defaults.iDlssNRWorkingScale = m_SetsPP.iDlssNRWorkingScale;
				CopyDlssSettings(m_SetsPP, defaults);
				SetControls();
				EnableControls();
				SetDirty();
				return (INT_PTR)1;
			}
		}

		if (action == EN_CHANGE) {
			// The display's peak, in two boxes for the one setting: the HDR tab's Nits and the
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
				return (INT_PTR)1;
			}
		}

		if (action == CBN_SELCHANGE) {
			// Lists whose selected position is the value that gets saved. Their order
			// must never change: it is what the registry holds.
			const struct { int id; int* pValue; bool bEnables; } byPosition[] = {
				{ IDC_COMBO4,  &m_SetsPP.iSwapEffect,        false },
				{ IDC_COMBO6,  &m_SetsPP.iResizeStats,       false },
				{ IDC_COMBO7,  &m_SetsPP.iHdrToggleDisplay,  false },
				{ IDC_COMBO8,  &m_SetsPP.iVPSuperRes,        true  },   // the artifact removal steps aside for it
				{ IDC_COMBO9,  &m_SetsPP.iVPDeinterlacing,   false },
				{ IDC_SHARPEN, &m_SetsPP.iSharpen,           true  },
			};
			for (const auto& c : byPosition) {
				if (nID == c.id) {
					const int value = (int)Send(c.id, CB_GETCURSEL);
					if (value != *c.pValue) {
						*c.pValue = value;
						SetDirty();
						if (c.bEnables) {
							EnableControls();
						}
					}
					return (INT_PTR)1;
				}
			}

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

			// Lists that carry their value as item data, so they can be ordered freely.
			const struct { int id; int* pValue; bool bEnables; } byData[] = {
				{ IDC_COMBO2,  &m_SetsPP.iUpscaling,       false },
				{ IDC_COMBO3,  &m_SetsPP.iDownscaling,     false },
				{ IDC_COMBO16, &m_SetsPP.iUpscalingSmall,  false },
				{ IDC_COMBO5,  &m_SetsPP.iChromaScaling,   false },
				{ IDC_COMBO11, &m_SetsPP.iDlssNRStyle,     false },
				{ IDC_COMBO12, &m_SetsPP.iDlssNRPreset,    false },
				{ IDC_COMBO13, &m_SetsPP.iDlssNRToggleKey, false },
				{ IDC_COMBO15, &m_SetsPP.iDlssSRPreset,    false },
				{ IDC_DLAA_PLACE,  &m_SetsPP.iDlaaPlace,              true  },   // the order after DLSS 5 NR follows it
				{ IDC_DLAA_PRESET, &m_SetsPP.iDlaaPreset,             false },
				{ IDC_COMBO_DVTM,  &m_SetsPP.iHdrDoviToneMappingType, false },
				{ IDC_COMBO_SDRTM, &m_SetsPP.iSdrToneMappingType,     true  },
				{ IDC_DEBLOCK,     &m_SetsPP.iDeblock,                true  },
				{ IDC_FRAMEGEN,     &m_SetsPP.iFrameGen,              true  },   // the hiccup boxes follow it
				{ IDC_FRAMEGEN_TARGET, &m_SetsPP.iFrameGenTarget,     true  },   // the note beside it
				{ IDC_FRAMEGEN_VFG, &m_SetsPP.iFrameGenVfgQuality,    false },
				{ IDC_MOTION_DLSS,  &m_SetsPP.iMotionDlss,            false },
				{ IDC_MOTION_MADE,  &m_SetsPP.iMotionMade,            true  },   // Edge Aegis follows it
			};
			for (const auto& c : byData) {
				if (nID == c.id) {
					const int value = (int)Combo_CurData(Item(c.id));
					if (value != *c.pValue) {
						*c.pValue = value;
						SetDirty();
						if (c.bEnables) {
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

		if (hCtrl == Item(IDC_SHARPEN_LEVEL)) {
			const int value = (int)Send(IDC_SHARPEN_LEVEL, TBM_GETPOS);
			if (value != m_SetsPP.iSharpenLevel) {
				m_SetsPP.iSharpenLevel = value;
				SetText(IDC_SHARPEN_LEVEL_TEXT, std::to_wstring(value).c_str());
				SetDirty();
			}
			return (INT_PTR)1;
		}
		const struct { int slider, text; int* pValue; } cleanLevels[] = {
			{ IDC_DEBLOCK_LEVEL, IDC_DEBLOCK_LEVEL_TEXT, &m_SetsPP.iDeblockLevel },
			{ IDC_DEBAND_LEVEL,  IDC_DEBAND_LEVEL_TEXT,  &m_SetsPP.iDebandLevel  },
		};
		if (hCtrl == Item(IDC_LOGO_MARGIN)) {
			const int value = (int)Send(IDC_LOGO_MARGIN, TBM_GETPOS);
			if (value != m_SetsPP.iLogoMargin) {
				m_SetsPP.iLogoMargin = value;
				SetText(IDC_LOGO_MARGIN_TEXT, std::format(L"{} px", value).c_str());
				SetDirty();
			}
			return (INT_PTR)1;
		}
		for (const auto& c : cleanLevels) {
			if (hCtrl == Item(c.slider)) {
				const int value = (int)Send(c.slider, TBM_GETPOS);
				if (value != *c.pValue) {
					*c.pValue = value;
					SetText(c.text, std::to_wstring(value).c_str());
					SetDirty();
				}
				return (INT_PTR)1;
			}
		}
		if (hCtrl == Item(IDC_SLIDER1)) {
			const int value = (int)Send(IDC_SLIDER1, TBM_GETPOS);
			if (value != m_SetsPP.iHdrOsdBrightness) {
				m_SetsPP.iHdrOsdBrightness = value;
				SetDirty();
			}
			return (INT_PTR)1;
		}
		if (hCtrl == Item(IDC_SLIDER2)) {
			const int value = (int)Send(IDC_SLIDER2, TBM_GETPOS) * SDR_NITS_STEP;
			if (value != m_SetsPP.iSDRDisplayNits) {
				m_SetsPP.iSDRDisplayNits = value;
				SetText(IDC_EDIT1, std::to_wstring(value).c_str());
				SetDirty();
				// This one applies as it is dragged, so the picture follows the slider.
				Settings_t sets;
				m_pVideoRenderer->GetSettings(sets);
				sets.iSDRDisplayNits = m_SetsPP.iSDRDisplayNits;
				m_pVideoRenderer->SetSettings(sets);
			}
			return (INT_PTR)1;
		}
		if (hCtrl == Item(IDC_HDRCURVE_STRENGTH)) {
			const int value = (int)Send(IDC_HDRCURVE_STRENGTH, TBM_GETPOS);
			if (value != m_SetsPP.iHdrCurveStrength) {
				m_SetsPP.iHdrCurveStrength = value;
				SetText(IDC_HDRCURVE_STRENGTH_TEXT, std::format(L"{} %", value).c_str());
				SetDirty();
				// Applied as it is dragged, so that it is judged on the picture: the strength
				// alone, on the curve the renderer has.
				Settings_t sets;
				m_pVideoRenderer->GetSettings(sets);
				sets.iHdrCurveStrength = m_SetsPP.iHdrCurveStrength;
				m_pVideoRenderer->SetSettings(sets);
				m_curveSeen.iHdrCurveStrength = sets.iHdrCurveStrength; // the page's change, not a tune's
			}
			return (INT_PTR)1;
		}
		if (hCtrl == Item(IDC_SLIDER8)) {
			const int value = (int)Send(IDC_SLIDER8, TBM_GETPOS) * VIDEO_DELAY_STEP;
			if (value != m_SetsPP.iVideoDelay) {
				m_SetsPP.iVideoDelay = value;
				SetText(IDC_EDIT10, DelayText(value).c_str());
				SetDirty();
				// This one applies as it is dragged too: it is set by ear, with the film
				// playing, and a round of Apply for every try would be nobody's patience.
				Settings_t sets;
				m_pVideoRenderer->GetSettings(sets);
				sets.iVideoDelay = m_SetsPP.iVideoDelay;
				m_pVideoRenderer->SetSettings(sets);
			}
			return (INT_PTR)1;
		}

		// The DLSS sliders are not applied on drag: a settings round-trip per pixel
		// of travel would recreate state on every mouse move.
		if (hCtrl == Item(IDC_SLIDER10)) {
			const int value = FlowDividerAt((int)Send(IDC_SLIDER10, TBM_GETPOS));
			if (value != m_SetsPP.iDlssNRFlowDivider) {
				m_SetsPP.iDlssNRFlowDivider = value;
				SetText(IDC_EDIT12, FlowDividerText(value).c_str());
				SetDirty();
			}
			return (INT_PTR)1;
		}
		if (hCtrl == Item(IDC_SLIDER9)) {
			const int value = (int)Send(IDC_SLIDER9, TBM_GETPOS) * DLSSNR_SCALE_STEP;
			if (value != m_SetsPP.iDlssNRWorkingScale) {
				m_SetsPP.iDlssNRWorkingScale = value;
				SetText(IDC_EDIT11, ScaleText(value).c_str());
				SetDirty();
			}
			return (INT_PTR)1;
		}
		const struct { int idSlider; int idEdit; int* pValue; bool bStrength; } sliders[] = {
			{ IDC_SLIDER3, IDC_EDIT3, &m_SetsPP.iDlssNRIntensity,      true  },
			{ IDC_SLIDER4, IDC_EDIT4, &m_SetsPP.iDlssNRLocalTone,      true  },
			{ IDC_SLIDER5, IDC_EDIT5, &m_SetsPP.iDlssNRLocalStructure, true  },
			{ IDC_SLIDER6, IDC_EDIT6, &m_SetsPP.iDlssNRSkinStructure,  true  },
			{ IDC_SLIDER7, IDC_EDIT8, &m_SetsPP.iDlssNRStabilizer,     false },
		};
		for (const auto& s : sliders) {
			if (hCtrl == Item(s.idSlider)) {
				const int value = (int)Send(s.idSlider, TBM_GETPOS);
				if (value != *s.pValue) {
					*s.pValue = value;
					SetText(s.idEdit, (s.bStrength ? StrengthText(value) : StabilizerText(value)).c_str());
					if (!s.bStrength) {
						EnableControls(); // the vectors box needs a running stabilizer
					}
					SetDirty();
				}
				return (INT_PTR)1;
			}
		}
	}

	return (INT_PTR)FALSE;
}

// ---------------------------------------------------------------- presets
//
// A preset is a whole Settings_t kept by the renderer under a key of its own. The
// page only shows the eight rows and passes the buttons on: Save hands over what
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

// NVIDIA VFG's runtime is NVIDIA's and never comes with the filter: the page says whether it
// is where the renderer looks for it.
void CVRSettingsPPage::ShowFrameGenStatus()
{
#ifdef _WIN64
	const bool bFound = !CVfgGenerator::FindRuntime().empty();
	SetText(IDC_FRAMEGEN_STATUS, bFound ? L"NVIDIA VFG: its runtime is installed."
		: L"NVIDIA VFG: its runtime is not installed (a folder nvidia-vfx beside the filter): Auto makes the pictures with EchoFG.");
#else
	SetText(IDC_FRAMEGEN_STATUS, L"NVIDIA VFG: in the 64-bit filter only. Auto makes the pictures with EchoFG.");
#endif
}

// What the target asks of the screen the page is on.
void CVRSettingsPPage::ShowFrameGenTarget()
{
	std::wstring text;
	if (m_SetsPP.iFrameGenTarget > 0) {
		MONITORINFOEXW mi = {};
		mi.cbSize = sizeof(mi);
		GetMonitorInfoW(MonitorFromWindow(m_hWnd, MONITOR_DEFAULTTONEAREST), &mi);
		const int hz = ScreenRate::PickFor(mi.szDevice, m_SetsPP.iFrameGenTarget);
		text = !hz ? std::wstring(L"no such mode here: screen's own")
			: hz == m_SetsPP.iFrameGenTarget ? std::format(L"the screen at {}Hz", hz)
			: std::format(L"the screen at {}Hz, every {}", hz, hz / m_SetsPP.iFrameGenTarget);
	}
	SetText(IDC_FRAMEGEN_TARGET_NOTE, text.c_str());
}

void CVRSettingsPPage::ShowLogoStatus()
{
	std::wstring status;
	if (CComQIPtr<IExFilterConfig> pIExFilterConfig = m_pVideoRenderer.p) {
		LPWSTR pstr = nullptr;
		if (S_OK == pIExFilterConfig->Flt_GetString("logoStatus", &pstr, nullptr) && pstr) {
			status = pstr;
			CoTaskMemFree(pstr);
		}
	}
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
	std::wstring list;
	int choice = 0;
	if (CComQIPtr<IExFilterConfig> pIExFilterConfig = m_pVideoRenderer.p) {
		LPWSTR pstr = nullptr;
		if (S_OK == pIExFilterConfig->Flt_GetString("logoList", &pstr, nullptr) && pstr) {
			list = pstr;
			CoTaskMemFree(pstr);
		}
		if (FAILED(pIExFilterConfig->Flt_GetInt("logoChoice", &choice))) {
			choice = 0;
		}
	}
	if (list != m_strLogoList || Send(IDC_LOGO_LIST, CB_GETCOUNT) <= 0) {
		m_strLogoList = list;
		Send(IDC_LOGO_LIST, CB_RESETCONTENT);
		Send(IDC_LOGO_LIST, CB_ADDSTRING, 0, (LPARAM)L"Automatic");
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

		AddHint(IDC_PRESET_NAME1 + slot, L"Name of this preset. Shown briefly on the picture when its shortcut is used.", (UINT_PTR)&g_presetTags[slot * 5]);
		AddHint(IDC_PRESET_MOD1 + slot, L"Key(s) to hold with the key on the right, as in Ctrl+1 or Shift+F6. None: the "
			"key alone. Ignored without a key.", (UINT_PTR)&g_presetTags[slot * 5 + 4]);
		AddHint(IDC_PRESET_KEY1 + slot, L"Key that applies this preset during playback, without opening this page. The "
			"player no longer receives this key combination, except while you type in a text "
			"box.\n"
			"A preset that changes Direct3D 11, the swap effect or exclusive fullscreen "
			"restarts the rendering: the picture blinks briefly.", (UINT_PTR)&g_presetTags[slot * 5 + 1]);
		AddHint(IDC_PRESET_SAVE1 + slot, L"Stores everything this page shows into this preset, applied or not. Takes effect "
			"at once: Apply is not needed.", (UINT_PTR)&g_presetTags[slot * 5 + 2]);
		AddHint(IDC_PRESET_LOAD1 + slot, L"Puts this preset back into the page. Nothing changes until you click Apply. "
			"Greyed while nothing has been saved here.", (UINT_PTR)&g_presetTags[slot * 5 + 3]);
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
			}
		}
		return true;
	}

	if (int slot = Row(IDC_PRESET_LOAD1); slot >= 0) {
		if (action == BN_CLICKED) {
			Settings_t sets;
			if (S_OK == m_pVideoRenderer->LoadPreset(slot, sets)) {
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
		MessageBoxW(L"Invalid display peak brightness (HDR tab, or HDR curve tab): enter a number of nits from 100 to 10000.", L"MPCVR-Plus",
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
	ApplyPresetNames();

	m_oldSDRDisplayNits = m_SetsPP.iSDRDisplayNits;
	m_oldVideoDelay = m_SetsPP.iVideoDelay;
	m_oldHdrCurveStrength = m_SetsPP.iHdrCurveStrength;
	m_bDlssNRSeen = m_SetsPP.bDlssNR;
	SeeCurve(m_SetsPP);

	ShowHdrCurveValues(); // a value typed out of its range shows the one kept
	EnableControls(); // what was just applied decides part of the greying

	// And whether the DLSS sessions came up with it.
	if (CComQIPtr<IExFilterConfig> pIExFilterConfig = m_pVideoRenderer.p) {
		const struct { const char* field; int id; } statuses[] = {
			{ "dlssStatus",   IDC_STATIC28 },
			{ "dlssSRStatus", IDC_STATIC38 },
		};
		for (const auto& s : statuses) {
			LPWSTR pstr = nullptr;
			std::wstring status;
			if (S_OK == pIExFilterConfig->Flt_GetString(s.field, &pstr, nullptr) && pstr) {
				status = pstr;
				CoTaskMemFree(pstr);
			}
			SetText(s.id, status.empty() ? L"" : (L"Status: " + status).c_str());
		}
	}

	return S_OK;
}

void CVRSettingsPPage::AddHint(int id, LPCWSTR text, UINT_PTR tag)
{
	HWND hItem = Item(id);
	if (!hItem) {
		return;
	}
	if (!m_hHint) {
		m_hHint = CreateHintWindow(m_Dlg, 15000);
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
