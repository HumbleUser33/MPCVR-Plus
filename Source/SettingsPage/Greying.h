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

#include "../IVideoRenderer.h"

// Which of the lists the hardware video processor and the shaders share still have
// something to do, and whether the driver's Super Resolution can do anything.
//
// These decide each other, and they are the ones a user notices when they are
// wrong. They live here rather than inside the page, and they are pure, so the bench
// can put the same question to them that the page puts -- for settings and for a
// state of the renderer that no film to hand would produce.
//
// bWin8 and bWin10 are IsWindows8OrGreater() and IsWindows10OrGreater(), passed in
// rather than asked here for the same reason.
//
// They are decided from the settings and from nothing else. The renderer can say
// what it is doing with the picture at hand, and the page used to listen, which read
// well and worked badly: a 4K film on a 4K screen leaves the processor nothing to
// resize, and a Dolby Vision one keeps it out of the chain altogether, so the page
// moved under the user as the film changed. Worse, it put Video Super Resolution
// out of reach -- with the processor out of the chain it greyed whatever the chroma
// pre-pass box said, and that box is the one it is supposed to answer. These are
// settings for every film there will ever be, so the film playing now does not get
// a vote -- with one exception, and it is a deliberate one. Dolby Vision is not a
// matter of degree: the picture carries Dolby Vision's own colour and its own
// reshaping, which a fixed-function processor cannot convert, so the renderer hands
// the whole chain to the shaders and the processor is not in it at all. Everything
// inside the processor can then do nothing, and everything the shaders do is theirs
// again -- which is a different page, not a shade of the same one. bDoViNow says so,
// and the page tells the user why in a line under the box.

struct Greying {
	bool bVPResizingBox;     // "Use the video processor for resizing"
	bool bChromaList;        // Chroma upsampling, and its label
	bool bUpscalingList;     // Upscaling, and its label
	bool bDownscalingList;   // Downscaling, and its label
	bool bSuperRes;          // Video Super Resolution, and its label
	bool bCleaning;          // Deblocking and Debanding, and their levels: they step aside on a
	                         // film RTX Video Super Resolution takes (SuperResCleans)
	bool bLogo;              // Hide the channel logo, and its buttons: kept under RTX Video
	                         // Super Resolution, which does not hide logos
	bool bDlssSRBox;         // "Use DLSS Super Resolution for upscaling"
	bool bDlssSRDlaaBox;     // its "Also run when no enlarging is needed (DLAA)", and the note
	bool bDlssPresetList;    // DLSS Super Resolution's preset, and its label
	bool bDlaaAfterBox;      // the Detail tab's "Apply DLAA Picture Cleaner"
	bool bDlaaPlaceList;     // its Before / After scaling
	bool bDlaaPresetList;    // its own preset, and the label
	bool bDlaaAfterNRBox;    // its "Run it after DLSS 5 NR"
	bool bHdrCurveBox;       // "Adjust the light of HDR pictures"
	bool bHdrCurveValues;    // its preset, strength and values
	bool bFrameGenList;      // Frame generation, and its label
	bool bFrameGenTarget;    // its target rate, and its label and note
	bool bFrameGenVfg;       // NVIDIA VFG's model, and its label
	bool bCadenceSlips;      // the Presentation tab's two hiccup boxes
	bool bMotionSR;          // the vectors DLSS Super Resolution is given as it enlarges, and the label
	bool bMotionNR;          // DLSS 5 NR's network's
	bool bMotionDlaa;        // the DLAA's: the Picture cleaner's, DLSS Super Resolution's DLAA's
	bool bMotionMade;        // what EchoFG's and OccFGv2's pictures stand on, and its label
	bool bMotionEdgeAegisHalf;   // Edge Aegis at half resolution on 4K pictures
	bool bMotionResolution;  // the motion vectors' resolution, its label and value
};

inline Greying GreyingFor(const Settings_t& s, bool bWin8, bool bWin10, bool bDoViNow)
{
	// What the video processor takes, the shaders never see. It converts the formats
	// ticked in Source, chroma upsampling included, and resizes as well when "Use the
	// video processor for resizing" is on. DLSS 5 NR does not change who resizes: the
	// network works at the source's size and the processor is given a second turn to
	// enlarge what it leaves (CDX11VideoProcessor::VPScalePass). For a long time it
	// did change it -- the processor was held at the source's size and the shaders
	// enlarged whatever the box said, so the page brought the lists back to tell the
	// truth about a renderer that was not doing what it was asked.
	// DLSS Super Resolution is the one that takes the resizing: it enlarges in the
	// processor's place, and in the Upscaling method's, which then only stands in
	// where it cannot run.
	// "Use this method instead of the video processor's chroma upsampling" gives the
	// chroma of a progressive 4:2:0/4:2:2 picture back to the shaders, and only the
	// chroma: the processor is handed a 4:4:4 picture and goes on converting and
	// resizing it.
	const bool bAllVPFormats = s.VPFmts.bNV12 && s.VPFmts.bP01x
		&& s.VPFmts.bYUY2 && s.VPFmts.bOther;
	const bool bVPAvailable = !(s.bUseD3D11 && !bWin8);   // no D3D11 VP on Windows 7
	// DLSS, its Super Resolution and its DLAA alike, is the 64-bit filter's: NGX has no 32-bit
	// runtime. Ticked in the 32-bit one, it does nothing, and greys nothing.
#ifdef _WIN64
	constexpr bool kDlss = true;
#else
	constexpr bool kDlss = false;
#endif
	const bool bDlssSR = kDlss && s.bUseD3D11 && s.bDlssSR;
	const bool bChromaToShaders = s.bUseD3D11 && s.bVPReplaceChroma;
	const bool bVPTakesPicture = bAllVPFormats && bVPAvailable && !bDoViNow;
	const bool bVPConverts = bVPTakesPicture && !bChromaToShaders;
	const bool bVPResizes = bVPTakesPicture && s.bVPScaling && !bDlssSR;

	Greying g = {};
	g.bVPResizingBox = !bDoViNow;
	g.bChromaList = !bVPConverts;
	g.bDownscalingList = !bVPResizes;
	g.bUpscalingList = !bVPResizes && !bDlssSR;

	// RTX Video Super Resolution lives inside the processor and is part of its
	// resizing: it is live while the processor resizes and at no other time, and the
	// renderer asks the driver for it on the turn that resizes and on no other. It
	// needs a subsampled picture as well: the driver leaves a 4:4:4 one untouched, so
	// it can do nothing while the chroma replacement is handing one over.
#ifdef _WIN64
	g.bSuperRes = s.bUseD3D11 && bWin10 && bVPResizes && !bChromaToShaders;
#else
	g.bSuperRes = false;   // the extension is x64 only
#endif

	// Deblocking and debanding clean the decoded planes before anything converts the
	// picture, whoever does. They are compute shaders: Direct3D 11. RTX Video Super
	// Resolution cleans the picture itself, in its own network, and they step aside for it
	// rather than clean it twice -- on the films it takes, which their size decides
	// (SuperResCleans), and on no other. They used to grey as soon as it was chosen, and a 4K
	// film, which it does not take, was then cleaned by nobody.
	g.bCleaning = s.bUseD3D11;
	g.bLogo = s.bUseD3D11;

	// DLSS Super Resolution, or DLSS's DLAA as the Picture cleaner on the Detail tab: one
	// session, one or the other. The cleaner resizes nothing, before the resizing or after
	// it, so it leaves every list above as it found it: before it, the processor that resizes
	// does so on a second turn (CDX11VideoProcessor::VPScalePass). Ticked together -- a
	// registry, a preset -- DLSS Super Resolution is the one that runs, and its box stays live
	// so that it can be unticked. Each has its own preset.
	const bool bCleaner = kDlss && s.bUseD3D11 && s.bDlaaAfterScaling && !bDlssSR;
	g.bDlssSRBox = kDlss && s.bUseD3D11 && (!s.bDlaaAfterScaling || bDlssSR);
	g.bDlssSRDlaaBox = bDlssSR;
	g.bDlssPresetList = bDlssSR;
	g.bDlaaAfterBox = kDlss && s.bUseD3D11 && !bDlssSR;
	g.bDlaaPlaceList = bCleaner;
	g.bDlaaPresetList = bCleaner;
	// Before DLSS 5 NR or after it, where the network runs on the same side of the resizing.
	const bool bCleanerAfter = s.iDlaaPlace != DLAA_PLACE_Before;
	g.bDlaaAfterNRBox = bCleaner && s.bDlssNR && s.bDlssNRAfterUpscale == bCleanerAfter;

	// The HDR curve is a Direct3D 11 step on a picture that leaves in HDR, which needs
	// Windows 10. Whether this film leaves in HDR is not asked: the box is for every film,
	// and does nothing to one that leaves in SDR.
	g.bHdrCurveBox = s.bUseD3D11 && bWin10;
	g.bHdrCurveValues = g.bHdrCurveBox && s.bHdrCurve;

	// The frame generation shows every refresh its own picture, which render ahead's schedule
	// places, on Direct3D 11. With it on, no cadence slips at all: the two boxes that place
	// them have nothing to place. They stay render ahead's otherwise, as before.
	const bool bRenderAhead = s.bUseD3D11 && s.bDlssRenderAhead;
	g.bFrameGenList = bRenderAhead;
	g.bFrameGenTarget = bRenderAhead && s.iFrameGen != FRAMEGEN_Off;
	// VFG's model where VFG may make the pictures: the frame generation at Auto or VFG, or with it
	// off the hiccups' interpolated frame, VFG's where it runs and has the time.
	g.bFrameGenVfg = bRenderAhead && (s.iFrameGen == FRAMEGEN_Auto || s.iFrameGen == FRAMEGEN_Vfg
		|| (s.iFrameGen == FRAMEGEN_Off && s.iCadenceSlips == CADENCE_SLIPS_OnCutOrMade));
	g.bCadenceSlips = bRenderAhead && s.iFrameGen == FRAMEGEN_Off;

	// The motion vectors, measured once for all who take them (MeasureMotion), each step's list
	// live with the step asked for: DLSS Super Resolution; DLSS 5 NR; the DLAA, the Picture
	// cleaner or DLSS Super Resolution's own; EchoFG where it may make pictures -- the frame
	// generation unless NVIDIA VFG alone is asked for (with RIFE, those it has no time for), or
	// with it off the hiccups' made pictures, EchoStorm's size included. Edge Aegis's half resolution with an entry that has Edge Aegis.
	// The resolution with any of them, and with VFG, which measures its own motion at it too.
	g.bMotionSR = bDlssSR;
	g.bMotionNR = s.bUseD3D11 && s.bDlssNR;
	g.bMotionDlaa = bCleaner || (bDlssSR && s.bDlssSRDlaa);
	g.bMotionMade = bRenderAhead && (s.iFrameGen == FRAMEGEN_Auto || s.iFrameGen == FRAMEGEN_EchoFG || s.iFrameGen == FRAMEGEN_OccFGv2
		|| s.iFrameGen == FRAMEGEN_Rife
		|| (s.iFrameGen == FRAMEGEN_Off && s.iCadenceSlips == CADENCE_SLIPS_OnCutOrMade));
	g.bMotionEdgeAegisHalf = g.bMotionMade && (s.iMotionMade == MOTION_MADE_Merged || s.iMotionMade == MOTION_MADE_EchoStormAegis);
	g.bMotionResolution = g.bMotionSR || g.bMotionNR || g.bMotionDlaa || g.bMotionMade || g.bFrameGenVfg;
	return g;
}

// The sources RTX Video Super Resolution takes at each of its sizes, as CD3D11VP::SetSuperRes
// asks the driver for it: no larger either way round, 1080p with a little to spare.
inline bool SuperResTakesSize(int iSuperRes, unsigned w, unsigned h)
{
	const unsigned longSide = w >= h ? w : h;
	const unsigned shortSide = w >= h ? h : w;
	switch (iSuperRes) {
	case SUPERRES_SD:    return longSide <= 1024 && shortSide <= 576;
	case SUPERRES_720p:  return longSide <= 1280 && shortSide <= 720;
	case SUPERRES_1080p: return longSide <= 2048 && shortSide <= 1088;
	case SUPERRES_1440p: return longSide <= 2560 && shortSide <= 1440;
	}
	return false;
}

// Whether RTX Video Super Resolution takes a film of this size, so that deblocking and
// debanding step aside for it (CDX11VideoProcessor::CleaningAllowed): chosen and live, and the
// film within its size.
inline bool SuperResCleans(const Settings_t& s, bool bWin8, bool bWin10, bool bDoViNow, unsigned w, unsigned h)
{
	return GreyingFor(s, bWin8, bWin10, bDoViNow).bSuperRes && s.iVPSuperRes != SUPERRES_Disable
		&& SuperResTakesSize(s.iVPSuperRes, w, h);
}
