/*
 * (C) 2018-2026 see Authors.txt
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

#include <mfidl.h>
#include <dxva2api.h>
#include <thread>
#include "renbase2.h"
#include "IVideoRenderer.h"
#include "DX9VideoProcessor.h"
#include "DX11VideoProcessor.h"
#include "HdrCurveTuneProbe.h"
#include <ISubRender.h>
#include <ISubRender11.h>
#include <ID3DFullscreenControl.h>
#include <FilterInterfacesImpl.h>
#include <SubRenderIntf.h>
#include "SubPic/ISubPic.h"

const AMOVIESETUP_MEDIATYPE sudPinTypesIn[] = {
	{&MEDIATYPE_Video, &MEDIASUBTYPE_NV12},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_P010},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_P016},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_P210},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_P216},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_YUY2},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_UYVY},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_AYUV},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_Y210},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_Y216},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_v210}, // experimental
	{&MEDIATYPE_Video, &MEDIASUBTYPE_Y410},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_Y416},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_YV12},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_YV16},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_YV24},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_I420},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_IYUV},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_Y42B},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_NV16},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_444P},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_YUV444P16},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_RGB24},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_RGB32},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_ARGB32},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_RGB48},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_BGR48},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_b48r},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_BGRA64},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_b64a},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_r210},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_R10k},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_Y8},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_Y800},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_Y16},
	{&MEDIATYPE_Video, &MEDIASUBTYPE_LAV_RAWVIDEO}
};

class CVideoRendererInputPin;

class __declspec(uuid("71F080AA-8661-4093-B15E-4F6903E77D0A"))
	CMpcVideoRenderer
	: public CBaseVideoRenderer2
	, public IKsPropertySet
	, public IMFGetService
	, public IBasicVideo2
	, public IVideoWindow
	, public ISpecifyPropertyPages
	, public IVideoRenderer
	, public ISubRender
	, public ISubRender11
	, public CExFilterConfigImpl
	, public ID3DFullscreenControl
	, public ISubRenderConsumer2
{
private:
	friend class CVideoRendererInputPin;
	friend class CVideoProcessor;
	friend class CDX9VideoProcessor;
	friend class CDX11VideoProcessor;

	// Options
	Settings_t m_Sets;

	FILTER_STATE m_filterState = State_Stopped;
	bool m_bFlushing = false;
	bool m_bValidBuffer = false;
	// How often a picture's turn was cancelled after it had been scheduled, leaving
	// the streaming thread with nothing that could ever wake it. Nothing should ever
	// raise this; the statistics carry it because that is the only place it can be
	// seen from, and because it is the proof that the freeze it prevents was real.
	int m_nRenderWaitsBroken = 0;
	// How often a picture's turn was still seconds away when the renderer had been
	// handed only that one picture: the time it was scheduled against is not the time
	// the clock is keeping. Counted apart from the one above because which of the two
	// fires is what says where the fault is.
	int m_nRenderWaitsLate = 0;
	// What the last overdue turn looked like: how far away it still was, and how far
	// the clock had moved since the one before it. A distance that stays the same
	// while the clock runs normally means the renderer and the pictures it is fed are
	// not measuring from the same place.
	int m_msLastTurnAhead = 0;
	int m_msClockSinceLastTurn = 0;
	int m_msBaseSinceLastTurn = 0;
	REFERENCE_TIME m_rtLastTurnClock = 0;
	REFERENCE_TIME m_rtLastTurnBase = 0;
	// Set when the clock was caught not moving between two turns given up on, and
	// cleared by the first turn that arrives. While it is set the pictures are paced
	// by the stream's own frame duration, because a stopped clock cannot be waited
	// for and every picture after one looks further ahead than the last.
	bool m_bClockStalled = false;
	// When the next picture is due while the clock is stopped, in ticks. Kept from
	// one picture to the next so the rate is the film's and not the film's minus
	// whatever drawing cost.
	ULONGLONG m_tickPictureDue = 0;
	// Which filter gives the graph its clock, for the statistics: when that clock
	// stops, the first thing worth knowing is whose it is. A fixed buffer because the
	// statistics are drawn on another thread than the one that fills it.
	wchar_t m_szClockName[64] = {};
	void NoteWhoKeepsTime();

	HWND m_hWnd           = nullptr;
	// Thread-local keyboard hook for the DLSS toggle key. Scoped to the thread
	// that owns the video window, and it only swallows the one key it is bound
	// to -- everything else passes straight through to the player.
	HHOOK m_hKeyboardHook = nullptr;
	int  m_presetKeys[PRESET_COUNT] = {};   // the key that recalls each preset and what is held with it, 0 for none
	// The settings, the presets and these keys: VideoRendererSettings.cpp.
	void ReadStoredSettings();
	void ShipPresetsAgain(unsigned slots);
	void ReadPresetKeys();
	void RecallPreset(int slot);
	// One shot, for the notice to be taken down while nothing else redraws the picture.
	HANDLE m_hNoticeTimer = nullptr;
	static void CALLBACK NoticeTimerProc(void* pParam, BOOLEAN);
	DWORD m_dwHookedThread = 0;
	void InstallToggleKeyHook();
	void RemoveToggleKeyHook();
	static LRESULT CALLBACK ToggleKeyProc(int code, WPARAM wParam, LPARAM lParam);
	HWND m_hWndWindow     = nullptr;
	HWND m_hWndParent     = nullptr;
	HWND m_hWndDrain      = nullptr;
	HWND m_hWndParentMain = nullptr;

	HMONITOR m_hMon = nullptr;
	bool m_bPrimaryDisplay = false;
	DisplayConfig_t m_DisplayConfig = {};

	int m_Stepping = 0;
	REFERENCE_TIME m_rtStartTime = 0;

	// VideoProcessor
	std::unique_ptr<CVideoProcessor> m_VideoProcessor;

	CMediaType m_inputMT;
	// The film the source reads, for the logo library: read when the input pin connects,
	// and never asked of the graph again (CompleteConnect).
	std::wstring m_strFilm;

	// The HDR curve's tune (VideoRendererHdrTune.cpp): what its worker and the render path
	// share; how many flushes the input has been through, since a picture after a seek's
	// flush is one from where the seek went; the worker; what it found, for the bench.
	CHdrTuneProbe m_HdrTune;
	std::atomic<unsigned> m_nFlushGen = 0;
	HANDLE m_hHdrTuneThread = nullptr;
	CCritSec m_HdrTuneLock;
	std::wstring m_strHdrTuneReport;
	HRESULT StartHdrTune(int mode);
	static DWORD WINAPI HdrTuneThreadProc(LPVOID param);
	void HdrTuneRun(IFilterGraph* pGraph, int mode);
	void ApplyTunedCurve(const HdrCurve::Values& values);
	void SetHdrTuneReport(const std::wstring& report);
	// A notice for `ms`, drawn now if the film is paused, and taken down after: the timer
	// under a lock of its own, never under the renderer's, which its callback takes.
	CCritSec m_NoticeLock;
	void PostNotice(const std::wstring& text, DWORD ms, bool bRedraw = true);

	ISubRenderCallback* m_pSubCallBack = nullptr;
	ISubRender11Callback* m_pSub11CallBack = nullptr;

	CRect m_windowRect, m_videoRect;

	bool m_bForceRedrawing = true;

	bool m_bEnableFullscreenControl = false;

	CSize m_videoSize, m_videoAspectRatio;

	HRESULT Init(const bool bCreateWindow);
	// place: where it goes in its parent, as SetWindowPosition was last told. bQuiet: the
	// parent is not told (WS_EX_NOPARENTNOTIFY).
	HWND CreateVideoWindow(const bool bDisabled, const RECT& place, const bool bQuiet = false);
	// Init asking the window's own thread for its replacement (WM_VR_REMAKE): waiting
	// for it, taken by that thread, or neither -- given up on, or never asked.
	enum : int { RemakeIdle, RemakeWaiting, RemakeTaken };
	std::atomic<int> m_remakeState = RemakeIdle;
	std::atomic<HWND> m_hWndRemade = nullptr;
	RECT m_remakePlace = {};

	std::atomic_bool m_bDisplayModeChanging = false;

	bool m_bSetNewMediaTypeToInputPin = false;

	CComPtr<ISubPicProvider>  m_pSubPicProvider;
	CComPtr<ISubPicQueue>     m_pSubPicQueue;

public:
	CMpcVideoRenderer(LPUNKNOWN pUnk, HRESULT* phr);
	~CMpcVideoRenderer();

	void NewSegment(REFERENCE_TIME startTime);
	long CalcImageSize(CMediaType& mt, bool redefine_mt);

	// CBaseRenderer
	HRESULT CheckMediaType(const CMediaType *pmt) override;
	HRESULT SetMediaType(const CMediaType *pmt) override;
	HRESULT CompleteConnect(IPin* pReceivePin) override;
	HRESULT DoRenderSample(IMediaSample* pSample) override;
	HRESULT Receive(IMediaSample* pMediaSample) override;
	HRESULT WaitForRenderTime() override;
	int GetRenderAhead() override { return m_VideoProcessor ? m_VideoProcessor->GetRenderAhead() : 0; }
	int GetVideoDelay() override { return m_Sets.iVideoDelay * 10000; }

	HRESULT BeginFlush() override;
	HRESULT EndFlush() override;

	void UpdateDisplayInfo();
	void OnDisplayModeChange(const bool bReset = false);
	void OnWindowMove();

	DECLARE_IUNKNOWN
	STDMETHODIMP NonDelegatingQueryInterface(REFIID riid, void** ppv);

	// IMediaFilter
	STDMETHODIMP Run(REFERENCE_TIME rtStart) override;
	STDMETHODIMP Pause() override;
	STDMETHODIMP Stop() override;
	// IBaseFilter: leaving the graph stops the HDR curve's tune.
	STDMETHODIMP JoinFilterGraph(IFilterGraph* pGraph, LPCWSTR pName) override;

	// IKsPropertySet
	STDMETHODIMP Set(REFGUID PropSet, ULONG Id, LPVOID pInstanceData, ULONG InstanceLength, LPVOID pPropertyData, ULONG DataLength);
	STDMETHODIMP Get(REFGUID PropSet, ULONG Id, LPVOID pInstanceData, ULONG InstanceLength, LPVOID pPropertyData, ULONG DataLength, ULONG* pBytesReturned);
	STDMETHODIMP QuerySupported(REFGUID PropSet, ULONG Id, ULONG* pTypeSupport);

	// IMFGetService
	STDMETHODIMP GetService(REFGUID guidService, REFIID riid, LPVOID *ppvObject);

	// IDispatch
	STDMETHODIMP GetTypeInfoCount(UINT* pctinfo) { return E_NOTIMPL; }
	STDMETHODIMP GetTypeInfo(UINT itinfo, LCID lcid, ITypeInfo** pptinfo) { return E_NOTIMPL; }
	STDMETHODIMP GetIDsOfNames(REFIID riid, OLECHAR** rgszNames, UINT cNames, LCID lcid, DISPID* rgdispid) { return E_NOTIMPL; }
	STDMETHODIMP Invoke(DISPID dispidMember, REFIID riid, LCID lcid, WORD wFlags, DISPPARAMS* pdispparams, VARIANT* pvarResult, EXCEPINFO* pexcepinfo, UINT* puArgErr) { return E_NOTIMPL; }

	// IBasicVideo
	STDMETHODIMP get_AvgTimePerFrame(REFTIME *pAvgTimePerFrame) { return E_NOTIMPL; }
	STDMETHODIMP get_BitRate(long *pBitRate) { return E_NOTIMPL; }
	STDMETHODIMP get_BitErrorRate(long *pBitErrorRate) { return E_NOTIMPL; }
	STDMETHODIMP get_VideoWidth(long *pVideoWidth) { return E_NOTIMPL; }
	STDMETHODIMP get_VideoHeight(long *pVideoHeight) { return E_NOTIMPL; }
	STDMETHODIMP put_SourceLeft(long SourceLeft) { return E_NOTIMPL; }
	STDMETHODIMP get_SourceLeft(long *pSourceLeft) { return E_NOTIMPL; }
	STDMETHODIMP put_SourceWidth(long SourceWidth) { return E_NOTIMPL; }
	STDMETHODIMP get_SourceWidth(long *pSourceWidth) { return E_NOTIMPL; }
	STDMETHODIMP put_SourceTop(long SourceTop) { return E_NOTIMPL; }
	STDMETHODIMP get_SourceTop(long *pSourceTop) { return E_NOTIMPL; }
	STDMETHODIMP put_SourceHeight(long SourceHeight) { return E_NOTIMPL; }
	STDMETHODIMP get_SourceHeight(long *pSourceHeight) { return E_NOTIMPL; }
	STDMETHODIMP put_DestinationLeft(long DestinationLeft) { return E_NOTIMPL; }
	STDMETHODIMP get_DestinationLeft(long *pDestinationLeft) { return E_NOTIMPL; }
	STDMETHODIMP put_DestinationWidth(long DestinationWidth) { return E_NOTIMPL; }
	STDMETHODIMP get_DestinationWidth(long *pDestinationWidth) { return E_NOTIMPL; }
	STDMETHODIMP put_DestinationTop(long DestinationTop) { return E_NOTIMPL; }
	STDMETHODIMP get_DestinationTop(long *pDestinationTop) { return E_NOTIMPL; }
	STDMETHODIMP put_DestinationHeight(long DestinationHeight) { return E_NOTIMPL; }
	STDMETHODIMP get_DestinationHeight(long *pDestinationHeight) { return E_NOTIMPL; }
	STDMETHODIMP SetSourcePosition(long Left, long Top, long Width, long Height) { return E_NOTIMPL; }
	STDMETHODIMP GetSourcePosition(long *pLeft, long *pTop, long *pWidth, long *pHeight);
	STDMETHODIMP SetDefaultSourcePosition(void) { return E_NOTIMPL; }
	STDMETHODIMP SetDestinationPosition(long Left, long Top, long Width, long Height);
	STDMETHODIMP GetDestinationPosition(long *pLeft, long *pTop, long *pWidth, long *pHeight);
	STDMETHODIMP SetDefaultDestinationPosition(void) { return E_NOTIMPL; }
	STDMETHODIMP GetVideoSize(long *pWidth, long *pHeight);
	STDMETHODIMP GetVideoPaletteEntries(long StartIndex, long Entries, long *pRetrieved, long *pPalette) { return E_NOTIMPL; }
	STDMETHODIMP GetCurrentImage(long *pBufferSize, long *pDIBImage);
	STDMETHODIMP IsUsingDefaultSource(void) { return E_NOTIMPL; }
	STDMETHODIMP IsUsingDefaultDestination(void) { return E_NOTIMPL; }

	// IBasicVideo2
	STDMETHODIMP GetPreferredAspectRatio(long *plAspectX, long *plAspectY);

	// IVideoWindow
	STDMETHODIMP put_Caption(BSTR strCaption) { return E_NOTIMPL; }
	STDMETHODIMP get_Caption(BSTR *strCaption) { return E_NOTIMPL; }
	STDMETHODIMP put_WindowStyle(long WindowStyle) { return E_NOTIMPL; }
	STDMETHODIMP get_WindowStyle(long *WindowStyle) { return E_NOTIMPL; }
	STDMETHODIMP put_WindowStyleEx(long WindowStyleEx) { return E_NOTIMPL; }
	STDMETHODIMP get_WindowStyleEx(long *WindowStyleEx) { return E_NOTIMPL; }
	STDMETHODIMP put_AutoShow(long AutoShow) { return E_NOTIMPL; }
	STDMETHODIMP get_AutoShow(long *AutoShow) { return E_NOTIMPL; }
	STDMETHODIMP put_WindowState(long WindowState) { return E_NOTIMPL; }
	STDMETHODIMP get_WindowState(long *WindowState) { return E_NOTIMPL; }
	STDMETHODIMP put_BackgroundPalette(long BackgroundPalette) { return E_NOTIMPL; }
	STDMETHODIMP get_BackgroundPalette(long *pBackgroundPalette) { return E_NOTIMPL; }
	STDMETHODIMP put_Visible(long Visible) { return E_NOTIMPL; }
	STDMETHODIMP get_Visible(long *pVisible) { return E_NOTIMPL; }
	STDMETHODIMP put_Left(long Left) { return E_NOTIMPL; }
	STDMETHODIMP get_Left(long *pLeft) { return E_NOTIMPL; }
	STDMETHODIMP put_Width(long Width) { return E_NOTIMPL; }
	STDMETHODIMP get_Width(long *pWidth) { return E_NOTIMPL; }
	STDMETHODIMP put_Top(long Top) { return E_NOTIMPL; }
	STDMETHODIMP get_Top(long *pTop) { return E_NOTIMPL; }
	STDMETHODIMP put_Height(long Height) { return E_NOTIMPL; }
	STDMETHODIMP get_Height(long *pHeight) { return E_NOTIMPL; }
	STDMETHODIMP put_Owner(OAHWND Owner);
	STDMETHODIMP get_Owner(OAHWND *Owner);
	STDMETHODIMP put_MessageDrain(OAHWND Drain);
	STDMETHODIMP get_MessageDrain(OAHWND* Drain);
	STDMETHODIMP get_BorderColor(long *Color) { return E_NOTIMPL; }
	STDMETHODIMP put_BorderColor(long Color) { return E_NOTIMPL; }
	STDMETHODIMP get_FullScreenMode(long *FullScreenMode) { return E_NOTIMPL; }
	STDMETHODIMP put_FullScreenMode(long FullScreenMode) { return E_NOTIMPL; }
	STDMETHODIMP SetWindowForeground(long Focus) { return E_NOTIMPL; }
	STDMETHODIMP NotifyOwnerMessage(OAHWND hwnd, long uMsg, LONG_PTR wParam, LONG_PTR lParam) { return E_NOTIMPL; }
	STDMETHODIMP SetWindowPosition(long Left, long Top, long Width, long Height);
	STDMETHODIMP GetWindowPosition(long *pLeft, long *pTop, long *pWidth, long *pHeight) { return E_NOTIMPL; }
	STDMETHODIMP GetMinIdealImageSize(long *pWidth, long *pHeight) { return E_NOTIMPL; }
	STDMETHODIMP GetMaxIdealImageSize(long *pWidth, long *pHeight) { return E_NOTIMPL; }
	STDMETHODIMP GetRestorePosition(long *pLeft, long *pTop, long *pWidth, long *pHeight) { return E_NOTIMPL; }
	STDMETHODIMP HideCursor(long HideCursor) { return E_NOTIMPL; }
	STDMETHODIMP IsCursorHidden(long *CursorHidden) { return E_NOTIMPL; }

	// ISpecifyPropertyPages
	STDMETHODIMP GetPages(CAUUID* pPages);

	// IVideoRenderer
	STDMETHODIMP GetVideoProcessorInfo(std::wstring& str);
	STDMETHODIMP_(bool) GetActive();
	STDMETHODIMP_(unsigned) GetVideoProcessorUse();

	STDMETHODIMP_(void) GetSettings(Settings_t& setings);
	STDMETHODIMP_(void) SetSettings(const Settings_t& setings);

	STDMETHODIMP SaveSettings();
	STDMETHODIMP SavePreset(int slot, const Settings_t& sets, LPCWSTR name, int vk);
	STDMETHODIMP LoadPreset(int slot, Settings_t& sets);
	STDMETHODIMP GetPresetInfo(int slot, LPWSTR name, int cchName, int* pVk);
	STDMETHODIMP SetPresetInfo(int slot, LPCWSTR name, int vk);

	// ISubRender (DX9)
	STDMETHODIMP SetCallback(ISubRenderCallback* cb) override;

	// ISubRender11 (DX11)
	STDMETHODIMP SetCallback11(ISubRender11Callback* cb) override;

	// IExFilterConfig
	STDMETHODIMP Flt_GetBool(LPCSTR field, bool* value) override;
	STDMETHODIMP Flt_GetInt(LPCSTR field,  int*  value) override;
	STDMETHODIMP Flt_GetInt64(LPCSTR field, __int64* value) override;
	STDMETHODIMP Flt_GetBin(LPCSTR field, LPVOID* value, unsigned* size) override;
	STDMETHODIMP Flt_GetString(LPCSTR field, LPWSTR* value, unsigned* chars) override;

	STDMETHODIMP Flt_SetBool(LPCSTR field, bool value) override;
	STDMETHODIMP Flt_SetInt(LPCSTR field, int value) override;
	STDMETHODIMP Flt_SetBin(LPCSTR field, LPVOID value, int size) override;

	// ID3DFullscreenControl
	STDMETHODIMP SetD3DFullscreen(bool bEnabled);
	STDMETHODIMP GetD3DFullscreen(bool* pbEnabled);

	// ISubRenderConsumer2
	STDMETHODIMP Clear(REFERENCE_TIME clearNewerThan = 0);

	// ISubRenderConsumer
	STDMETHODIMP GetMerit(ULONG* plMerit);
	STDMETHODIMP Connect(ISubRenderProvider* subtitleRenderer);
	STDMETHODIMP Disconnect();
	STDMETHODIMP DeliverFrame(REFERENCE_TIME start, REFERENCE_TIME stop, LPVOID context, ISubRenderFrame* subtitleFrame);

	// ISubRenderOptions
	STDMETHODIMP GetBool(LPCSTR field, bool* value) { return E_INVALIDARG; }
	STDMETHODIMP GetInt(LPCSTR field, int* value) { return E_INVALIDARG; }
	STDMETHODIMP GetSize(LPCSTR field, SIZE* value);
	STDMETHODIMP GetRect(LPCSTR field, RECT* value);
	STDMETHODIMP GetUlonglong(LPCSTR field, ULONGLONG* value);
	STDMETHODIMP GetDouble(LPCSTR field, double* value);
	STDMETHODIMP GetString(LPCSTR field, LPWSTR* value, int* chars);
	STDMETHODIMP GetBin(LPCSTR field, LPVOID* value, int* size) { return E_INVALIDARG; }
	STDMETHODIMP SetBool(LPCSTR field, bool value) { return E_INVALIDARG; }
	STDMETHODIMP SetInt(LPCSTR field, int value) { return E_INVALIDARG; }
	STDMETHODIMP SetSize(LPCSTR field, SIZE value) { return E_INVALIDARG; }
	STDMETHODIMP SetRect(LPCSTR field, RECT value) { return E_INVALIDARG; }
	STDMETHODIMP SetUlonglong(LPCSTR field, ULONGLONG value) { return E_INVALIDARG; }
	STDMETHODIMP SetDouble(LPCSTR field, double value) { return E_INVALIDARG; }
	STDMETHODIMP SetString(LPCSTR field, LPWSTR value, int chars) { return E_INVALIDARG; }
	STDMETHODIMP SetBin(LPCSTR field, LPVOID value, int size) { return E_INVALIDARG; }

	CComPtr<ISubPic> GetSubPic(REFERENCE_TIME rtStart);

	LRESULT OnReceiveMessage(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam);

	bool m_bExclusiveScreen = false;
	bool m_bIsD3DFullscreen = false;
	bool m_bFullScreen      = false;

private:
	HRESULT Redraw();
	void DoAfterChangingDevice();
};
