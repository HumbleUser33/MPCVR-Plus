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

#include "IVideoRenderer.h"

// The presets the filter comes with: the last three slots, as the maintainer set them up in
// their own player, names and keys included. The filter puts them in once, in a slot nothing
// was saved in, named or given a key (CMpcVideoRenderer's ShipPresets); the settings page's
// Default puts them back, on Apply, whatever those three slots hold.
//
// Each is the default settings with what it changes, and a preset holds what it held when it
// was written: a default changed later reaches it only through Default. What KeepOutOfPreset
// leaves out is not set here, since recalling a preset never takes it.
namespace ShippedPresets {

// Written beside the settings once they are in (ShippedPresets), so that a slot emptied by
// hand, or a preset of the user's own, is never filled again. A later release that ships other
// presets raises it.
constexpr int kVersion = 1;

struct Preset {
	int slot;               // 0-based: slot 8 is 7
	const wchar_t* name;
	int key;                // as a preset's key: a virtual key and what is held with it
};

constexpr Preset kPresets[] = {
	{ 7, L"Faster Quality",     PRESETKEY_Shift | '8' },
	{ 8, L"Movie High Quality", PRESETKEY_Shift | '9' },
	{ 9, L"Anim High Quality",  PRESETKEY_Shift | '0' },
};

// The preset that comes in a slot, or none.
inline const Preset* InSlot(int slot)
{
	for (const auto& p : kPresets) {
		if (p.slot == slot) {
			return &p;
		}
	}
	return nullptr;
}

inline unsigned AllSlots()
{
	unsigned mask = 0;
	for (const auto& p : kPresets) {
		mask |= 1u << p.slot;
	}
	return mask;
}

inline Settings_t SettingsOf(const Preset& p)
{
	Settings_t s;   // the defaults

	// The three alike: the shaders resize rather than the video processor, the 4:4:4 pre-pass
	// gives it the colour, Spline36 shrinks, Dolby Vision comes first and the dither moves.
	s.bUseD3D11            = true;   // the default from Windows 8 on; everything below needs it
	s.bVPScaling           = false;
	s.bVPReplaceChroma     = true;
	s.iDownscaling         = DOWNSCALE_Spline36;
	s.bHdrPreferDoVi       = true;
	s.bDitherMoving        = true;

	switch (p.slot) {
	case 7:   // Faster Quality: the light chain, 8 or 10 bits as the film asks
		s.iTexFormat       = TEXFMT_AUTOINT;
		s.iChromaScaling   = CHROMA_CatmullRom;
		s.iUpscaling       = UPSCALE_Jinc2;
		s.bUpscalingSmall  = false;
		s.iUpscalingSmall  = UPSCALE_Jinc2;
		s.iSharpen         = SHARPEN_Disabled;
		s.bDeband          = false;
		s.bHideLogo        = false;
		s.bVPRTXVideoHDR   = false;
		break;
	case 8:   // Movie High Quality: FSRCNNX 16 held to the source's range, CAS, the logo hidden
		s.iTexFormat       = TEXFMT_16FLOAT;
		s.iChromaScaling   = CHROMA_EwaLanczosSharp;
		s.iUpscaling       = UPSCALE_FSRCNNX16AR;
		s.bUpscalingSmall  = true;
		s.iUpscalingSmall  = UPSCALE_RAVUZoom;
		s.iSharpen         = SHARPEN_CAS;
		s.iSharpenLevel    = 3;
		s.bDeband          = false;
		s.bHideLogo        = true;
		s.bVPRTXVideoHDR   = true;
		break;
	case 9:   // Anim High Quality: Anime4K, RAVU on the colour, light debanding and sharpening
		s.iTexFormat       = TEXFMT_16FLOAT;
		s.iChromaScaling   = CHROMA_RAVU;
		s.iUpscaling       = UPSCALE_Anime4KAR;
		s.bUpscalingSmall  = true;
		s.iUpscalingSmall  = UPSCALE_Anime4KAR;
		s.iSharpen         = SHARPEN_CAS;
		s.iSharpenLevel    = 2;
		s.bDeband          = true;
		s.iDebandLevel     = 1;
		s.bHideLogo        = true;
		s.bVPRTXVideoHDR   = true;
		break;
	}
	return s;
}

} // namespace ShippedPresets
