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
#include <atomic>
#include <climits>
#include <cmath>
#include <cstddef>
#include <mutex>
#include <string>
#include <vector>
#include "../Helper.h"
#include "ScreenRate.h"

namespace ScreenRate {

namespace {

// What is wanted, and what was done of it. Never held across a mode change, which sends
// messages to every window, the renderer's among them.
std::mutex g_lock;
int g_target = 0;
std::wstring g_device;
bool g_bFilm = false;
unsigned g_wanted = 0;          // counts the Wants, for a Settle in progress to see a new one
bool g_bNone = false;

// Of the screen g_heldDevice, until the film is closed: the mode it was in before the film, once
// it or the player's call for one was touched, and the mode the player last asked for.
std::wstring g_heldDevice;
bool g_bBefore = false;
DEVMODEW g_before = {};
bool g_bAsked = false;
DEVMODEW g_asked = {};
bool g_bAskedOwed = false;      // it was given the target's rate instead
bool g_bHeld = false;           // the screen was put in a rate of ours, g_givenHz
int g_givenHz = 0;

// One Settle at a time, and a second never waits for the first: it may be on the thread whose
// windows the first one's mode change is telling.
std::mutex g_settling;

thread_local int t_own = 0;

std::atomic<int> g_changing = 0;
std::atomic<ULONGLONG> g_changeEnded = 0;

constexpr DWORD kModeFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY | DM_DISPLAYFLAGS;

bool Current(LPCWSTR device, DEVMODEW& mode)
{
	mode = {};
	mode.dmSize = sizeof(mode);
	return EnumDisplaySettingsW(device, ENUM_CURRENT_SETTINGS, &mode) != FALSE;
}

std::wstring Primary()
{
	MONITORINFOEXW mi = {};
	mi.cbSize = sizeof(mi);
	return GetMonitorInfoW(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi) ? std::wstring(mi.szDevice) : std::wstring();
}

// The rates a screen has at one size and depth, progressive or interlaced.
std::vector<int> RatesAt(LPCWSTR device, const DWORD width, const DWORD height, const DWORD bits, const bool bInterlaced)
{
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
	return rates;
}

int PickAt(LPCWSTR device, const DEVMODEW& mode, const int target)
{
	const std::vector<int> rates = RatesAt(device, mode.dmPelsWidth, mode.dmPelsHeight, mode.dmBitsPerPel,
		!!(mode.dmDisplayFlags & DM_INTERLACED));
	return Pick(rates.data(), (int)rates.size(), target);
}

bool Change(const std::wstring& device, DEVMODEW mode)
{
	mode.dmFields = kModeFields;
	OwnCall own;
	const LONG ret = ChangeDisplaySettingsExW(device.c_str(), &mode, nullptr, CDS_FULLSCREEN, nullptr);
	DLogIf(ret != DISP_CHANGE_SUCCESSFUL, L"ScreenRate : {}x{} at {} Hz refused ({})", mode.dmPelsWidth, mode.dmPelsHeight, mode.dmDisplayFrequency, ret);
	return ret == DISP_CHANGE_SUCCESSFUL;
}

// The screen held in a rate of ours put back, unless something else has changed it since.
void PutBack(const std::wstring& device, const DEVMODEW& back, const int givenHz)
{
	DEVMODEW now;
	if (Current(device.c_str(), now) && (int)now.dmDisplayFrequency == givenHz && back.dmDisplayFrequency != now.dmDisplayFrequency) {
		Change(device, back);
	}
}

struct Later {
	HMODULE hModule;
	DWORD ms;
};

DWORD WINAPI SettleThread(void* pParameter)
{
	const Later later = *static_cast<Later*>(pParameter);
	delete static_cast<Later*>(pParameter);
	if (later.ms) {
		Sleep(later.ms);
	}
	Settle();
	FreeLibraryAndExitThread(later.hModule, 0);
}

} // namespace

int Pick(const int* rates, const int count, const int target)
{
	int best = 0;
	for (int i = 0; rates && i < count && target > 0; i++) {
		if (rates[i] >= target && rates[i] % target == 0 && (!best || rates[i] < best)) {
			best = rates[i];
		}
	}
	return best;
}

int Every(const double hz, const int target)
{
	if (target <= 0) {
		return 1;
	}
	const double times = hz / target;
	const double whole = std::round(times);
	return whole >= 1 && std::abs(times / whole - 1.0) < 0.002 ? std::min((int)whole, 8) : 1;
}

int PickFor(LPCWSTR device, const int target)
{
	DEVMODEW now;
	return Current(device, now) ? PickAt(device, now, target) : 0;
}

void Want(const int target, LPCWSTR device, const bool bFilm)
{
	std::lock_guard<std::mutex> lock(g_lock);
	g_target = std::max(target, 0);
	if (device && *device) {
		g_device = device;
	}
	g_bFilm = bFilm;
	if (!bFilm) {
		g_bAsked = g_bAskedOwed = false;   // what the player asked for was for that film
	}
	g_bNone = false;
	g_wanted++;
}

void Settle()
{
	std::unique_lock<std::mutex> settling(g_settling, std::try_to_lock);
	if (!settling.owns_lock()) {
		return;   // the one in progress looks again before it ends
	}
	for (;;) {
		int target, givenHz;
		unsigned wanted;
		bool bFilm, bHeld, bAsked, bAskedOwed;
		std::wstring device, heldDevice;
		DEVMODEW before, asked;
		{
			std::lock_guard<std::mutex> lock(g_lock);
			target = g_target;
			device = g_device;
			bFilm = g_bFilm;
			wanted = g_wanted;
			bHeld = g_bHeld;
			heldDevice = g_heldDevice;
			before = g_before;
			givenHz = g_givenHz;
			bAsked = g_bAsked;
			bAskedOwed = g_bAskedOwed;
			asked = g_asked;
		}
		const bool bSameScreen = !heldDevice.empty() && heldDevice == device;
		if (target <= 0 || !bSameScreen) {
			if (bHeld) {
				PutBack(heldDevice, bFilm && bAsked && bSameScreen ? asked : before, givenHz);
			} else if (bAskedOwed && bFilm && bSameScreen) {
				// Never switched by us, the player's own mode having been answered with the rate
				// the screen was in: with the film open still, that mode is made now.
				DEVMODEW now;
				if (Current(device.c_str(), now) && now.dmDisplayFrequency != asked.dmDisplayFrequency) {
					Change(device, asked);
				}
			}
			std::lock_guard<std::mutex> lock(g_lock);
			g_bHeld = g_bAskedOwed = false;
			if (!bFilm || !bSameScreen) {
				g_bBefore = g_bAsked = false;
				g_heldDevice.clear();
			}
		}
		if (target > 0) {
			DEVMODEW now;
			const int hz = Current(device.c_str(), now) ? PickAt(device.c_str(), now, target) : 0;
			bool bChanged = false;
			if (hz > 0 && hz != (int)now.dmDisplayFrequency) {
				DEVMODEW mode = now;
				mode.dmDisplayFrequency = (DWORD)hz;
				bChanged = Change(device, mode);
			}
			std::lock_guard<std::mutex> lock(g_lock);
			g_bNone = hz <= 0;
			if (bChanged) {
				if (!g_bBefore) {
					g_bBefore = true;
					g_heldDevice = device;
					g_before = now;
				}
				g_bHeld = true;
				g_bAskedOwed = g_bAsked;
				g_givenHz = hz;
			}
		}
		std::lock_guard<std::mutex> lock(g_lock);
		if (wanted == g_wanted) {
			return;
		}
	}
}

void SettleSoon(const DWORD ms)
{
	{
		std::lock_guard<std::mutex> lock(g_lock);
		if (g_target <= 0 && !g_bHeld && !g_bBefore) {
			return;   // nothing to do, and nothing to undo
		}
	}
	// The filter's own reference while the thread lives: the player may unload it meanwhile.
	HMODULE hModule = nullptr;
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&SettleThread), &hModule)) {
		return;
	}
	Later* pLater = new Later{ hModule, ms };
	const HANDLE hThread = CreateThread(nullptr, 0, SettleThread, pLater, 0, nullptr);
	if (hThread) {
		CloseHandle(hThread);
	} else {
		delete pLater;
		FreeLibrary(hModule);
	}
}

State Now()
{
	std::lock_guard<std::mutex> lock(g_lock);
	State state;
	state.target = g_target;
	state.bNone = g_bNone;
	state.askedHz = g_bAsked && g_bAskedOwed ? (int)g_asked.dmDisplayFrequency : 0;
	return state;
}

bool OnPlayerCall(LPCWSTR device, DEVMODEW& mode)
{
	constexpr size_t kUpToRate = offsetof(DEVMODEW, dmDisplayFrequency) + sizeof(DWORD);
	if (t_own > 0 || mode.dmSize < kUpToRate || !(mode.dmFields & DM_DISPLAYFREQUENCY) || mode.dmDisplayFrequency <= 1) {
		return false;
	}
	int target;
	std::wstring wanted;
	{
		std::lock_guard<std::mutex> lock(g_lock);
		target = g_target;
		wanted = g_device;
	}
	const std::wstring asked = device && *device ? std::wstring(device) : Primary();
	DEVMODEW now;
	if (_wcsicmp(asked.c_str(), wanted.c_str()) != 0 || !Current(wanted.c_str(), now)) {
		return false;   // another screen
	}
	// The player's mode in full: what it leaves out is the screen's.
	DEVMODEW full = now;
	full.dmPelsWidth = (mode.dmFields & DM_PELSWIDTH) ? mode.dmPelsWidth : now.dmPelsWidth;
	full.dmPelsHeight = (mode.dmFields & DM_PELSHEIGHT) ? mode.dmPelsHeight : now.dmPelsHeight;
	full.dmBitsPerPel = (mode.dmFields & DM_BITSPERPEL) ? mode.dmBitsPerPel : now.dmBitsPerPel;
	full.dmDisplayFlags = (mode.dmFields & DM_DISPLAYFLAGS) ? mode.dmDisplayFlags : 0;
	full.dmDisplayFrequency = mode.dmDisplayFrequency;
	const int hz = target > 0 ? PickAt(wanted.c_str(), full, target) : 0;
	std::lock_guard<std::mutex> lock(g_lock);
	if (!hz || hz == (int)mode.dmDisplayFrequency) {
		// The mode it asks for is made: what it would be put back to, were one of ours to be.
		g_bAsked = g_bBefore;
		g_asked = full;
		g_bAskedOwed = g_bHeld = false;
		return false;
	}
	if (!g_bBefore) {
		g_bBefore = true;
		g_heldDevice = wanted;
		g_before = now;
	}
	g_bAsked = g_bAskedOwed = true;
	g_asked = full;
	g_bHeld = g_bHeld || hz != (int)now.dmDisplayFrequency;
	g_givenHz = hz;
	mode.dmDisplayFrequency = (DWORD)hz;
	return true;
}

bool IsCurrent(LPCWSTR device, const DEVMODEW& mode)
{
	DEVMODEW now;
	if (!Current(device, now)) {
		return false;
	}
	return (!(mode.dmFields & DM_PELSWIDTH) || mode.dmPelsWidth == now.dmPelsWidth)
		&& (!(mode.dmFields & DM_PELSHEIGHT) || mode.dmPelsHeight == now.dmPelsHeight)
		&& (!(mode.dmFields & DM_BITSPERPEL) || mode.dmBitsPerPel == now.dmBitsPerPel)
		&& mode.dmDisplayFrequency == now.dmDisplayFrequency;
}

OwnCall::OwnCall()
{
	t_own++;
}

OwnCall::~OwnCall()
{
	t_own--;
}

Changing::Changing()
{
	g_changing++;
}

Changing::~Changing()
{
	g_changeEnded.store(GetTickCount64());
	g_changing--;
}

ULONGLONG SinceChange()
{
	if (g_changing.load() > 0) {
		return 0;
	}
	const ULONGLONG ended = g_changeEnded.load();
	return ended ? GetTickCount64() - ended : ULLONG_MAX;
}

} // namespace ScreenRate
