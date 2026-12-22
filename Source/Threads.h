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

// What this thread is, or what it is waiting for, for whoever looks at a frozen player from
// outside.
//
// Windows keeps a description per thread and hands it out across processes, so a tool
// that walks the stacks of a hung player can read it with no cooperation and no file
// to leave behind. It is the only way to tell two waits apart that look identical in
// a stack. Resolved at the first call because Windows 7 does not have it.
inline void NameThisThread(const wchar_t* name)
{
	using PFN_SetThreadDescription = HRESULT(WINAPI*)(HANDLE, PCWSTR);
	static const PFN_SetThreadDescription pfn = []() -> PFN_SetThreadDescription {
		const HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
		return kernel ? (PFN_SetThreadDescription)GetProcAddress(kernel, "SetThreadDescription") : nullptr;
	}();
	if (pfn) {
		pfn(GetCurrentThread(), name);
	}
}

// For a thread whose work can wait. The pictures are drawn on the decoder's thread, at normal
// priority: at the same one, a search through the pictures for a logo has as much right to a
// processor as the picture due now, which counts where there are few of them.
//
// A thread left waiting for a processor may be holding a lock. So the render thread tries the
// locks of these threads rather than wait for them, and these threads ask nothing of the graph
// nor of another filter while they are below normal.
inline void RunBelowTheRenderThread(const bool bBelow = true)
{
	SetThreadPriority(GetCurrentThread(), bBelow ? THREAD_PRIORITY_BELOW_NORMAL : THREAD_PRIORITY_NORMAL);
}
