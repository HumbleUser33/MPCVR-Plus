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
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <mutex>
#include <vector>
#include "ScreenRate.h"

namespace ScreenRate {

namespace {

std::mutex g_lock;
bool g_bOn = false;
double g_filmFps = 0;
int g_capHz = 0;
Raised g_raised;

thread_local int t_own = 0;

// The refreshes the frame generation holds one of at hz: the largest rate the screen's divides
// that is not above the cap (CDX11VideoProcessor::FgAsked).
int Every(const double hz, const int capHz)
{
	return capHz > 0 ? std::clamp((int)std::ceil(hz / capHz - 1e-3), 1, 8) : 1;
}

// Whether a picture is made there at all: the schedule's own bound, a screen at least
// every + 0.02 times the film's rate (CDX11VideoProcessor::FgNothingBetween).
bool Makes(const double hz, const double filmFps, const int capHz)
{
	return hz / filmFps >= Every(hz, capHz) + 0.02;
}

} // namespace

double RealHz(const int hz)
{
	return (hz + 1) % 24 == 0 || (hz + 1) % 30 == 0 ? (hz + 1) / 1.001 : (double)hz;
}

int Pick(const int* rates, const int count, const int askedHz, const double filmFps, const int capHz)
{
	if (!rates || count <= 0 || askedHz <= 0 || filmFps <= 0 || Makes(RealHz(askedHz), filmFps, capHz)) {
		return 0;
	}
	int best = 0;
	bool bestWhole = false;
	double bestHeld = 0;
	for (int i = 0; i < count; i++) {
		const int hz = rates[i];
		const double real = hz > 1 ? RealHz(hz) : 0.0;
		if (real <= 0 || !Makes(real, filmFps, capHz)) {
			continue;
		}
		const double k = real / filmFps;
		const double whole = std::round(k);
		const bool bWhole = whole >= 2 && std::abs(k / whole - 1.0) < 5e-4;   // 120 for 23.976 is 5.005: not whole
		const double held = real / Every(real, capHz);
		const bool bBetter = !best
			|| (bWhole != bestWhole ? bWhole
				: held > bestHeld + 1e-3 ? true
				: held < bestHeld - 1e-3 ? false
				: hz < best);
		if (bBetter) {
			best = hz;
			bestWhole = bWhole;
			bestHeld = held;
		}
	}
	return best;
}

void SetWanted(const bool bOn, const double filmFps, const int capHz)
{
	std::lock_guard<std::mutex> lock(g_lock);
	g_bOn = bOn;
	g_filmFps = filmFps;
	g_capHz = capHz;
}

Raised LastRaised()
{
	std::lock_guard<std::mutex> lock(g_lock);
	return g_raised;
}

bool Raise(LPCWSTR device, DEVMODEW& mode)
{
	constexpr size_t kUpToRate = offsetof(DEVMODEW, dmDisplayFrequency) + sizeof(DWORD);
	if (t_own > 0 || mode.dmSize < kUpToRate || !(mode.dmFields & DM_DISPLAYFREQUENCY) || mode.dmDisplayFrequency <= 1) {
		return false;
	}
	bool bOn;
	double filmFps;
	int capHz;
	{
		std::lock_guard<std::mutex> lock(g_lock);
		bOn = g_bOn;
		filmFps = g_filmFps;
		capHz = g_capHz;
	}
	if (!bOn || filmFps <= 0) {
		return false;
	}

	DEVMODEW current = {};
	current.dmSize = sizeof(current);
	if (!EnumDisplaySettingsW(device, ENUM_CURRENT_SETTINGS, &current)) {
		return false;
	}
	// The size and depth the player asks for, or the screen's where it leaves them; the modes
	// the screen takes at those, progressive or interlaced as asked.
	const DWORD width = (mode.dmFields & DM_PELSWIDTH) ? mode.dmPelsWidth : current.dmPelsWidth;
	const DWORD height = (mode.dmFields & DM_PELSHEIGHT) ? mode.dmPelsHeight : current.dmPelsHeight;
	const DWORD bits = (mode.dmFields & DM_BITSPERPEL) ? mode.dmBitsPerPel : current.dmBitsPerPel;
	const bool bInterlaced = (mode.dmFields & DM_DISPLAYFLAGS) && (mode.dmDisplayFlags & DM_INTERLACED);
	std::vector<int> rates;
	DEVMODEW listed = {};
	listed.dmSize = sizeof(listed);
	for (DWORD i = 0; EnumDisplaySettingsExW(device, i, &listed, 0); i++) {
		if (listed.dmPelsWidth == width && listed.dmPelsHeight == height && listed.dmBitsPerPel == bits
				&& !!(listed.dmDisplayFlags & DM_INTERLACED) == bInterlaced
				&& std::find(rates.begin(), rates.end(), (int)listed.dmDisplayFrequency) == rates.end()) {
			rates.push_back((int)listed.dmDisplayFrequency);
		}
		listed = {};
		listed.dmSize = sizeof(listed);
	}

	const int hz = Pick(rates.data(), (int)rates.size(), (int)mode.dmDisplayFrequency, filmFps, capHz);
	if (!hz) {
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(g_lock);
		g_raised.askedHz = (int)mode.dmDisplayFrequency;
		g_raised.givenHz = hz;
		g_raised.count++;
	}
	mode.dmDisplayFrequency = (DWORD)hz;
	return true;
}

bool IsCurrent(LPCWSTR device, const DEVMODEW& mode)
{
	DEVMODEW current = {};
	current.dmSize = sizeof(current);
	if (!EnumDisplaySettingsW(device, ENUM_CURRENT_SETTINGS, &current)) {
		return false;
	}
	return (!(mode.dmFields & DM_PELSWIDTH) || mode.dmPelsWidth == current.dmPelsWidth)
		&& (!(mode.dmFields & DM_PELSHEIGHT) || mode.dmPelsHeight == current.dmPelsHeight)
		&& (!(mode.dmFields & DM_BITSPERPEL) || mode.dmBitsPerPel == current.dmBitsPerPel)
		&& mode.dmDisplayFrequency == current.dmDisplayFrequency;
}

OwnCall::OwnCall()
{
	t_own++;
}

OwnCall::~OwnCall()
{
	t_own--;
}

} // namespace ScreenRate
