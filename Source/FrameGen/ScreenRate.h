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

// The screen's rate for the frame generation's target (Settings_t::iFrameGenTarget): 60 pictures
// a second on a screen at 60Hz, 120 on one at 120Hz. The renderer puts the screen in it as the
// film starts, and back once the film is closed.
//
// A player that switches the display mode for each film asks for the film's own rate -- MPC-HC,
// from its fullscreen options, asks for 24Hz for a 24 fps film once the graph is built -- and
// would undo it, or have it done twice. While a target is wanted, any mode the player asks for
// is given the target's rate instead, through the ChangeDisplaySettingsExW hook the renderer
// makes beside its SetWindowPos one: the screen is switched once.
//
// The mode is made as a temporary one (CDS_FULLSCREEN): a player that ends without closing its
// film leaves Windows to put the desktop's own back.
namespace ScreenRate {

// Of a screen's rates at one size, the one for a target: the target itself; where the screen
// has no such mode, its slowest whole multiple of it, each picture then held as many
// refreshes; 0 where it has neither.
int Pick(const int* rates, int count, int target);

// The refreshes a picture is held for on a screen at hz: how many times the target goes in it,
// where that is a whole number; otherwise 1, a picture for every refresh, as with no target.
int Every(double hz, int target);

// The rate a screen would be given for a target at the size it is in; 0, it has none.
int PickFor(LPCWSTR device, int target);

// What the renderer wants from here on: a target for the screen `device`, 0 for none. bFilm: a
// film is open still, so that with no target the screen goes to the mode the player last asked
// for, and not to the one it was in before the film. The screen is not touched here.
void Want(int target, LPCWSTR device, bool bFilm);

// The screen put where Want left it: now, on this thread, or ms from now on one of its own. The
// second is for a caller that holds a lock, or that closes the film: the next film of a playlist
// may want the same rate, and finds the screen in it.
void Settle();
void SettleSoon(DWORD ms);

struct State {
	int target = 0;        // wanted now
	bool bNone = false;    // the screen has no rate for it, and was left as it was
	int askedHz = 0;       // what the player last asked for, and was given the target's rate instead; 0, nothing
};
State Now();

// The hook's work: the mode the player asks for on device, its rate made the target's in place.
// True when it was. The renderer's own calls (OwnCall) are left alone.
bool OnPlayerCall(LPCWSTR device, DEVMODEW& mode);

// True when the screen is already in that mode: the call is then not made again, as the
// player would not have made it had it asked for that mode itself.
bool IsCurrent(LPCWSTR device, const DEVMODEW& mode);

// The renderer's own mode changes -- ToggleHDR putting back the mode Windows changed, the ones
// made here -- while one of these lives on the thread.
class OwnCall {
public:
	OwnCall();
	~OwnCall();
};

// A mode change under way while one of these lives, made around every call that goes through the
// renderer's hook, the player's and ours. What the presentation does across one is the screen's
// and not the GPU's: the frame generation does not judge its generator by it.
class Changing {
public:
	Changing();
	~Changing();
};
// Milliseconds since the last mode change ended: 0 while one is under way, ULLONG_MAX when there
// was none.
ULONGLONG SinceChange();

} // namespace ScreenRate
