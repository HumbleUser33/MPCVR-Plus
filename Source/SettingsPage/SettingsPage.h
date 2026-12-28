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

// CVRSettingsPPage
//
// The one settings page: a row of tabs across the top, the section's own child
// dialog filling the page under them. It replaces upstream's Settings page and the fork's DLSS
// page, and owns every field of Settings_t between them, which is why there is no
// cross-page timer dance here. CopyDlssSettings is what its two Default buttons share
// the fields out by.
//
// Upstream's page (CVRMainPPage, IDD_MAINPROPPAGE) is left in the tree in upstream's
// own text and offered by nobody: a merge from upstream then costs nothing, which is
// the whole point of writing a new page rather than reworking theirs. So nothing is
// added to it, a new method in one of its lists included: nobody sees it. Its CLSID is
// another matter: GetPages() lists it and dllmain.cpp makes this page for it, since
// every installation of the original has it registered and a host that makes pages
// through COM finds nothing under ours unless the filter was registered itself. The
// CLSID below stays registered by DllRegisterServer, and nothing asks for it.
//
// The sections are separate dialogs, so a control lives in one of them and not in
// the page. Item() finds it by id wherever it is, and everything below works in
// ids as the old pages did.

class __declspec(uuid("B6F4E8A2-3C71-4D59-9E80-1F2A7C4B5D63"))
	CVRSettingsPPage : public CBasePropertyPage, public CWindow
{
public:
	enum Section {
		SECTION_Source = 0,
		SECTION_Chroma,
		SECTION_Scaling,
		SECTION_Detail,
		SECTION_DlssNR,
		SECTION_Hdr,
		SECTION_Present,
		SECTION_Presets,
		SECTION_HdrCurve,   // shown after HDR: the number is what the page remembers, the tabs keep their own order
		SECTION_FrameGen,   // shown before Presentation, likewise
		SECTION_COUNT
	};

	CVRSettingsPPage(LPUNKNOWN lpunk, HRESULT* phr);
	~CVRSettingsPPage();

	// Called by the section dialogs' shared window procedure.
	INT_PTR OnSectionMessage(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam);

private:
	CComQIPtr<IVideoRenderer> m_pVideoRenderer;

	Settings_t m_SetsPP;
	int m_oldSDRDisplayNits = SDR_NITS_DEF;
	int m_oldVideoDelay = 0;
	int m_oldHdrCurveStrength = 100;   // applied as its slider is dragged, like the two above

	// The HDR curve's six values, as the curve takes them: a preset's on this display, or
	// the ones typed. Filling them in is not an edit of the user's.
	void ShowHdrCurveValues();
	bool m_bFillingCurve = false;
	bool m_bSyncingNits = false;   // one of the two display peak boxes being written into the other

	// Dolby Vision is the one thing about the film the page still watches: it takes
	// the processor out of the chain, which is a different page and not a shade of
	// the same one. [[Greying.h]] says what it changes.
	bool m_bDoViByShaders = false;

	bool m_bActivated = false;
	HWND m_hHint = nullptr;

	// What the renderer last held for DLSS, so the toggle key can be told apart
	// from an edit of the page's own that has not been applied yet.
	bool m_bDlssNRSeen = false;
	// And for the HDR curve, which its tune's key sets while the page is open.
	Settings_t m_curveSeen;
	static bool SameCurve(const Settings_t& a, const Settings_t& b);
	void SeeCurve(const Settings_t& from);

	// The HDR curve's tune key: its two lists, filled from the presets' keys, and the key they show.
	void FillTuneKeyCombos();
	int  TuneKeyShown();

	HWND m_hSections[SECTION_COUNT] = {};
	int m_iSection = SECTION_Source;

	static INT_PTR CALLBACK SectionProc(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam);

	// A control by id, wherever it lives: in one of the sections, or on the page
	// itself for the list and the Default button.
	HWND Item(int id) const;
	void    Enable(int id, BOOL bEnable) const;
	bool    Checked(int id) const;
	void    SetCheck(int id, bool bChecked) const;
	LRESULT Send(int id, UINT uMsg, WPARAM wParam = 0, LPARAM lParam = 0) const;
	void    SetText(int id, LPCWSTR text) const;

	int  SectionOf(HWND hDlg) const;
	void ShowSection(int section);
	void FillCombos();
	void SetControls();
	void EnableControls();
	std::wstring FilterText(const char* field) const;   // a line the renderer has for the page, empty if none
	void ShowDlssStatuses();
	void ShowDllsFound();        // whether each DLSS DLL is where the filter looks for it
	void ShowLogoStatus();   // what hiding the channel's logo is doing, read from the renderer
	void ShowFrameGenStatus();   // whether NVIDIA VFG's runtime is there to be loaded
	void ShowFrameGenTarget();   // what the target asks of the screen
	bool ShowLogoList();     // the logos kept for the film playing, and the one chosen
	void HideLogoNow();      // the box ticked and applied at once, as Find the logo does
	std::wstring m_strLogoMoved;   // the status as the list was last read for it, its numbers left out
	std::wstring m_strLogoList;    // the list as the renderer last gave it

	HRESULT OnConnect(IUnknown* pUnknown) override;
	HRESULT OnDisconnect() override;
	HRESULT OnActivate() override;
	HRESULT OnDeactivate() override;
	INT_PTR OnReceiveMessage(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) override;
	HRESULT OnApplyChanges() override;

	// Filling the controls must not light the Apply button, and nothing before
	// OnActivate has finished is an edit of the user's.
	void SetDirty() {
		if (m_bActivated && !m_bDirty) {
			m_bDirty = TRUE;
			if (m_pPageSite) {
				m_pPageSite->OnStatusChange(PROPPAGESTATUS_DIRTY);
			}
		}
	}

	// Nothing tells a page that the renderer changed under it, and the toggle key
	// can switch DLSS 5 NR while this is open.
	static constexpr UINT_PTR kRefreshTimer = 1;
	static constexpr UINT_PTR kDllTimer = 2;

	// tag: a value unique among this dialog's tools and never a window handle.
	void AddHint(int id, LPCWSTR text, UINT_PTR tag);

	// The Presets tab: ten rows of a name, a key, Save and Load.
	void ShowPresets();
	int  PresetKeyShown(int slot);
	bool OnPresetCommand(int nID, int action);
	void ApplyPresetNames();
	// Default shows the presets the filter comes with in their rows, and Apply has the filter
	// write them (ShippedPresets.h): one bit a slot still to write. Save on one of those rows
	// takes it out, since what was just saved there is what the row holds.
	void ShowShippedPresets();
	unsigned m_shipPending = 0;
};
