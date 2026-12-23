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

// A field of Settings_t named in a table: the settings kept in the registry
// (VideoRendererSettings.cpp) and the controls of the settings page (SettingsPage.cpp).
//
// A function that gives the field, and not a pointer to member or an offset: a pointer to
// member cannot name the four formats, which are inside a struct of Settings_t's, and an
// offset says nothing of the type, so that an int written over a bool would take its three
// neighbours with it. Here a row of the wrong kind does not compile.
using BoolField = bool& (*)(Settings_t&);
using IntField  = int&  (*)(Settings_t&);

#define BOOL_FIELD(field) [](Settings_t& s) -> bool& { return s.field; }
#define INT_FIELD(field)  [](Settings_t& s) -> int&  { return s.field; }
