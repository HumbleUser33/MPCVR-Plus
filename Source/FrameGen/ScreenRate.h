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

#include <windows.h>

// The screen's rate for the frame generation. On a screen at the film's own rate there is
// nothing to make: every refresh already has its picture. A player that switches the display
// mode for each film puts it there -- MPC-HC, from its fullscreen options, gives a 24 fps film
// 24Hz -- once the graph is built and before it runs, pausing for the screen to settle if it
// is told to. With the frame generation on, the renderer gives that call the fastest mode of
// the same size that holds a whole number of refreshes a picture instead: 120Hz for 24 fps,
// 100 for 25, 119 for 23.976. The player's own switch is then the only one, the screen goes
// dark once as it would have anyway, and the mode the player puts back as it leaves full
// screen is its own. The renderer changes no mode by itself.
//
// The call is the player's ChangeDisplaySettingsExW, which the renderer hooks as it already
// hooks SetWindowPos (CDX11VideoProcessor).
namespace ScreenRate {

// The real rate behind a mode's whole number of hertz: 23, 29, 47, 59, 119 are the NTSC
// rates, 24, 30, 48, 60, 120 over 1.001.
double RealHz(int hz);

// Of a screen's rates at one size, the one to give a film of filmFps when the player asks for
// askedHz, or 0 to leave the player's: only a rate that leaves nothing to make is replaced,
// and only by one that leaves something. A whole number of refreshes a picture first -- the
// pictures drawn then keep refreshes of their own, and the film does not judder should the
// frame generation be switched off --, then the most pictures a second held, then the slower
// screen. capHz: the frame generation's "at most", 0 for every refresh.
int Pick(const int* rates, int count, int askedHz, double filmFps, int capHz);

// What the renderer wants, set as its settings and its media type change: the film's rate and
// the frame generation's "at most" (0 for every refresh), with bOn false where it is off.
void SetWanted(bool bOn, double filmFps, int capHz);

struct Raised {
	int askedHz = 0;      // what the player asked for, last time
	int givenHz = 0;      // what it was given
	unsigned count = 0;   // modes raised since the renderer was loaded
};
Raised LastRaised();

// The hook's work: the mode the player asks for, its rate raised in place where it should be.
// True when it was. The renderer's own calls (OwnCall) are left alone.
bool Raise(LPCWSTR device, DEVMODEW& mode);

// True when the screen is already in that mode: the call is then not made again, as the
// player would not have made it had it asked for that mode itself.
bool IsCurrent(LPCWSTR device, const DEVMODEW& mode);

// The renderer's own mode changes -- ToggleHDR putting back the mode Windows changed --
// while one of these lives on the thread.
class OwnCall {
public:
	OwnCall();
	~OwnCall();
};

} // namespace ScreenRate
