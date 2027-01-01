// Render ahead, measured in a real DirectShow graph: a synthetic film at 23.976 fps
// (or --fps) played by the renderer's own filter (_bin\Filter_x64\MpcVideoRenderer64.ax) in a
// window, on the system clock. For each configuration -- DLSS off, DLSS SR, DLSS 5
// NR with SR, render ahead off and on -- it reads the statistics the renderer
// draws (IExFilterConfig "statsText") ten times a second and reports:
//
//   sync offset  where the picture was against its time: the renderer's On screen, what
//                DXGI saw of it, where it says so; otherwise its Sync offset, the refresh
//                chosen for the picture where the renderer chose one, when Present returned
//                where it did not (the Discard swap effect, or render ahead off; it then
//                sits about half a refresh early). The statistics leave the Sync offset
//                out once On screen is known.
//   on screen    the renderer's line of that name: what DXGI saw of a picture, and
//                how many were repeated, dropped or late once the film had settled
//   skipped      pictures the renderer dropped while measuring
//
// Then it pauses, runs and stops the graph, and fails if a state change takes more
// than a second: a held picture must never block the player.
//
// The settings are handed to the filter for this run only; nothing is saved.
//
// --scalers plays a still NV12 picture through the shader video processor with each
// Upscaling and Chroma upsampling method in turn instead (Catmull-Rom, Jinc2m, the
// mpv prescalers), reports what the statistics say they did and cost, saves the
// displayed picture as scalers_<n>.bmp next to the program and compares each with
// the Catmull-Rom one: a wrong pass shows as a large difference.
//
//   playback_test.exe [--seconds 20] [--size 800x450] [--window 1280x720] [--fps 23.976] [--only N] [--scalers]
//   playback_test.exe --mainpage N    shows the filter's settings page for N seconds
//                                     --section K picks which of its sections to show
//                                     --offdesktop keeps its window off the screen, the picture taken all the same
//   playback_test.exe --chroma10 <png>  --chroma in ten bits: P010 against a Y410 reference
//   playback_test.exe --chroma <png> --ewa   libplacebo's polar kernels on the chroma instead of the
//                                     list's methods, each through the Jinc (EWA) entry
//                                     (the filter's test hook MPCVR_CHROMA_EWA), with RAVU-zoom
//                                     and FSRCNNX 8 AR beside them
//   playback_test.exe --chroma <png> --upscale   the picture shown at twice its size, enlarged by
//                                     Catmull-Rom, sharpening off; also scored against the file's
//                                     own picture before it was reduced (a 4K frame for a 1080p one)
//   playback_test.exe --chroma <png> --interlaced   the media type says interlaced, to see
//   playback_test.exe --chroma <png> --size 1280x720 --parity <folder> [--filter <.ax>]   every choice that
//                                     shows on a still picture, off the desktop, for parity_compare.py to set
//                                     two builds side by side (parity_suite.inl)
//   playback_test.exe --toggle          settings changed in full playback, as the player does
//   playback_test.exe --delay N [--delayto M]   the Video delay setting, and moved while it plays;
//                                     with MPCVR_PACING_TRACE set, pacing_report.py says where the pictures went
//   playback_test.exe --nrscale N [--nrscaleto M]   DLSS 5 NR's working size, per cent, and moved while it plays
//   playback_test.exe --letterbox       the picture keeps its shape in the window, with bars, instead of filling it
//   playback_test.exe --file <film> --hdrtm N   HDR output: -1 off, 0 passthrough, 1..7 a tone mapping method;
//                                     --measurepeak 0|1, --dovitm 0|6, --sdrtm 0..2 (Fixed, Metadata,
//                                     Measured), --tosdr 0|1, --prefdovi 0|1: upstream 0.11's HDR settings
//                                     which processor then converts the picture
//   playback_test.exe --clean <png>     the artifact removal: the picture's planes coded as MPEG-2 intra
//                                     blocks, fed in NV12, cleaned by each path that converts it;
//                                     --clean10 the same in P010. --file <film> --deblock N --deband N
//                                     plays a film with the artifact removal at those levels (0 off)
//   playback_test.exe --file <film> --aftergrab   the screen on the same paused picture, statistics
//                                     off, before the first snapshot and after the last: a snapshot
//                                     must leave the renderer as it found it
//   playback_test.exe --file <film> --cadence N   the cadence slips: 0 where they fall, 1 on a scene
//                                     cut, 2 on a cut or else a made picture (with MPCVR_PACING_TRACE,
//                                     pacing_report.py counts them)
//   playback_test.exe --file <film> --peakcuts 0|1   the measured peak's window starts over at a
//                                     scene cut (SdrPeakSceneCuts); with MPCVR_PACING_TRACE,
//                                     pacing_report.py --peak says how the peak followed each cut
//   playback_test.exe --file <film> --hdrcurve N   the HDR curve with preset N (1..6): its step in
//                                     the statistics, and the same paused picture read off an HDR
//                                     desktop with it and without it (shadows, mid tones, peak)

#include <windows.h>
#include <VersionHelpers.h>
#include <streams.h>
#include <dvdmedia.h>
#include <atlbase.h>
#include <d3d11.h>
#include <d3d9.h>
#include <dxva2api.h>
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <format>
#include <string>
#include <vector>
#include <atomic>
#include <numeric>
#include <functional>
#include <tlhelp32.h>
#include <commctrl.h>
#include <shlobj.h>
#include "../../Source/SettingsPage/Greying.h"
#include "../../Source/HdrCurve.h"
#include "../../Source/HdrCurveTune.h"
#include <map>
#include <thread>
#include <vector>
#include "IVideoRenderer.h"
#include "../../Include/ID3DVideoMemoryConfiguration.h"
#include "../../Include/FilterInterfaces.h"
#include "mpeg2_intra.inl"

#pragma comment(lib, "strmiids.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")

// BaseClasses' DLL entry code comes along with the library; an executable has no
// class factories to list.
CFactoryTemplate g_Templates[] = { { L"", nullptr, nullptr, nullptr, nullptr } };
int g_cTemplates = 0;

static const CLSID CLSID_MpcVideoRenderer = { 0x71F080AA, 0x8661, 0x4093, { 0xB1, 0x5E, 0x4F, 0x69, 0x03, 0xE7, 0x7D, 0x0A } };

static REFERENCE_TIME g_frameDuration = 417083; // 23.976 fps unless --fps says otherwise
static bool g_bScalers = false; // --scalers: a still picture, in NV12
static bool g_bHardwareVP = false; // --vp: leave the video processor the formats it is set for
// --chroma: one still picture fed as 4:2:0 and as 4:4:4, at 1:1, to see what each
// chroma upsampler rebuilds -- the hardware video processor included.
static bool g_bChroma = false;
static bool g_bEwa = false;       // --ewa: with --chroma, libplacebo's polar kernels
static bool g_bChroma444 = false;      // this run feeds AYUV, the reference
// --clean: the same machinery, the 4:2:0 picture's planes coded as MPEG-2 intra blocks at
// this quantiser_scale_code first, and each run asking for its own artifact removal.
static bool g_bClean = false;
static bool g_bRotate = false;    // --rotate: that picture turned, through each path that turns one
// --sharpencal --file <film>: each sharpening method at a run of strengths, set through
// MPCVR_SHARPEN_STRENGTH, the displayed picture's mean luma gradient against the same
// picture unsharpened, and the strength that gives each level's gain (+4, +8, +13, +20 and
// +28 %). --calup N: the Upscaling method it is read under (UPSCALE_*), else the registry's.
static bool g_bSharpenCal = false;
static int g_calUpscaling = -1;
static constexpr int kCleanQ = 8;
static int g_filmDeblock = -1;         // --file: --deblock N, 0 off
static int g_filmDeblockMethod = DEBLOCK_PP7;   // --file: --spp, --neural or --ongrid, another method
static int g_filmDeband = -1;          // --file: --deband N, 0 off
static bool g_bToggle = false;         // --toggle: settings changed while the film plays
static bool g_bToggleHdr = false;      // --toggle --hdr: with HDR passthrough, the case that freezes
static bool g_bToggleHdrOff = false;   // --toggle --hdroff --file <HDR film>: HDR output off while it plays
static bool g_bToggleThread = false;   // --toggle --thread: applied from another thread, as the player's page does
static bool g_bToggleSwitch = false;   // --toggle --switch: the processor's extras as the chroma moves to the shaders and back
static const wchar_t* g_filmFile = nullptr;  // --file <path>: a real film, split and decoded as the player does
// What to ask of the processor on the film path. Sent through SetSettings rather than
// left to the registry, so the same request reaches any build of the filter: the one
// MPC-HC ships does not read the registry at all, and Settings_t now carries upstream's
// fields first and this fork's after them, so the layout it reads is the one it expects.
static int g_filmRtxHdr = -1;     // --rtxhdr 0|1
static int g_filmSuperRes = -1;   // --superres 0..4
static int g_filmPrepass = -1;    // --prepass 0|1
static int g_filmHdrOut = -1;     // --hdrout 0|1
static int g_filmVPScale = -1;    // --vpscale 0|1
static int g_filmStats = -1;      // --stats 0|1
// Upstream 0.11's HDR settings. --hdrtm: -1 off, 0 passthrough, 1..7 a tone mapping
// method (6 is Dolby Vision's and not offered); the others are the fields themselves.
static int g_filmHdrTm = -2;      // --hdrtm -1..7
static int g_filmMeasurePeak = -1; // --measurepeak 0|1
static int g_filmDoviTm = -1;     // --dovitm 0|6
static int g_filmSdrTm = -1;      // --sdrtm 0 Fixed, 1 Metadata, 2 Measured
static int g_filmToSdr = -1;      // --tosdr 0|1
static int g_filmPreferDovi = -1; // --prefdovi 0|1
static int g_filmCadence = -1;    // --cadence 0..2: where the cadence slips go (CADENCE_SLIPS_*)
static int g_filmFrameGen = -1;   // --framegen 0..9: the frame generation (FRAMEGEN_*; 5 RIFE, 8 OccFGv3, 9 OccFGv3 + RIFE)
static int g_filmFrameGenTarget = 0; // --fgtarget N: at N pictures a second, the screen put in that rate; 0, its own; 2 to 4, the film's so many times over
static int g_filmFrameGenTargetTo = -1; // --fgtargetto N: and changed to N three seconds in, as Apply does
static int g_filmFrameGenTo = -1;       // --framegento N: or the frame generation itself
static int g_filmVfgQuality = -1; // --vfgquality 0..2: NVIDIA VFG's model (FRAMEGEN_VFG_*)
static int g_filmMotionSR = -1;   // --motionsr 0..2: the vectors DLSS SR is given as it enlarges (MOTION_VEC_*)
static int g_filmMotionNR = -1;   // --motionnr 0..2: DLSS 5 NR's network's
static int g_filmMotionDlaa = -1; // --motiondlaa 0..2: the DLAA's, the Picture cleaner's and DLSS SR's own
static int g_filmMotionMade = -1; // --motionmade 0..6: what EchoFG's pictures stand on (MOTION_MADE_*)
static int g_filmEdgeAegisHalf = -1; // --edgeaegishalf 0|1: Edge Aegis at half resolution on 4K pictures
static int g_filmFlowDivider = -1; // --flowdivider 0..5: Optical Flow's resolution (DLSSNR_FLOW_*)
static int g_filmNRStab = -1;      // --nrstab 0..100: DLSS 5 NR's stabilizer; at 0 the network keeps its vectors
static int g_filmPeakCuts = -1;   // --peakcuts 0|1: the measured peak starts over at a cut
// --hdrcurve N: the HDR curve with preset N (HdrCurve.h, 1..6) at 100 %; without it the curve
// is off, whatever the registry holds. With --file, the same paused picture is read off the
// desktop with the curve and without it.
static int g_filmHdrCurve = 0;
// --asis: leave the settings exactly as the registry has them. The only way to drive a
// renderer this bench did not build: Settings_t has grown fields since, so SetSettings
// on the stock filter writes a layout it does not know and it ignores the lot. Each
// renderer then plays what its own key says: the stock one the original's, this one
// ...\MPC Video Renderer Plus, copied from the original's the first time it has none.
static bool g_bAsIs = false;
static bool g_bToggleGpu = false;      // --toggle --gpu: the pictures arrive as D3D11 textures, as from a hardware decoder
static bool g_bToggleTap = false;      // --toggle --tap: pause and play tapped, nothing else -- the reported freeze
static bool g_bToggleWindow = false;   // --toggle --fswitch: paused, the window changes, playback resumes -- the double click
static double g_filmSeek = 0;          // --seek <seconds>: where to start in it
static int g_frameSeconds = 0;         // --frame N: the page inside a real property frame
static bool g_bThemedHost = false;     // --themed: and a player that paints it
static bool g_bDlaa = false;           // --dlaa: let DLSS SR run without enlarging
static bool g_bDlaaAfter = false;      // --dlaaafter: DLSS's DLAA after whoever resized, DLSS SR off
static bool g_bDlaaAfterNR = false;    // --dlaaafternr: and after DLSS 5 NR where that runs on its side of the resizing
static bool g_bDlaaBefore = false;     // --dlaabefore: the same Picture cleaner before the resizing, on the film's size
static bool g_bAfterNR = false;        // --afternr: who enlarges what DLSS 5 NR leaves, on a real film (--file)
static bool g_bNRAfter = false;        // --nrafter: DLSS 5 NR applied after the upscaling, the processor's one turn enlarging
static bool g_bVPTurns = false;        // --vpturns: who enlarges, without DLSS, the desktop read unclipped (--file)
static bool g_bAfterGrab = false;      // --aftergrab: the screen on the same paused picture before and after a snapshot (--file)
static bool g_bLogo = false;           // --logo: the channel's logo found and hidden on a real film (--file)
static int g_smallUpscaling = -1;      // --small N: another method under 5 %
static int g_videoDelay = 0;           // --delay N: every picture N ms after its time (the Video delay setting)
static int g_videoDelayTo = INT_MIN;   // --delayto N: and changed to N three seconds in, as the page's slider does
static int g_nrScale = DLSSNR_SCALE_MAX;   // --nrscale N: DLSS 5 NR at N per cent of the picture's size; 0, Auto
static int g_nrScaleTo = 0;            // --nrscaleto N: and changed to N three seconds in, as Apply does
static int g_hz = 0;                   // --hz N: put the screen at N Hz for the run, and back after
static int g_playerHz = 0;             // --playerhz N: ask for N Hz as a player does, the graph built
static bool g_bJolt = false;           // --jolt: change a setting while it plays, and watch the queue
static bool g_bPresetKeys = false;     // --presets: save two, recall each by its key while it plays
static bool g_bStatsKey = false;       // --statskey: Ctrl+J, which the filter takes where the player has none
static bool g_bRewindow = false;       // --rewindow: have the video window made again, from another thread and from this one
// --letterbox: the picture keeps its shape in the window, with bars, as a player shows it,
// where otherwise it is stretched to the window: a picture enlarged to its size is then
// still to be put in its place.
static bool g_bLetterbox = false;

// --hz: a film at the screen's own rate is the case where a picture that once
// arrived late never gets its refresh back, and a 60 Hz desktop never shows it.
// The mode is put back whatever happens: this is somebody's screen.
static DEVMODEW g_modeBefore = {};
static bool g_bModeChanged = false;

static void RestoreDisplayMode()
{
	if (g_bModeChanged) {
		ChangeDisplaySettingsExW(nullptr, &g_modeBefore, nullptr, 0, nullptr);
		g_bModeChanged = false;
		Sleep(1500);
	}
}

static bool SetDisplayHz(int hz)
{
	g_modeBefore.dmSize = sizeof(g_modeBefore);
	if (!EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &g_modeBefore)) {
		return false;
	}
	DEVMODEW mode = g_modeBefore;
	mode.dmDisplayFrequency = hz;
	mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
	if (ChangeDisplaySettingsExW(nullptr, &mode, nullptr, 0, nullptr) != DISP_CHANGE_SUCCESSFUL) {
		return false;
	}
	g_bModeChanged = true;
	atexit(RestoreDisplayMode);
	Sleep(2500);   // the screen takes its time over a mode change
	return true;
}

static unsigned ScreenHz()
{
	DEVMODEW now = {};
	now.dmSize = sizeof(now);
	return EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &now) ? (unsigned)now.dmDisplayFrequency : 0;
}

// --playerhz: what a player that switches the display for each film does -- MPC-HC, from its
// fullscreen options -- once the graph is built and before it runs: the film's rate asked for,
// with ChangeDisplaySettingsExW and the flag MPC-HC gives it. With a target for the frame
// generation the renderer gives that instead (ScreenRate.h); what the screen is at then is
// printed. Put back after.
static void PlayerSwitchesMode(const int hz)
{
	if (!g_bModeChanged) {
		g_modeBefore = {};
		g_modeBefore.dmSize = sizeof(g_modeBefore);
		if (!EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &g_modeBefore)) {
			printf("   player's mode: the screen's own could not be read, nothing asked\n");
			return;
		}
	}
	DEVMODEW mode = {};
	mode.dmSize = sizeof(mode);
	mode.dmPelsWidth = g_modeBefore.dmPelsWidth;
	mode.dmPelsHeight = g_modeBefore.dmPelsHeight;
	mode.dmBitsPerPel = g_modeBefore.dmBitsPerPel;
	mode.dmDisplayFrequency = hz;
	mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY | DM_DISPLAYFLAGS;
	const LONG ret = ChangeDisplaySettingsExW(nullptr, &mode, nullptr, CDS_FULLSCREEN, nullptr);
	if (!g_bModeChanged) {
		g_bModeChanged = true;
		atexit(RestoreDisplayMode);
	}
	Sleep(2500);   // the screen takes its time over a mode change
	printf("   player's mode: %d Hz asked (%ld), the screen at %u Hz\n", hz, ret, ScreenHz());
}
static bool g_bGreying = false;        // --greying: the rules alone, without a film
static std::vector<int> g_hoverIds;     // --hover <id>: put the pointer on it and read the tip
static int g_pageSection = -1;         // --section N: which one to show, or the page's own choice
// --typenits N: N typed into the HDR curve tab's display peak, which must reach the HDR tab's
// Nits, and the roll-off's start it shows then read back. Nothing is applied.
static int g_typeNits = 0;
static bool g_bPageApply = false;      // --apply: press Apply before closing it
// The picture is fed as NV12 wherever the hardware video processor has to be able
// to take it; elsewhere RGB32 keeps the film exact.
static bool NV12Source() { return g_bScalers || g_bToggle; }
static bool g_bChroma10 = false;       // --chroma10: 10 bits, P010 against Y410
static bool g_bPq = false;             // --parity: the ten bits said to be PQ in BT.2020
static bool g_bInterlaced = false;     // --interlaced: the media type says so, to see who converts
static std::vector<BYTE> g_refPicture; // BGRA, top-down, the picture --chroma plays
// --upscale: the picture shown at this many times its size; and the file's picture before
// it was reduced by two, when it was, at the size it is shown then.
static int g_chromaScale = 1;
static std::vector<BYTE> g_refFull;
static int g_refFullW = 0, g_refFullH = 0;
static bool g_bChromaVerbose = false;  // --verbose: the whole overlay of each run

// The film: soft gradients, a textured band and discs moving at different speeds,
// so Optical Flow and the networks have real work. For --scalers it stands still, in
// NV12, with fine lines of colour and of luma for the scalers to show on.
class CFilmStream : public CSourceStream
{
	const int m_width;
	const int m_height;
	int m_frame = 0;
	std::vector<BYTE> m_rgb;

public:
	CFilmStream(HRESULT* phr, CSource* pParent, int width, int height)
		: CSourceStream(L"Film", phr, pParent, L"Out")
		, m_width(width), m_height(height)
	{}

	HRESULT OnThreadCreate() override
	{
		m_frame = 0; // a run after a stop starts again at stream time 0
		return S_OK;
	}

	HRESULT GetMediaType(CMediaType* pmt) override
	{
		if (g_bChroma) {
			// The colour is said, not guessed: both paths then read the picture the
			// same way and only the chroma upsampling differs.
			auto vih2 = (VIDEOINFOHEADER2*)pmt->AllocFormatBuffer(sizeof(VIDEOINFOHEADER2));
			if (!vih2) {
				return E_OUTOFMEMORY;
			}
			ZeroMemory(vih2, sizeof(VIDEOINFOHEADER2));
			vih2->AvgTimePerFrame = g_frameDuration;
			vih2->dwPictAspectRatioX = m_width;
			vih2->dwPictAspectRatioY = m_height;
			DXVA2_ExtendedFormat ex = {};
			ex.SampleFormat           = AMCONTROL_USED | AMCONTROL_COLORINFO_PRESENT;
			ex.VideoChromaSubsampling = DXVA2_VideoChromaSubsampling_MPEG2; // left sited
			ex.NominalRange           = DXVA2_NominalRange_16_235;
			ex.VideoTransferMatrix    = DXVA2_VideoTransferMatrix_BT709;
			ex.VideoLighting          = DXVA2_VideoLighting_dim;
			ex.VideoPrimaries         = DXVA2_VideoPrimaries_BT709;
			ex.VideoTransferFunction  = DXVA2_VideoTransFunc_709;
			if (g_bPq) {
				ex.VideoTransferMatrix   = 9;    // BT.2020 non constant luminance, ST 2084, BT.2020: what LAV Filters says
				ex.VideoTransferFunction = 15;
				ex.VideoPrimaries        = 9;
			}
			vih2->dwControlFlags = ex.value;
			if (g_bInterlaced) {
				// Only the flag matters here: it decides which processor takes the picture.
				vih2->dwInterlaceFlags = AMINTERLACE_IsInterlaced | AMINTERLACE_DisplayModeBobOrWeave;
			}
			vih2->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
			vih2->bmiHeader.biWidth = m_width;
			vih2->bmiHeader.biHeight = m_height;
			vih2->bmiHeader.biPlanes = 1;
			vih2->bmiHeader.biBitCount = g_bChroma444 ? 32 : g_bChroma10 ? 24 : 12;
			vih2->bmiHeader.biCompression = g_bChroma444
				? (g_bChroma10 ? MAKEFOURCC('Y', '4', '1', '0') : MAKEFOURCC('A', 'Y', 'U', 'V'))
				: (g_bChroma10 ? MAKEFOURCC('P', '0', '1', '0') : MAKEFOURCC('N', 'V', '1', '2'));
			vih2->bmiHeader.biSizeImage = SampleSize();
			SetRect(&vih2->rcSource, 0, 0, m_width, m_height);
			SetRect(&vih2->rcTarget, 0, 0, m_width, m_height);
			const FOURCCMap subtype(vih2->bmiHeader.biCompression);
			pmt->SetType(&MEDIATYPE_Video);
			pmt->SetSubtype(&subtype);
			pmt->SetFormatType(&FORMAT_VideoInfo2);
			pmt->SetTemporalCompression(FALSE);
			pmt->SetSampleSize(vih2->bmiHeader.biSizeImage);
			return S_OK;
		}

		auto vih = (VIDEOINFOHEADER*)pmt->AllocFormatBuffer(sizeof(VIDEOINFOHEADER));
		if (!vih) {
			return E_OUTOFMEMORY;
		}
		ZeroMemory(vih, sizeof(VIDEOINFOHEADER));
		vih->AvgTimePerFrame = g_frameDuration;
		vih->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
		vih->bmiHeader.biWidth = m_width;
		vih->bmiHeader.biHeight = m_height;
		vih->bmiHeader.biPlanes = 1;
		const bool bNV12 = NV12Source();
		vih->bmiHeader.biBitCount = bNV12 ? 12 : 32;
		vih->bmiHeader.biCompression = bNV12 ? MAKEFOURCC('N', 'V', '1', '2') : BI_RGB;
		vih->bmiHeader.biSizeImage = SampleSize();
		SetRect(&vih->rcSource, 0, 0, m_width, m_height);
		SetRect(&vih->rcTarget, 0, 0, m_width, m_height);
		pmt->SetType(&MEDIATYPE_Video);
		pmt->SetSubtype(bNV12 ? &MEDIASUBTYPE_NV12 : &MEDIASUBTYPE_RGB32);
		pmt->SetFormatType(&FORMAT_VideoInfo);
		pmt->SetTemporalCompression(FALSE);
		pmt->SetSampleSize(vih->bmiHeader.biSizeImage);
		return S_OK;
	}

	long SampleSize() const
	{
		if (g_bChroma) {
			return g_bChroma444 ? m_width * m_height * 4
				: g_bChroma10 ? m_width * m_height * 3 : m_width * m_height * 3 / 2;
		}
		return NV12Source() ? m_width * m_height * 3 / 2 : m_width * m_height * 4;
	}

	HRESULT DecideBufferSize(IMemAllocator* pAlloc, ALLOCATOR_PROPERTIES* pProps) override
	{
		CAutoLock lock(m_pFilter->pStateLock());
		pProps->cBuffers = std::max(pProps->cBuffers, 1L);
		pProps->cbBuffer = std::max(pProps->cbBuffer, SampleSize());
		ALLOCATOR_PROPERTIES actual = {};
		const HRESULT hr = pAlloc->SetProperties(pProps, &actual);
		if (FAILED(hr)) {
			return hr;
		}
		return actual.cbBuffer < pProps->cbBuffer ? E_FAIL : S_OK;
	}

	// BT.709, limited range, from a BGRA pixel.
	static void ToYCbCr(const BYTE* bgra, double& y, double& cb, double& cr)
	{
		const double r = bgra[2] / 255.0, g = bgra[1] / 255.0, b = bgra[0] / 255.0;
		const double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;
		y  = 16.0 + 219.0 * luma;
		cb = 128.0 + 224.0 * (b - luma) / 1.8556;
		cr = 128.0 + 224.0 * (r - luma) / 1.5748;
	}

	// The picture as 4:4:4 (AYUV: V, U, Y, A) or as 4:2:0 (NV12) with the chroma
	// sited to the left, which is what the media type says and what video uses:
	// [1 2 1] / 4 across, centred on the even column, and the two rows averaged.
	// The same picture in ten bits: Y410 packs U, Y, V and two bits of alpha into a
	// word, P010 keeps the ten bits in the high bits of each 16-bit sample.
	void WriteChromaSample10(BYTE* p) const
	{
		const int w = m_width, h = m_height;
		const auto At = [&](int x, int y) { return &g_refPicture[((size_t)std::clamp(y, 0, h - 1) * w + std::clamp(x, 0, w - 1)) * 4]; };
		const auto Q = [](double v) { return (UINT)std::lround(std::clamp(v * 4.0, 0.0, 1023.0)); };
		if (g_bChroma444) {
			UINT* d = (UINT*)p;
			for (int y = 0; y < h; y++) {
				for (int x = 0; x < w; x++) {
					double luma, cb, cr;
					ToYCbCr(At(x, y), luma, cb, cr);
					d[(size_t)y * w + x] = Q(cb) | (Q(luma) << 10) | (Q(cr) << 20) | (3u << 30);
				}
			}
			return;
		}
		UINT16* d = (UINT16*)p;
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				double luma, cb, cr;
				ToYCbCr(At(x, y), luma, cb, cr);
				d[(size_t)y * w + x] = (UINT16)(Q(luma) << 6);
			}
		}
		UINT16* uv = d + (size_t)w * h;
		for (int y = 0; y < h / 2; y++) {
			for (int x = 0; x < w / 2; x++) {
				double cb = 0, cr = 0;
				for (int j = 0; j < 2; j++) {
					static const double weights[3] = { 0.25, 0.5, 0.25 };
					for (int i = -1; i <= 1; i++) {
						double luma, b, r;
						ToYCbCr(At(2 * x + i, 2 * y + j), luma, b, r);
						cb += weights[i + 1] * b;
						cr += weights[i + 1] * r;
					}
				}
				uv[(size_t)y * w + 2 * x]     = (UINT16)(Q(cb / 2) << 6);
				uv[(size_t)y * w + 2 * x + 1] = (UINT16)(Q(cr / 2) << 6);
			}
		}
	}

	void WriteChromaSample(BYTE* p) const
	{
		if (g_bChroma10) {
			WriteChromaSample10(p);
			return;
		}
		const int w = m_width, h = m_height;
		const auto At = [&](int x, int y) { return &g_refPicture[((size_t)std::clamp(y, 0, h - 1) * w + std::clamp(x, 0, w - 1)) * 4]; };
		if (g_bChroma444) {
			for (int y = 0; y < h; y++) {
				for (int x = 0; x < w; x++) {
					double luma, cb, cr;
					ToYCbCr(At(x, y), luma, cb, cr);
					BYTE* d = p + ((size_t)y * w + x) * 4;
					d[0] = (BYTE)std::lround(std::clamp(cr, 0.0, 255.0));
					d[1] = (BYTE)std::lround(std::clamp(cb, 0.0, 255.0));
					d[2] = (BYTE)std::lround(std::clamp(luma, 0.0, 255.0));
					d[3] = 255;
				}
			}
			return;
		}
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				double luma, cb, cr;
				ToYCbCr(At(x, y), luma, cb, cr);
				p[(size_t)y * w + x] = (BYTE)std::lround(std::clamp(luma, 0.0, 255.0));
			}
		}
		BYTE* uv = p + (size_t)w * h;
		for (int y = 0; y < h / 2; y++) {
			for (int x = 0; x < w / 2; x++) {
				double cb = 0, cr = 0;
				for (int j = 0; j < 2; j++) {
					static const double weights[3] = { 0.25, 0.5, 0.25 };
					for (int i = -1; i <= 1; i++) {
						double luma, b, r;
						ToYCbCr(At(2 * x + i, 2 * y + j), luma, b, r);
						cb += weights[i + 1] * b;
						cr += weights[i + 1] * r;
					}
				}
				uv[(size_t)y * w + 2 * x]     = (BYTE)std::lround(std::clamp(cb / 2, 0.0, 255.0));
				uv[(size_t)y * w + 2 * x + 1] = (BYTE)std::lround(std::clamp(cr / 2, 0.0, 255.0));
			}
		}
	}

	// --clean: the 4:2:0 sample just written, its three planes coded as MPEG-2 intra
	// blocks (mpeg2_intra.inl), made once and kept: the same picture every time.
	void DegradeSample(BYTE* p)
	{
		static std::vector<BYTE> made;
		const size_t size = (size_t)SampleSize();
		if (made.size() != size) {
			const int w = m_width, h = m_height, cw = w / 2, ch = h / 2;
			const bool b10 = g_bChroma10;
			const int levels = b10 ? 1023 : 255;
			auto get = [&](size_t i) { return b10 ? (((const UINT16*)p)[i] >> 6) / 1023.0f : p[i] / 255.0f; };
			std::vector<float> y((size_t)w * h), cb((size_t)cw * ch), cr((size_t)cw * ch);
			for (size_t i = 0; i < y.size(); i++) {
				y[i] = get(i);
			}
			for (int j = 0; j < ch; j++) {
				for (int i = 0; i < cw; i++) {
					cb[(size_t)j * cw + i] = get((size_t)w * h + (size_t)j * w + 2 * i);
					cr[(size_t)j * cw + i] = get((size_t)w * h + (size_t)j * w + 2 * i + 1);
				}
			}
			Mpeg2Intra(y, w, h, kCleanQ, 0, 0, levels);
			Mpeg2Intra(cb, cw, ch, kCleanQ, 0, 0, levels);
			Mpeg2Intra(cr, cw, ch, kCleanQ, 0, 0, levels);
			made.assign(p, p + size);
			auto put = [&](size_t i, float v) {
				const UINT code = (UINT)std::lround(std::clamp(v, 0.0f, 1.0f) * levels);
				if (b10) {
					((UINT16*)made.data())[i] = (UINT16)(code << 6);
				} else {
					made[i] = (BYTE)code;
				}
			};
			for (size_t i = 0; i < y.size(); i++) {
				put(i, y[i]);
			}
			for (int j = 0; j < ch; j++) {
				for (int i = 0; i < cw; i++) {
					put((size_t)w * h + (size_t)j * w + 2 * i, cb[(size_t)j * cw + i]);
					put((size_t)w * h + (size_t)j * w + 2 * i + 1, cr[(size_t)j * cw + i]);
				}
			}
		}
		memcpy(p, made.data(), size);
	}

	HRESULT FillBuffer(IMediaSample* pSample) override
	{
		BYTE* p = nullptr;
		if (FAILED(pSample->GetPointer(&p)) || pSample->GetSize() < SampleSize()) {
			return E_FAIL;
		}
		if (g_bChroma) {
			WriteChromaSample(p);
			if (g_bClean && !g_bChroma444) {
				DegradeSample(p);
			}
			REFERENCE_TIME start = m_frame * g_frameDuration;
			REFERENCE_TIME end = start + g_frameDuration;
			pSample->SetTime(&start, &end);
			pSample->SetSyncPoint(TRUE);
			pSample->SetActualDataLength(SampleSize());
			m_frame++;
			return S_OK;
		}
		const int still = g_bScalers ? 0 : m_frame;
		const double t = still;
		const double cx1 = m_width * (0.5 + 0.35 * std::sin(t * 0.05)), cy1 = m_height * (0.5 + 0.3 * std::cos(t * 0.04));
		const double cx2 = std::fmod(t * 6.0, m_width + 200.0) - 100.0, cy2 = m_height * 0.7;
		const double r1 = m_height * 0.12, r2 = m_height * 0.08;
		m_rgb.resize((size_t)m_width * m_height * 4);
		for (int y = 0; y < m_height; y++) {
			BYTE* row = m_rgb.data() + (size_t)y * m_width * 4; // top-down
			for (int x = 0; x < m_width; x++) {
				double r = 60 + 80.0 * x / m_width;
				double g = 50 + 90.0 * y / m_height;
				double b = 90 + 40.0 * std::sin((x + 2.0 * t) * 0.02);
				if (y > m_height / 3 && y < m_height / 2) { // a textured band panning left
					const int u = x + 3 * still;
					const double tex = ((u * 37 ^ y * 91) & 63) - 32;
					r += tex; g += tex; b += tex;
				}
				if ((x - cx1) * (x - cx1) + (y - cy1) * (y - cy1) < r1 * r1) {
					r = 220; g = 180; b = 140;
				}
				if ((x - cx2) * (x - cx2) + (y - cy2) * (y - cy2) < r2 * r2) {
					r = 40; g = 70; b = 200;
				}
				if (g_bScalers && y > m_height * 3 / 4) {
					// Lines 1 to 4 pixels wide: red on blue on the left, then grey
					// diagonals, for chroma and luma edges.
					if (x < m_width / 2) {
						const int width = 1 + x * 8 / m_width;
						const bool on = (x % (2 * width)) < width;
						r = on ? 210 : 30; g = on ? 40 : 50; b = on ? 40 : 200;
					} else {
						const bool on = ((x + y) % 7) < 2 || ((x - y + 7000) % 11) < 1;
						r = g = b = on ? 230 : 25;
					}
				}
				row[x * 4 + 0] = (BYTE)std::clamp(b, 0.0, 255.0);
				row[x * 4 + 1] = (BYTE)std::clamp(g, 0.0, 255.0);
				row[x * 4 + 2] = (BYTE)std::clamp(r, 0.0, 255.0);
				row[x * 4 + 3] = 255;
			}
		}
		if (NV12Source()) {
			// BT.601 limited range, what the renderer assumes for a picture of this
			// size, chroma averaged over 2x2 blocks.
			for (int y = 0; y < m_height; y++) {
				for (int x = 0; x < m_width; x++) {
					const BYTE* s = &m_rgb[((size_t)y * m_width + x) * 4];
					p[(size_t)y * m_width + x] = (BYTE)std::lround(16.0 + (65.481 * s[2] + 128.553 * s[1] + 24.966 * s[0]) / 255.0);
				}
			}
			BYTE* uv = p + (size_t)m_width * m_height;
			for (int y = 0; y < m_height / 2; y++) {
				for (int x = 0; x < m_width / 2; x++) {
					double cb = 0, cr = 0;
					for (int j = 0; j < 2; j++) {
						for (int i = 0; i < 2; i++) {
							const BYTE* s = &m_rgb[((size_t)(2 * y + j) * m_width + 2 * x + i) * 4];
							cb += 128.0 + (-37.797 * s[2] - 74.203 * s[1] + 112.0 * s[0]) / 255.0;
							cr += 128.0 + (112.0 * s[2] - 93.786 * s[1] - 18.214 * s[0]) / 255.0;
						}
					}
					uv[(size_t)y * m_width + 2 * x] = (BYTE)std::lround(cb / 4);
					uv[(size_t)y * m_width + 2 * x + 1] = (BYTE)std::lround(cr / 4);
				}
			}
		} else {
			for (int y = 0; y < m_height; y++) {
				memcpy(p + (size_t)(m_height - 1 - y) * m_width * 4, &m_rgb[(size_t)y * m_width * 4], (size_t)m_width * 4); // bottom-up
			}
		}
		REFERENCE_TIME start = m_frame * g_frameDuration;
		REFERENCE_TIME end = start + g_frameDuration;
		pSample->SetTime(&start, &end);
		pSample->SetSyncPoint(TRUE);
		pSample->SetActualDataLength(SampleSize());
		m_frame++;
		return S_OK;
	}
};

class CFilmSource : public CSource
{
public:
	CFilmSource(HRESULT* phr, int width, int height)
		: CSource(L"Film source", nullptr, GUID_NULL, phr)
	{
		new CFilmStream(phr, this, width, height); // the pin registers itself with the filter
	}
};

static CComPtr<IPin> GetPin(IBaseFilter* pFilter, PIN_DIRECTION dir)
{
	CComPtr<IEnumPins> pEnum;
	if (SUCCEEDED(pFilter->EnumPins(&pEnum))) {
		for (CComPtr<IPin> pPin; pEnum->Next(1, &pPin, nullptr) == S_OK; pPin.Release()) {
			PIN_DIRECTION d;
			if (SUCCEEDED(pPin->QueryDirection(&d)) && d == dir) {
				return pPin;
			}
		}
	}
	return nullptr;
}

// The renderer's own window under ours, and the thread that owns it.
static DWORD VideoWindowThread(HWND hwndParent, HWND* phwnd = nullptr)
{
	struct Found { HWND hwnd; } found = {};
	EnumChildWindows(hwndParent, [](HWND h, LPARAM l) -> BOOL {
		wchar_t name[32] = {};
		GetClassNameW(h, name, 32);
		if (!wcscmp(name, L"VRWindow")) {
			((Found*)l)->hwnd = h;
			return FALSE;
		}
		return TRUE;
	}, (LPARAM)&found);
	if (phwnd) {
		*phwnd = found.hwnd;
	}
	return found.hwnd ? GetWindowThreadProcessId(found.hwnd, nullptr) : 0;
}

static void Pump(DWORD ms)
{
	const ULONGLONG end = GetTickCount64() + ms;
	for (;;) {
		MSG msg;
		while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
		const ULONGLONG now = GetTickCount64();
		if (now >= end) {
			return;
		}
		MsgWaitForMultipleObjects(0, nullptr, FALSE, (DWORD)std::min<ULONGLONG>(end - now, 10), QS_ALLINPUT);
	}
}

// What hiding the channel's logo is doing, as the settings page shows it.
static std::wstring LogoStatus(IBaseFilter* pRenderer)
{
	std::wstring text;
	if (CComQIPtr<IExFilterConfig> pConfig{ pRenderer }) {
		LPWSTR pstr = nullptr;
		if (S_OK == pConfig->Flt_GetString("logoStatus", &pstr, nullptr) && pstr) {
			text = pstr;
			CoTaskMemFree(pstr);
		}
	}
	return text;
}

// The settings page's list of the logos kept for the film playing, one a line.
static int LogoListed(IBaseFilter* pRenderer)
{
	int n = 0;
	if (CComQIPtr<IExFilterConfig> pConfig{ pRenderer }) {
		LPWSTR pstr = nullptr;
		if (S_OK == pConfig->Flt_GetString("logoList", &pstr, nullptr) && pstr) {
			for (const wchar_t* c = pstr; *c; c++) {
				n += *c == L'\n';
			}
			CoTaskMemFree(pstr);
		}
	}
	return n;
}

// The logos the filter keeps, which a test leaves as it found them.
static std::wstring LogoFolder()
{
	wchar_t base[MAX_PATH] = {};
	if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, base))) {
		return {};
	}
	return std::wstring(base) + L"\\MPC-BE Filters\\MPC Video Renderer\\logos\\";
}

static std::vector<std::wstring> LogoFiles()
{
	std::vector<std::wstring> out;
	const std::wstring dir = LogoFolder();
	WIN32_FIND_DATAW fd = {};
	HANDLE h = FindFirstFileW((dir + L"*.logo").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE) {
		do {
			out.push_back(dir + fd.cFileName);
		} while (FindNextFileW(h, &fd));
		FindClose(h);
	}
	return out;
}

// A logo the library holds, as a test found it: its bytes, for one the filter lets go when a
// logo the test found makes one too many, and when it was last used, which the recognition
// and the settings page's list go by.
struct KeptLogo {
	std::wstring path;
	std::vector<char> bytes;
	FILETIME used = {};
};

static std::vector<KeptLogo> SaveLogos()
{
	std::vector<KeptLogo> out;
	for (const std::wstring& f : LogoFiles()) {
		HANDLE h = CreateFileW(f.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
		if (h == INVALID_HANDLE_VALUE) {
			continue;
		}
		KeptLogo k;
		k.path = f;
		LARGE_INTEGER size = {};
		DWORD got = 0;
		if (GetFileSizeEx(h, &size) && size.QuadPart > 0 && size.QuadPart < (64 << 20)) {
			k.bytes.resize((size_t)size.QuadPart);
			if (!ReadFile(h, k.bytes.data(), (DWORD)k.bytes.size(), &got, nullptr) || got != k.bytes.size()) {
				k.bytes.clear();
			}
		}
		GetFileTime(h, nullptr, nullptr, &k.used);
		CloseHandle(h);
		out.push_back(std::move(k));
	}
	return out;
}

// What a run put into the library goes again, what it took out comes back, and each logo is
// as recently used as it was.
static void PutLogosBack(const std::vector<KeptLogo>& before)
{
	for (const std::wstring& f : LogoFiles()) {
		if (std::none_of(before.begin(), before.end(), [&](const KeptLogo& k) { return k.path == f; })) {
			DeleteFileW(f.c_str());
		}
	}
	for (const KeptLogo& k : before) {
		HANDLE h = CreateFileW(k.path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
		if (h == INVALID_HANDLE_VALUE && !k.bytes.empty()) {
			h = CreateFileW(k.path.c_str(), GENERIC_WRITE | FILE_WRITE_ATTRIBUTES, 0, nullptr, CREATE_NEW, 0, nullptr);
			DWORD put = 0;
			if (h != INVALID_HANDLE_VALUE && !WriteFile(h, k.bytes.data(), (DWORD)k.bytes.size(), &put, nullptr)) {
				CloseHandle(h);
				DeleteFileW(k.path.c_str());
				h = INVALID_HANDLE_VALUE;
			}
		}
		if (h != INVALID_HANDLE_VALUE) {
			SetFileTime(h, nullptr, nullptr, &k.used);
			CloseHandle(h);
		}
	}
}

static std::wstring StatsText(IBaseFilter* pRenderer)
{
	std::wstring text;
	if (CComQIPtr<IExFilterConfig> pConfig{ pRenderer }) {
		LPWSTR pstr = nullptr;
		if (S_OK == pConfig->Flt_GetString("statsText", &pstr, nullptr) && pstr) {
			text = pstr;
			CoTaskMemFree(pstr);
		}
	}
	return text;
}

// The rest of the line after a label such as L"Sync offset   : ".
static std::wstring StatsLine(const std::wstring& text, const wchar_t* label)
{
	const size_t pos = text.find(label);
	if (pos == std::wstring::npos) {
		return {};
	}
	const size_t start = pos + wcslen(label);
	const size_t end = text.find(L'\n', start);
	return text.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
}

// A line of the statistics' pipeline, by the step's name and whatever number it was
// given ("3 Scaling     : ..."), or a step's sub-line ("    motion    : ..."): what
// follows the colon, and the time at its end, in a column of its own, apart. The time
// is the last word when it is a number with one decimal, which no step's text ends on, in
// brackets where it is not in the total.
// A text too long for the room before the time goes on under it, on lines that start
// where the text does; they are put back after it.
static std::wstring StepLine(const std::wstring& text, const wchar_t* name, double* pMs = nullptr)
{
	if (pMs) {
		*pMs = -1;
	}
	constexpr size_t kIndent = 16;   // the label's 14 characters and ": "
	const size_t nameLength = wcslen(name);
	for (size_t pos = 0; pos < text.size();) {
		size_t end = text.find(L'\n', pos);
		if (end == std::wstring::npos) {
			end = text.size();
		}
		const std::wstring line = text.substr(pos, end - pos);
		pos = end + 1;
		const auto Continued = [&](std::wstring rest) {
			while (pos < text.size()) {
				size_t next = text.find(L'\n', pos);
				if (next == std::wstring::npos) {
					next = text.size();
				}
				const std::wstring more = text.substr(pos, next - pos);
				if (more.size() <= kIndent || more.find_first_not_of(L' ') != kIndent) {
					break;
				}
				rest += L' ';
				rest += more.substr(kIndent);
				pos = next + 1;
			}
			return rest;
		};
		size_t i = 0;
		while (i < line.size() && (iswdigit(line[i]) || line[i] == L' ')) {
			i++;
		}
		// A step has a number or an indent; the lines around the pipeline have neither.
		if (!i || line.compare(i, nameLength, name)) {
			continue;
		}
		size_t colon = i + nameLength;
		while (colon < line.size() && line[colon] == L' ') {
			colon++;
		}
		if (colon >= line.size() || line[colon] != L':') {
			continue;
		}
		std::wstring rest = line.substr(std::min(colon + 2, line.size()));
		const size_t last = rest.find_last_not_of(L' ');
		if (last == std::wstring::npos) {
			return {};
		}
		const size_t space = rest.find_last_of(L' ', last);
		if (space != std::wstring::npos) {
			std::wstring word = rest.substr(space + 1, last - space);
			if (word.size() > 2 && word.front() == L'(' && word.back() == L')') {
				word = word.substr(1, word.size() - 2);
			}
			const size_t dot = word.find(L'.');
			wchar_t* stop = nullptr;
			const double value = wcstod(word.c_str(), &stop);
			if (dot != std::wstring::npos && dot + 2 == word.size() && stop && !*stop) {
				if (pMs) {
					*pMs = value;
				}
				rest.resize(space);
			}
		}
		rest.erase(rest.find_last_not_of(L' ') + 1);
		return Continued(rest);
	}
	return {};
}

// The number the statistics give a step of the pipeline, which is its place in the order
// the picture goes through them; -1 for none.
static int StepNumber(const std::wstring& text, const wchar_t* name)
{
	const size_t nameLength = wcslen(name);
	for (size_t pos = 0; pos < text.size();) {
		size_t end = text.find(L'\n', pos);
		if (end == std::wstring::npos) {
			end = text.size();
		}
		const std::wstring line = text.substr(pos, end - pos);
		pos = end + 1;
		size_t i = 0;
		while (i < line.size() && iswdigit(line[i])) {
			i++;
		}
		if (i && i < line.size() && line[i] == L' ' && !line.compare(i + 1, nameLength, name)
				&& (i + 1 + nameLength == line.size() || line[i + 1 + nameLength] == L' ' || line[i + 1 + nameLength] == L':')) {
			return _wtoi(line.c_str());
		}
	}
	return -1;
}

static double StepMs(const std::wstring& text, const wchar_t* name)
{
	double ms = -1;
	StepLine(text, name, &ms);
	return ms;
}

// The old "DLSS (ms)" line of the statistics, put back together from the steps that
// carry those times now, so that the report reads as it always has and the checks
// that look for "NR " and "resize " in it keep their meaning.
static std::wstring DlssTimes(const std::wstring& text)
{
	std::wstring times;
	const auto Add = [&](const wchar_t* name, double ms) {
		if (ms >= 0) {
			times += std::format(L"{}{} {:.1f}", times.empty() ? L"" : L", ", name, ms);
		}
	};
	const std::wstring scaling = StepLine(text, L"Scaling");
	if (StepMs(text, L"DLSS 5 NR") >= 0) {
		Add(L"NR", StepMs(text, L"DLSS 5 NR"));
		Add(L"scale", StepMs(text, L"working"));
		Add(L"stabilizer", StepMs(text, L"stabilizer"));
		// The processor's second turn, after the network. On its first turn it resizes in
		// the call that converts, the Processor step says so, and its time is that step's.
		if (scaling.find(L" D3D11") != std::wstring::npos
				&& StepLine(text, L"Processor").find(L", resizes") == std::wstring::npos) {
			Add(L"resize", StepMs(text, L"Scaling"));
		}
	}
	if (scaling.find(L" DLSS SR ") != std::wstring::npos) {
		Add(L"OF", StepMs(text, L"motion"));
		Add(L"SR", StepMs(text, L"Scaling"));
	}
	return times;
}

// The old "Prescale (ms)" line: the mpv prescalers' steps, luma and chroma.
static std::wstring PrescaleTimes(const std::wstring& text)
{
	std::wstring times;
	for (const wchar_t* step : { L"Scaling", L"Chroma", L"Convert" }) {
		double ms = -1;
		const std::wstring line = StepLine(text, step, &ms);
		for (const wchar_t* prescaler : { L"FSRCNNX", L"RAVU", L"ArtCNN" }) {
			if (line.find(prescaler) != std::wstring::npos && ms >= 0) {
				times += std::format(L"{}{} {:.1f}", times.empty() ? L"" : L", ",
					wcscmp(step, L"Scaling") ? L"chroma" : L"luma", ms);
				break;
			}
		}
	}
	return times;
}

// The old "VideoProcessor" line: what converts the picture, after the chroma step
// that rebuilds the chroma for the processor when there is one.
static std::wstring ConvertLine(const std::wstring& text)
{
	std::wstring line = StepLine(text, L"Processor");
	if (line.empty()) {
		line = StepLine(text, L"Convert");
	}
	const std::wstring chroma = StepLine(text, L"Chroma");
	return chroma.empty() ? line : chroma + L" | " + line;
}

#include "screen_watch.inl"

struct Config {
	const char* name;
	bool bNR;
	bool bSR;
	bool bAhead;
	int iUpscaling = -1;     // UPSCALE_*, -1: the saved setting
	int iChromaScaling = -1; // CHROMA_*, -1: the saved setting
	bool bHardwareVP = false; // --chroma: this run goes through the hardware processor
	bool b444 = false;        // --chroma: this run feeds 4:4:4, the reference
	bool bReplaceChroma = false; // --chroma: the processor keeps the picture, the shaders its chroma
	bool bHdrOut = false;        // --chroma: HDR passthrough, for the RTX Video HDR runs
	int iRtxHdr = -1;            // and the extension: -1 leaves the setting, 0 off, 1 on
	int iVPScale = -1;           // --afternr: "Use the video processor for resizing", 0 or 1
	int iSuperRes = -1;          // and Request Super Resolution, SUPERRES_*
	int iPrepass = -1;           // and "Replace VP chroma upsampling", 0 or 1
	int iDeblock = 0;            // --clean: the deblocking level, 0 off
	int iDeband = 0;             // and the debanding's
	int iDeblockMethod = DEBLOCK_PP7; // and the deblocking's method
	int iSharpen = -1;              // --sharpencal: SHARPEN_*, -1 the saved setting
	float fSharpenStrength = 0;     // and the strength it is given instead of its level's, 0: none
	int iSharpenLevel = SHARPEN_LEVEL_DEF;  // the level, when no strength replaces it
	const wchar_t* ewa = nullptr;   // --ewa: the polar kernel the Jinc entry takes (MPCVR_CHROMA_EWA)
};

struct Result {
	std::vector<BYTE> logoShown;   // --logo: the same picture with the logo left on
	std::wstring logoStatus, logoStep;
	double logoMs = -1;
	double logoHiddenAt = -1, logoFoundAt = -1;   // seconds after Find was pressed
	int logoListed = -1;                          // the logos the page's list holds
	std::wstring logoChosen, logoBack;            // the first of them chosen, then Automatic again
	int logoChoiceRead = -1;                      // what the filter says is chosen, after choosing
	bool bRan = false;
	std::wstring screenLine;   // what the desktop itself held, read past the renderer
	std::vector<BYTE> screenCrop;  // and the picture that reading was taken from
	std::string screenWhere;       // where on the desktop it was taken
	std::vector<BYTE> windowShot;  // the window with everything the renderer drew on it
	int windowShotW = 0, windowShotH = 0;
	int screenCropW = 0, screenCropH = 0;
	std::vector<int> syncs;
	int skippedAtStart = -1;
	int skippedAtEnd = -1;
	int framesAtStart = 0;
	int framesAtEnd = 0;
	std::wstring nrLine, srLine, dlssTimes, aheadLine;
	std::wstring onScreenLine;   // what DXGI saw of a picture, and what the schedule had to do
	std::wstring vprocLine, scalingLine, prescaleTimes;
	std::wstring hdrLine;        // what the picture is on its way out: SDR, or PQ and how
	std::wstring statsAll; // --chroma: the whole overlay, to see what else differs
	std::vector<BYTE> picture;      // BGRA, top-down, as displayed
	std::vector<BYTE> statsPicture; // the same with the statistics drawn over it
	int pictureW = 0, pictureH = 0;
	unsigned vpUse = 0;             // VPUSE_*, as the film played
	std::vector<BYTE> stillCrop;    // --afternr: the paused picture as the desktop showed it
	int stillW = 0, stillH = 0;
	std::vector<float> stillLinear; // --vpturns: the same, unclipped scRGB
	double stillMean = 0, stillP99 = 0, stillPeak = 0, stillColour = 0, stillAbove = 0, stillDetail = 0;
	DXGI_FORMAT stillFormat = DXGI_FORMAT_UNKNOWN;  // what the desktop frame came in
	std::string seekNote;           // --seek not where it was asked, and what was done about it
	bool bSeekFailed = false;       // and the still not taken, the film being somewhere else
	double stopSeconds[3] = {};
	bool bSnapshotChanged = false;  // --aftergrab: the screen was not the same after a snapshot
	int curveFailures = 0;          // --hdrcurve: what the curve did on the screen, against what it is for
	int tuneFailures = 0;           // --hdrtune and its kin: what the curve's tune did, against what it is for
	bool bTuneOnly = false;         // the run was the tune's alone: nothing else to judge
	bool bTuneStopped = false;      // --stopat: the graph let go while the tune ran, its thread to be looked for after
	int changeFailures = 0;         // --clean: a setting changed under a picture that then was not there any more
	std::string error;
};

// The back buffer as the renderer hands it out (IExFilterConfig "displayedImage").
static bool GrabDisplayed(IBaseFilter* pRenderer, std::vector<BYTE>& bgra, int& w, int& h)
{
	CComQIPtr<IExFilterConfig> pConfig{ pRenderer };
	LPVOID data = nullptr;
	unsigned size = 0;
	if (!pConfig || S_OK != pConfig->Flt_GetBin("displayedImage", &data, &size) || !data) {
		return false;
	}
	const auto bih = (const BITMAPINFOHEADER*)data;
	const bool ok = bih->biBitCount == 32 && size >= sizeof(BITMAPINFOHEADER) + (size_t)bih->biWidth * std::abs(bih->biHeight) * 4;
	if (ok) {
		w = bih->biWidth;
		h = std::abs(bih->biHeight);
		const BYTE* bits = (const BYTE*)(bih + 1);
		bgra.assign(bits, bits + (size_t)w * h * 4);
	}
	LocalFree(data);
	return ok;
}

// --clean, on the runs that clean nothing: what a user does to a picture he is looking at. The
// cleaning switched on and off while paused has to show on the picture held, which nothing sends
// again, and a step that comes in the middle of a film (the 3D conversion, over a picture with bars)
// has to find somewhere to draw.
static int ChangesUnderAPicture(IMediaControl* pMC, IBaseFilter* pRenderer, IVideoRenderer* pVR, Settings_t sets)
{
	int failures = 0, w = 0, h = 0;
	std::vector<BYTE> before, now;
	const auto Grab = [&](std::vector<BYTE>& picture) {
		Pump(500);
		return GrabDisplayed(pRenderer, picture, w, h);
	};
	const auto Report = [&](const char* what, const double most) {
		double sum = 0;
		size_t n = 0;
		if (Grab(now) && now.size() == before.size()) {
			for (size_t i = 0; i + 3 < now.size(); i += 4) {
				for (int k = 0; k < 3; k++) {
					sum += std::abs((int)now[i + k] - (int)before[i + k]);
				}
				n += 3;
			}
		}
		const double apart = n ? sum / n : 255.0;
		const bool ok = apart <= most;
		printf("   %-34s: %6.2f levels from the picture before%s\n", what, apart, ok ? "" : "  FAIL: the picture is lost");
		failures += ok ? 0 : 1;
	};

	pMC->Pause();
	if (!Grab(before)) {
		printf("   the paused picture cannot be read: FAIL\n");
		return 1;
	}
	sets.bDeband = true;
	sets.iDebandLevel = 3;
	pVR->SetSettings(sets);
	Report("paused, debanding on", 3.0);
	sets.iDeblock = DEBLOCK_Net;
	sets.iDeblockLevel = 3;
	pVR->SetSettings(sets);
	Report("paused, deblocking on as well", 3.0);
	sets.iDeblock = DEBLOCK_Off;
	sets.bDeband = false;
	pVR->SetSettings(sets);
	Report("paused, both off again", 0.5);
	pMC->Run();

	CComQIPtr<IExFilterConfig> pConfig{ pRenderer };
	CComQIPtr<IBasicVideo> pBasicVideo{ pRenderer };
	long left = 0, top = 0, width = 0, height = 0;
	if (pConfig && pBasicVideo && SUCCEEDED(pBasicVideo->GetDestinationPosition(&left, &top, &width, &height))) {
		// Nothing else after the resize: the conversion is then the first step there is.
		sets.iSharpen = SHARPEN_Disabled;
		sets.bUseDither = false;
		sets.bHdrCurve = false;
		sets.iTexFormat = TEXFMT_8INT;
		pVR->SetSettings(sets);
		pBasicVideo->SetDestinationPosition(left + width / 8, top + height / 8, width - width / 4, height - height / 4);
		Grab(before);
		pConfig->Flt_SetInt("stereo3dTransform", 1);
		Report("3D half over-under to interlaced", 60.0);
		pConfig->Flt_SetInt("stereo3dTransform", 0);
		Report("and back", 1.0);
		pBasicVideo->SetDestinationPosition(left, top, width, height);
		Pump(300);
	}
	return failures;
}

// The picture --chroma plays: the middle w x h of the file, so the renderer shows
// it at its own size and no resize shader takes part in the measurement.
static bool LoadPicture(const wchar_t* path, int w, int h, std::string& error)
{
	CComPtr<IWICImagingFactory> factory;
	HRESULT hr = factory.CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER);
	CComPtr<IWICBitmapDecoder> decoder;
	if (SUCCEEDED(hr)) {
		hr = factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder);
	}
	CComPtr<IWICBitmapFrameDecode> frame;
	if (SUCCEEDED(hr)) {
		hr = decoder->GetFrame(0, &frame);
	}
	UINT sw = 0, sh = 0;
	if (SUCCEEDED(hr)) {
		hr = frame->GetSize(&sw, &sh);
	}
	if (FAILED(hr)) {
		error = std::format("cannot decode the picture (0x{:08X})", (unsigned)hr);
		return false;
	}
	// A 4K frame is reduced by two, which is what a careful encoder does and what
	// the harness measures on: the middle of the picture cropped at that size would
	// keep chroma far smoother than real video of this size ever is.
	const int factor = ((int)sw >= 2 * w && (int)sh >= 2 * h) ? 2 : 1;
	if ((int)sw < factor * w || (int)sh < factor * h) {
		error = std::format("the picture is {}x{}, smaller than the {}x{} asked for", sw, sh, w, h);
		return false;
	}
	CComPtr<IWICFormatConverter> converter;
	hr = factory->CreateFormatConverter(&converter);
	if (SUCCEEDED(hr)) {
		hr = converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
	}
	std::vector<BYTE> taken(4 * (size_t)factor * w * factor * h);
	const WICRect rect = { (INT)(sw - factor * w) / 2, (INT)(sh - factor * h) / 2, factor * w, factor * h };
	if (SUCCEEDED(hr)) {
		hr = converter->CopyPixels(&rect, 4 * (UINT)factor * w, (UINT)taken.size(), taken.data());
	}
	if (FAILED(hr)) {
		error = std::format("cannot read the pixels (0x{:08X})", (unsigned)hr);
		return false;
	}
	g_refPicture.assign(4 * (size_t)w * h, 0);
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			for (int k = 0; k < 4; k++) {
				int acc = 0;
				for (int j = 0; j < factor; j++) {
					for (int i = 0; i < factor; i++) {
						acc += taken[4 * ((size_t)(factor * y + j) * factor * w + factor * x + i) + k];
					}
				}
				g_refPicture[4 * ((size_t)y * w + x) + k] = (BYTE)((acc + factor * factor / 2) / (factor * factor));
			}
		}
	}
	if (factor == 2) {
		g_refFull = std::move(taken);
		g_refFullW = 2 * w;
		g_refFullH = 2 * h;
	}
	printf("picture: %dx%d, reduced by %d from the file\n", w, h, factor);
	return true;
}

static bool PrintWindowToBgra(HWND hwnd, std::vector<BYTE>& bgra, int& w, int& h)
{
	RECT rc = {};
	GetClientRect(hwnd, &rc);
	w = rc.right;
	h = rc.bottom;
	if (w < 8 || h < 8) {
		return false;
	}
	HDC screen = GetDC(nullptr);
	HDC mem = CreateCompatibleDC(screen);
	BITMAPINFO bi = {};
	bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
	bi.bmiHeader.biWidth = w;
	bi.bmiHeader.biHeight = -h;   // top-down
	bi.bmiHeader.biPlanes = 1;
	bi.bmiHeader.biBitCount = 32;
	bi.bmiHeader.biCompression = BI_RGB;
	void* bits = nullptr;
	HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
	bool ok = false;
	if (bmp && bits) {
		HGDIOBJ old = SelectObject(mem, bmp);
		ok = PrintWindow(hwnd, mem, 2 /* PW_RENDERFULLCONTENT */) != FALSE;
		if (ok) {
			bgra.assign((const BYTE*)bits, (const BYTE*)bits + (size_t)w * h * 4);
		}
		SelectObject(mem, old);
	}
	if (bmp) {
		DeleteObject(bmp);
	}
	DeleteDC(mem);
	ReleaseDC(nullptr, screen);
	return ok;
}

static bool SaveBmp(const std::wstring& path, const std::vector<BYTE>& bgra, int w, int h)
{
	FILE* f = nullptr;
	if (_wfopen_s(&f, path.c_str(), L"wb") || !f) {
		return false;
	}
	BITMAPFILEHEADER bfh = {};
	BITMAPINFOHEADER bih = {};
	bih.biSize = sizeof(bih);
	bih.biWidth = w;
	bih.biHeight = -h; // top-down
	bih.biPlanes = 1;
	bih.biBitCount = 32;
	bih.biSizeImage = (DWORD)bgra.size();
	bfh.bfType = 0x4D42;
	bfh.bfOffBits = sizeof(bfh) + sizeof(bih);
	bfh.bfSize = bfh.bfOffBits + bih.biSizeImage;
	fwrite(&bfh, sizeof(bfh), 1, f);
	fwrite(&bih, sizeof(bih), 1, f);
	fwrite(bgra.data(), 1, bgra.size(), f);
	fclose(f);
	return true;
}

static bool ParseSkipped(const std::wstring& text, int& frames, int& skipped)
{
	const std::wstring line = StatsLine(text, L"Frames        : ");
	int failed = 0;
	return !line.empty() && swscanf_s(line.c_str(), L"%d received, %d skipped, %d failed",
		&frames, &skipped, &failed) >= 2;
}

#include "file_graph.inl"

// --seektime N: what a seek costs while the film is paused, N of them spread over the film
// as the HDR curve's tune spreads them, exact and to the key frame. Each is timed in three
// parts: SetPositions returning, the graph saying it is paused again (the decoder has a
// picture for the renderer), and the renderer counting one more picture received. The
// position it started from is put back, and the film plays again, at the end.
static int g_seekTime = 0;

static double SinceMs(const LARGE_INTEGER& from)
{
	LARGE_INTEGER now, freq;
	QueryPerformanceCounter(&now);
	QueryPerformanceFrequency(&freq);
	return (now.QuadPart - from.QuadPart) * 1000.0 / freq.QuadPart;
}

static void ReportSeekTime(IFilterGraph2* pGraph, IBaseFilter* pRenderer, int count)
{
	CComQIPtr<IMediaSeeking> pMS(pGraph);
	CComQIPtr<IMediaControl> pMC(pGraph);
	if (!pMS || !pMC) {
		printf("-- paused seeks: the graph has no IMediaSeeking\n");
		return;
	}
	LONGLONG duration = 0;
	DWORD caps = 0;
	GUID format = {};
	pMS->GetDuration(&duration);
	pMS->GetCapabilities(&caps);
	pMS->GetTimeFormat(&format);
	printf("\n-- paused seeks, %d over the film\n", count);
	printf("   duration %.1f s, media time %s, capabilities 0x%04X\n", duration / 1e7,
		format == TIME_FORMAT_MEDIA_TIME ? "yes" : "no", (unsigned)caps);

	pMC->Pause();
	OAFilterState state = State_Stopped;
	pMC->GetState(5000, &state);
	Pump(300);
	LONGLONG start = 0;
	pMS->GetCurrentPosition(&start);

	const auto Frames = [&]() {
		int frames = -1, skipped = 0;
		ParseSkipped(StatsText(pRenderer), frames, skipped);
		return frames;
	};

	for (const bool bKey : { false, true }) {
		std::vector<double> totals;
		int missed = 0;
		printf("   %s:\n", bKey ? "to the key frame" : "exact");
		for (int i = 0; i < count; i++) {
			LONGLONG target = (LONGLONG)(duration * (0.04 + 0.88 * (i + 0.5) / count));
			const int before = Frames();
			LARGE_INTEGER t0;
			QueryPerformanceCounter(&t0);
			const HRESULT hrSeek = pMS->SetPositions(&target,
				AM_SEEKING_AbsolutePositioning | (bKey ? AM_SEEKING_SeekToKeyFrame : 0), nullptr, AM_SEEKING_NoPositioning);
			const double seekMs = SinceMs(t0);
			const HRESULT hrState = pMC->GetState(5000, &state);
			const double stateMs = SinceMs(t0);
			double pictureMs = -1;
			while (SinceMs(t0) < 5000) {
				Pump(2);
				if (Frames() != before) {
					pictureMs = SinceMs(t0);
					break;
				}
			}
			LONGLONG now = 0;
			pMS->GetCurrentPosition(&now);
			printf("   %2d  %7.1f s  SetPositions %5.0f ms (0x%08X), paused %5.0f ms (0x%08X), picture %5.0f ms, position %+.2f s\n",
				i + 1, target / 1e7, seekMs, (unsigned)hrSeek, stateMs, (unsigned)hrState, pictureMs, (now - target) / 1e7);
			if (pictureMs < 0) {
				missed++;
			} else {
				totals.push_back(pictureMs);
			}
		}
		std::sort(totals.begin(), totals.end());
		const double sum = std::accumulate(totals.begin(), totals.end(), 0.0);
		printf("   %s: %d pictures, %d missed, total %.0f ms, median %.0f, p95 %.0f, max %.0f\n",
			bKey ? "to the key frame" : "exact", (int)totals.size(), missed, sum,
			totals.empty() ? 0.0 : totals[totals.size() / 2],
			totals.empty() ? 0.0 : totals[std::min(totals.size() - 1, (size_t)std::ceil(totals.size() * 0.95) - 1)],
			totals.empty() ? 0.0 : totals.back());
	}

	LARGE_INTEGER t0;
	QueryPerformanceCounter(&t0);
	pMS->SetPositions(&start, AM_SEEKING_AbsolutePositioning, nullptr, AM_SEEKING_NoPositioning);
	pMC->GetState(5000, &state);
	printf("   back to %.2f s in %.0f ms\n", start / 1e7, SinceMs(t0));
	pMC->Run();
	Pump(500);
}

// --hdrtune: the HDR curve's tune, started as its key starts it, on the film playing. Then
// again, measuring only, to see the same values: the tune measures before the curve. Checked:
// within 30 s, twelve places of sixteen at least, the film back on its picture and playing,
// the values the curve's Custom ones, at full strength, in the filter and in the registry.
// --hdrtunescan: measuring only, once, for the targets (hdr_tune_targets.py reads its report).
// --cancelat S, --playat S, --stopat S: its key pressed again, the player's Play, the player's
// Stop at S seconds into it; after Stop the graph is let go at once and the tune's thread
// must be gone a few seconds later. The registry key's values are put back as they were:
// a tune keeps what it found with SaveSettings, which writes every setting in force.
static int g_hdrTune = 0;
static double g_hdrTuneCancelAt = 0, g_hdrTunePlayAt = 0, g_hdrTuneStopAt = 0;
// --bykey: the tune started by its key, Ctrl+F9 bound for the run and pressed with SendInput,
// the window in front: the hook reads real keys only.
static bool g_bHdrTuneByKey = false;
static const wchar_t* kPlusKey = L"Software\\MPC-BE Filters\\MPC Video Renderer Plus";

struct RegValue {
	std::wstring name;
	DWORD type = 0;
	std::vector<BYTE> data;
};

static std::vector<RegValue> g_tuneSavedKey;   // --stopat: put back once the tune is gone

static std::vector<RegValue> ReadKeyValues(const wchar_t* path)
{
	std::vector<RegValue> values;
	HKEY key = nullptr;
	if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_READ, &key) != ERROR_SUCCESS) {
		return values;
	}
	for (DWORD i = 0;; i++) {
		wchar_t name[256];
		DWORD nameLen = (DWORD)std::size(name), type = 0, size = 0;
		if (RegEnumValueW(key, i, name, &nameLen, nullptr, &type, nullptr, &size) != ERROR_SUCCESS) {
			break;
		}
		RegValue v{ name, type, std::vector<BYTE>(size) };
		nameLen = (DWORD)std::size(name);
		RegEnumValueW(key, i, name, &nameLen, nullptr, &type, v.data.data(), &size);
		values.push_back(std::move(v));
	}
	RegCloseKey(key);
	return values;
}

static void WriteKeyValues(const wchar_t* path, const std::vector<RegValue>& values)
{
	HKEY key = nullptr;
	if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_READ | KEY_WRITE, &key) != ERROR_SUCCESS) {
		return;
	}
	for (const RegValue& now : ReadKeyValues(path)) {
		if (std::none_of(values.begin(), values.end(), [&](const RegValue& v) { return v.name == now.name; })) {
			RegDeleteValueW(key, now.name.c_str());
		}
	}
	for (const RegValue& v : values) {
		RegSetValueExW(key, v.name.c_str(), 0, v.type, v.data.data(), (DWORD)v.data.size());
	}
	RegCloseKey(key);
}

static DWORD KeyDword(const std::vector<RegValue>& values, const wchar_t* name, DWORD missing = 0xFFFFFFFF)
{
	for (const RegValue& v : values) {
		if (v.name == name && v.type == REG_DWORD && v.data.size() == 4) {
			return *(const DWORD*)v.data.data();
		}
	}
	return missing;
}

static std::wstring TuneReport(IBaseFilter* pRenderer)
{
	std::wstring text;
	if (CComQIPtr<IExFilterConfig> pConfig{ pRenderer }) {
		LPWSTR pstr = nullptr;
		if (S_OK == pConfig->Flt_GetString("hdrCurveTuneReport", &pstr, nullptr) && pstr) {
			text = pstr;
			CoTaskMemFree(pstr);
		}
	}
	return text;
}

// The line of the report holding `what`, without it.
static std::wstring TuneLine(const std::wstring& report, const wchar_t* what)
{
	const size_t at = report.find(what);
	if (at == std::wstring::npos) {
		return {};
	}
	const size_t start = report.rfind(L'\n', at);
	const size_t end = report.find(L'\n', at);
	return report.substr(start == std::wstring::npos ? 0 : start + 1, (end == std::wstring::npos ? report.size() : end) - (start == std::wstring::npos ? 0 : start + 1));
}

// Ctrl and a key pressed as a user presses them, the window brought to the front first: what has the
// focus gets the key, and the hook is on the thread of the window's owner.
static bool PressCtrl(HWND hwnd, WORD vk, bool bCtrl = true)
{
	SetForegroundWindow(hwnd);
	BringWindowToTop(hwnd);
	Pump(300);
	if (GetForegroundWindow() != hwnd) {
		printf("   the window is not in front: the key would go elsewhere\n");
		return false;
	}
	INPUT in[4] = {};
	for (INPUT& i : in) {
		i.type = INPUT_KEYBOARD;
	}
	in[0].ki.wVk = VK_CONTROL;
	in[1].ki.wVk = vk;
	in[2].ki.wVk = vk;
	in[2].ki.dwFlags = KEYEVENTF_KEYUP;
	in[3].ki.wVk = VK_CONTROL;
	in[3].ki.dwFlags = KEYEVENTF_KEYUP;
	return bCtrl ? SendInput(4, in, sizeof(INPUT)) == 4 : SendInput(2, in + 1, sizeof(INPUT)) == 2;
}

// The tune started as its key starts it, and waited for, the window's messages pumped; at
// `at` seconds into it, `then`. With hwnd, by the key itself. Returns how long it ran, in seconds.
static double RunTune(IBaseFilter* pRenderer, int mode, double at = 0, const std::function<void()>& then = {}, HWND byKey = nullptr)
{
	CComQIPtr<IExFilterConfig> pConfig{ pRenderer };
	LARGE_INTEGER t0;
	QueryPerformanceCounter(&t0);
	if (byKey) {
		if (!pConfig || !PressCtrl(byKey, VK_F9)) {
			printf("   the key could not be pressed\n");
			return 0;
		}
		// Up to a second for the hook to have it.
		int running = 0;
		for (int i = 0; i < 20 && !running; i++) {
			Pump(50);
			pConfig->Flt_GetInt("hdrCurveTune", &running);
		}
		if (!running) {
			printf("   the key did not start the tune\n");
			return 0;
		}
	} else {
		const HRESULT hr = pConfig ? pConfig->Flt_SetInt("cmd_hdrCurveTune", mode) : E_NOINTERFACE;
		if (FAILED(hr)) {
			printf("   the tune did not start (0x%08X)\n", (unsigned)hr);
			return 0;
		}
	}
	bool bFired = false;
	while (SinceMs(t0) < 45000) {
		Pump(50);
		if (!bFired && at > 0 && SinceMs(t0) >= at * 1000) {
			bFired = true;
			if (then) {
				then();
			}
		}
		int running = 0;
		pConfig->Flt_GetInt("hdrCurveTune", &running);
		if (!running) {
			break;
		}
	}
	return SinceMs(t0) / 1000.0;
}

static void PrintTuneReport(const std::wstring& report)
{
	size_t start = 0;
	while (start < report.size()) {
		const size_t end = report.find(L'\n', start);
		wprintf(L"   | %s\n", report.substr(start, (end == std::wstring::npos ? report.size() : end) - start).c_str());
		if (end == std::wstring::npos) {
			break;
		}
		start = end + 1;
	}
}

// How many threads of this process still carry the tune's name: 0 once it has ended.
static int TuneThreadLeft()
{
	using PFN_GetThreadDescription = HRESULT(WINAPI*)(HANDLE, PWSTR*);
	const auto pfn = (PFN_GetThreadDescription)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription");
	if (!pfn) {
		printf("   the tune's thread: cannot be looked for on this Windows\n");
		return 0;
	}
	int left = -1;
	for (int attempt = 0; attempt < 50 && left; attempt++) {
		if (attempt) {
			Pump(100);
		}
		left = 0;
		const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
		THREADENTRY32 te = { sizeof(te) };
		for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
			if (te.th32OwnerProcessID != GetCurrentProcessId()) {
				continue;
			}
			const HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
			PWSTR name = nullptr;
			if (h && SUCCEEDED(pfn(h, &name)) && name) {
				left += !wcscmp(name, L"MPCVR HDR curve tune");
				LocalFree(name);
			}
			if (h) {
				CloseHandle(h);
			}
		}
		CloseHandle(snap);
	}
	printf("   the tune's thread, 5 s after the graph was let go: %s\n", left ? "STILL THERE" : "gone");
	if (left) {
		printf("   FAIL: the tune's thread outlived the graph\n");
	}
	return left ? 1 : 0;
}

// The curve's values in the registry as they were before the tune.
static bool CurveKeyUnchanged(const std::vector<RegValue>& savedKey)
{
	const std::vector<RegValue> key = ReadKeyValues(kPlusKey);
	const wchar_t* names[] = { L"HdrCurve", L"HdrCurvePreset", L"HdrCurveStrength", L"HdrCurveShadowLift", L"HdrCurveShadowRange",
		L"HdrCurveMidGrey", L"HdrCurveHighlightStart", L"HdrCurveRollOff", L"HdrCurvePeakCap" };
	bool bSame = true;
	for (const wchar_t* n : names) {
		bSame &= KeyDword(key, n) == KeyDword(savedKey, n);
	}
	printf("   the curve in the registry: %s\n", bSame ? "as it was" : "CHANGED");
	return bSame;
}

// The checks of a tune that ran to its end, on the film that was playing.
static int CheckTune(const std::wstring& report, double seconds, IMediaControl* pMC, bool bKept,
                     IVideoRenderer* pVR, const std::vector<RegValue>& savedKey)
{
	int failures = 0;
	int measured = 0, places = 0, misses = 0;
	swscanf_s(TuneLine(report, L" places measured").c_str(), L"%d of %d places measured, %d", &measured, &places, &misses);
	double backSec = 0, delta = 1e9;
	swscanf_s(TuneLine(report, L"back at ").c_str(), L"back at %lf s, %lf", &backSec, &delta);
	OAFilterState state = State_Stopped;
	pMC->GetState(2000, &state);
	printf("   %.1f s, %d of %d places measured, back %+.3f s from its picture, %s\n", seconds, measured, places, delta,
		state == State_Running ? "playing" : state == State_Paused ? "paused" : "stopped");
	if (seconds > 30.0) {
		printf("   FAIL: the tune took more than 30 s\n");
		failures++;
	}
	if (measured < 12) {
		printf("   FAIL: fewer than 12 places measured\n");
		failures++;
	}
	if (std::abs(delta) > 0.05) {
		printf("   FAIL: the film is not back on its picture\n");
		failures++;
	}
	if (state != State_Running) {
		printf("   FAIL: the film does not play again\n");
		failures++;
	}
	if (bKept) {
		Settings_t s;
		pVR->GetSettings(s);
		const std::wstring values = TuneLine(report, L"values: ");
		const HdrCurve::Values v = HdrCurve::ValuesOf(s);
		const std::vector<RegValue> key = ReadKeyValues(kPlusKey);
		const bool bFilter = s.bHdrCurve && s.iHdrCurvePreset == HdrCurve::Custom && s.iHdrCurveStrength == 100
			&& values.find(L"values: " + HdrCurveTune::Describe(v)) == 0;
		const bool bRegistry = KeyDword(key, L"HdrCurve") == 1 && KeyDword(key, L"HdrCurvePreset") == HdrCurve::Custom
			&& KeyDword(key, L"HdrCurveStrength") == 100 && (int)KeyDword(key, L"HdrCurveShadowLift") == v.liftEv100
			&& (int)KeyDword(key, L"HdrCurveMidGrey") == v.midGreyNits && (int)KeyDword(key, L"HdrCurveHighlightStart") == v.startNits
			&& (int)KeyDword(key, L"HdrCurvePeakCap") == v.capNits && (int)KeyDword(key, L"HdrCurveRollOff") == v.rollOffPercent
			&& (int)KeyDword(key, L"HdrCurveShadowRange") == v.rangeNits;
		wprintf(L"   kept         : %s, in the filter %s, in the registry %s\n", HdrCurveTune::Describe(v).c_str(),
			bFilter ? L"yes" : L"NO", bRegistry ? L"yes" : L"NO");
		if (!bFilter || !bRegistry) {
			printf("   FAIL: the tuned values are not the curve's Custom ones, at full strength, in the filter and the registry\n");
			failures++;
		}
	} else if (!CurveKeyUnchanged(savedKey)) {
		printf("   FAIL: a tune that kept nothing changed the registry\n");
		failures++;
	}
	return failures;
}

// --vpuse: what the hardware video processor is really doing with the film at hand,
// and what the page would therefore grey. The settings that grey each other are
// decided from both, so a film that keeps the processor out of the chain -- Dolby
// Vision does -- or one that needs no resizing at all moves the whole page.
static void ReportVPUse(IVideoRenderer* pVR)
{
	if (!pVR) {
		return;
	}
	Settings_t sets;
	pVR->GetSettings(sets);
	const bool bActive = pVR->GetActive();
	const unsigned use = bActive ? pVR->GetVideoProcessorUse() : 0;
	printf("\n-- the video processor, and what the page makes of it\n");
	printf("   renderer active   : %s\n", bActive ? "yes" : "no");
	printf("   processor use     : 0x%X (%s%s%s%s)\n", use,
		(use & VPUSE_Converting) ? "converting " : "",
		(use & VPUSE_Resizing) ? "resizing " : "",
		(use & VPUSE_DoViByShaders) ? "out of the chain: Dolby Vision" : "",
		use ? "" : "not in the chain at all");
	printf("   settings          : d3d11 %d, vpscale %d, prepass %d, dlssNR %d, dlssSR %d\n",
		(int)sets.bUseD3D11, (int)sets.bVPScaling, (int)sets.bVPReplaceChroma,
		(int)sets.bDlssNR, (int)sets.bDlssSR);

	const auto say = [](const char* what, const Greying& g) {
		printf("   %-18s chroma %-6s upscaling %-6s downscaling %-6s superres %s\n",
			what,
			g.bChromaList ? "live" : "GREYED",
			g.bUpscalingList ? "live" : "GREYED",
			g.bDownscalingList ? "live" : "GREYED",
			g.bSuperRes ? "live" : "GREYED");
	};
	say("as it stands  :", GreyingFor(sets, true, true, (use & VPUSE_DoViByShaders) != 0));

	// The one the user reaches for: the chroma replacement is what Super Resolution
	// is said to wait on, so the page has to answer differently with it turned round.
	Settings_t flipped = sets;
	flipped.bVPReplaceChroma = !sets.bVPReplaceChroma;
	char what[64] = {};
	sprintf_s(what, "prepass %s :", flipped.bVPReplaceChroma ? "on " : "off");
	say(what, GreyingFor(flipped, true, true, (use & VPUSE_DoViByShaders) != 0));
}

// --greying: what the page greys, for every state the renderer can be in and with
// the chroma pre-pass both ways. No film and no window: the rules are pure, and the
// states that matter are exactly the ones a film to hand will not produce on demand
// -- a 4K picture on a 4K screen leaves the processor nothing to resize, and a Dolby
// Vision one keeps it out of the chain altogether.
static int ShowGreying()
{
	const struct { const char* what; bool bActive; unsigned use; } states[] = {
		{ "nothing playing",              false, 0 },
		{ "converting and resizing",      true,  VPUSE_Converting | VPUSE_Resizing },
		{ "converting, nothing to resize",true,  VPUSE_Converting },
		{ "resizing, chroma by shaders",  true,  VPUSE_Resizing },
		{ "not in the chain (Dolby Vision)", true, VPUSE_DoViByShaders },
	};

	printf("what the page greys, for the settings a default install has\n");
	printf("(Direct3D 11, every format to the processor, use it for resizing, no DLSS)\n\n");
	printf("%-34s %-8s %-7s %-10s %-12s %-7s\n",
		"the processor is", "prepass", "chroma", "upscaling", "downscaling", "superres");
	printf("(and the resizing box itself, which greys only for Dolby Vision)\n\n");

	for (const auto& st : states) {
		for (const bool bPrepass : { false, true }) {
			Settings_t sets;   // the defaults, which is what a fresh install runs
			sets.bUseD3D11 = true;
			sets.bVPScaling = true;
			sets.VPFmts.bNV12 = sets.VPFmts.bP01x = sets.VPFmts.bYUY2 = sets.VPFmts.bOther = true;
			sets.bDlssNR = sets.bDlssSR = false;
			sets.bVPReplaceChroma = bPrepass;
			// The state is printed and not passed: that it no longer enters into the
			// answer is the thing this table is for.
			const Greying g = GreyingFor(sets, true, true, (st.use & VPUSE_DoViByShaders) != 0);
			printf("%-34s %-8s %-7s %-10s %-12s %-7s  box %s\n",
				bPrepass ? "" : st.what,
				bPrepass ? "on" : "off",
				g.bChromaList ? "live" : "GREYED",
				g.bUpscalingList ? "live" : "GREYED",
				g.bDownscalingList ? "live" : "GREYED",
				g.bSuperRes ? "live" : "GREYED",
				g.bVPResizingBox ? "live" : "GREYED");
		}
	}
	printf("\nSuper Resolution has to answer the prepass box: a line that reads the same\n"
	       "with it on and off is one the user cannot get back. The first four rows have\n"
	       "to read alike, or the page moves under the user as the film changes. The\n"
	       "Dolby Vision row is meant to differ: the processor is not in the chain at\n"
	       "all there, so everything inside it is out and everything the shaders do is\n"
	       "theirs again.\n");

	// The DLSS boxes. DLSS 5 NR works at the source's size and leaves the resizing to
	// whoever had it, so its rows have to read as the rows without it; DLSS Super
	// Resolution enlarges by itself, and takes the Upscaling list and the driver's
	// Super Resolution with it whatever the resizing box says.
	printf("\nand with the DLSS boxes ticked, the processor in the chain\n\n");
	printf("%-22s %-9s %-8s %-10s %-12s %-7s\n",
		"ticked", "resizing", "prepass", "upscaling", "downscaling", "superres");
	const struct { const char* what; bool bNR, bSR; } passes[] = {
		{ "neither",               false, false },
		{ "DLSS 5 NR",             true,  false },
		{ "DLSS SR",               false, true  },
		{ "DLSS 5 NR and DLSS SR", true,  true  },
	};
	int wrong = 0;
	Greying without[2][2] = {};
	for (const auto& pass : passes) {
		for (const bool bResizing : { true, false }) {
			for (const bool bPrepass : { false, true }) {
				Settings_t sets;
				sets.bUseD3D11 = true;
				sets.bVPScaling = bResizing;
				sets.VPFmts.bNV12 = sets.VPFmts.bP01x = sets.VPFmts.bYUY2 = sets.VPFmts.bOther = true;
				sets.bDlssNR = pass.bNR;
				sets.bDlssSR = pass.bSR;
				sets.bVPReplaceChroma = bPrepass;
				const Greying g = GreyingFor(sets, true, true, false);
				bool bWrong = false;
				if (!pass.bNR && !pass.bSR) {
					without[bResizing][bPrepass] = g;
				} else if (!pass.bSR) {
					const Greying& w = without[bResizing][bPrepass];
					bWrong = g.bUpscalingList != w.bUpscalingList || g.bDownscalingList != w.bDownscalingList
						|| g.bSuperRes != w.bSuperRes || g.bChromaList != w.bChromaList;
				} else {
					bWrong = g.bUpscalingList || g.bSuperRes || !g.bDownscalingList;
				}
				wrong += bWrong;
				printf("%-22s %-9s %-8s %-10s %-12s %-7s%s\n",
					(bResizing && !bPrepass) ? pass.what : "",
					bResizing ? "ticked" : "off",
					bPrepass ? "on" : "off",
					g.bUpscalingList ? "live" : "GREYED",
					g.bDownscalingList ? "live" : "GREYED",
					g.bSuperRes ? "live" : "GREYED",
					bWrong ? "   <-- WRONG" : "");
			}
		}
	}
	printf("\n%s\n", wrong
		? "DLSS 5 NR has to leave every line as it is without it, and DLSS SR has to grey\n"
		  "Upscaling and Super Resolution and leave Downscaling live."
		: "DLSS 5 NR changes no line, and DLSS SR takes the enlarging.");

	// The artifact removal: RTX Video Super Resolution cleans the picture itself, so the
	// two step aside on the films it takes -- chosen, able to run, and the film within the
	// size chosen -- and only there; the boxes stay live, since a film larger is cleaned. The
	// renderer asks the same functions (CDX11VideoProcessor::CleaningAllowed).
	printf("\nthe artifact removal, against RTX Video Super Resolution (up to 1080p)\n\n");
	printf("%-10s %-9s %-8s %-9s %-9s %-9s %-11s %-11s\n", "superres", "resizing", "prepass", "superres", "cleaning", "logo",
		"1080p film", "4K film");
	int wrongClean = 0;
	for (const bool bVsr : { false, true }) {
		for (const bool bResizing : { true, false }) {
			for (const bool bPrepass : { false, true }) {
				Settings_t sets;
				sets.bUseD3D11 = true;
				sets.bVPScaling = bResizing;
				sets.VPFmts.bNV12 = sets.VPFmts.bP01x = sets.VPFmts.bYUY2 = sets.VPFmts.bOther = true;
				sets.bDlssNR = sets.bDlssSR = false;
				sets.bVPReplaceChroma = bPrepass;
				sets.iVPSuperRes = bVsr ? SUPERRES_1080p : SUPERRES_Disable;
				const Greying g = GreyingFor(sets, true, true, false);
				const bool bTakes = bVsr && bResizing && !bPrepass;
				const bool bAside1080 = SuperResCleans(sets, true, true, false, 1920, 1080);
				const bool bAside4K = SuperResCleans(sets, true, true, false, 3840, 2160);
				// Hiding the logo stays live whatever Super Resolution does: it does not hide logos.
				const bool bWrong = !g.bCleaning || !g.bLogo || bAside1080 != bTakes || bAside4K;
				wrongClean += bWrong;
				printf("%-10s %-9s %-8s %-9s %-9s %-9s %-11s %-11s%s\n",
					(bResizing && !bPrepass) ? (bVsr ? "chosen" : "off") : "",
					bResizing ? "ticked" : "off",
					bPrepass ? "on" : "off",
					g.bSuperRes ? "live" : "GREYED",
					g.bCleaning ? "live" : "GREYED",
					g.bLogo ? "live" : "GREYED",
					bAside1080 ? "steps aside" : "cleaned",
					bAside4K ? "steps aside" : "cleaned",
					bWrong ? "   <-- WRONG" : "");
			}
		}
	}
	// Each size's bound, as CD3D11VP::SetSuperRes asks the driver for it, either way round.
	{
		const struct { int size; unsigned w, h; bool bTaken; } bounds[] = {
			{ SUPERRES_SD, 1024, 576, true }, { SUPERRES_SD, 1280, 720, false }, { SUPERRES_SD, 576, 1024, true },
			{ SUPERRES_720p, 1280, 720, true }, { SUPERRES_720p, 1920, 800, false },
			{ SUPERRES_1080p, 2048, 1088, true }, { SUPERRES_1080p, 1920, 1090, false }, { SUPERRES_1080p, 1080, 1920, true },
			{ SUPERRES_1440p, 2560, 1440, true }, { SUPERRES_1440p, 3840, 1600, false },
			{ SUPERRES_Disable, 640, 360, false },
		};
		int wrongSize = 0;
		for (const auto& b : bounds) {
			wrongSize += SuperResTakesSize(b.size, b.w, b.h) != b.bTaken;
		}
		printf("%-10s Super Resolution's sizes: %d of %d bounds wrong%s\n", "", wrongSize, (int)std::size(bounds),
			wrongSize ? "   <-- WRONG" : "");
		wrongClean += wrongSize;
	}
	{
		Settings_t sets;
		sets.bUseD3D11 = false;
		const Greying g = GreyingFor(sets, true, true, false);
		const bool bWrong = g.bCleaning || g.bLogo;
		wrongClean += bWrong;
		printf("%-10s Direct3D 9: cleaning %s, logo %s%s\n", "", g.bCleaning ? "live" : "GREYED", g.bLogo ? "live" : "GREYED",
			bWrong ? "   <-- WRONG" : "");
	}
	printf("\n%s\n", wrongClean
		? "The cleaning has to stay live, and step aside on the films Super Resolution chosen and live\n"
		  "takes, and on no other; it and the logo's hiding grey only under Direct3D 9."
		: "The cleaning stays live, and steps aside on the films Super Resolution chosen and live takes,\n"
		  "and on no other; the logo's hiding stays live with it.");
	wrong += wrongClean;

	// DLSS's DLAA as the Picture cleaner against DLSS Super Resolution: one or the other, DLSS
	// SR winning when the two are found ticked, each with its own preset; the cleaner's place
	// and preset with the cleaner; its order against DLSS 5 NR only where the network runs on
	// the same side of the resizing; and the cleaner, which resizes nothing before the resizing
	// or after it, leaving every list as it was without it.
	printf("\nThe DLAA Picture cleaner, against DLSS Super Resolution\n\n");
	printf("%-8s %-8s %-7s %-7s %-7s %-8s %-9s %-7s %-7s %-7s %-9s %-6s\n",
		"DLSS SR", "cleaner", "place", "NR", "SR box", "SR DLAA", "SR preset", "box", "place", "preset", "its order", "lists");
	int wrongDlaa = 0;
	for (const bool bSR : { false, true }) {
		for (const bool bClean : { false, true }) {
			for (const int place : { (int)DLAA_PLACE_Before, (int)DLAA_PLACE_After }) {
				for (const int nr : { 0, 1, 2 }) {   // off, before the resizing, after it
					Settings_t sets;
					sets.bUseD3D11 = true;
					sets.bVPScaling = true;
					sets.VPFmts.bNV12 = sets.VPFmts.bP01x = sets.VPFmts.bYUY2 = sets.VPFmts.bOther = true;
					sets.bDlssNR = nr != 0;
					sets.bDlssNRAfterUpscale = nr == 2;
					sets.bDlssSR = bSR;
					sets.bDlaaAfterScaling = bClean;
					sets.iDlaaPlace = place;
					const Greying g = GreyingFor(sets, true, true, false);
					Settings_t plain = sets;
					plain.bDlaaAfterScaling = false;
					const Greying p = GreyingFor(plain, true, true, false);
					const bool bListsKept = g.bUpscalingList == p.bUpscalingList && g.bDownscalingList == p.bDownscalingList
						&& g.bSuperRes == p.bSuperRes && g.bVPResizingBox == p.bVPResizingBox && g.bChromaList == p.bChromaList;
					const bool bCleaner = !bSR && bClean;
					const bool bSameSide = nr != 0 && (nr == 2) == (place == DLAA_PLACE_After);
					const bool bWrong = g.bDlssSRBox != (bSR || !bClean) || g.bDlssSRDlaaBox != bSR
						|| g.bDlssPresetList != bSR || g.bDlaaAfterBox != !bSR
						|| g.bDlaaPlaceList != bCleaner || g.bDlaaPresetList != bCleaner
						|| g.bDlaaAfterNRBox != (bCleaner && bSameSide) || !bListsKept;
					wrongDlaa += bWrong;
					printf("%-8s %-8s %-7s %-7s %-7s %-8s %-9s %-7s %-7s %-7s %-9s %-6s%s\n",
						bSR ? "ticked" : "off", bClean ? "ticked" : "off", place == DLAA_PLACE_Before ? "before" : "after",
						nr == 0 ? "off" : nr == 1 ? "before" : "after",
						g.bDlssSRBox ? "live" : "GREYED", g.bDlssSRDlaaBox ? "live" : "GREYED",
						g.bDlssPresetList ? "live" : "GREYED", g.bDlaaAfterBox ? "live" : "GREYED",
						g.bDlaaPlaceList ? "live" : "GREYED", g.bDlaaPresetList ? "live" : "GREYED",
						g.bDlaaAfterNRBox ? "live" : "GREYED", bListsKept ? "kept" : "MOVED",
						bWrong ? "   <-- WRONG" : "");
				}
			}
		}
	}
	printf("\n%s\n", wrongDlaa
		? "DLSS SR and the Picture cleaner have to grey each other, DLSS SR's box staying live when both\n"
		  "are ticked, each with its own preset; the cleaner's place and preset with it, its order only\n"
		  "with DLSS 5 NR on the same side of the resizing; and the cleaner has to leave every list as it\n"
		  "is without it."
		: "DLSS SR and the Picture cleaner grey each other, each with its own preset; the cleaner's place\n"
		  "and preset follow it, its order DLSS 5 NR on the same side; and it leaves every list as it is\n"
		  "without it.");
	wrong += wrongDlaa;

	// The HDR curve: its box with Direct3D 11 on Windows 10, its values with the box; and it
	// leaves every other control of the page as it is without it.
	printf("\nThe HDR curve\n\n");
	printf("%-9s %-9s %-7s %-8s %-8s %-6s\n", "D3D11", "Win 10", "curve", "box", "values", "others");
	int wrongCurve = 0;
	for (const bool bD3D11 : { false, true }) {
		for (const bool bWin10 : { false, true }) {
			for (const bool bCurve : { false, true }) {
				Settings_t sets;
				sets.bUseD3D11 = bD3D11;
				sets.bHdrCurve = bCurve;
				const Greying g = GreyingFor(sets, true, bWin10, false);
				Settings_t plain = sets;
				plain.bHdrCurve = false;
				const Greying p = GreyingFor(plain, true, bWin10, false);
				const bool bOthersKept = g.bUpscalingList == p.bUpscalingList && g.bDownscalingList == p.bDownscalingList
					&& g.bSuperRes == p.bSuperRes && g.bChromaList == p.bChromaList && g.bCleaning == p.bCleaning
					&& g.bDlssSRBox == p.bDlssSRBox && g.bDlaaAfterBox == p.bDlaaAfterBox;
				const bool bWrong = g.bHdrCurveBox != (bD3D11 && bWin10) || g.bHdrCurveValues != (bD3D11 && bWin10 && bCurve)
					|| !bOthersKept;
				wrongCurve += bWrong;
				printf("%-9s %-9s %-7s %-8s %-8s %-6s%s\n", bD3D11 ? "yes" : "no", bWin10 ? "yes" : "no",
					bCurve ? "ticked" : "off", g.bHdrCurveBox ? "live" : "GREYED", g.bHdrCurveValues ? "live" : "GREYED",
					bOthersKept ? "kept" : "MOVED", bWrong ? "   <-- WRONG" : "");
			}
		}
	}
	printf("\n%s\n", wrongCurve
		? "The HDR curve's box has to be live with Direct3D 11 on Windows 10, its values with the box,\n"
		  "and nothing else on the page may move with it."
		: "The HDR curve's box is live with Direct3D 11 on Windows 10, its values with the box, and\n"
		  "nothing else on the page moves with it.");
	wrong += wrongCurve;

	// The frame generation: its list with Direct3D 11 and render ahead, its rate with the list and
	// a generator chosen, VFG's model with a choice that may ask for VFG; the hiccup boxes of the
	// Presentation tab only with it off; and nothing else on the page moves with it.
	printf("\nThe frame generation\n\n");
	printf("%-9s %-9s %-9s %-8s %-8s %-8s %-9s %-8s %-6s\n", "D3D11", "ahead", "frame gen", "made", "list", "rate", "VFG model", "hiccups", "others");
	int wrongFg = 0;
	for (const bool bD3D11 : { false, true }) {
		for (const bool bAhead : { false, true }) {
			for (const int fg : { (int)FRAMEGEN_Off, (int)FRAMEGEN_Auto, (int)FRAMEGEN_Vfg, (int)FRAMEGEN_EchoFG, (int)FRAMEGEN_Rife, (int)FRAMEGEN_OccFGv3, (int)FRAMEGEN_Occ3Rife }) {
			for (const int slips : { (int)CADENCE_SLIPS_OnCut, (int)CADENCE_SLIPS_OnCutOrMade }) {
				Settings_t sets;
				sets.bUseD3D11 = bD3D11;
				sets.bDlssRenderAhead = bAhead;
				sets.iFrameGen = fg;
				sets.iCadenceSlips = slips;
				const Greying g = GreyingFor(sets, true, true, false);
				Settings_t plain = sets;
				plain.iFrameGen = FRAMEGEN_Off;
				const Greying p = GreyingFor(plain, true, true, false);
				const bool bOthersKept = g.bUpscalingList == p.bUpscalingList && g.bDownscalingList == p.bDownscalingList
					&& g.bSuperRes == p.bSuperRes && g.bChromaList == p.bChromaList && g.bCleaning == p.bCleaning
					&& g.bDlssSRBox == p.bDlssSRBox && g.bDlaaAfterBox == p.bDlaaAfterBox && g.bHdrCurveBox == p.bHdrCurveBox;
				const bool bList = bD3D11 && bAhead;
				const bool bWrong = g.bFrameGenList != bList || g.bFrameGenTarget != (bList && fg != FRAMEGEN_Off)
					|| g.bFrameGenVfg != (bList && (fg == FRAMEGEN_Auto || fg == FRAMEGEN_Vfg
						|| (fg == FRAMEGEN_Off && slips == CADENCE_SLIPS_OnCutOrMade)))
					|| g.bCadenceSlips != (bList && fg == FRAMEGEN_Off) || !bOthersKept;
				wrongFg += bWrong;
				printf("%-9s %-9s %-9s %-8s %-8s %-8s %-9s %-8s %-6s%s\n", bD3D11 ? "yes" : "no", bAhead ? "on" : "off",
					fg == FRAMEGEN_Off ? "off" : fg == FRAMEGEN_Auto ? "auto" : fg == FRAMEGEN_Vfg ? "VFG" : fg == FRAMEGEN_Rife ? "RIFE" : fg == FRAMEGEN_OccFGv3 ? "OccFGv3" : fg == FRAMEGEN_Occ3Rife ? "OccFGv3 + RIFE" : "EchoFG",
					slips == CADENCE_SLIPS_OnCutOrMade ? "ticked" : "-",
					g.bFrameGenList ? "live" : "GREYED", g.bFrameGenTarget ? "live" : "GREYED", g.bFrameGenVfg ? "live" : "GREYED",
					g.bCadenceSlips ? "live" : "GREYED", bOthersKept ? "kept" : "MOVED", bWrong ? "   <-- WRONG" : "");
			}
			}
		}
	}
	printf("\n%s\n", wrongFg
		? "The frame generation's list has to be live with Direct3D 11 and render ahead, its rate with a\n"
		  "generator chosen, VFG's model with Auto or VFG or, with it off, the hiccups' interpolated frame\n"
		  "(made), the hiccup boxes only with it off, and nothing else on the page may move with it."
		: "The frame generation's list is live with Direct3D 11 and render ahead, its rate with a generator\n"
		  "chosen, VFG's model with Auto or VFG or, with it off, the hiccups' interpolated frame (made), the\n"
		  "hiccup boxes only with it off, and nothing else on the page moves with it.");
	wrong += wrongFg;

	// The motion vectors: each DLSS step's list with that step -- DLSS SR's with DLSS SR, DLSS 5
	// NR's with DLSS 5 NR, the DLAA's with the Picture cleaner or DLSS SR's own DLAA -- and what
	// EchoFG's and OccFGv3's pictures stand on where they may make them (the frame generation, what
	// NVIDIA VFG has no time for included, or with it off the hiccups' made pictures), which
	// MeasureMotion and CadenceTakePicture
	// hand it; Optical Flow's resolution with any of them, and with NVIDIA VFG, which measures its
	// own motion at it (CVfgGenerator); Edge Aegis's half resolution with EchoFG's list on an entry
	// that has Edge Aegis, Camera + raw or EchoStorm's (CFrameMaker::MeasurePair); and nothing else
	// on the page moves with them.
	printf("\nThe motion vectors\n\n");
	printf("%-6s %-7s %-6s %-9s %-8s %-6s %-6s %-6s %-8s %-11s %-8s %-6s\n", "D3D11", "DLSS", "ahead", "frame gen", "hiccups", "SR's", "NR's",
		"DLAA's", "EchoFG's", "resolution", "EA half", "others");
	int wrongMotion = 0;
	for (const bool bD3D11 : { false, true }) {
		for (const int dlss : { 0, 1, 2, 3, 4 }) {   // none, DLSS 5 NR, DLSS SR, DLSS SR with its DLAA, the Picture cleaner
			for (const bool bAhead : { false, true }) {
				for (const int fg : { (int)FRAMEGEN_Off, (int)FRAMEGEN_Auto, (int)FRAMEGEN_Vfg, (int)FRAMEGEN_EchoFG, (int)FRAMEGEN_Rife, (int)FRAMEGEN_OccFGv3, (int)FRAMEGEN_Occ3Rife }) {
					for (const int slips : { (int)CADENCE_SLIPS_OnCut, (int)CADENCE_SLIPS_OnCutOrMade }) {
						Settings_t sets;
						sets.bUseD3D11 = bD3D11;
						sets.bDlssNR = dlss == 1;
						sets.bDlssSR = dlss == 2 || dlss == 3;
						sets.bDlssSRDlaa = dlss == 3;
						sets.bDlaaAfterScaling = dlss == 4;
						sets.bDlssRenderAhead = bAhead;
						sets.iFrameGen = fg;
						sets.iCadenceSlips = slips;
						const Greying g = GreyingFor(sets, true, true, false);
						Settings_t plain = sets;
						plain.iMotionSR = MOTION_VEC_Raw;
						plain.iMotionNR = MOTION_VEC_Raw;
						plain.iMotionDlaa = MOTION_VEC_Camera;
						plain.iMotionMade = MOTION_MADE_EchoStorm;
						plain.iDlssNRFlowDivider = 1;
						plain.bMotionEdgeAegisHalf = false;
						const Greying p = GreyingFor(plain, true, true, false);
						const bool bOthersKept = g.bUpscalingList == p.bUpscalingList && g.bDownscalingList == p.bDownscalingList
							&& g.bSuperRes == p.bSuperRes && g.bChromaList == p.bChromaList && g.bCleaning == p.bCleaning
							&& g.bDlssSRBox == p.bDlssSRBox && g.bDlaaAfterBox == p.bDlaaAfterBox && g.bHdrCurveBox == p.bHdrCurveBox
							&& g.bFrameGenList == p.bFrameGenList && g.bFrameGenTarget == p.bFrameGenTarget && g.bFrameGenVfg == p.bFrameGenVfg
							&& g.bCadenceSlips == p.bCadenceSlips && g.bMotionSR == p.bMotionSR && g.bMotionNR == p.bMotionNR
							&& g.bMotionDlaa == p.bMotionDlaa && g.bMotionMade == p.bMotionMade && g.bMotionResolution == p.bMotionResolution;
						const bool bSR = bD3D11 && (dlss == 2 || dlss == 3);
						const bool bNR = bD3D11 && dlss == 1;
						const bool bDlaa = bD3D11 && (dlss == 3 || dlss == 4);
						const bool bList = bD3D11 && bAhead;
						const bool bMade = bList && (fg != FRAMEGEN_Off || slips == CADENCE_SLIPS_OnCutOrMade);
						const bool bVfg = bList && (fg == FRAMEGEN_Auto || fg == FRAMEGEN_Vfg
							|| (fg == FRAMEGEN_Off && slips == CADENCE_SLIPS_OnCutOrMade));
						// Edge Aegis's half resolution: greyed with Auto and plain EchoStorm, live with the two
						// entries that have Edge Aegis wherever EchoFG's list is.
						Settings_t aegis = plain;
						aegis.iMotionMade = MOTION_MADE_EchoStormAegis;
						const Greying a = GreyingFor(aegis, true, true, false);
						Settings_t merged = plain;
						merged.iMotionMade = MOTION_MADE_Merged;
						const Greying m = GreyingFor(merged, true, true, false);
						const bool bWrong = g.bMotionSR != bSR || g.bMotionNR != bNR || g.bMotionDlaa != bDlaa || g.bMotionMade != bMade
							|| g.bMotionResolution != (bSR || bNR || bDlaa || bMade || bVfg)
							|| g.bMotionEdgeAegisHalf || p.bMotionEdgeAegisHalf || a.bMotionEdgeAegisHalf != bMade
							|| m.bMotionEdgeAegisHalf != bMade || !bOthersKept;
						wrongMotion += bWrong;
						if (bWrong || (bD3D11 && bAhead)) {
							printf("%-6s %-7s %-6s %-9s %-8s %-6s %-6s %-6s %-8s %-11s %-8s %-6s%s\n", bD3D11 ? "yes" : "no",
								dlss == 0 ? "none" : dlss == 1 ? "NR" : dlss == 2 ? "SR" : dlss == 3 ? "SR+DLAA" : "cleaner",
								bAhead ? "on" : "off",
								fg == FRAMEGEN_Off ? "off" : fg == FRAMEGEN_Auto ? "auto" : fg == FRAMEGEN_Vfg ? "VFG" : fg == FRAMEGEN_Rife ? "RIFE" : fg == FRAMEGEN_OccFGv3 ? "OccFGv3" : fg == FRAMEGEN_Occ3Rife ? "OccFGv3 + RIFE" : "EchoFG",
								slips == CADENCE_SLIPS_OnCutOrMade ? "made" : "cut",
								g.bMotionSR ? "live" : "GREYED", g.bMotionNR ? "live" : "GREYED", g.bMotionDlaa ? "live" : "GREYED",
								g.bMotionMade ? "live" : "GREYED", g.bMotionResolution ? "live" : "GREYED",
								a.bMotionEdgeAegisHalf ? "live" : "GREYED", bOthersKept ? "kept" : "MOVED", bWrong ? "   <-- WRONG" : "");
						}
					}
				}
			}
		}
	}
	printf("\n%s\n", wrongMotion
		? "Each DLSS step's vectors have to be live with that step, the DLAA's with the Picture cleaner or DLSS\n"
		  "SR's DLAA, EchoFG's where EchoFG may make pictures, the resolution with any of them or VFG, Edge\n"
		  "Aegis's half resolution with an entry that has Edge Aegis, and nothing else on the page may move."
		: "Each DLSS step's vectors are live with that step, the DLAA's with the Picture cleaner or DLSS SR's\n"
		  "DLAA, EchoFG's where EchoFG may make pictures, the resolution with any of them or VFG, Edge Aegis's\n"
		  "half resolution with an entry that has Edge Aegis (shown for EchoStorm, Edge Aegis), and nothing\n"
		  "else on the page moves with them (the rows with Direct3D 11 and render ahead shown).");
	wrong += wrongMotion;
	printf("%d failure(s)\n", wrong);
	return wrong ? 1 : 0;
}

// How far two pictures of the same still are apart in colour, whatever enlarged them.
// The mean of a 16x16 block does not depend on the filter that made the picture that
// size, and it moves at once when a matrix or a range is wrong.
struct StillDifference {
	bool ok = false;
	double shift[3] = {};   // R, G, B: the whole picture's mean against the reference's
	double mean = 0;        // of the blocks' differences
	double most = 0;
};

static StillDifference CompareStills(const std::vector<BYTE>& picture, const std::vector<BYTE>& reference, int w, int h)
{
	StillDifference d;
	const int size = 16;
	const int bw = w / size, bh = h / size;
	if (!bw || !bh || picture.size() != reference.size() || picture.size() < (size_t)w * h * 4) {
		return d;
	}
	double sum = 0;
	for (int by = 0; by < bh; by++) {
		for (int bx = 0; bx < bw; bx++) {
			double a[3] = {}, b[3] = {};
			for (int y = 0; y < size; y++) {
				const size_t row = ((size_t)(by * size + y) * w + (size_t)bx * size) * 4;
				for (int x = 0; x < size; x++) {
					for (int c = 0; c < 3; c++) {
						a[c] += picture[row + x * 4 + (2 - c)];
						b[c] += reference[row + x * 4 + (2 - c)];
					}
				}
			}
			for (int c = 0; c < 3; c++) {
				const double delta = (a[c] - b[c]) / (size * size);
				d.shift[c] += delta;
				sum += std::abs(delta);
				d.most = std::max(d.most, std::abs(delta));
			}
		}
	}
	const double blocks = (double)bw * bh;
	for (double& v : d.shift) {
		v /= blocks;
	}
	d.mean = sum / (3 * blocks);
	d.ok = true;
	return d;
}

static Result RunConfig(HMODULE hFilter, HWND hwnd, const Config& config, SIZE source, SIZE window, int seconds)
{
	// Read by the filter as it writes its conversion shader, so before there is a renderer.
	SetEnvironmentVariableW(L"MPCVR_CHROMA_EWA", config.ewa);
	Result result;
	HRESULT hr = S_OK;

	CComPtr<IFilterGraph2> pGraph;
	if (FAILED(pGraph.CoCreateInstance(CLSID_FilterGraph, nullptr, CLSCTX_INPROC_SERVER))) {
		result.error = "no filter graph";
		return result;
	}

	auto pSourceFilter = new CFilmSource(&hr, source.cx, source.cy);
	CComPtr<IBaseFilter> pSource = pSourceFilter;

	using PFN_DllGetClassObject = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*);
	const auto pfnGetClassObject = (PFN_DllGetClassObject)GetProcAddress(hFilter, "DllGetClassObject");
	CComPtr<IClassFactory> pFactory;
	CComPtr<IBaseFilter> pRenderer;
	if (!pfnGetClassObject || FAILED(pfnGetClassObject(CLSID_MpcVideoRenderer, IID_IClassFactory, (LPVOID*)&pFactory))
			|| FAILED(pFactory->CreateInstance(nullptr, IID_IBaseFilter, (void**)&pRenderer))) {
		result.error = "the renderer could not be created";
		return result;
	}

	// This run's settings, handed over without saving them.
	CComQIPtr<IVideoRenderer> pVR(pRenderer.p);
	Settings_t sets;
	if (g_bAsIs) {
		// Nothing is written: what plays is what the registry says, for either filter.
		pVR->GetSettings(sets);
	} else {
	pVR->GetSettings(sets);
	sets.bUseD3D11 = true;
	sets.bShowStats = true;
	sets.bExclusiveFS = false;
	// The test never touches the screen: with a Windows 10 manifest the filter is
	// allowed to switch the display's HDR state itself, which is not what is measured
	// here and leaves the desktop changed behind it.
	sets.bHdrPassthrough = false;
	sets.iHdrToggleDisplay = HDRTD_Disabled;
	sets.bDlssNR = config.bNR;
	// --nrafter: the network after the upscaling. Without it, before, whatever the
	// registry holds, so that a run measures the order it names.
	sets.bDlssNRAfterUpscale = g_bNRAfter;
	sets.bDlssSR = config.bSR;
	// --dlaa: DLSS Super Resolution at the picture's own size. It only shows itself
	// when the window is the size of the source or smaller, after the Downscaling
	// method then, which are the cases the ordinary runs never produce -- they enlarge.
	sets.bDlssSRDlaa = g_bDlaa;
	// --dlaaafter, --dlaaafternr: DLSS's DLAA Picture cleaner after the resizing, whoever
	// resizes; --dlaabefore, before it. Off without them, whatever the registry holds.
	sets.bDlaaAfterScaling = g_bDlaaAfter;
	sets.bDlaaAfterNR = g_bDlaaAfterNR;
	sets.iDlaaPlace = g_bDlaaBefore ? DLAA_PLACE_Before : DLAA_PLACE_After;
	// And its own preset left to DLSS, as it ships: with the registry's, the time measured
	// would be whatever preset the machine was last set to.
	sets.iDlaaPreset = DLSSSR_PRESET_DEF;
	// --hdrcurve N: the HDR curve, preset N at its full strength. Off without it, whatever the
	// registry holds.
	sets.bHdrCurve = g_filmHdrCurve > 0;
	if (g_filmHdrCurve > 0) {
		sets.iHdrCurvePreset = g_filmHdrCurve;
		sets.iHdrCurveStrength = 100;
		// The values typed for Custom as well, which a preset does not use but the "curve
		// kept" line prints: the registry's would make the report the machine's.
		HdrCurve::StoreValues(sets, HdrCurve::ValuesOf(Settings_t{}));
	}
	// --small N: the Upscaling method that stands in under five per cent, by its
	// UPSCALE_ value. Without it the option is off, whatever the registry holds, so
	// that every other run measures the method it names.
	sets.bUpscalingSmall = g_smallUpscaling >= 0;
	if (g_smallUpscaling >= 0) {
		sets.iUpscalingSmall = g_smallUpscaling;
	}
	sets.bDlssRenderAhead = config.bAhead;
	// --delay N. Without it there is none, whatever the registry holds: a delay set by
	// ear in somebody's room is not what the other runs measure.
	sets.iVideoDelay = g_videoDelay;
	// --nrscale N. Without it, the full size, for the same reason.
	sets.iDlssNRWorkingScale = g_nrScale;
	if (config.iUpscaling >= 0) {
		sets.iUpscaling = config.iUpscaling;
	}
	if (config.iChromaScaling >= 0) {
		sets.iChromaScaling = config.iChromaScaling;
	}
	if (config.iSharpen >= 0) {
		// The filter reads the strength from its environment as it sets the sharpening up,
		// and this process is its environment.
		wchar_t value[32] = {};
		swprintf_s(value, L"%.4f", config.fSharpenStrength);
		SetEnvironmentVariableW(L"MPCVR_SHARPEN_STRENGTH", config.fSharpenStrength > 0 ? value : nullptr);
		sets.iSharpen = config.iSharpen;
		sets.iSharpenLevel = config.iSharpenLevel;
	}
	if (g_bChroma) {
		// Nothing but the chroma upsampling changes between the runs: the picture is
		// shown at its own size, the dither would add noise of its own, and the
		// formats decide whether the hardware processor converts or the shaders do.
		sets.VPFmts = { config.bHardwareVP, config.bHardwareVP, config.bHardwareVP, config.bHardwareVP };
		sets.bVPReplaceChroma = config.bReplaceChroma;
		sets.bVPScaling = false;
		sets.iTexFormat = TEXFMT_AUTOINT;
		sets.bUseDither = false;
		// The RTX Video HDR runs ask for HDR output. The desktop has to be in HDR
		// already for that to mean anything -- the filter is still not allowed to
		// switch it, iHdrToggleDisplay stays Disabled just above.
		if (config.bHdrOut) {
			sets.bHdrPassthrough = true;
		}
		if (config.iRtxHdr >= 0) {
			sets.bVPRTXVideoHDR = config.iRtxHdr != 0;
		}
		// --clean: each run its own artifact removal, and none in the --chroma runs,
		// whatever the registry holds. Super Resolution asked for needs the processor
		// to be the one resizing: at 1:1 it then has nothing to do, and the cleaning
		// is still to step aside for it.
		sets.iDeblock = config.iDeblock > 0 ? config.iDeblockMethod : DEBLOCK_Off;
		sets.bDeband = config.iDeband > 0;
		// Nor the grain over it, which is added on purpose and would be scored as an error: the
		// grain has its own suite, --tgrain.
		sets.iCleanGrain = 0;
		if (config.iDeblock > 0) {
			sets.iDeblockLevel = config.iDeblock;
		}
		if (config.iDeband > 0) {
			sets.iDebandLevel = config.iDeband;
		}
		if (config.iSuperRes >= 0) {
			sets.bVPScaling = true;
			sets.iVPSuperRes = config.iSuperRes;
		}
		// --upscale: the enlargement every run shares. The networks take their colour from
		// Catmull-Rom too, so what this says of the chroma holds under them.
		if (g_chromaScale > 1) {
			sets.iUpscaling = UPSCALE_CatmullRom;
			sets.bUpscalingSmall = false;
			sets.iSharpen = SHARPEN_Disabled;
		}
	}
	if (g_filmFile) {
		// The film runs with the hardware processor taking every format, since that is
		// the path both extensions live on, and with whatever the command line asked
		// for. Only what was asked for is touched.
		sets.VPFmts = { true, true, true, true };
		if (g_filmVPScale >= 0) {
			sets.bVPScaling = g_filmVPScale != 0;
		}
		if (g_filmHdrOut >= 0) {
			sets.bHdrPassthrough = g_filmHdrOut != 0;
		}
		if (g_filmRtxHdr >= 0) {
			sets.bVPRTXVideoHDR = g_filmRtxHdr != 0;
		}
		if (g_filmSuperRes >= 0) {
			sets.iVPSuperRes = g_filmSuperRes;
		}
		if (g_filmPrepass >= 0) {
			sets.bVPReplaceChroma = g_filmPrepass != 0;
		}
		if (g_filmStats >= 0) {
			sets.bShowStats = g_filmStats != 0;
		}
		if (g_filmHdrTm >= -1) {
			sets.bHdrPassthrough = g_filmHdrTm == 0;
			sets.bHdrLocalToneMapping = g_filmHdrTm > 0;
			if (g_filmHdrTm > 0) {
				sets.iHdrLocalToneMappingType = g_filmHdrTm;
			}
		}
		if (g_filmMeasurePeak >= 0) {
			sets.bHdrLocalMeasurePeak = g_filmMeasurePeak != 0;
		}
		if (g_filmDoviTm >= 0) {
			sets.iHdrDoviToneMappingType = g_filmDoviTm;
		}
		if (g_filmSdrTm >= 0) {
			sets.iSdrToneMappingType = g_filmSdrTm;
		}
		if (g_filmCadence >= 0) {
			sets.iCadenceSlips = g_filmCadence;
		}
		if (g_filmFrameGen >= 0) {
			sets.iFrameGen = g_filmFrameGen;
			sets.iFrameGenTarget = g_filmFrameGenTarget;
		}
		if (g_filmVfgQuality >= 0) {
			sets.iFrameGenVfgQuality = g_filmVfgQuality;
		}
		if (g_filmMotionSR >= 0) {
			sets.iMotionSR = g_filmMotionSR;
		}
		if (g_filmMotionNR >= 0) {
			sets.iMotionNR = g_filmMotionNR;
		}
		if (g_filmMotionDlaa >= 0) {
			sets.iMotionDlaa = g_filmMotionDlaa;
		}
		if (g_filmMotionMade >= 0) {
			sets.iMotionMade = g_filmMotionMade;
		}
		if (g_filmEdgeAegisHalf >= 0) {
			sets.bMotionEdgeAegisHalf = g_filmEdgeAegisHalf != 0;
		}
		if (g_filmFlowDivider >= 0) {
			sets.iDlssNRFlowDivider = g_filmFlowDivider;
		}
		if (g_filmNRStab >= 0) {
			sets.iDlssNRStabilizer = g_filmNRStab;
		}
		if (g_filmPeakCuts >= 0) {
			sets.bSdrPeakSceneCuts = g_filmPeakCuts != 0;
		}
		if (g_filmToSdr >= 0) {
			sets.bConvertToSdr = g_filmToSdr != 0;
		}
		if (g_filmPreferDovi >= 0) {
			sets.bHdrPreferDoVi = g_filmPreferDovi != 0;
		}
		if (g_filmDeblock >= 0) {
			sets.iDeblock = g_filmDeblock > 0 ? g_filmDeblockMethod : DEBLOCK_Off;
			if (g_filmDeblock > 0) {
				sets.iDeblockLevel = g_filmDeblock;
			}
		}
		if (g_filmDeband >= 0) {
			sets.bDeband = g_filmDeband > 0;
			if (g_filmDeband > 0) {
				sets.iDebandLevel = g_filmDeband;
			}
		}
		// --afternr: who resizes is each run's own business.
		if (config.iVPScale >= 0) {
			sets.bVPScaling = config.iVPScale != 0;
		}
		if (config.iSuperRes >= 0) {
			sets.iVPSuperRes = config.iSuperRes;
		}
		if (g_bLogo) {
			sets.bHideLogo = true;
		}
		if (config.iPrepass >= 0) {
			sets.bVPReplaceChroma = config.iPrepass != 0;
		}
	}
	if (g_bScalers && !g_bHardwareVP) {
		// The shader video processor converts and scales, not the hardware one.
		sets.VPFmts = { false, false, false, false };
		sets.bVPScaling = false;
		sets.iTexFormat = TEXFMT_AUTOINT;
	}
	pVR->SetSettings(sets);
	if (g_filmFile) {
		// Read back what the filter kept. A build the bench did not compile against
		// shares the interface but not necessarily the structure behind it, and this
		// is the one place that would show it.
		Settings_t back;
		pVR->GetSettings(back);
		printf("   settings kept: stats %d, rtxhdr %d, superres %d, prepass %d, hdrout %d, vpscale %d, nrscale %d\n",
			(int)back.bShowStats, (int)back.bVPRTXVideoHDR, back.iVPSuperRes,
			(int)back.bVPReplaceChroma, (int)back.bHdrPassthrough, (int)back.bVPScaling, back.iDlssNRWorkingScale);
		// On a line of its own, asked for or not, so that the line above reads as it always has.
		if (g_filmHdrTm >= -1 || g_filmMeasurePeak >= 0 || g_filmDoviTm >= 0 || g_filmSdrTm >= 0
				|| g_filmToSdr >= 0 || g_filmPreferDovi >= 0) {
			printf("   hdr kept     : passthrough %d, tone mapping %d type %d, measured peak %d, dovi %d, to sdr %d method %d, prefer dovi %d\n",
				(int)back.bHdrPassthrough, (int)back.bHdrLocalToneMapping, back.iHdrLocalToneMappingType,
				(int)back.bHdrLocalMeasurePeak, back.iHdrDoviToneMappingType, (int)back.bConvertToSdr,
				back.iSdrToneMappingType, (int)back.bHdrPreferDoVi);
		}
		// The artifact removal, the last four fields of Settings_t: a build whose
		// structure differs from the bench's shows it here first.
		if (g_filmDeblock >= 0 || g_filmDeband >= 0) {
			printf("   clean kept   : deblock %d level %d, deband %d level %d\n",
				back.iDeblock, back.iDeblockLevel, (int)back.bDeband, back.iDebandLevel);
		}
		// The cadence slips, and the last field of Settings_t now, the dither's.
		if (g_filmCadence >= 0) {
			printf("   cadence kept : slips %d, swap chain renewal %d, logo margin %d\n", back.iCadenceSlips,
				(int)back.bSwapChainRenew, back.iLogoMargin);
		}
		// The frame generation, the last fields of Settings_t now.
		if (g_filmFrameGen >= 0) {
			printf("   framegen kept: %d, target %d\n", back.iFrameGen, back.iFrameGenTarget);
		}
		// The motion vectors.
		if (g_filmMotionSR >= 0 || g_filmMotionNR >= 0 || g_filmMotionDlaa >= 0 || g_filmMotionMade >= 0 || g_filmFlowDivider >= 0) {
			printf("   motion kept  : DLSS SR %d, DLSS 5 NR %d, DLAA %d, EchoFG %d, resolution %d\n", back.iMotionSR, back.iMotionNR,
				back.iMotionDlaa, back.iMotionMade, back.iDlssNRFlowDivider);
		}
		// NVIDIA VFG's model, the last field of Settings_t now.
		if (g_filmVfgQuality >= 0) {
			printf("   VFG kept     : model %d\n", back.iFrameGenVfgQuality);
		}
		if (g_filmPeakCuts >= 0) {
			printf("   peak kept    : start over at a cut %d, dither moving %d\n", (int)back.bSdrPeakSceneCuts,
				(int)back.bDitherMoving);
		}
		// The HDR curve, the last fields of Settings_t now.
		if (g_filmHdrCurve > 0) {
			printf("   curve kept   : on %d, preset %d, strength %d, cap %d\n", (int)back.bHdrCurve,
				back.iHdrCurvePreset, back.iHdrCurveStrength, back.iHdrCurvePeakCap);
		}
	}
	}

	if (g_filmFile) {
		// The real file, split and decoded as the player does it: that is the only way
		// a decoded video surface ever reaches the processor.
		const std::string bad = BuildFileGraph(pGraph, g_filmFile, pRenderer);
		if (!bad.empty()) {
			result.error = bad;
			return result;
		}
	} else {
		pGraph->AddFilter(pSource, L"Film source");
		pGraph->AddFilter(pRenderer, L"MPC Video Renderer");
		hr = pGraph->ConnectDirect(GetPin(pSource, PINDIR_OUTPUT), GetPin(pRenderer, PINDIR_INPUT), nullptr);
		if (FAILED(hr)) {
			result.error = "connection failed";
			return result;
		}
	}

	CComQIPtr<IVideoWindow> pVW(pRenderer.p);
	CComQIPtr<IBasicVideo> pBV(pRenderer.p);
	pVW->put_Owner((OAHWND)hwnd);
	pVW->put_WindowStyle(WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);
	pVW->SetWindowPosition(0, 0, window.cx, window.cy);
	long destX = 0, destY = 0, destW = window.cx, destH = window.cy;
	long videoW = 0, videoH = 0;
	if (g_bLetterbox && SUCCEEDED(pBV->GetVideoSize(&videoW, &videoH)) && videoW > 0 && videoH > 0) {
		if ((long long)window.cx * videoH <= (long long)window.cy * videoW) {
			destH = (long)((long long)window.cx * videoH / videoW);
			destY = (window.cy - destH) / 2;
		} else {
			destW = (long)((long long)window.cy * videoW / videoH);
			destX = (window.cx - destW) / 2;
		}
	}
	pBV->SetDestinationPosition(destX, destY, destW, destH);

	CComQIPtr<IMediaControl> pMC(pGraph.p);
	if (g_filmFile && g_filmSeek > 0) {
		SeekTo(pGraph, g_filmSeek);
	}
	if (g_playerHz > 0) {
		PlayerSwitchesMode(g_playerHz);
	}
	if (g_filmFile && g_filmFrameGen > 0) {
		LARGE_INTEGER before;
		QueryPerformanceCounter(&before);
		const unsigned hz = ScreenHz();
		pMC->Run();
		printf("   screen       : %u Hz before Run, %u Hz as it returned %.1f s later\n", hz, ScreenHz(), SinceMs(before) / 1000.0);
	} else {
		pMC->Run();
	}
	result.bRan = true;

	// Sessions, features and Optical Flow settle first.
	Pump(5000);
	// A still of the film's start was once compared with another run's at --seek, two
	// moments of the film. Where the film is once it plays is checked, and the seek made
	// before Run made again if it is somewhere else.
	if (g_filmFile && g_filmSeek > 0) {
		const double at = PositionSeconds(pGraph);
		if (at >= 0 && (at < g_filmSeek - 1 || at > g_filmSeek + 10)) {
			const HRESULT hrSeek = SeekTo(pGraph, g_filmSeek);
			Pump(3000);
			result.seekNote = std::format("asked for {:.1f} s, at {:.1f} s 5 s after Run; seeked again (0x{:08X}), at {:.1f} s",
				g_filmSeek, at, (unsigned)hrSeek, PositionSeconds(pGraph));
		}
	}
	// The desktop as Windows composes it, which is the only place the video
	// processor's own extensions can be seen at all.
	CScreenWatch watch;
	if (g_filmFile) {
		const std::string bad = watch.Start(hwnd);
		if (!bad.empty()) {
			printf("   screen watch: %s\n", bad.c_str());
		} else {
			printf("   screen watch: half floats asked for, 0x%08X\n", (unsigned)watch.HdrAttempt());
		}
	}

	if (g_seekTime > 0 && g_filmFile) {
		ReportSeekTime(pGraph, pRenderer, g_seekTime);
	}

	if (g_hdrTune && g_filmFile) {
		const std::vector<RegValue> savedKey = ReadKeyValues(kPlusKey);
		g_tuneSavedKey = savedKey;
		result.bTuneOnly = true;
		const char* what = g_hdrTuneStopAt > 0 ? "stopped by the player" : g_hdrTunePlayAt > 0 ? "the player playing again"
			: g_hdrTuneCancelAt > 0 ? "cancelled by its key" : g_hdrTune == 2 ? "measuring only" : "tuning and keeping";
		printf("\n-- the HDR curve's tune, %s\n", what);
		if (g_hdrTuneStopAt > 0) {
			// Stopped, and the graph let go at once, the tune still running: its last
			// reference may be the tune's, and the filter go on the tune's thread.
			CComQIPtr<IExFilterConfig> pConfig{ pRenderer.p };
			LARGE_INTEGER t0;
			QueryPerformanceCounter(&t0);
			pConfig->Flt_SetInt("cmd_hdrCurveTune", 1);
			while (SinceMs(t0) < g_hdrTuneStopAt * 1000) {
				Pump(20);
			}
			int running = 0;
			pConfig->Flt_GetInt("hdrCurveTune", &running);
			pMC->Stop();
			printf("   stopped %.1f s into it, the tune %s; the graph let go at once\n", SinceMs(t0) / 1000.0,
				running ? "running" : "ALREADY OVER");
			if (!running) {
				printf("   FAIL: the tune was over before the film was stopped: nothing tested\n");
				result.tuneFailures++;
			}
			result.bTuneStopped = true;
			return result;   // the registry is put back by the caller, once the tune is gone
		}
		if (g_hdrTuneCancelAt > 0 || g_hdrTunePlayAt > 0) {
			const bool bCancel = g_hdrTuneCancelAt > 0;
			CComQIPtr<IExFilterConfig> pConfig{ pRenderer.p };
			const double seconds = RunTune(pRenderer, 1, bCancel ? g_hdrTuneCancelAt : g_hdrTunePlayAt, [&]() {
				if (bCancel) {
					pConfig->Flt_SetInt("cmd_hdrCurveTune", 0);
				} else {
					pMC->Run();
				}
			});
			const std::wstring report = TuneReport(pRenderer);
			PrintTuneReport(report);
			const wchar_t* said = bCancel ? L"stopped: cancelled by its key" : L"stopped: the player played the film";
			if (report.find(said) == std::wstring::npos) {
				wprintf(L"   FAIL: the tune did not say \"%s\"\n", said);
				result.tuneFailures++;
			}
			// Cancelled, nothing is kept; with Play, what was measured by then may be.
			int measured = 0;
			swscanf_s(TuneLine(report, L" places measured").c_str(), L"%d", &measured);
			const bool bKept = !bCancel && report.find(L"applied and kept") != std::wstring::npos;
			// The checks of a whole tune, but for the places measured.
			OAFilterState state = State_Stopped;
			pMC->GetState(2000, &state);
			double backSec = 0, delta = 1e9;
			swscanf_s(TuneLine(report, L"back at ").c_str(), L"back at %lf s, %lf", &backSec, &delta);
			printf("   %.1f s, %d places measured, back %+.3f s from its picture, %s, %s\n", seconds, measured, delta,
				state == State_Running ? "playing" : "NOT PLAYING", bKept ? "kept" : "nothing kept");
			if (state != State_Running || std::abs(delta) > 0.05) {
				printf("   FAIL: the film is not playing again from its picture\n");
				result.tuneFailures++;
			}
			if (bCancel && !CurveKeyUnchanged(savedKey)) {
				printf("   FAIL: a cancelled tune changed the curve in the registry\n");
				result.tuneFailures++;
			}
			WriteKeyValues(kPlusKey, savedKey);
			return result;
		}

		if (g_bHdrTuneByKey) {
			Settings_t keyed;
			pVR->GetSettings(keyed);
			keyed.iHdrCurveTuneKey = VK_F9 | PRESETKEY_Ctrl;
			pVR->SetSettings(keyed);
			printf("   started by its key, Ctrl+F9\n");
		}
		const double first = RunTune(pRenderer, g_hdrTune, 0, {}, g_bHdrTuneByKey ? hwnd : nullptr);
		const std::wstring report = TuneReport(pRenderer);
		PrintTuneReport(report);
		result.tuneFailures += CheckTune(report, first, pMC, g_hdrTune == 1, pVR, savedKey);
		if (g_hdrTune == 1) {
			// Again, measuring only: the same places, the same pictures before the curve, the
			// same values -- whatever the curve now does to them.
			Pump(1500);
			const double second = RunTune(pRenderer, 2);
			const std::wstring again = TuneReport(pRenderer);
			const std::wstring a = TuneLine(report, L"values: "), b = TuneLine(again, L"values: ");
			wprintf(L"   again, %.1f s, the curve on: %s; %s\n", second, TuneLine(again, L" places measured").c_str(), b.c_str());
			if (a.empty() || a != b) {
				printf("   FAIL: a second tune on the same film did not find the same values\n");
				result.tuneFailures++;
			}
		}
		WriteKeyValues(kPlusKey, savedKey);
		return result;
	}

	std::wstring text = StatsText(pRenderer);
	ParseSkipped(text, result.framesAtStart, result.skippedAtStart);

	// --logo: the analysis started as the button starts it.
	std::wstring lastLogo;
	if (g_bLogo) {
		if (CComQIPtr<IExFilterConfig> pConfig{ pRenderer.p }) {
			pConfig->Flt_SetBool("cmd_findLogo", true);
		}
	}

	for (int i = 0; i < seconds * 10; i++) {
		Pump(100);
		if (g_bLogo && i % 5 == 4) {
			const std::wstring now = LogoStatus(pRenderer);
			if (now != lastLogo) {
				printf("   %5.1f s  logo: %S\n", (i + 1) / 10.0, now.c_str());
				lastLogo = now;
			}
			if (result.logoHiddenAt < 0 && now.find(L"hidden") != std::wstring::npos) {
				result.logoHiddenAt = (i + 1) / 10.0;
			}
			if (result.logoFoundAt < 0 && now.find(L" found, hidden") != std::wstring::npos) {
				result.logoFoundAt = (i + 1) / 10.0;
			}
		}
		text = StatsText(pRenderer);
		std::wstring sync = StatsLine(text, L"Sync offset   : ");
		if (sync.empty()) {
			sync = StatsLine(text, L"On screen     : ");
		}
		// Shown to a tenth now, counted to the millisecond as the report always has.
		double value = 0;
		if (!sync.empty() && swscanf_s(sync.c_str(), L"%lf", &value) == 1) {
			result.syncs.push_back((int)std::lround(value));
		}
		if (g_bRewindow) {
			// The swap effect is the plainest setting that has the renderer make its
			// window again. Changed from another thread first, as a player's options
			// do when the film was opened on a worker thread, then from this one. The
			// window must stay on the thread that first made it both times: MPC-HC
			// stops hiding the pointer when it changes threads.
			static std::atomic<int> done{ 0 };
			const auto Flip = [pVR] {
				Settings_t sets;
				pVR->GetSettings(sets);
				sets.iSwapEffect = (sets.iSwapEffect == SWAPEFFECT_Flip) ? SWAPEFFECT_Discard : SWAPEFFECT_Flip;
				pVR->SetSettings(sets);
				done++;
			};
			HWND hVideo = nullptr;
			const DWORD owner = VideoWindowThread(hwnd, &hVideo);
			if (i == 20) {
				printf("   %4.1f s  video window %p on thread %lu; this thread is %lu\n", i / 10.0, (void*)hVideo, owner, GetCurrentThreadId());
			}
			if (i == 30) {
				std::thread other([&] {
					printf("   %4.1f s  -- swap effect changed from thread %lu --\n", i / 10.0, GetCurrentThreadId());
					Flip();
				});
				other.detach();
			}
			if (i == 50) {
				printf("   %4.1f s  -- swap effect changed from this thread --\n", i / 10.0);
				Flip();
			}
			if (i == 45 || i == 65) {
				wprintf(L"   %4.1f s  video window %p on thread %lu (%s), changes done: %d | frames: %s\n", i / 10.0, (void*)hVideo, owner,
					owner == GetCurrentThreadId() ? L"still this one" : owner ? L"MOVED" : L"GONE with the thread that made it", done.load(),
					StatsLine(text, L"Frames        : ").c_str());
			}
		}
		if (g_bStatsKey && (i == 10 || i == 20 || i == 30)) {
			// Ctrl+J, J alone, which is nobody's, and Ctrl+J again. A player that has the key itself
			// is left it: this bench copied as mpc-hc64.exe is taken for one.
			wchar_t self[MAX_PATH] = {};
			GetModuleFileNameW(nullptr, self, MAX_PATH - 1);
			const wchar_t* name = wcsrchr(self, L'\\');
			const bool bTaken = i != 20 && !(name && (!_wcsnicmp(name + 1, L"mpc-hc", 6) || !_wcsnicmp(name + 1, L"mpc-be", 6)));
			Settings_t before, after;
			pVR->GetSettings(before);
			const bool bPressed = PressCtrl(hwnd, 'J', i != 20);
			Pump(300);
			pVR->GetSettings(after);
			const bool bRight = bPressed && (before.bShowStats != after.bShowStats) == bTaken;
			printf("   %4.1f s  %s: the statistics %s -> %s%s\n", i / 10.0, i == 20 ? "J alone" : "Ctrl+J",
				before.bShowStats ? "shown" : "hidden", after.bShowStats ? "shown" : "hidden", bRight ? "" : "   FAIL");
			result.changeFailures += !bRight;
		}
		if (g_bPresetKeys) {
			// Two presets that differ in something the statistics name, saved through
			// the interface, then recalled the way a user would: by the key, which
			// reaches the filter through its keyboard hook and nothing else.
			if (i == 15) {
				SetForegroundWindow(hwnd);   // focus takes a moment to arrive, so it is asked for early
				Settings_t a, b;
				pVR->GetSettings(a);
				b = a;
				a.iUpscaling = UPSCALE_CatmullRom;
				b.iUpscaling = UPSCALE_Lanczos3;
				b.iSharpen = SHARPEN_Adaptive;
				// The first slot and the last, so that the last is reached by its key too.
				printf("   save 1 \"Soft\" on F6: 0x%08X, save %d \"Sharp\" on Ctrl+F7: 0x%08X\n",
					(unsigned)pVR->SavePreset(0, a, L"Soft", VK_F6), PRESET_COUNT,
					(unsigned)pVR->SavePreset(PRESET_COUNT - 1, b, L"Sharp", VK_F7 | PRESETKEY_Ctrl));
				Settings_t empty;
				printf("   slot 3, never saved, loads as 0x%08X (S_FALSE is 1)\n", (unsigned)pVR->LoadPreset(2, empty));
			}
			// F7 alone first, which belongs to nobody: the last preset wants Ctrl held with it.
			// Then Ctrl+F7, then Ctrl+F6, which is not preset 1's key either, then F6.
			// And paused, where nothing draws the name unless the recall asks for it:
			// Ctrl+F7 a second into the pause, F6 four seconds later, once the first
			// name has had time to come down.
			if (i == 90) {
				pMC->Pause();
				printf("   %4.1f s  -- paused --\n", i / 10.0);
			}
			if (i == 25 || i == 40 || i == 55 || i == 70 || i == 100 || i == 140) {
				const UINT vk = (i == 25 || i == 40 || i == 100) ? VK_F7 : VK_F6;
				const bool bCtrl = (i == 40 || i == 55 || i == 100);
				// Real input, not a posted message: a WH_KEYBOARD hook is only shown
				// what comes off the input queue, so a posted key walks straight
				// past it and proves nothing.
				SetForegroundWindow(hwnd);
				INPUT in[4] = {};
				int n = 0;
				const auto Key = [&](WORD k, bool up) {
					in[n].type = INPUT_KEYBOARD;
					in[n].ki.wVk = k;
					in[n].ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
					n++;
				};
				if (bCtrl) Key(VK_CONTROL, false);
				Key((WORD)vk, false);
				Key((WORD)vk, true);
				if (bCtrl) Key(VK_CONTROL, true);
				SendInput(n, in, sizeof(INPUT));
				printf("   %4.1f s  -- %s%s pressed --\n", i / 10.0, bCtrl ? "Ctrl+" : "", vk == VK_F6 ? "F6" : "F7");
			}
			if (i == 35 || i == 50 || i == 65 || i == 80) {
				Settings_t now;
				pVR->GetSettings(now);
				wprintf(L"   %4.1f s  scaling: %s | upscaling %d, sharpen %d | skipped so far: %s\n", i / 10.0,
					StepLine(text, L"Scaling").c_str(), now.iUpscaling, now.iSharpen,
					StatsLine(text, L"Frames        : ").c_str());
			}
		}
		if (g_videoDelayTo != INT_MIN && i == 30) {
			// The slider of the page: the delay changed while the film plays.
			Settings_t moved;
			pVR->GetSettings(moved);
			moved.iVideoDelay = g_videoDelayTo;
			pVR->SetSettings(moved);
			printf("   %4.1f s  -- Video delay changed from %d to %d ms --\n", i / 10.0, g_videoDelay, g_videoDelayTo);
		}
		if ((g_filmFrameGenTargetTo >= 0 || g_filmFrameGenTo >= 0) && (i == 30 || i == 70)) {
			if (i == 30) {
				Settings_t moved;
				pVR->GetSettings(moved);
				if (g_filmFrameGenTargetTo >= 0) {
					moved.iFrameGenTarget = g_filmFrameGenTargetTo;
				}
				if (g_filmFrameGenTo >= 0) {
					moved.iFrameGen = g_filmFrameGenTo;
				}
				printf("   %4.1f s  -- the screen at %u Hz; frame generation %d target %d asked --\n", i / 10.0, ScreenHz(),
					moved.iFrameGen, moved.iFrameGenTarget);
				pVR->SetSettings(moved);
			} else {
				printf("   %4.1f s  -- the screen at %u Hz --\n", i / 10.0, ScreenHz());
			}
		}
		if (g_nrScaleTo && i == 30) {
			// Apply on the page: the network starts again at the new size while the film plays.
			Settings_t moved;
			pVR->GetSettings(moved);
			moved.iDlssNRWorkingScale = g_nrScaleTo;
			pVR->SetSettings(moved);
			printf("   %4.1f s  -- DLSS 5 NR working size changed from %d to %d %% --\n", i / 10.0, g_nrScale, g_nrScaleTo);
		}
		if ((g_nrScale != DLSSNR_SCALE_MAX || g_nrScaleTo) && i % 10 == 9) {
			const std::wstring working = StepLine(text, L"working");
			wprintf(L"   %4.1f s  %s%s%s | %s | skipped %s\n", i / 10.0, StepLine(text, L"DLSS 5 NR").c_str(),
				working.empty() ? L"" : L", at ", working.c_str(), DlssTimes(text).c_str(), StatsLine(text, L"Frames        : ").c_str());
		}
		if ((g_videoDelay || g_videoDelayTo != INT_MIN) && i % 10 == 9) {
			wprintf(L"   %4.1f s  sync %s | on screen %s | %s\n", i / 10.0, sync.c_str(),
				StatsLine(text, L"On screen     : ").c_str(), StatsLine(text, L"Video delay   : ").c_str());
		}
		if (g_bJolt) {
			// Three seconds in, the Upscaling method is changed and changed back, as a
			// user trying an option does: shaders are reloaded and textures made
			// again, and the picture that pays for it arrives late.
			if (i == 30 || i == 33) {
				Settings_t jolt;
				pVR->GetSettings(jolt);
				jolt.iUpscaling = (i == 30) ? UPSCALE_FSRCNNX16AR : UPSCALE_Jinc2;
				pVR->SetSettings(jolt);
				printf("   %4.1f s  -- Upscaling changed --\n", i / 10.0);
			}
			if (i % 5 == 4) {
				wprintf(L"   %4.1f s  sync %s | on screen %s\n", i / 10.0, sync.c_str(),
					StatsLine(text, L"On screen     : ").c_str());
			}
		}
	}
	if (g_bLogo && result.logoFoundAt >= 0) {
		// The list on the settings page: the logo just found is in it; chosen there it is
		// hidden at once, and Automatic gives it back to the recognition, as the page does.
		if (CComQIPtr<IExFilterConfig> pConfig{ pRenderer.p }) {
			result.logoListed = LogoListed(pRenderer);
			if (result.logoListed > 0) {
				pConfig->Flt_SetInt("logoChoice", 1);
				for (int i = 0; i < 30 && result.logoChosen.find(L"hidden") == std::wstring::npos; i++) {
					Pump(100);
					result.logoChosen = LogoStatus(pRenderer);
				}
				pConfig->Flt_GetInt("logoChoice", &result.logoChoiceRead);
				pConfig->Flt_SetInt("logoChoice", 0);
				for (int i = 0; i < 150 && result.logoBack.find(L"hidden") == std::wstring::npos; i++) {
					Pump(100);
					result.logoBack = LogoStatus(pRenderer);
				}
				printf("   list: %d kept; chosen: %S; automatic again: %S\n", result.logoListed,
					result.logoChosen.c_str(), result.logoBack.c_str());
			}
		}
	}
	if (g_filmFile && watch.Ready()) {
		// The desktop shows whatever is in front: a window left behind another one
		// is not what the duplication composes, and the reading would be of the
		// wrong picture entirely.
		SetForegroundWindow(hwnd);
		BringWindowToTop(hwnd);
		Pump(600);
		const CScreenWatch::Reading s = watch.Measure(hwnd);
		const RECT w = watch.LastRect();
		result.screenWhere = std::format("{},{} to {},{}", w.left, w.top, w.right, w.bottom);
		// And the window as the window manager draws it, which carries whatever the
		// renderer wrote over its own picture -- the only thing a build without
		// statsText will tell the bench.
		PrintWindowToBgra(hwnd, result.windowShot, result.windowShotW, result.windowShotH);
		result.screenCrop = s.crop;
		result.screenCropW = s.cropW;
		result.screenCropH = s.cropH;
		result.screenLine = s.ok
			? std::format(L"{}, mean {:.4f}, p99 {:.4f}, peak {:.3f}, colour {:.4f}, past SDR white {:.2f}%, detail {:.5f}",
				watch.Format() == DXGI_FORMAT_R16G16B16A16_FLOAT ? L"HDR desktop (scRGB half floats)" : L"SDR desktop (8-bit)",
				s.mean, s.p99, s.peak, s.colour, s.aboveWhite, s.detail)
			: L"could not be read";
	}

	ParseSkipped(text, result.framesAtEnd, result.skippedAtEnd);
	// The report keeps its own lines as they were: what the statistics now say step by
	// step is put back into them.
	result.nrLine = StepLine(text, L"DLSS 5 NR");
	result.scalingLine = StepLine(text, L"Scaling");
	if (result.scalingLine.find(L" DLSS SR ") != std::wstring::npos) {
		const std::wstring motion = StepLine(text, L"motion");
		result.srLine = motion.empty() ? result.scalingLine : result.scalingLine + L", " + motion;
	} else {
		result.srLine = StepLine(text, L"DLSS SR");
	}
	result.dlssTimes = DlssTimes(text);
	result.aheadLine = StatsLine(text, L"Render ahead  : ");
	result.onScreenLine = StatsLine(text, L"On screen     : ");
	result.vprocLine = ConvertLine(text);
	result.statsAll = text;
	result.hdrLine = StepLine(text, L"HDR");
	result.prescaleTimes = PrescaleTimes(text);
	if (g_filmFile) {
		ReportVPUse(pVR);
		result.vpUse = pVR->GetActive() ? pVR->GetVideoProcessorUse() : 0;
	}
	if (g_filmFile) {
		// Two renderers can only be compared on the same picture, and playback never
		// stops on the same frame twice. Paused and seeked again, the frame shown is
		// the one at that position and nothing else -- once the graph says it is paused
		// again, which a renderer flushed while paused says only when the picture after the
		// seek has reached it (the frame counter does not tell: it counts only while
		// running), and the graph says it is there. A seek that did not take is tried
		// again, and said; the still is not taken at all after three, rather than compared
		// with another moment of the film.
		pMC->Pause();
		OAFilterState state = State_Stopped;
		pMC->GetState(5000, &state);
		Pump(500);
		std::string tries;
		bool bThere = false;
		for (int attempt = 0; attempt < 3 && !bThere; attempt++) {
			const HRESULT hrSeek = SeekTo(pGraph, g_filmSeek);
			const HRESULT hrState = pMC->GetState(5000, &state);
			Pump(2500);   // the DLSS passes settle on the paused picture, as before
			const double at = PositionSeconds(pGraph);
			bThere = SUCCEEDED(hrSeek) && hrState == S_OK && state == State_Paused
				&& at >= 0 && std::abs(at - g_filmSeek) <= 0.5;
			if (!bThere) {
				tries += std::format("{}paused seek {}: 0x{:08X}, state 0x{:08X}, at {:.2f} s", tries.empty() ? "" : "; ",
					attempt + 1, (unsigned)hrSeek, (unsigned)hrState, at);
			}
		}
		if (!tries.empty()) {
			result.seekNote += (result.seekNote.empty() ? "" : "; ") + tries + (bThere ? ", then there" : "");
		}
		result.bSeekFailed = !bThere;
	}
	// --hdrcurve: its step in the statistics, then the same paused picture off the desktop,
	// statistics off, with the curve and without it. The shadows are the pixels under 10 nits
	// without it, the mid tones those from 10 to 200: their mean light either way, in nits,
	// and the brightest pixel's. What the preset is for is checked on them: shadows raised
	// where it lifts, nothing above its cap, the mid tones darker where only its mid grey moves
	// them down.
	if (g_filmHdrCurve > 0 && g_filmFile) {
		double finishMs = -1;
		const std::wstring finish = StepLine(text, L"Finish", &finishMs);
		const std::wstring curveLine = StepLine(text, L"HDR curve");
		wprintf(L"   Finish       : %s%s\n", finish.c_str(), finishMs >= 0 ? std::format(L", {:.1f} ms", finishMs).c_str() : L"");
		wprintf(L"   HDR curve    : %s\n", curveLine.empty() ? L"(no line)" : curveLine.c_str());
		const bool bHdrOut = !result.hdrLine.empty();
		if (bHdrOut && finish.find(L"HDR curve") == std::wstring::npos) {
			printf("   FAIL: the picture leaves in HDR and Finish has no HDR curve\n");
			result.curveFailures++;
		}
		if (bHdrOut && curveLine.empty()) {
			printf("   FAIL: no HDR curve line in the statistics\n");
			result.curveFailures++;
		}
		if (watch.Ready() && watch.Format() != DXGI_FORMAT_B8G8R8A8_UNORM && bHdrOut) {
			const bool bStats = sets.bShowStats;
			sets.bShowStats = false;
			pVR->SetSettings(sets);
			watch.m_bKeepLinear = true;
			const auto ReadStill = [&]() {
				SeekTo(pGraph, g_filmSeek);
				Pump(2500);
				SetForegroundWindow(hwnd);
				BringWindowToTop(hwnd);
				Pump(600);
				return watch.Measure(hwnd);
			};
			const CScreenWatch::Reading on = ReadStill();
			sets.bHdrCurve = false;
			pVR->SetSettings(sets);
			const CScreenWatch::Reading off = ReadStill();
			sets.bHdrCurve = true;
			sets.bShowStats = bStats;
			pVR->SetSettings(sets);
			watch.m_bKeepLinear = false;
			if (on.ok && off.ok && !on.linear.empty() && on.linear.size() == off.linear.size()) {
				double darkOn = 0, darkOff = 0, midOn = 0, midOff = 0, peakOn = 0, peakOff = 0;
				size_t nDark = 0, nMid = 0;
				for (size_t i = 0; i + 2 < on.linear.size(); i += 3) {
					// scRGB, BT.709, 1.0 = 80 nits
					const double yOn = 80.0 * (0.2126 * on.linear[i] + 0.7152 * on.linear[i + 1] + 0.0722 * on.linear[i + 2]);
					const double yOff = 80.0 * (0.2126 * off.linear[i] + 0.7152 * off.linear[i + 1] + 0.0722 * off.linear[i + 2]);
					peakOn = std::max(peakOn, yOn);
					peakOff = std::max(peakOff, yOff);
					if (yOff < 10.0) {
						darkOn += yOn;
						darkOff += yOff;
						nDark++;
					} else if (yOff < 200.0) {
						midOn += yOn;
						midOff += yOff;
						nMid++;
					}
				}
				darkOn /= std::max<size_t>(nDark, 1);
				darkOff /= std::max<size_t>(nDark, 1);
				midOn /= std::max<size_t>(nMid, 1);
				midOff /= std::max<size_t>(nMid, 1);
				const size_t n = on.linear.size() / 3;
				printf("   on screen    : shadows %.3f -> %.3f nits (%.1f%% of the picture), mid tones %.2f -> %.2f (%.1f%%),"
					" brightest %.1f -> %.1f\n", darkOff, darkOn, 100.0 * nDark / n, midOff, midOn, 100.0 * nMid / n, peakOff, peakOn);
				const HdrCurve::Values v = HdrCurve::Applied(g_filmHdrCurve, {}, sets.iHdrDisplayMaxNits, 100);
				if (v.liftEv100 > 0 && nDark && !(darkOn > darkOff)) {
					printf("   FAIL: the preset lifts the shadows, and they are no brighter\n");
					result.curveFailures++;
				}
				if (v.capNits && peakOn > v.capNits * 1.02) {
					printf("   FAIL: %.1f nits on the screen, over the cap of %d\n", peakOn, v.capNits);
					result.curveFailures++;
				}
				if (!v.liftEv100 && v.midGreyNits < HdrCurve::kMidNeutral && nMid && !(midOn < midOff)) {
					printf("   FAIL: the preset's mid grey darkens the mid tones, and they are no darker\n");
					result.curveFailures++;
				}
			} else {
				printf("   FAIL: the paused picture could not be read off the desktop with and without the curve\n");
				result.curveFailures++;
			}
		} else {
			printf("   on screen    : not measured (%s)\n", !bHdrOut ? "the picture leaves in SDR" : "an SDR desktop");
		}
	}
	// A snapshot (GetCurrentImage, the player's "save image") renders the picture again
	// into a target of its own, and puts the renderer back as it found it. Whether it
	// does is read on the screen: the same paused picture, statistics off, before the
	// first snapshot and after the last one.
	std::wstring screenBeforeGrab;
	const auto ReadPausedScreen = [&]() {
		SeekTo(pGraph, g_filmSeek);
		Pump(2500);
		SetForegroundWindow(hwnd);
		BringWindowToTop(hwnd);
		Pump(600);
		const CScreenWatch::Reading s = watch.Measure(hwnd);
		return s.ok
			? std::format(L"mean {:.4f}, p99 {:.4f}, peak {:.3f}, colour {:.4f}, past SDR white {:.2f}%",
				s.mean, s.p99, s.peak, s.colour, s.aboveWhite)
			: std::wstring(L"could not be read");
	};
	if (g_bAfterGrab && g_filmFile && watch.Ready()) {
		sets.bShowStats = false;
		pVR->SetSettings(sets);
		screenBeforeGrab = ReadPausedScreen();
	}
	if (g_bScalers || g_bChroma || g_filmFile) {
		// One picture with the statistics over it, for the look of the box.
		GrabDisplayed(pRenderer, result.statsPicture, result.pictureW, result.pictureH);
		// Then one without, which is what the configurations are compared on. The
		// back buffer of a flip-discard swap chain is not always the picture just
		// presented, so the same picture has to come back twice before it is taken.
		// With --asis nothing may be written to the filter, so whether the statistics
		// are drawn is the registry's business and both pictures are the same one.
		if (!g_bAsIs) {
			sets.bShowStats = false;
			pVR->SetSettings(sets);
		}
		Pump(800);
		std::vector<BYTE> previous;
		for (int attempt = 0; attempt < 8; attempt++) {
			GrabDisplayed(pRenderer, result.picture, result.pictureW, result.pictureH);
			if (!result.picture.empty() && result.picture == previous) {
				break;
			}
			previous = result.picture;
			Pump(250);
		}
		if (g_bLogo) {
			// The same picture with the logo left on, to set beside it.
			result.logoStatus = LogoStatus(pRenderer);
			result.logoStep = StepLine(text, L"Logo", &result.logoMs);
			sets.bHideLogo = false;
			pVR->SetSettings(sets);
			Pump(800);
			previous.clear();
			int w = 0, h = 0;
			for (int attempt = 0; attempt < 8; attempt++) {
				GrabDisplayed(pRenderer, result.logoShown, w, h);
				if (!result.logoShown.empty() && result.logoShown == previous) {
					break;
				}
				previous = result.logoShown;
				Pump(250);
			}
		}
	}
	if (g_bClean && !config.iDeblock && !config.iDeband) {
		result.changeFailures = ChangesUnderAPicture(pMC, pRenderer, pVR, sets);
	}
	if (!screenBeforeGrab.empty()) {
		// The pictures above are the back buffer as it is ("displayedImage"); a player's
		// "save image" asks IBasicVideo::GetCurrentImage instead, which renders the
		// picture again (GetCurentImage) and is the path that rebuilds the renderer's
		// HDR shaders around it.
		CComQIPtr<IBasicVideo> pBasicVideo(pRenderer.p);
		long imageSize = 0;
		HRESULT hrImage = pBasicVideo ? pBasicVideo->GetCurrentImage(&imageSize, nullptr) : E_NOINTERFACE;
		if (SUCCEEDED(hrImage) && imageSize > 0) {
			std::vector<BYTE> image(imageSize);
			hrImage = pBasicVideo->GetCurrentImage(&imageSize, reinterpret_cast<long*>(image.data()));
		}
		printf("   GetCurrentImage  : 0x%08lX, %ld bytes\n", hrImage, imageSize);
		const std::wstring after = ReadPausedScreen();
		wprintf(L"   before a snapshot: %s\n   after a snapshot : %s\n   %s\n", screenBeforeGrab.c_str(), after.c_str(),
			after == screenBeforeGrab ? L"the snapshot left the picture as it was" : L"FAIL: the picture changed after a snapshot");
		result.bSnapshotChanged = after != screenBeforeGrab;
	}
	if ((g_bAfterNR || g_bVPTurns) && watch.Ready() && !result.bSeekFailed) {
		// The same still under every run, as the desktop shows it. The filter's own
		// snapshot is drawn without the DLSS passes, so it would compare the runs on a
		// picture none of them put on the screen.
		SetForegroundWindow(hwnd);
		BringWindowToTop(hwnd);
		Pump(600);
		watch.m_bKeepLinear = g_bVPTurns;
		const CScreenWatch::Reading still = watch.Measure(hwnd);
		watch.m_bKeepLinear = false;
		if (still.ok) {
			result.stillCrop = still.crop;
			result.stillW = still.cropW;
			result.stillH = still.cropH;
			result.stillLinear = still.linear;
			result.stillMean = still.mean;
			result.stillP99 = still.p99;
			result.stillPeak = still.peak;
			result.stillColour = still.colour;
			result.stillAbove = still.aboveWhite;
			result.stillDetail = still.detail;
			result.stillFormat = watch.Format();
		}
	}

	// State changes while pictures are being held.
	const auto TimeCall = [&](auto&& call) {
		const ULONGLONG t0 = GetTickCount64();
		call();
		return (GetTickCount64() - t0) / 1000.0;
	};
	result.stopSeconds[0] = TimeCall([&] { pMC->Pause(); });
	Pump(700);
	result.stopSeconds[1] = TimeCall([&] { pMC->Run(); });
	Pump(1500);
	result.stopSeconds[2] = TimeCall([&] { pMC->Stop(); });
	Pump(200);

	pVW->put_Visible(OAFALSE);
	pVW->put_Owner(0);
	pGraph->RemoveFilter(pRenderer);
	pGraph->RemoveFilter(pSource);
	return result;
}

#include "parity_suite.inl"

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// The smallest site a property page accepts, to show one without registering the filter.
class CPageSite : public IPropertyPageSite
{
public:
	STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override
	{
		if (riid == IID_IUnknown || riid == IID_IPropertyPageSite) {
			*ppv = static_cast<IPropertyPageSite*>(this);
			return S_OK;
		}
		*ppv = nullptr;
		return E_NOINTERFACE;
	}
	STDMETHODIMP_(ULONG) AddRef() override { return 2; }  // lives on the stack
	STDMETHODIMP_(ULONG) Release() override { return 1; }
	STDMETHODIMP OnStatusChange(DWORD) override { return S_OK; }
	STDMETHODIMP GetLocaleID(LCID* pLocaleID) override { *pLocaleID = LOCALE_USER_DEFAULT; return S_OK; }
	STDMETHODIMP GetPageContainer(IUnknown** ppUnk) override { *ppUnk = nullptr; return E_NOTIMPL; }
	STDMETHODIMP TranslateAccelerator(MSG*) override { return S_FALSE; }
};

// What a window looks like, through PrintWindow: a property page is then checked from
// its picture rather than by eye.
static bool CaptureWindow(HWND hwnd, std::vector<BYTE>& bgra, int& w, int& h)
{
	RECT rc = {};
	if (!GetClientRect(hwnd, &rc) || rc.right <= 0 || rc.bottom <= 0) {
		return false;
	}
	w = rc.right;
	h = rc.bottom;

	const HDC hdcWindow = GetDC(hwnd);
	const HDC hdc = CreateCompatibleDC(hdcWindow);
	BITMAPINFO bi = {};
	bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	bi.bmiHeader.biWidth = w;
	bi.bmiHeader.biHeight = -h; // top-down
	bi.bmiHeader.biPlanes = 1;
	bi.bmiHeader.biBitCount = 32;
	bi.bmiHeader.biCompression = BI_RGB;
	void* bits = nullptr;
	const HBITMAP hbm = CreateDIBSection(hdcWindow, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
	bool ok = false;
	if (hbm && bits) {
		const HGDIOBJ prev = SelectObject(hdc, hbm);
		ok = PrintWindow(hwnd, hdc, PW_CLIENTONLY) != FALSE;
		GdiFlush();
		if (ok) {
			bgra.assign((const BYTE*)bits, (const BYTE*)bits + (size_t)w * h * 4);
		}
		SelectObject(hdc, prev);
	}
	if (hbm) {
		DeleteObject(hbm);
	}
	DeleteDC(hdc);
	ReleaseDC(hwnd, hdcWindow);
	return ok;
}

// --mainpage N: the filter's settings page in the window for N
// seconds, to look at -- the greying and the layout without going through a player.
// Which of the controls that grey each other are live, and how the two scaling lists
// were built. A picture of the page says nothing about either, and a control that is
// accepted but does nothing is exactly the fault worth catching.
// A control by id anywhere on the page: the sections are child dialogs of their
// own, so the control is a grandchild and GetDlgItem alone does not reach it.
static HWND FindItem(HWND hRoot, int id)
{
    if (HWND h = GetDlgItem(hRoot, id)) {
        return h;
    }
    for (HWND child = GetWindow(hRoot, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        if (HWND h = GetDlgItem(child, id)) {
            return h;
        }
    }
    return nullptr;
}

// --hover <id>, repeatable: what tip the page has ready for a control, and whether
// it actually comes up under the pointer. Worth a mode of its own because a tooltip
// that never appears compiles perfectly, and the ones that matter most sit on greyed
// controls -- which Windows gives no mouse at all, so a tool registered on the
// control itself can never fire for one.
static HWND FindTooltip(bool* pbVisible)
{
	struct Hunt { HWND found; } hunt = { nullptr };
	EnumThreadWindows(GetCurrentThreadId(), [](HWND hwnd, LPARAM param) -> BOOL {
		wchar_t cls[64] = {};
		GetClassNameW(hwnd, cls, (int)std::size(cls));
		if (!_wcsicmp(cls, TOOLTIPS_CLASSW)) {
			((Hunt*)param)->found = hwnd;
			return FALSE;
		}
		return TRUE;
	}, (LPARAM)&hunt);
	if (pbVisible) {
		*pbVisible = hunt.found && IsWindowVisible(hunt.found);
	}
	return hunt.found;
}

static void FirstLine(wchar_t* text)
{
	if (wchar_t* nl = wcschr(text, L'\n')) {
		*nl = 0;
	}
}

static void HoverControls(HWND hDlg, const std::vector<int>& ids)
{
	const HWND hTip = FindTooltip(nullptr);
	printf("\n-- the tips the page has ready\n");
	if (!hTip) {
		printf("   no tooltip window at all\n");
		return;
	}
	// There can be more than one on the thread: a combo box or a tab control may keep
	// its own, and the page's is the one with the tools in it.
	EnumThreadWindows(GetCurrentThreadId(), [](HWND hwnd, LPARAM) -> BOOL {
		wchar_t cls[64] = {};
		GetClassNameW(hwnd, cls, (int)std::size(cls));
		if (!_wcsicmp(cls, TOOLTIPS_CLASSW)) {
			printf("   tooltip %p: %d tools, owner %p\n", (void*)hwnd,
				(int)SendMessageW(hwnd, TTM_GETTOOLCOUNT, 0, 0),
				(void*)GetWindow(hwnd, GW_OWNER));
		}
		return TRUE;
	}, 0);

	for (const int id : ids) {
		const HWND h = FindItem(hDlg, id);
		if (!h) {
			printf("  %-5d not on the page\n", id);
			continue;
		}
		const HWND hParent = GetParent(h);
		RECT rc = {};
		GetWindowRect(h, &rc);
		POINT centre = { (rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2 };

		// What the control itself has, and what the dialog has over the same spot:
		// the second is the one a greyed control depends on.
		wchar_t onCtrl[1024] = {}, onDlg[1024] = {};
		POINT inCtrl = centre, inDlg = centre;
		ScreenToClient(h, &inCtrl);
		ScreenToClient(hParent, &inDlg);
		TTHITTESTINFOW hit = {};
		hit.ti.cbSize = sizeof(TOOLINFOW);
		hit.hwnd = h;
		hit.pt = inCtrl;
		hit.ti.lpszText = onCtrl;
		const bool bOnCtrl = SendMessageW(hTip, TTM_HITTESTW, 0, (LPARAM)&hit) != 0;
		TTHITTESTINFOW hit2 = {};
		hit2.ti.cbSize = sizeof(TOOLINFOW);
		hit2.hwnd = hParent;
		hit2.pt = inDlg;
		hit2.ti.lpszText = onDlg;
		const bool bOnDlg = SendMessageW(hTip, TTM_HITTESTW, 0, (LPARAM)&hit2) != 0;
		FirstLine(onCtrl);
		FirstLine(onDlg);

		// And then for real, with the pointer, which is the only thing the user does.
		SetCursorPos(centre.x, centre.y);
		Pump(1200);
		bool bUp = false;
		wchar_t shown[1024] = {};
		if (const HWND hNow = FindTooltip(&bUp)) {
			GetWindowTextW(hNow, shown, (int)std::size(shown));
		}
		FirstLine(shown);
		SetCursorPos(rc.left - 60, rc.top - 60);
		Pump(500);

		wprintf(L"  %-5d %-7s on the control: %-3s  on the dialog: %-3s  came up: %s\n",
			id, IsWindowEnabled(h) ? L"live" : L"GREYED",
			bOnCtrl ? L"yes" : L"no", bOnDlg ? L"yes" : L"no",
			bUp ? shown : L"(nothing)");
	}
}

static void DumpPageState(HWND hwnd, const char* when)
{
    const HWND hDlg = GetWindow(hwnd, GW_CHILD);
    if (!hDlg) {
        return;
    }
    printf("\n-- the page %s\n", when);
    for (const auto& c : { std::pair{ 1025, "Use for resizing" },
                           std::pair{ 1048, "Request Super Resolution" },
                           std::pair{ 1249, "Replace VP chroma upsampling" },
                           std::pair{ 1045, "Chroma upsampling list" },
                           std::pair{ 1042, "Upscaling list" },
                           std::pair{ 1043, "Downscaling list" },
                           std::pair{ 1251, "Sharpening list" },
                           std::pair{ 1253, "Sharpening intensity" },
                           std::pair{ 1200, "DLSS 5 NR enable" } }) {
        const HWND h = FindItem(hDlg, c.first);
        if (!h) {
            printf("  %-30s (not on this page)\n", c.second);
            continue;
        }
        const bool bCheck = (SendMessageW(h, WM_GETDLGCODE, 0, 0) & DLGC_BUTTON) != 0;
        printf("  %-30s %-7s%s\n", c.second, IsWindowEnabled(h) ? "live" : "GREYED",
            bCheck ? (SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED ? ", ticked" : ", unticked") : "");
    }
    for (const auto& list : { std::pair{ 1045, "Chroma upsampling" }, std::pair{ 1042, "Upscaling" }, std::pair{ 1043, "Downscaling" } }) {
        const HWND hCombo = FindItem(hDlg, list.first);
        if (!hCombo) {
            continue;
        }
        const LRESULT count = SendMessageW(hCombo, CB_GETCOUNT, 0, 0);
        const LRESULT current = SendMessageW(hCombo, CB_GETCURSEL, 0, 0);
        printf("%s, best first:\n", list.second);
        for (LRESULT i = 0; i < count; i++) {
            wchar_t text[64] = {};
            SendMessageW(hCombo, CB_GETLBTEXT, i, (LPARAM)text);
            wprintf(L"  %2d  %-20s value %2d%s\n", (int)i, text,
                (int)SendMessageW(hCombo, CB_GETITEMDATA, i, 0), i == current ? L"   <- selected" : L"");
        }
    }
    fflush(stdout);
}


// --frame N: the page through OleCreatePropertyFrame, which is how a player puts
// it up -- not through Activate, which is how everything above does. The two are
// not the same host, and a page can look right in one and wrong in the other.
//
// The frame creates the page by its class id, so COM has to be able to find the
// build under test. Registering it for this user alone needs no administrator and
// is undone on the way out.
static const wchar_t* const kPageClsidKey =
	L"Software\\Classes\\CLSID\\{B6F4E8A2-3C71-4D59-9E80-1F2A7C4B5D63}";

static bool RegisterPageForThisUser(const std::wstring& axPath)
{
	const std::wstring inproc = std::wstring(kPageClsidKey) + L"\\InprocServer32";
	if (RegSetKeyValueW(HKEY_CURRENT_USER, kPageClsidKey, nullptr, REG_SZ,
			L"MPCVR settings page (test)", (DWORD)(sizeof(wchar_t) * 27)) != ERROR_SUCCESS) {
		return false;
	}
	if (RegSetKeyValueW(HKEY_CURRENT_USER, inproc.c_str(), nullptr, REG_SZ,
			axPath.c_str(), (DWORD)((axPath.size() + 1) * sizeof(wchar_t))) != ERROR_SUCCESS) {
		return false;
	}
	return RegSetKeyValueW(HKEY_CURRENT_USER, inproc.c_str(), L"ThreadingModel", REG_SZ,
		L"Both", (DWORD)(5 * sizeof(wchar_t))) == ERROR_SUCCESS;
}

static void UnregisterPageForThisUser()
{
	const std::wstring inproc = std::wstring(kPageClsidKey) + L"\\InprocServer32";
	RegDeleteKeyW(HKEY_CURRENT_USER, inproc.c_str());
	RegDeleteKeyW(HKEY_CURRENT_USER, kPageClsidKey);
}

struct FrameHunt {
	DWORD pid;
	HWND skip;
	HWND found;
};

static BOOL CALLBACK FindFrameWindow(HWND hwnd, LPARAM param)
{
	auto* hunt = (FrameHunt*)param;
	DWORD pid = 0;
	GetWindowThreadProcessId(hwnd, &pid);
	if (pid == hunt->pid && hwnd != hunt->skip && IsWindowVisible(hwnd) && !GetParent(hwnd)) {
		hunt->found = hwnd;
		return FALSE;
	}
	return TRUE;
}

// --themed: a player that paints the property sheet it put the page in. MPC-HC does
// this: it takes the window procedure of every label, check box and list, and from
// then on they paint their own background and ignore whatever the dialog answers to
// WM_CTLCOLORSTATIC. The colours below were read off a user's screenshot, so this is
// what that player really does and not a guess at it.
//
// The page no longer argues with any of that -- it is drawn in the system's own
// furniture now, and a player that recolours the system is welcome to recolour it.
// What this checks is that the page still reads and still works underneath: the
// picture it leaves behind is the evidence.
static const COLORREF kPlayerBack = RGB(25, 25, 25);
static const COLORREF kPlayerText = RGB(220, 220, 220);
static const COLORREF kPlayerSel  = RGB(119, 119, 119);
static std::map<HWND, WNDPROC> g_taken;

static LRESULT CALLBACK PlayerPaintProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	const auto it = g_taken.find(hWnd);
	const WNDPROC prev = (it == g_taken.end()) ? nullptr : it->second;
	if (uMsg == WM_ERASEBKGND) {
		return 1;
	}
	if (uMsg == WM_PAINT) {
		PAINTSTRUCT ps = {};
		HDC hdc = BeginPaint(hWnd, &ps);
		RECT rc = {};
		GetClientRect(hWnd, &rc);
		HBRUSH hbr = CreateSolidBrush(kPlayerBack);
		FillRect(hdc, &rc, hbr);
		DeleteObject(hbr);
		wchar_t cls[32] = {};
		GetClassNameW(hWnd, cls, (int)std::size(cls));
		SetBkMode(hdc, TRANSPARENT);
		SetTextColor(hdc, kPlayerText);
		HGDIOBJ old = nullptr;
		if (HFONT hf = (HFONT)SendMessageW(hWnd, WM_GETFONT, 0, 0)) {
			old = SelectObject(hdc, hf);
		}
		if (!_wcsicmp(cls, L"ListBox")) {
			const int count = (int)SendMessageW(hWnd, LB_GETCOUNT, 0, 0);
			const int sel = (int)SendMessageW(hWnd, LB_GETCURSEL, 0, 0);
			for (int i = 0; i < count; i++) {
				RECT item = {};
				SendMessageW(hWnd, LB_GETITEMRECT, i, (LPARAM)&item);
				if (i == sel) {
					HBRUSH hs = CreateSolidBrush(kPlayerSel);
					FillRect(hdc, &item, hs);
					DeleteObject(hs);
				}
				wchar_t name[64] = {};
				SendMessageW(hWnd, LB_GETTEXT, i, (LPARAM)name);
				item.left += 6;
				DrawTextW(hdc, name, -1, &item, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
			}
		} else {
			wchar_t text[512] = {};
			GetWindowTextW(hWnd, text, (int)std::size(text));
			RECT rcText = rc;
			if (!_wcsicmp(cls, L"Button")) {
				rcText.left += 18;   // where a plain check box leaves its label
				const RECT box = { rc.left + 2, rc.top + 2, rc.left + 14, rc.top + 14 };
				FrameRect(hdc, &box, (HBRUSH)GetStockObject(GRAY_BRUSH));
			}
			DrawTextW(hdc, text, -1, &rcText, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
		}
		if (old) {
			SelectObject(hdc, old);
		}
		EndPaint(hWnd, &ps);
		return 0;
	}
	return prev ? CallWindowProcW(prev, hWnd, uMsg, wParam, lParam)
	            : DefWindowProcW(hWnd, uMsg, wParam, lParam);
}

static BOOL CALLBACK TakeOverOne(HWND hwnd, LPARAM)
{
	wchar_t cls[32] = {};
	GetClassNameW(hwnd, cls, (int)std::size(cls));
	const bool bCheck = !_wcsicmp(cls, L"Button")
		&& (GetWindowLongW(hwnd, GWL_STYLE) & BS_TYPEMASK) == BS_AUTOCHECKBOX;
	if (!_wcsicmp(cls, L"Static") || !_wcsicmp(cls, L"ListBox") || bCheck) {
		const auto prev = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)PlayerPaintProc);
		if (prev != PlayerPaintProc) {
			g_taken[hwnd] = prev;
		}
	}
	EnumChildWindows(hwnd, TakeOverOne, 0);
	return TRUE;
}

static int StillTheirs()
{
	int held = 0;
	for (const auto& it : g_taken) {
		if ((WNDPROC)GetWindowLongPtrW(it.first, GWLP_WNDPROC) == PlayerPaintProc) {
			held++;
		}
	}
	return held;
}

// The window procedure is the whole of it: a picture can be argued with, and a
// control whose procedure belongs to the player paints what the player says.
static void PaintLikeAPlayer(HWND frame)
{
	EnumChildWindows(frame, TakeOverOne, 0);
	printf("a player took %d controls over, and holds %d of them\n",
		(int)g_taken.size(), StillTheirs());
}

// settleMs is how long the page is given before the shutter. The first picture
// wants less than the page's own half-second look, or it photographs the recovery
// instead of the thing it was meant to catch.
static void ShootFrame(HWND frame, const std::wstring& path, int settleMs = 700)
{
	RedrawWindow(frame, nullptr, nullptr,
		RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
	Sleep(settleMs);
	std::vector<BYTE> shot;
	int w = 0, h = 0;
	if (CaptureWindow(frame, shot, w, h)) {
		SaveBmp(path, shot, w, h);
		wprintf(L"picture: %s\n", path.c_str());
	}
}

static int ShowPropertyFrame(HMODULE hFilter, HWND hwndOurs, int seconds, const std::wstring& axPath)
{
	if (!RegisterPageForThisUser(axPath)) {
		printf("could not register the page for this user\n");
		return 1;
	}

	using PFN_DllGetClassObject = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*);
	const auto pfnGetClassObject = (PFN_DllGetClassObject)GetProcAddress(hFilter, "DllGetClassObject");
	CComPtr<IClassFactory> pFactory;
	CComPtr<IBaseFilter> pRenderer;
	if (!pfnGetClassObject
			|| FAILED(pfnGetClassObject(CLSID_MpcVideoRenderer, IID_IClassFactory, (LPVOID*)&pFactory))
			|| FAILED(pFactory->CreateInstance(nullptr, IID_IBaseFilter, (void**)&pRenderer))) {
		printf("the renderer could not be created\n");
		UnregisterPageForThisUser();
		return 1;
	}

	static const CLSID clsidPage = { 0xB6F4E8A2, 0x3C71, 0x4D59, { 0x9E, 0x80, 0x1F, 0x2A, 0x7C, 0x4B, 0x5D, 0x63 } };
	CComPtr<IUnknown> pUnk;
	pRenderer->QueryInterface(IID_PPV_ARGS(&pUnk));
	IUnknown* objects[] = { pUnk.p };

	wchar_t exe[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	const std::wstring dir = std::wstring(exe).substr(0, std::wstring(exe).find_last_of(L'\\'));

	// The frame runs its own loop, so the picture has to be taken from beside it.
	std::thread shooter([&] {
		Sleep(seconds * 1000);
		FrameHunt hunt = { GetCurrentProcessId(), hwndOurs, nullptr };
		EnumWindows(FindFrameWindow, (LPARAM)&hunt);
		if (hunt.found) {
			if (g_bThemedHost) {
				PaintLikeAPlayer(hunt.found);
				ShootFrame(hunt.found, dir + L"\\propframe_themed.bmp");
			} else {
				ShootFrame(hunt.found, dir + L"\\propframe.bmp");
			}
			// What the page really built, read from outside it.
			if (const HWND hPage = GetWindow(hunt.found, GW_CHILD)) {
				DumpPageState(hunt.found, "in the frame");
			}
			PostMessageW(hunt.found, WM_CLOSE, 0, 0);
		} else {
			printf("the frame window was not found\n");
		}
	});

	const HRESULT hr = OleCreatePropertyFrame(nullptr, 0, 0, L"MPC Video Renderer",
		1, objects, 1, (CLSID*)&clsidPage, 0, 0, nullptr);
	printf("OleCreatePropertyFrame returned 0x%08X\n", (unsigned)hr);
	shooter.join();
	UnregisterPageForThisUser();
	return 0;
}

// Its picture is saved next to the program as proppage.bmp.
static int ShowPropertyPage(HMODULE hFilter, HWND hwnd, int seconds, REFCLSID clsidPage,
	const std::vector<int>& clicks = {})
{
	using PFN_DllGetClassObject = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*);
	const auto pfnGetClassObject = (PFN_DllGetClassObject)GetProcAddress(hFilter, "DllGetClassObject");
	CComPtr<IClassFactory> pRendererFactory, pPageFactory;
	CComPtr<IBaseFilter> pRenderer;
	CComPtr<IPropertyPage> pPage;
	if (!pfnGetClassObject
			|| FAILED(pfnGetClassObject(CLSID_MpcVideoRenderer, IID_IClassFactory, (LPVOID*)&pRendererFactory))
			|| FAILED(pRendererFactory->CreateInstance(nullptr, IID_IBaseFilter, (void**)&pRenderer))
			|| FAILED(pfnGetClassObject(clsidPage, IID_IClassFactory, (LPVOID*)&pPageFactory))
			|| FAILED(pPageFactory->CreateInstance(nullptr, IID_IPropertyPage, (void**)&pPage))) {
		printf("the property page could not be created\n");
		return 1;
	}
	CPageSite site;
	pPage->SetPageSite(&site);
	IUnknown* objects[] = { pRenderer.p };
	pPage->SetObjects(1, objects);
	PROPPAGEINFO info = { sizeof(info) };
	pPage->GetPageInfo(&info);
	CoTaskMemFree(info.pszTitle);
	CoTaskMemFree(info.pszDocString);
	CoTaskMemFree(info.pszHelpFile);

	RECT rc = { 0, 0, info.size.cx, info.size.cy };
	AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
	SetWindowPos(hwnd, nullptr, 20, 20, rc.right - rc.left, rc.bottom - rc.top, SWP_NOZORDER);
	RECT page = { 0, 0, info.size.cx, info.size.cy };
	pPage->Activate(hwnd, &page, FALSE);
	pPage->Show(SW_SHOW);
	if (const HWND hDlg = GetWindow(hwnd, GW_CHILD)) {
		if (const HWND hTabs = GetDlgItem(hDlg, 1254)) {   // IDC_SECTION_TABS
			if (g_pageSection >= 0) {
				TabCtrl_SetCurSel(hTabs, g_pageSection);
				// SetCurSel does not notify, so the page is told the way a click
				// would have told it.
				NMHDR nm = { hTabs, 1254, (UINT)TCN_SELCHANGE };
				SendMessageW(hDlg, WM_NOTIFY, 1254, (LPARAM)&nm);
			}
			// Without --section, say which one the page chose for itself: it is
			// supposed to come back where it was last left.
			const int at = TabCtrl_GetCurSel(hTabs);
			wchar_t name[64] = {};
			if (at >= 0) {
				TCITEMW item = {};
				item.mask = TCIF_TEXT;
				item.pszText = name;
				item.cchTextMax = (int)std::size(name);
				TabCtrl_GetItem(hTabs, at, &item);
			}
			wprintf(L"section %d: %s\n", at, name);
		}
	}
	if (!g_hoverIds.empty()) {
		if (const HWND hDlg = GetWindow(hwnd, GW_CHILD)) {
			SetForegroundWindow(hwnd);
			Pump(300);
			HoverControls(hDlg, g_hoverIds);
		}
	}
	printf("property page %ldx%ld shown for %d s\n", info.size.cx, info.size.cy, seconds);
	fflush(stdout);
	Pump(700);
	wchar_t exe[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	const std::wstring dir = std::wstring(exe).substr(0, std::wstring(exe).find_last_of(L'\\'));
	const auto Shoot = [&](const wchar_t* name) {
		std::vector<BYTE> shot;
		int shotW = 0, shotH = 0;
		if (CaptureWindow(hwnd, shot, shotW, shotH)) {
			const std::wstring path = dir + L"\\" + name;
			SaveBmp(path, shot, shotW, shotH);
			wprintf(L"picture: %s\n", path.c_str());
		}
	};
	Shoot(L"proppage.bmp");

	DumpPageState(hwnd, "as it opens");

	// Tick a box and take the page again: how the greying answers, without a player.
	// Several boxes in turn, since a greying rule usually takes more than one of them
	// to show itself: --click 1025 --click 1249 ticks the resizing box, then the chroma
	// one, and the page is read out after each.
	for (const int clickId : clicks) {
		const HWND hDlg = GetWindow(hwnd, GW_CHILD);
		const HWND hControl = hDlg ? FindItem(hDlg, clickId) : nullptr;
		if (hControl) {
			const HWND hOwner = GetParent(hControl);
			SendMessageW(hControl, BM_SETCHECK,
				SendMessageW(hControl, BM_GETCHECK, 0, 0) == BST_CHECKED ? BST_UNCHECKED : BST_CHECKED, 0);
			SendMessageW(hOwner, WM_COMMAND, MAKEWPARAM(clickId, BN_CLICKED), (LPARAM)hControl);
			Pump(900);
			Shoot(L"proppage_clicked.bmp");
			char what[64] = {};
			sprintf_s(what, "after clicking %d", clickId);
			DumpPageState(hwnd, what);
		} else {
			printf("control %d not found\n", clickId);
		}
	}
	// --apply: press Apply as the frame would, so the whole write-back path is
	// exercised and the registry can be compared before and after.
	if (g_bPageApply) {
		const HRESULT hr = pPage->Apply();
		printf("Apply returned 0x%08X, the page says it is %s\n", (unsigned)hr,
			pPage->IsPageDirty() == S_OK ? "still dirty" : "clean");
		Pump(300);
	}

	// --typenits: the display's peak typed into the HDR curve's box, as a user would, which
	// must be written into the HDR tab's Nits, the one setting both stand for; and the roll-off's
	// start the curve's tab then shows, which a preset scales by it. Dark and bright is chosen
	// first, as a user would: the preset the registry holds may be Custom, which nothing scales.
	// Typed only: the page is closed without Apply, and nothing reaches the registry.
	int failures = 0;
	if (g_typeNits > 0) {
		const HWND hDlg = GetWindow(hwnd, GW_CHILD);
		const HWND hCurveNits = hDlg ? FindItem(hDlg, 1294) : nullptr;   // IDC_HDRCURVE_NITS
		const HWND hHdrNits = hDlg ? FindItem(hDlg, 1003) : nullptr;     // IDC_EDIT_DISPLAYMAX
		const HWND hStart = hDlg ? FindItem(hDlg, 1398) : nullptr;       // IDC_HDRCURVE_START
		const HWND hPreset = hDlg ? FindItem(hDlg, 1392) : nullptr;      // IDC_HDRCURVE_PRESET
		int item = -1;
		if (hPreset) {
			const int count = (int)SendMessageW(hPreset, CB_GETCOUNT, 0, 0);
			for (int i = 0; i < count && item < 0; i++) {
				if ((int)SendMessageW(hPreset, CB_GETITEMDATA, i, 0) == HdrCurve::DarkAndBright) {
					item = i;
				}
			}
		}
		if (!hCurveNits || !hHdrNits || !hStart || item < 0) {
			printf("FAIL: the display peak boxes, or Dark and bright, are not on the page\n");
			failures++;
		} else {
			SendMessageW(hPreset, CB_SETCURSEL, item, 0);
			SendMessageW(GetParent(hPreset), WM_COMMAND, MAKEWPARAM(1392, CBN_SELCHANGE), (LPARAM)hPreset);
			Pump(100);
			wchar_t nits[16] = {}, before[16] = {}, typed[16] = {}, mirrored[16] = {}, start[16] = {};
			GetWindowTextW(hCurveNits, nits, (int)std::size(nits));
			GetWindowTextW(hStart, before, (int)std::size(before));
			SetWindowTextW(hCurveNits, std::to_wstring(g_typeNits).c_str());
			Pump(200);
			GetWindowTextW(hCurveNits, typed, (int)std::size(typed));
			GetWindowTextW(hHdrNits, mirrored, (int)std::size(mirrored));
			GetWindowTextW(hStart, start, (int)std::size(start));
			const HdrCurve::Values preset = HdrCurve::PresetValues(HdrCurve::DarkAndBright);
			const int wantBefore = HdrCurve::ForDisplay(preset, _wtoi(nits)).startNits;
			const int want = HdrCurve::ForDisplay(preset, g_typeNits).startNits;
			wprintf(L"display peak typed %s on the HDR curve tab: the HDR tab's Nits says %s; "
				L"Dark and bright's roll-off from %s, was %s at %s nits\n", typed, mirrored, start, before, nits);
			if (wcscmp(typed, mirrored)) {
				printf("FAIL: the HDR tab's Nits did not follow the HDR curve's\n");
				failures++;
			}
			if (_wtoi(before) != wantBefore || _wtoi(start) != want) {
				printf("FAIL: the roll-off shown is not the preset's on this display: %d then %d wanted\n",
					wantBefore, want);
				failures++;
			}
		}
	}

	Pump(std::max(0, seconds * 1000 - 1000));

	pPage->Deactivate();
	pPage->SetObjects(0, nullptr);
	pPage->SetPageSite(nullptr);
	if (g_typeNits > 0) {
		printf("%d failure(s)\n", failures);
	}
	return failures ? 1 : 0;
}

// --clean: the displayed picture's luma against the clean picture's, and how much of the
// codec's grid is left in it: the steps across the 8-pixel grid against the steps
// elsewhere, both ways, as dlssnr_harness --tclean has it (1.00: no blocks at all).
struct CleanMetrics {
	double psnr = 0;
	double block = 0;
};

// The mean length of the luma's gradient over the picture, central differences, the frame's
// two outer pixels left out: what a sharpener raises, the measure its levels are set on.
static double MeanLumaGradient(const std::vector<BYTE>& bgra, int w, int h)
{
	if (w < 5 || h < 5 || bgra.size() < (size_t)w * h * 4) {
		return 0;
	}
	std::vector<float> y((size_t)w * h);
	for (size_t i = 0; i < y.size(); i++) {
		const BYTE* p = &bgra[i * 4];
		y[i] = (0.0722f * p[0] + 0.7152f * p[1] + 0.2126f * p[2]) / 255.0f;
	}
	double sum = 0;
	for (int yy = 2; yy < h - 2; yy++) {
		for (int x = 2; x < w - 2; x++) {
			const size_t i = (size_t)yy * w + x;
			const double gx = 0.5 * (y[i + 1] - y[i - 1]);
			const double gy = 0.5 * (y[i + w] - y[i - w]);
			sum += std::sqrt(gx * gx + gy * gy);
		}
	}
	return sum / ((double)(w - 4) * (h - 4));
}

static CleanMetrics ScoreClean(const std::vector<BYTE>& test, const std::vector<BYTE>& ref, int w, int h)
{
	auto luma = [](const BYTE* p) { return (0.2126 * p[2] + 0.7152 * p[1] + 0.0722 * p[0]) / 255.0; };
	std::vector<double> y((size_t)w * h);
	double se = 0;
	for (size_t i = 0; i < y.size(); i++) {
		y[i] = luma(&test[4 * i]);
		const double d = y[i] - luma(&ref[4 * i]);
		se += d * d;
	}
	CleanMetrics m;
	m.psnr = se > 0 ? 10.0 * std::log10(y.size() / se) : 99.0;
	double on[2] = {}, off[2] = {};
	long long nOn[2] = {}, nOff[2] = {};
	for (int j = 0; j < h; j++) {
		for (int i = 0; i < w; i++) {
			const double v = y[(size_t)j * w + i];
			if (i > 0) {
				const double s = std::abs(v - y[(size_t)j * w + i - 1]);
				if ((i & 7) == 0) { on[0] += s; nOn[0]++; } else { off[0] += s; nOff[0]++; }
			}
			if (j > 0) {
				const double s = std::abs(v - y[(size_t)(j - 1) * w + i]);
				if ((j & 7) == 0) { on[1] += s; nOn[1]++; } else { off[1] += s; nOff[1]++; }
			}
		}
	}
	for (int k = 0; k < 2; k++) {
		m.block += (nOn[k] && nOff[k] && off[k] > 0) ? 0.5 * (on[k] / nOn[k]) / (off[k] / nOff[k]) : 0;
	}
	return m;
}

// What one displayed picture keeps of the 4:4:4 one, chroma first: the luma is the
// same in both, so what differs is what the upsampler made of Cb and Cr.
struct ChromaMetrics {
	double psnrRgb = 0;
	double psnrChroma = 0; // Cb and Cr, from the displayed pixels
	double psnrEdges = 0;  // the same where the luma has edges, where bleeding shows
	double offsetCb = 0;   // a constant shift of the colour, in 8-bit levels
	double offsetCr = 0;
};

static ChromaMetrics ScoreChroma(const std::vector<BYTE>& test, const std::vector<BYTE>& ref, int w, int h)
{
	const auto Chroma = [](const BYTE* p, double& y, double& cb, double& cr) {
		const double r = p[2] / 255.0, g = p[1] / 255.0, b = p[0] / 255.0;
		y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
		cb = (b - y) / 1.8556;
		cr = (r - y) / 1.5748;
	};
	double seRgb = 0, seChroma = 0, seEdges = 0, sumCb = 0, sumCr = 0;
	size_t edges = 0;
	const size_t n = (size_t)w * h;
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			const size_t i = ((size_t)y * w + x) * 4;
			double ty, tcb, tcr, ry, rcb, rcr;
			Chroma(&test[i], ty, tcb, tcr);
			Chroma(&ref[i], ry, rcb, rcr);
			for (int k = 0; k < 3; k++) {
				const double d = (test[i + k] - ref[i + k]) / 255.0;
				seRgb += d * d;
			}
			const double dcb = tcb - rcb, dcr = tcr - rcr;
			seChroma += dcb * dcb + dcr * dcr;
			sumCb += dcb;
			sumCr += dcr;
			// An edge of the luma next door: chroma errors show as bleeding there.
			const size_t right = ((size_t)y * w + std::min(x + 1, w - 1)) * 4;
			const size_t below = ((size_t)std::min(y + 1, h - 1) * w + x) * 4;
			double ny, ncb, ncr, by, bcb, bcr;
			Chroma(&ref[right], ny, ncb, ncr);
			Chroma(&ref[below], by, bcb, bcr);
			if (std::abs(ny - ry) + std::abs(by - ry) > 0.05) {
				seEdges += dcb * dcb + dcr * dcr;
				edges++;
			}
		}
	}
	const auto Psnr = [](double mse) { return mse > 0 ? 10.0 * std::log10(1.0 / mse) : 99.0; };
	ChromaMetrics m;
	m.psnrRgb = Psnr(seRgb / (3.0 * n));
	m.psnrChroma = Psnr(seChroma / (2.0 * n));
	m.psnrEdges = edges ? Psnr(seEdges / (2.0 * edges)) : 99.0;
	m.offsetCb = 255.0 * sumCb / n;
	m.offsetCr = 255.0 * sumCr / n;
	return m;
}

#include "d3d11_source.inl"
#include "toggle_suite.inl"
#include "rotation_suite.inl"

int wmain(int argc, wchar_t* argv[])
{
	// Declared before any window exists, because that is the only time it counts --
	// and without it the desktop duplication will not hand over anything but 8 bits,
	// which on an HDR desktop is a tone-mapped copy and not what is on the screen.
	if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
		using PFN = HANDLE (WINAPI*)(HANDLE);
		if (auto set = (PFN)GetProcAddress(user32, "SetProcessDpiAwarenessContext")) {
			set((HANDLE)-4);  // per-monitor aware, v2
		}
	}
	setvbuf(stdout, nullptr, _IONBF, 0); // so a crash keeps what was already reported

	int seconds = 20;
	int only = -1;
	int pageSeconds = 0;
	std::vector<int> clickControls; // --click N, repeatable: boxes to tick once the page is up
	const wchar_t* chromaFile = nullptr; // --chroma <file>: the picture to measure on
	const wchar_t* parityFolder = nullptr; // --parity <folder>: parity_suite.inl, with --chroma's picture
	const wchar_t* filterFile = nullptr; // --filter <path>: another build of the x64 filter, to compare with
	SIZE source = { 800, 450 };
	SIZE window = { 1280, 720 };
	for (int i = 1; i + 1 < argc; i++) {
		if (!wcscmp(argv[i], L"--seconds")) {
			seconds = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--size")) {
			swscanf_s(argv[i + 1], L"%dx%d", &source.cx, &source.cy);
		} else if (!wcscmp(argv[i], L"--window")) {
			swscanf_s(argv[i + 1], L"%dx%d", &window.cx, &window.cy);
		} else if (!wcscmp(argv[i], L"--fps")) {
			g_frameDuration = (REFERENCE_TIME)std::llround(10000000.0 / _wtof(argv[i + 1]));
		} else if (!wcscmp(argv[i], L"--only")) {
			only = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--frame")) {
			g_frameSeconds = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--section")) {
			g_pageSection = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--hz")) {
			g_hz = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--playerhz")) {
			g_playerHz = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--small")) {
			g_smallUpscaling = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--delay")) {
			g_videoDelay = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--delayto")) {
			g_videoDelayTo = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--nrscale")) {
			g_nrScale = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--nrscaleto")) {
			g_nrScaleTo = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--hover")) {
			g_hoverIds.push_back(_wtoi(argv[i + 1]));
		} else if (!wcscmp(argv[i], L"--typenits")) {
			g_typeNits = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--click")) {
			clickControls.push_back(_wtoi(argv[i + 1]));
		} else if (!wcscmp(argv[i], L"--parity")) {
			parityFolder = argv[i + 1];
		} else if (!wcscmp(argv[i], L"--filter")) {
			filterFile = argv[i + 1];
		} else if (!wcscmp(argv[i], L"--file")) {
			g_filmFile = argv[i + 1];
		} else if (!wcscmp(argv[i], L"--seek")) {
			g_filmSeek = _wtof(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--seektime")) {
			g_seekTime = std::clamp(_wtoi(argv[i + 1]), 1, 64);
		} else if (!wcscmp(argv[i], L"--rtxhdr")) {
			g_filmRtxHdr = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--hdrcurve")) {
			g_filmHdrCurve = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--superres")) {
			g_filmSuperRes = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--prepass")) {
			g_filmPrepass = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--hdrout")) {
			g_filmHdrOut = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--vpscale")) {
			g_filmVPScale = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--stats")) {
			g_filmStats = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--hdrtm")) {
			g_filmHdrTm = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--measurepeak")) {
			g_filmMeasurePeak = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--dovitm")) {
			g_filmDoviTm = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--sdrtm")) {
			g_filmSdrTm = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--peakcuts")) {
			g_filmPeakCuts = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--framegen") && i + 1 < argc) {
			g_filmFrameGen = std::clamp(_wtoi(argv[i + 1]), 0, FRAMEGEN_COUNT - 1);
		} else if (!wcscmp(argv[i], L"--fgtargetto") && i + 1 < argc) {
			g_filmFrameGenTargetTo = std::clamp(_wtoi(argv[i + 1]), 0, FRAMEGEN_TARGET_MAX);
		} else if (!wcscmp(argv[i], L"--framegento") && i + 1 < argc) {
			g_filmFrameGenTo = std::clamp(_wtoi(argv[i + 1]), 0, FRAMEGEN_COUNT - 1);
		} else if (!wcscmp(argv[i], L"--fgtarget") && i + 1 < argc) {
			g_filmFrameGenTarget = std::clamp(_wtoi(argv[i + 1]), 0, FRAMEGEN_TARGET_MAX);
		} else if (!wcscmp(argv[i], L"--vfgquality") && i + 1 < argc) {
			g_filmVfgQuality = std::clamp(_wtoi(argv[i + 1]), 0, FRAMEGEN_VFG_COUNT - 1);
		} else if (!wcscmp(argv[i], L"--motionsr") && i + 1 < argc) {
			g_filmMotionSR = std::clamp(_wtoi(argv[i + 1]), 0, MOTION_VEC_COUNT - 1);
		} else if (!wcscmp(argv[i], L"--motionnr") && i + 1 < argc) {
			g_filmMotionNR = std::clamp(_wtoi(argv[i + 1]), 0, MOTION_VEC_COUNT - 1);
		} else if (!wcscmp(argv[i], L"--motiondlaa") && i + 1 < argc) {
			g_filmMotionDlaa = std::clamp(_wtoi(argv[i + 1]), 0, MOTION_VEC_COUNT - 1);
		} else if (!wcscmp(argv[i], L"--motionmade") && i + 1 < argc) {
			g_filmMotionMade = std::clamp(_wtoi(argv[i + 1]), 0, MOTION_MADE_COUNT - 1);
		} else if (!wcscmp(argv[i], L"--edgeaegishalf") && i + 1 < argc) {
			g_filmEdgeAegisHalf = std::clamp(_wtoi(argv[i + 1]), 0, 1);
		} else if (!wcscmp(argv[i], L"--flowdivider") && i + 1 < argc) {
			g_filmFlowDivider = std::clamp(_wtoi(argv[i + 1]), 0, DLSSNR_FLOW_LAST);
		} else if (!wcscmp(argv[i], L"--nrstab") && i + 1 < argc) {
			g_filmNRStab = std::clamp(_wtoi(argv[i + 1]), 0, DLSSNR_STAB_MAX);
		} else if (!wcscmp(argv[i], L"--cadence")) {
			g_filmCadence = std::clamp(_wtoi(argv[i + 1]), 0, CADENCE_SLIPS_COUNT - 1);
		} else if (!wcscmp(argv[i], L"--tosdr")) {
			g_filmToSdr = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--prefdovi")) {
			g_filmPreferDovi = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--chroma") || !wcscmp(argv[i], L"--chroma10")
				|| !wcscmp(argv[i], L"--clean") || !wcscmp(argv[i], L"--clean10")) {
			g_bChroma = true;
			g_bChroma10 = !wcscmp(argv[i], L"--chroma10") || !wcscmp(argv[i], L"--clean10");
			g_bClean = !wcsncmp(argv[i], L"--clean", 7);
			chromaFile = argv[i + 1];
		} else if ((!wcscmp(argv[i], L"--rotate") || !wcscmp(argv[i], L"--rotate10")) && i + 1 < argc) {
			g_bChroma = g_bRotate = true;
			g_bChroma10 = !wcscmp(argv[i], L"--rotate10");
			chromaFile = argv[i + 1];
		} else if (!wcscmp(argv[i], L"--deblock")) {
			g_filmDeblock = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--spp")) {
			g_filmDeblockMethod = DEBLOCK_SPP;
		} else if (!wcscmp(argv[i], L"--neural")) {
			g_filmDeblockMethod = DEBLOCK_Net;
		} else if (!wcscmp(argv[i], L"--ongrid")) {
			g_filmDeblockMethod = DEBLOCK_Grid;
		} else if (!wcscmp(argv[i], L"--logo")) {
			g_bLogo = true;
		} else if (!wcscmp(argv[i], L"--hdrtune")) {
			g_hdrTune = 1;
		} else if (!wcscmp(argv[i], L"--hdrtunescan")) {
			g_hdrTune = 2;
		} else if (!wcscmp(argv[i], L"--bykey")) {
			g_hdrTune = 1;
			g_bHdrTuneByKey = true;
		} else if (!wcscmp(argv[i], L"--cancelat") && i + 1 < argc) {
			g_hdrTune = 1;
			g_hdrTuneCancelAt = _wtof(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--playat") && i + 1 < argc) {
			g_hdrTune = 1;
			g_hdrTunePlayAt = _wtof(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--stopat") && i + 1 < argc) {
			g_hdrTune = 1;
			g_hdrTuneStopAt = _wtof(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--sharpencal")) {
			g_bSharpenCal = true;
		} else if (!wcscmp(argv[i], L"--calup") && i + 1 < argc) {
			g_calUpscaling = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--deband")) {
			g_filmDeband = _wtoi(argv[i + 1]);
		} else if (!wcscmp(argv[i], L"--mainpage")) {
			pageSeconds = _wtoi(argv[i + 1]);
		}
	}
	for (int i = 1; i < argc; i++) {
		if (!wcscmp(argv[i], L"--ewa")) {
			g_bEwa = true;
		}
		if (!wcscmp(argv[i], L"--upscale")) {
			g_chromaScale = 2;
		}
		if (!wcscmp(argv[i], L"--scalers")) {
			g_bScalers = true;
			source.cx &= ~1; // NV12
			source.cy &= ~1;
		} else if (!wcscmp(argv[i], L"--rewindow")) {
			g_bRewindow = true;
		} else if (!wcscmp(argv[i], L"--letterbox")) {
			g_bLetterbox = true;
		} else if (!wcscmp(argv[i], L"--presets")) {
			g_bPresetKeys = true;
		} else if (!wcscmp(argv[i], L"--statskey")) {
			g_bStatsKey = true;
		} else if (!wcscmp(argv[i], L"--jolt")) {
			g_bJolt = true;
		} else if (!wcscmp(argv[i], L"--greying")) {
			g_bGreying = true;
		} else if (!wcscmp(argv[i], L"--afternr")) {
			g_bAfterNR = true;
		} else if (!wcscmp(argv[i], L"--nrafter")) {
			g_bNRAfter = true;
		} else if (!wcscmp(argv[i], L"--aftergrab")) {
			g_bAfterGrab = true;
		} else if (!wcscmp(argv[i], L"--vpturns")) {
			g_bVPTurns = true;
		} else if (!wcscmp(argv[i], L"--dlaa")) {
			g_bDlaa = true;
		} else if (!wcscmp(argv[i], L"--dlaaafter")) {
			g_bDlaaAfter = true;
		} else if (!wcscmp(argv[i], L"--dlaaafternr")) {
			g_bDlaaAfter = true;
			g_bDlaaAfterNR = true;
		} else if (!wcscmp(argv[i], L"--dlaabefore")) {
			g_bDlaaAfter = true;
			g_bDlaaBefore = true;
		} else if (!wcscmp(argv[i], L"--themed")) {
			g_bThemedHost = true;
		} else if (!wcscmp(argv[i], L"--apply")) {
			g_bPageApply = true;
		} else if (!wcscmp(argv[i], L"--vp")) {
			g_bHardwareVP = true;
		} else if (!wcscmp(argv[i], L"--verbose")) {
			g_bChromaVerbose = true;
		} else if (!wcscmp(argv[i], L"--interlaced")) {
			g_bInterlaced = true;
		} else if (!wcscmp(argv[i], L"--hdr")) {
			g_bToggleHdr = true;
		} else if (!wcscmp(argv[i], L"--hdroff")) {
			g_bToggleHdr = true;      // it starts in passthrough
			g_bToggleHdrOff = true;
		} else if (!wcscmp(argv[i], L"--switch")) {
			g_bToggleSwitch = true;
		} else if (!wcscmp(argv[i], L"--gpu")) {
			g_bToggleGpu = true;
		} else if (!wcscmp(argv[i], L"--thread")) {
			g_bToggleThread = true;
		} else if (!wcscmp(argv[i], L"--fswitch")) {
			g_bToggleWindow = true;
		} else if (!wcscmp(argv[i], L"--tap")) {
			g_bToggleTap = true;
		} else if (!wcscmp(argv[i], L"--asis")) {
			g_bAsIs = true;
		} else if (!wcscmp(argv[i], L"--toggle")) {
			g_bToggle = true;
			source.cx &= ~1; // NV12
			source.cy &= ~1;
		}
	}

	if (g_hz > 0 && !SetDisplayHz(g_hz)) {
		printf("the screen would not go to %d Hz\n", g_hz);
		return 1;
	}
	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

	if (g_bChroma) {
		// The picture is shown at its own size: no resize shader takes part, so the
		// only difference between the runs is what rebuilt Cb and Cr.
		source.cx &= ~1;
		source.cy &= ~1;
		std::string error = chromaFile ? std::string() : "a picture file is needed: --chroma <file>";
		if (!chromaFile || !LoadPicture(chromaFile, source.cx, source.cy, error)) {
			printf("--chroma: %s\n", error.c_str());
			return 1;
		}
		window = { source.cx * g_chromaScale, source.cy * g_chromaScale };
		if (g_chromaScale > 1) {
			printf("shown at %dx%d, enlarged by Catmull-Rom%s\n", window.cx, window.cy,
				g_refFullW == window.cx && g_refFullH == window.cy ? "; scored against the file's own picture as well" : "");
		}
	}

	wchar_t exe[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	std::wstring filterPath = exe;
	filterPath = filterPath.substr(0, filterPath.find_last_of(L'\\')) + L"\\..\\..\\_bin\\Filter_x64\\MpcVideoRenderer64.ax";
	if (filterFile) {
		filterPath = filterFile;
	}
	HMODULE hFilter = LoadLibraryExW(filterPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
	if (!hFilter) {
		wprintf(L"cannot load %s\n", filterPath.c_str());
		return 1;
	}

	WNDCLASSW wc = {};
	wc.lpfnWndProc = WndProc;
	wc.hInstance = GetModuleHandleW(nullptr);
	wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
	wc.lpszClassName = L"RenderAheadTest";
	RegisterClassW(&wc);
	if (parityFolder) {
		return RunParity(hFilter, parityFolder, only);
	}
	RECT rc = { 0, 0, window.cx, window.cy };
	AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
	// --offdesktop: past the desktop's right edge, taking nobody's screen nor the keyboard, for the page
	// (--mainpage, photographed through PrintWindow) and the rules (--greying). A film played there shows
	// nothing: the desktop does not compose it.
	bool bOff = false;
	for (int i = 1; i < argc; i++) {
		bOff = bOff || !wcscmp(argv[i], L"--offdesktop");
	}
	const int left = bOff ? GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) + 64 : 20;
	HWND hwnd = CreateWindowExW(bOff ? WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW : 0, wc.lpszClassName, L"MPC Video Renderer -- render ahead test",
		WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN, left, 20, rc.right - rc.left, rc.bottom - rc.top,
		nullptr, nullptr, wc.hInstance, nullptr);
	// The first ShowWindow of a process takes the show state it was started with,
	// hidden when a script starts it hidden, and a hidden window is never composed.
	ShowWindow(hwnd, bOff ? SW_SHOWNOACTIVATE : SW_SHOWNORMAL);
	ShowWindow(hwnd, bOff ? SW_SHOWNOACTIVATE : SW_SHOWNORMAL);
	if (!bOff) {
		SetForegroundWindow(hwnd);
	}
	Pump(300);
	if (!IsWindowVisible(hwnd)) {
		printf("the test window could not be shown\n");
		return 1;
	}

	if (g_bGreying) {
		return ShowGreying();
	}

	if (g_frameSeconds > 0) {
		const int rc = ShowPropertyFrame(hFilter, hwnd, g_frameSeconds, filterPath);
		DestroyWindow(hwnd);
		CoUninitialize();
		return rc;
	}

	if (pageSeconds > 0) {
		static const CLSID CLSID_SettingsPage = { 0xB6F4E8A2, 0x3C71, 0x4D59, { 0x9E, 0x80, 0x1F, 0x2A, 0x7C, 0x4B, 0x5D, 0x63 } };
		const int rc = ShowPropertyPage(hFilter, hwnd, pageSeconds, CLSID_SettingsPage, clickControls);
		DestroyWindow(hwnd);
		CoUninitialize();
		return rc;
	}

	if (g_bRotate) {
		const int rc = RunRotationSuite(hFilter, hwnd, source, only,
			std::wstring(exe).substr(0, std::wstring(exe).find_last_of(L'\\')).c_str(), g_bChromaVerbose);
		DestroyWindow(hwnd);
		CoUninitialize();
		return rc;
	}

	if (g_bToggle) {
		const int rc = RunToggleSuite(hFilter, hwnd, source, window, seconds > 20 ? 20 : seconds);
		DestroyWindow(hwnd);
		CoUninitialize();
		return rc;
	}

	static const Config dlssConfigs[] = {
		{ "DLSS off",                       false, false, true  },
		{ "DLSS SR, render ahead off",      false, true,  false },
		{ "DLSS SR, render ahead on",       false, true,  true  },
		{ "NR + SR, render ahead off",      true,  true,  false },
		{ "NR + SR, render ahead on",       true,  true,  true  },
	};
	// The first is the one the others are compared with.
	static const Config scalerConfigs[] = {
		{ "Catmull-Rom, chroma Catmull-Rom", false, false, true, UPSCALE_CatmullRom, CHROMA_CatmullRom },
		{ "Jinc2m, chroma Catmull-Rom",      false, false, true, UPSCALE_Jinc2,      CHROMA_CatmullRom },
		{ "FSRCNNX 8, chroma Catmull-Rom",   false, false, true, UPSCALE_FSRCNNX8,   CHROMA_CatmullRom },
		{ "FSRCNNX 16, chroma Catmull-Rom",  false, false, true, UPSCALE_FSRCNNX16,  CHROMA_CatmullRom },
		{ "RAVU-zoom, chroma Catmull-Rom",   false, false, true, UPSCALE_RAVUZoom,   CHROMA_CatmullRom },
		{ "FSRCNNX 8 AR, chroma Catmull-Rom", false, false, true, UPSCALE_FSRCNNX8AR, CHROMA_CatmullRom },
		{ "FSRCNNX 16 AR, chroma Catmull-Rom", false, false, true, UPSCALE_FSRCNNX16AR, CHROMA_CatmullRom },
		{ "ArtCNN C4F16 DS, chroma Catmull-Rom", false, false, true, UPSCALE_ArtCNN, CHROMA_CatmullRom },
		{ "Anime4K CNN x2 M AR, chroma Catmull-Rom", false, false, true, UPSCALE_Anime4KAR, CHROMA_CatmullRom },
		{ "Catmull-Rom, chroma RAVU-zoom",   false, false, true, UPSCALE_CatmullRom, CHROMA_RAVU       },
		{ "RAVU-zoom, chroma RAVU-zoom",     false, false, true, UPSCALE_RAVUZoom,   CHROMA_RAVU       },
		{ "ArtCNN C4F16 DS, chroma Jinc",    false, false, true, UPSCALE_ArtCNN,     CHROMA_Jinc       },
	};
	// The reference comes first: the same picture in 4:4:4, which needs no chroma
	// upsampling at all, through the same conversion to RGB.
	static const Config chromaConfigs[] = {
		{ "4:4:4 (AYUV), nothing to upsample", false, false, true, -1, -1,                false, true  },
		{ "4:2:0, hardware video processor",   false, false, true, -1, -1,                true,  false },
		{ "4:2:0, hardware VP, chroma replaced", false, false, true, -1, CHROMA_CatmullRom, true, false, true },
		{ "4:2:0, hardware VP, chroma replaced, RAVU", false, false, true, -1, CHROMA_RAVU, true, false, true },
		{ "4:2:0, shaders, Nearest",           false, false, true, -1, CHROMA_Nearest                  },
		{ "4:2:0, shaders, Bilinear",          false, false, true, -1, CHROMA_Bilinear                 },
		{ "4:2:0, shaders, Catmull-Rom",       false, false, true, -1, CHROMA_CatmullRom               },
		{ "4:2:0, shaders, RAVU-zoom",         false, false, true, -1, CHROMA_RAVU                     },
		{ "4:2:0, shaders, Jinc (EWA)",        false, false, true, -1, CHROMA_Jinc                     },
		{ "4:2:0, shaders, EWA Lanczos Sharp", false, false, true, -1, CHROMA_EwaLanczosSharp          },
		{ "4:2:0, shaders, EWA Lanczos4 Sharpest", false, false, true, -1, CHROMA_EwaLanczos4Sharpest  },
		{ "4:2:0, shaders, EWA Ginseng",       false, false, true, -1, CHROMA_EwaGinseng               },
		{ "4:2:0, shaders, FSRCNNX 8 AR",      false, false, true, -1, CHROMA_FSRCNNX8AR               },
		{ "4:2:0, hardware VP, chroma replaced, Jinc", false, false, true, -1, CHROMA_Jinc, true, false, true },
		{ "4:2:0, hardware VP, chroma replaced, FSRCNNX 8 AR", false, false, true, -1, CHROMA_FSRCNNX8AR, true, false, true },
		// Does the driver's RTX Video HDR do anything to this picture? The pair differs
		// by the extension alone, so the answer is whether their two pictures differ.
		{ "4:2:0, hardware VP, HDR out, RTX Video HDR OFF", false, false, true, -1, -1, true, false, false, true, 0 },
		{ "4:2:0, hardware VP, HDR out, RTX Video HDR ON",  false, false, true, -1, -1, true, false, false, true, 1 },
		{ "4:2:0, VP + 4:4:4 pre-pass, HDR out, RTX Video HDR ON", false, false, true, -1, CHROMA_CatmullRom, true, false, true, true, 1 },
	};
	// --ewa: the Jinc (EWA) entry with each of libplacebo's polar kernels (filters.c at
	// 29a56f92), against the 4:4:4 picture as --chroma has it. The first two are the list's,
	// for scale; "ewa_lanczos" is the shipped Jinc with libplacebo's exact constants.
	static const Config ewaConfigs[] = {
		{ "4:4:4 (AYUV), nothing to upsample", false, false, true, -1, -1,          false, true },
		{ "Catmull-Rom",                       false, false, true, -1, CHROMA_CatmullRom        },
		{ "Jinc (EWA), as shipped",            false, false, true, -1, CHROMA_Jinc              },
		{ .name = "ewa_lanczos",          .bAhead = true, .iChromaScaling = CHROMA_Jinc, .ewa = L"ewa_lanczos"          },
		{ .name = "ewa_lanczossharp",     .bAhead = true, .iChromaScaling = CHROMA_Jinc, .ewa = L"ewa_lanczossharp"     },
		{ .name = "ewa_lanczos4sharpest", .bAhead = true, .iChromaScaling = CHROMA_Jinc, .ewa = L"ewa_lanczos4sharpest" },
		{ .name = "ewa_jinc",             .bAhead = true, .iChromaScaling = CHROMA_Jinc, .ewa = L"ewa_jinc"             },
		{ .name = "ewa_ginseng",          .bAhead = true, .iChromaScaling = CHROMA_Jinc, .ewa = L"ewa_ginseng"          },
		{ .name = "ewa_hann",             .bAhead = true, .iChromaScaling = CHROMA_Jinc, .ewa = L"ewa_hann"             },
		{ .name = "ewa_robidoux",         .bAhead = true, .iChromaScaling = CHROMA_Jinc, .ewa = L"ewa_robidoux"         },
		{ .name = "ewa_robidouxsharp",    .bAhead = true, .iChromaScaling = CHROMA_Jinc, .ewa = L"ewa_robidouxsharp"    },
		{ "RAVU-zoom",                         false, false, true, -1, CHROMA_RAVU              },
		{ "FSRCNNX 8 AR",                      false, false, true, -1, CHROMA_FSRCNNX8AR        },
	};
	// --clean: the same reference, and the picture coded as MPEG-2 intra blocks through
	// each path that converts it, without the artifact removal and with it. The cleaning
	// works on the planes before any of them, so each path has to gain alike; and with
	// Super Resolution chosen it has to step aside, which leaves the picture as it was.
	static const Config cleanConfigs[] = {
		{ "4:4:4 (AYUV), the clean picture",            false, false, true, -1, -1,                false, true  },
		{ "shaders, nothing",                           false, false, true, -1, CHROMA_CatmullRom, false, false, false, false, -1, -1, -1, -1, 0, 0 },
		{ "shaders, deblock 3",                         false, false, true, -1, CHROMA_CatmullRom, false, false, false, false, -1, -1, -1, -1, 3, 0 },
		{ "shaders, deblock 3, deband 3",               false, false, true, -1, CHROMA_CatmullRom, false, false, false, false, -1, -1, -1, -1, 3, 3 },
		{ "processor, nothing",                         false, false, true, -1, -1,                true,  false, false, false, -1, -1, -1, -1, 0, 0 },
		{ "processor, deblock 3",                       false, false, true, -1, -1,                true,  false, false, false, -1, -1, -1, -1, 3, 0 },
		{ "processor, chroma replaced, nothing",        false, false, true, -1, CHROMA_CatmullRom, true,  false, true,  false, -1, -1, -1, -1, 0, 0 },
		{ "processor, chroma replaced, deblock 3",      false, false, true, -1, CHROMA_CatmullRom, true,  false, true,  false, -1, -1, -1, -1, 3, 0 },
		{ "processor, Super Resolution, nothing",       false, false, true, -1, -1,                true,  false, false, false, -1, -1, SUPERRES_1080p, -1, 0, 0 },
		{ "processor, Super Resolution, deblock 3",     false, false, true, -1, -1,                true,  false, false, false, -1, -1, SUPERRES_1080p, -1, 3, 0 },
		{ "shaders, deblock SPP 3",                     false, false, true, -1, CHROMA_CatmullRom, false, false, false, false, -1, -1, -1, -1, 3, 0, DEBLOCK_SPP },
		{ "processor, deblock SPP 3",                   false, false, true, -1, -1,                true,  false, false, false, -1, -1, -1, -1, 3, 0, DEBLOCK_SPP },
		{ "shaders, deblock on the grid 3",             false, false, true, -1, CHROMA_CatmullRom, false, false, false, false, -1, -1, -1, -1, 3, 0, DEBLOCK_Grid },
		{ "processor, deblock on the grid 3",           false, false, true, -1, -1,                true,  false, false, false, -1, -1, -1, -1, 3, 0, DEBLOCK_Grid },
		{ "shaders, deblock network 3",                 false, false, true, -1, CHROMA_CatmullRom, false, false, false, false, -1, -1, -1, -1, 3, 0, DEBLOCK_Net },
		{ "processor, deblock network 3",               false, false, true, -1, -1,                true,  false, false, false, -1, -1, -1, -1, 3, 0, DEBLOCK_Net },
	};
	// --afternr: DLSS 5 NR at the source's size, and each of the ways the picture it
	// leaves can be enlarged. A run where the shaders enlarge, which they have always
	// done, is what the runs after it are compared with. There are two of those: the
	// chroma replacement changes the colours by itself, before any of this -- on a
	// 10-bit film the processor's own conversion sits 0.6 of a level off in Cb and Cr
	// and the replacement does not (--chroma10) -- so its run has a reference of its own.
	static const Config afterNRConfigs[] = {
		{ "DLSS 5 NR, the shaders enlarge",                           true, false, true, UPSCALE_CatmullRom, -1, false, false, false, false, -1, 0, SUPERRES_Disable, 0 },
		{ "DLSS 5 NR, the processor enlarges",                        true, false, true, -1, -1, false, false, false, false, -1, 1, SUPERRES_Disable, 0 },
		{ "DLSS 5 NR, the processor enlarges, Super Resolution",      true, false, true, -1, -1, false, false, false, false, -1, 1, SUPERRES_1440p,   0 },
		{ "DLSS 5 NR, chroma replaced, the shaders enlarge",          true, false, true, UPSCALE_CatmullRom, -1, false, false, false, false, -1, 0, SUPERRES_Disable, 1 },
		{ "DLSS 5 NR, chroma replaced, the processor enlarges",       true, false, true, -1, -1, false, false, false, false, -1, 1, SUPERRES_1440p,   1 },
	};
	// --vpturns: the three ways of enlarging, with whatever RTX Video HDR, HDR output and
	// chroma replacement the command line says; the upscaler is the saved one.
	static const Config vpTurnConfigs[] = {
		{ "the shaders enlarge",                      false, false, true, -1, -1, false, false, false, false, -1, 0, SUPERRES_Disable, -1 },
		{ "the processor enlarges",                   false, false, true, -1, -1, false, false, false, false, -1, 1, SUPERRES_Disable, -1 },
		{ "the processor enlarges, Super Resolution", false, false, true, -1, -1, false, false, false, false, -1, 1, SUPERRES_1440p,   -1 },
	};
	// --logo: the channel's logo found and hidden, by the processor and by the shaders.
	static const Config logoConfigs[] = {
		{ "logo hidden, the processor enlarges",                  false, false, true, -1, -1, false, false, false, false, -1, 1, SUPERRES_Disable, 0 },
		{ "logo hidden, the processor enlarges, Super Resolution", false, false, true, -1, -1, false, false, false, false, -1, 1, SUPERRES_1440p,   0 },
		{ "logo hidden, the shaders enlarge",                     false, false, true, -1, -1, false, false, false, false, -1, 0, SUPERRES_Disable, -1 },
	};
	if ((g_bAfterNR || g_bVPTurns || g_bLogo || g_bSharpenCal) && !g_filmFile) {
		printf("%s plays a real film: --file <film> [--seek <seconds>]\n", g_bAfterNR ? "--afternr" : g_bLogo ? "--logo"
			: g_bSharpenCal ? "--sharpencal" : "--vpturns");
		return 1;
	}
	// --sharpencal: the picture unsharpened first, then each method at its strengths: the
	// levels it ships with among them, so that the table it is checked against is read too.
	struct CalMethod { int method; const char* name; std::vector<float> strengths; };
	const CalMethod calMethods[] = {
		{ SHARPEN_Adaptive,     "Adaptive-Sharpen", { 0.10f, 0.22f, 0.33f, 0.46f, 0.68f, 0.99f, 1.30f } },
		{ SHARPEN_UnsharpClamp, "Unsharp + Clamp",  { 0.20f, 0.45f, 0.62f, 0.83f, 1.17f, 1.49f, 1.90f, 2.30f, 2.80f, 3.40f } },
		{ SHARPEN_CAS,          "AMD CAS",          { 0.25f, 0.50f, 0.75f, 1.00f, 1.50f, 2.00f, 2.50f, 3.00f, 4.00f } },
	};
	std::vector<std::string> calNames;
	std::vector<Config> calConfigs;
	if (g_bSharpenCal) {
		calNames.reserve(64);
		auto add = [&](int method, float strength, std::string name) {
			calNames.push_back(std::move(name));
			Config c = { calNames.back().c_str(), false, false, true, g_calUpscaling };
			c.iSharpen = method;
			c.fSharpenStrength = strength;
			calConfigs.push_back(c);
		};
		add(SHARPEN_Disabled, 0, "no sharpening");
		for (const CalMethod& m : calMethods) {
			for (float st : m.strengths) {
				add(m.method, st, std::format("{} at {:.2f}", m.name, st));
			}
		}
		// Then each at its five levels as it ships, nothing replaced: the table read back.
		for (const CalMethod& m : calMethods) {
			for (int level = SHARPEN_LEVEL_MIN; level <= SHARPEN_LEVEL_MAX; level++) {
				add(m.method, 0, std::format("{} level {}", m.name, level));
				calConfigs.back().iSharpenLevel = level;
			}
		}
	}
	const Config* configs = g_bSharpenCal ? calConfigs.data() : g_bLogo ? logoConfigs : g_bAfterNR ? afterNRConfigs : g_bVPTurns ? vpTurnConfigs : g_bClean ? cleanConfigs
		: g_bChroma ? (g_bEwa ? ewaConfigs : chromaConfigs) : g_bScalers ? scalerConfigs : dlssConfigs;
	const int configCount = (int)(g_bSharpenCal ? calConfigs.size() : g_bLogo ? std::size(logoConfigs) : g_bAfterNR ? std::size(afterNRConfigs) : g_bVPTurns ? std::size(vpTurnConfigs)
		: g_bClean ? std::size(cleanConfigs) : g_bChroma ? (g_bEwa ? std::size(ewaConfigs) : std::size(chromaConfigs))
		: g_bScalers ? std::size(scalerConfigs) : std::size(dlssConfigs));

	printf("Film %ldx%ld at %.3f fps in a %ldx%ld window, %d s per configuration after 5 s to settle.\n",
		source.cx, source.cy, 10000000.0 / g_frameDuration, window.cx, window.cy, seconds);
	if (g_bClean) {
		printf("BT.709, limited range, shown at 1:1 with the dither off. The 4:2:0 picture's planes\n");
		printf("coded as MPEG-2 intra blocks at quantiser_scale_code %d. psnr: the displayed luma\n", kCleanQ);
		printf("against the clean picture's; block: its steps across the 8-pixel grid over its steps\n");
		printf("elsewhere, both ways (1.00: none).\n\n");
	} else if (g_bChroma) {
		printf(g_chromaScale > 1 ? "BT.709, limited range, chroma sited left, shown at twice its size with the dither off.\n"
			: "BT.709, limited range, chroma sited left, shown at 1:1 with the dither off.\n");
		printf("psnr-c: Cb and Cr of the displayed picture against the 4:4:4 one; psnr-e: the\n");
		printf("same where the luma has edges, where bleeding shows; offset: the constant\n");
		printf("shift of Cb and Cr, in 8-bit levels.\n\n");
	} else {
		printf("Sync offset in ms: where DXGI saw the picture against its time (On screen), where the\n");
		printf("renderer knows; else the refresh chosen for it (\"scheduled\"), or when Present returned.\n\n");
	}

	if (g_bAfterNR) {
		printf("--afternr: the film paused at the same place under each run, read off the desktop.\n");
		printf("still: against the last run the shaders enlarged, each channel's shift and the difference\n");
		printf("of 16x16 blocks, in 8-bit levels. A filter moves neither; a wrong matrix or range moves both.\n");
		printf(g_bNRAfter ? "--nrafter: DLSS 5 NR after the upscaling; the processor enlarges in its one turn, before it.\n\n" : "\n");
	}
	const std::wstring exeDir = std::wstring(exe).substr(0, std::wstring(exe).find_last_of(L'\\'));
	std::vector<BYTE> firstPicture;
	int firstW = 0, firstH = 0;
	int failures = 0;
	std::map<int, CleanMetrics> cleanScores;    // --clean: each run's, by its index
	std::map<int, double> calGradient;          // --sharpencal: each run's mean luma gradient
	int calW = 0, calH = 0;
	std::map<int, std::wstring> cleanLines;     // and what the statistics said of the cleaning
	std::map<int, std::wstring> cleanPaths;     // and of what converted the picture
	// --dlaaafter, whatever the mode: its own step after the resizing where DLSS SR is off,
	// none where it is on (it gives way), and with DLSS 5 NR after the upscaling, before the
	// network or, with --dlaaafternr, after it. --dlaabefore: the same before the resizing, and
	// against DLSS 5 NR before it.
	const auto CheckDlaaAfter = [&](const Result& r, const Config& config) {
		if (!g_bDlaaAfter) {
			return;
		}
		double dlaaMs = -1;
		const std::wstring dlaa = StepLine(r.statsAll, L"DLAA", &dlaaMs);
		if (!dlaa.empty()) {
			wprintf(L"   DLAA         : %s%s\n", dlaa.c_str(), dlaaMs >= 0 ? std::format(L", {:.1f} ms", dlaaMs).c_str() : L"");
		}
		const bool bRuns = !dlaa.compare(0, 7, L"preset ");
		if (config.bSR && !dlaa.empty()) {
			printf("   FAIL: a DLAA step after the resizing with DLSS SR on, which it is to give way to\n");
			failures++;
		} else if (!config.bSR && !bRuns) {
			printf("   FAIL: the DLAA Picture cleaner asked for and not running\n");
			failures++;
		}
		// The vectors each step takes, as the Motion step says it. With the lists on Auto
		// (--motionnr 0, --motiondlaa 0): the camera model's for DLSS 5 NR's network, and the
		// cleaner's own strict ones beside them, drawn a second time with the proof.
		const std::wstring motion = StepLine(r.statsAll, L"Motion");
		if (!motion.empty()) {
			wprintf(L"   Motion       : %s\n", motion.c_str());
		}
		if (bRuns && g_filmMotionDlaa == MOTION_VEC_Auto
				&& motion.find(L"camera, strict, for the DLAA cleaner") == std::wstring::npos) {
			printf("   FAIL: the cleaner on Auto and not given the strict vectors\n");
			failures++;
		}
		if (bRuns && config.bNR && g_filmMotionNR == MOTION_VEC_Auto
				&& motion.find(L"camera for DLSS 5 NR") == std::wstring::npos) {
			printf("   FAIL: DLSS 5 NR on Auto and not given the camera model's vectors\n");
			failures++;
		}
		const int dlaaAt = StepNumber(r.statsAll, L"DLAA"), nrAt = StepNumber(r.statsAll, L"DLSS 5 NR");
		const int scaleAt = StepNumber(r.statsAll, L"Scaling");
		if (bRuns && scaleAt > 0) {
			wprintf(L"   Scaling      : step %d, %s\n", scaleAt, StepLine(r.statsAll, L"Scaling").c_str());
			if ((dlaaAt < scaleAt) != g_bDlaaBefore) {
				printf("   FAIL: the DLAA %s the Scaling step, where it was asked to come %s it\n",
					dlaaAt < scaleAt ? "before" : "after", g_bDlaaBefore ? "before" : "after");
				failures++;
			}
		}
		if (bRuns && config.bNR && g_bNRAfter != g_bDlaaBefore && nrAt > 0) {
			printf("   order        : DLAA step %d, DLSS 5 NR step %d\n", dlaaAt, nrAt);
			if ((dlaaAt > nrAt) != g_bDlaaAfterNR) {
				printf("   FAIL: the DLAA %s DLSS 5 NR, where it was asked to come %s it\n",
					dlaaAt > nrAt ? "after" : "before", g_bDlaaAfterNR ? "after" : "before");
				failures++;
			}
		}
	};
	for (int c = 0; c < configCount; c++) {
		// The chroma's first run is what the others are scored against: --only keeps it.
		if (only >= 0 && c != only && !(g_bChroma && !g_bClean && c == 0)) {
			continue;
		}
		const Config& config = configs[c];
		g_bChroma444 = config.b444; // read by the source pin when the graph is built
		// The library of logos as this run finds it, put back once its graph is gone: each run
		// starts on the same, and the maintainer's own is left as it was, whatever the
		// registry's settings make the filter do on the film.
		const std::vector<KeptLogo> keptLogos = SaveLogos();
		const Result r = RunConfig(hFilter, hwnd, config, source, window, seconds);
		PutLogosBack(keptLogos);
		printf("== %s\n", config.name);
		if (!r.error.empty()) {
			printf("   FAILED: %s\n", r.error.c_str());
			failures++;
			continue;
		}
		failures += r.changeFailures;
		if (r.bSnapshotChanged) {
			failures++;
		}
		failures += r.curveFailures;
		failures += r.tuneFailures;
		if (r.bTuneStopped) {
			failures += TuneThreadLeft();
			WriteKeyValues(kPlusKey, g_tuneSavedKey);
		}
		if (r.bTuneOnly) {
			continue;
		}
		CheckDlaaAfter(r, config);
		// --cadence: who made the hiccups' interpolated frames, VFG and its model or EchoFG, as the
		// Cadence step says it at the end, and the hiccups counted.
		if (g_filmCadence >= 0) {
			for (const wchar_t* who : { L"VFG", L"OccFGv3", L"EchoFG" }) {
				double ms = -1;
				const std::wstring line = StepLine(r.statsAll, who, &ms);
				if (!line.empty()) {
					wprintf(L"   Cadence %-6s: %s%s\n", who, line.c_str(), ms >= 0 ? std::format(L", {:.1f} ms", ms).c_str() : L"");
				}
			}
			const std::wstring hiccups = StatsLine(r.statsAll, L"Hiccups       : ");
			if (!hiccups.empty()) {
				wprintf(L"   Hiccups      : %s\n", hiccups.c_str());
			}
		}
		// --framegen: who made the pictures and how many, as the Frame gen line says it at the end.
		if (g_filmFrameGen > 0) {
			double ms = -1;
			const std::wstring who = StepLine(r.statsAll, L"Frame gen", &ms);
			const std::wstring pictures = StepLine(r.statsAll, L"pictures");
			wprintf(L"   Frame gen    : %s%s\n", who.empty() ? L"(no line)" : who.c_str(), ms >= 0 ? std::format(L", {:.1f} ms", ms).c_str() : L"");
			if (!pictures.empty()) {
				wprintf(L"   pictures     : %s\n", pictures.c_str());
			}
			// RIFE: what it made in time. Where its folder is there (MPCVR_RIFE_DIR, or RIFE beside the
			// filter), it has to have run and made some: a session that never started, or pictures all
			// EchoFG's, would otherwise pass for EchoFG. Not where nothing made pictures at all (render
			// ahead off).
			const bool bRife = g_filmFrameGen == FRAMEGEN_Rife || g_filmFrameGen == FRAMEGEN_Occ3Rife;
			if (bRife && who.empty()) {
				printf("   (no frame generation in this configuration)\n");
			} else if (bRife) {
				double rifeMs = -1;
				const std::wstring rife = StepLine(r.statsAll, L"RIFE", &rifeMs);
				wprintf(L"   RIFE         : %s%s\n", rife.empty() ? L"(no line)" : rife.c_str(), rifeMs >= 0 ? std::format(L", {:.1f} ms", rifeMs).c_str() : L"");
				const size_t of = rife.rfind(L", ");   // "DirectML, 476 of 2100 in time"
				const unsigned long long taken = of != std::wstring::npos ? wcstoull(rife.c_str() + of + 2, nullptr, 10) : 0;
				if (who.find(L"RIFE not detected") != std::wstring::npos) {
					printf("   (RIFE's folder is not there: the pictures were EchoFG's)\n");
				} else if (who.find(L"RIFE too slow") != std::wstring::npos) {
					printf("   (RIFE left for EchoFG, too slow for this GPU at this size: the renderer's own judgement)\n");
				} else if (!wcstoull(pictures.c_str(), nullptr, 10) && r.aheadLine.empty()) {
					// Nothing made at all, EchoFG's none either, and no render ahead: DXGI gave no
					// refresh times, as for a window the desktop does not show (the screen black).
					printf("   FAILED: no frame generation ran, nor render ahead: was the window on the screen?\n");
					failures++;
				} else if (rife.empty() || taken == 0) {
					printf("   FAILED: RIFE made no picture in time\n");
					failures++;
				}
			}
		}
		if (g_bSharpenCal) {
			if (r.picture.empty()) {
				printf("   FAILED: no displayed picture\n");
				failures++;
				continue;
			}
			const double g = MeanLumaGradient(r.picture, r.pictureW, r.pictureH);
			if (calGradient.empty()) {
				calW = r.pictureW;
				calH = r.pictureH;
			}
			if (r.pictureW != calW || r.pictureH != calH) {
				printf("   FAILED: not the size of the unsharpened picture\n");
				failures++;
				continue;
			}
			calGradient[c] = g;
			wprintf(L"   %s\n", StepLine(r.statsAll, L"Finish").c_str());
			printf("   mean gradient %.5f%s\n\n", g, c == 0 ? "" : std::format(", {:+.1f} %", 100.0 * (g / calGradient[0] - 1)).c_str());
			continue;
		}
		if (g_bLogo) {
			printf("   logo: %S\n", r.logoStatus.c_str());
			printf("   step: %S (%.3f ms)\n", r.logoStep.c_str(), r.logoMs);
			printf("   hidden after %.1f s, found after %.1f s\n", r.logoHiddenAt, r.logoFoundAt);
			if (r.logoHiddenAt < 0) {
				printf("   FAILED: the logo was never hidden\n");
				failures++;
			}
			if (r.logoFoundAt >= 0) {
				printf("   list: %d kept, the first chosen: %S (choice read back %d), Automatic again: %S\n",
					r.logoListed, r.logoChosen.c_str(), r.logoChoiceRead, r.logoBack.c_str());
				if (r.logoListed < 1 || r.logoChosen.find(L", chosen, hidden") == std::wstring::npos || r.logoChoiceRead != 1
						|| r.logoBack.find(L"kept from") == std::wstring::npos || r.logoBack.find(L"hidden") == std::wstring::npos) {
					printf("   FAILED: the list of kept logos\n");
					failures++;
				}
			}
			if (!r.picture.empty() && !r.logoShown.empty()) {
				SaveBmp(exeDir + L"\\logo_" + std::to_wstring(c) + L"_hidden.bmp", r.picture, r.pictureW, r.pictureH);
				SaveBmp(exeDir + L"\\logo_" + std::to_wstring(c) + L"_shown.bmp", r.logoShown, r.pictureW, r.pictureH);
			}
		}
		if (g_bVPTurns) {
			// Its GPU time too, Super Resolution's included, which says when the driver ran it.
			const double vpMs = StepMs(r.statsAll, L"Processor");
			wprintf(L"   processor    : %s%s\n", r.vprocLine.c_str(), vpMs >= 0 ? std::format(L", {:.1f} ms", vpMs).c_str() : L"");
			wprintf(L"   scaling      : %s\n", r.scalingLine.c_str());
			printf("   the processor: %s\n", !(r.vpUse & (VPUSE_Converting | VPUSE_Resizing)) ? "not in the chain"
				: (r.vpUse & VPUSE_Resizing) ? "converts and resizes" : "converts");
			wprintf(L"   on its way out: %s\n", r.hdrLine.empty() ? L"SDR" : r.hdrLine.c_str());
			if (!r.seekNote.empty()) {
				printf("   seek         : %s\n", r.seekNote.c_str());
			}
			if (r.stillCrop.empty()) {
				printf(r.bSeekFailed ? "   FAIL: no still, the film not at --seek\n\n"
					: "   FAIL: no still read off the desktop\n\n");
				failures++;
				continue;
			}
			printf("   still        : mean %.4f, p99 %.4f, peak %.3f, colour %.4f, past SDR white %.2f%%, detail %.5f, %s\n",
				r.stillMean, r.stillP99, r.stillPeak, r.stillColour, r.stillAbove, r.stillDetail,
				r.stillFormat == DXGI_FORMAT_R16G16B16A16_FLOAT ? "half floats" : r.stillFormat == DXGI_FORMAT_R10G10B10A2_UNORM ? "10-bit PQ" : "8-bit");
			if (r.stillFormat != DXGI_FORMAT_R16G16B16A16_FLOAT && r.stillFormat != DXGI_FORMAT_R10G10B10A2_UNORM) {
				printf("   FAIL: the desktop came in 8 bits, clipped: this still says nothing of HDR\n");
				failures++;
			}
			const std::wstring base = exeDir + L"\\vpturns_" + std::to_wstring(c);
			SaveBmp(base + L".bmp", r.stillCrop, r.stillW, r.stillH);
			// Portable float map: the unclipped scRGB, bottom row first as the format has it.
			if (FILE* f = _wfopen((base + L".pfm").c_str(), L"wb")) {
				fprintf(f, "PF\n%d %d\n-1.0\n", r.stillW, r.stillH);
				for (int y = r.stillH - 1; y >= 0; y--) {
					fwrite(r.stillLinear.data() + (size_t)y * r.stillW * 3, sizeof(float), (size_t)r.stillW * 3, f);
				}
				fclose(f);
			}
			wprintf(L"   still saved  : %s.bmp, .pfm (%dx%d)\n\n", base.c_str(), r.stillW, r.stillH);
			continue;
		}
		if (g_bAfterNR) {
			const bool bProcessor = config.iVPScale == 1;
			const bool bResizes = (r.vpUse & VPUSE_Resizing) != 0;
			wprintf(L"   scaling      : %s\n", r.scalingLine.c_str());
			wprintf(L"   DLSS (ms)    : %s\n", r.dlssTimes.c_str());
			printf("   the processor: %s\n", !(r.vpUse & (VPUSE_Converting | VPUSE_Resizing)) ? "not in the chain"
				: bResizes ? "converts and resizes" : "converts");
			// PQ or not decides which of its two arrangements the second turn is made in.
			wprintf(L"   on its way out: %s\n", r.hdrLine.empty() ? L"SDR" : r.hdrLine.c_str());
			if (r.dlssTimes.find(L"NR ") == std::wstring::npos) {
				wprintf(L"   FAIL: DLSS 5 NR did not run (%s)\n", r.nrLine.c_str());
				failures++;
			}
			// After the upscaling, the statistics' step says so, and the processor has no
			// second turn: it enlarges in its first, before the network.
			if (g_bNRAfter != (r.nrLine.find(L"after upscaling") != std::wstring::npos)) {
				wprintf(L"   FAIL: DLSS 5 NR is not where it was asked to be (%s)\n", r.nrLine.c_str());
				failures++;
			}
			if (bProcessor != bResizes) {
				printf("   FAIL: %s\n", bProcessor ? (g_bNRAfter ? "the processor did not enlarge before DLSS 5 NR"
					: "the processor did not enlarge what DLSS 5 NR left") : "the processor resized where the shaders were asked to");
				failures++;
			}
			const bool bSecondTurn = r.dlssTimes.find(L"resize ") != std::wstring::npos;
			if (bProcessor && !g_bNRAfter && !bSecondTurn) {
				printf("   FAIL: the statistics give the processor's second turn no time\n");
				failures++;
			}
			if (g_bNRAfter && bSecondTurn) {
				printf("   FAIL: the processor took a second turn after a network that comes last\n");
				failures++;
			}
			const bool bStar = r.scalingLine.find(L"SuperResolution*") != std::wstring::npos;
			if (bStar != (config.iSuperRes != SUPERRES_Disable && config.iPrepass != 1 && bProcessor)) {
				printf("   FAIL: Super Resolution %s\n", bStar ? "is on in a run that did not ask for it"
					: g_bNRAfter ? "was asked for and the processor's turn does not have it"
					: "was asked for and the processor's second turn does not have it");
				failures++;
			}
			if (!r.seekNote.empty()) {
				printf("   seek         : %s\n", r.seekNote.c_str());
			}
			if (r.stillCrop.empty()) {
				printf(r.bSeekFailed ? "   FAIL: no still, the film not at --seek\n"
					: "   FAIL: no still read off the desktop\n");
				failures++;
			} else {
				SaveBmp(exeDir + L"\\afternr_" + std::to_wstring(c) + L".bmp", r.stillCrop, r.stillW, r.stillH);
				if (!bProcessor) {
					firstPicture = r.stillCrop;
					firstW = r.stillW;
					firstH = r.stillH;
					printf("   this is the still the next are measured against\n");
				} else {
					const StillDifference d = (r.stillW == firstW && r.stillH == firstH)
						? CompareStills(r.stillCrop, firstPicture, firstW, firstH) : StillDifference{};
					if (!d.ok) {
						printf("   FAIL: the still is not the size of the first\n");
						failures++;
					} else {
						printf("   still        : shift R %+.2f G %+.2f B %+.2f, blocks mean %.2f\n",
							d.shift[0], d.shift[1], d.shift[2], d.mean);
						// Measured: 0.11 to 0.67 of mean and 0.67 of shift at most, the driver's
						// sharpening included. A BT.709 matrix read as BT.2020, or a studio
						// range read as full, is several levels.
						if (d.mean > 2.5 || std::max({ std::abs(d.shift[0]), std::abs(d.shift[1]), std::abs(d.shift[2]) }) > 2.0) {
							printf("   FAIL: the colours are not those of the run the shaders enlarged\n");
							failures++;
						}
						// The block furthest off says what a mean cannot: a band of rows
						// from somewhere else, a picture a pixel out of place. It moves
						// from run to run with the sharpening (3 to 13 measured), so it is
						// judged and not printed among the rows two reports are compared on.
						if (d.most > 40.0) {
							printf("   FAIL: a block of the still is %.0f levels from the other's\n", d.most);
							failures++;
						}
					}
				}
			}
			printf("\n");
			continue;
		}
		if (g_bClean) {
			double ms = -1;
			const std::wstring artifacts = StepLine(r.statsAll, L"Artifacts", &ms);
			wprintf(L"   processor    : %s\n", r.vprocLine.c_str());
			if (config.iDeblock || config.iDeband) {
				wprintf(L"   artifacts    : %s\n", artifacts.empty() ? L"(no line in the statistics)" : artifacts.c_str());
			}
			if (g_bChromaVerbose) {
				wprintf(L"%s\n", r.statsAll.c_str());
			}
			if (r.picture.empty()) {
				printf("   FAIL: no displayed picture\n");
				failures++;
				continue;
			}
			SaveBmp(exeDir + L"\\clean_" + std::to_wstring(c) + L".bmp", r.picture, r.pictureW, r.pictureH);
			if (firstPicture.empty()) {
				firstPicture = r.picture;
				firstW = r.pictureW;
				firstH = r.pictureH;
				printf("   this is the clean picture the others are measured against\n\n");
				continue;
			}
			if (r.pictureW != firstW || r.pictureH != firstH) {
				printf("   FAIL: not the size of the clean picture\n");
				failures++;
				continue;
			}
			const CleanMetrics m = ScoreClean(r.picture, firstPicture, firstW, firstH);
			cleanScores[c] = m;
			cleanLines[c] = artifacts;
			cleanPaths[c] = r.vprocLine;
			printf("   %-44s psnr %6.2f  block %.3f\n\n", config.name, m.psnr, m.block);
			continue;
		}
		if (g_bChroma) {
			wprintf(L"   processor    : %s\n", r.vprocLine.c_str());
			if (g_bChromaVerbose) {
				wprintf(L"%s\n", r.statsAll.c_str());
			}
			if (!r.prescaleTimes.empty()) {
				wprintf(L"   prescale (ms): %s\n", r.prescaleTimes.c_str());
			}
			if (r.picture.empty()) {
				printf("   FAIL: no displayed picture\n");
				failures++;
				continue;
			}
			SaveBmp(exeDir + L"\\chroma_" + std::to_wstring(c) + L".bmp", r.picture, r.pictureW, r.pictureH);
			if (firstPicture.empty()) {
				firstPicture = r.picture;
				firstW = r.pictureW;
				firstH = r.pictureH;
				printf("   this is the reference the others are measured against\n");
				const bool bFull = g_refFullW == r.pictureW && g_refFullH == r.pictureH;
				if (bFull) {
					const ChromaMetrics f = ScoreChroma(r.picture, g_refFull, r.pictureW, r.pictureH);
					printf("   against the file's own picture: psnr-c %.2f, psnr-e %.2f, psnr-rgb %.2f\n",
						f.psnrChroma, f.psnrEdges, f.psnrRgb);
				}
				printf("\n   %-36s %8s %8s %9s %13s%s\n", "", "psnr-c", "psnr-e", "psnr-rgb", "offset Cb/Cr",
					bFull ? "   | file: psnr-c psnr-e psnr-rgb" : "");
			} else if (r.pictureW == firstW && r.pictureH == firstH) {
				const ChromaMetrics m = ScoreChroma(r.picture, firstPicture, firstW, firstH);
				printf("   %-36s %8.2f %8.2f %9.2f  %+6.2f/%+6.2f", config.name,
					m.psnrChroma, m.psnrEdges, m.psnrRgb, m.offsetCb, m.offsetCr);
				if (g_refFullW == r.pictureW && g_refFullH == r.pictureH) {
					const ChromaMetrics f = ScoreChroma(r.picture, g_refFull, r.pictureW, r.pictureH);
					printf("   | %12.2f %6.2f %9.2f", f.psnrChroma, f.psnrEdges, f.psnrRgb);
				}
				printf("\n");
			}
			continue;
		}
		if (g_filmFile && !r.screenCrop.empty()) {
			// The desktop's own picture, saved so it can be looked at and compared
			// between two renderers -- which the filter's snapshot cannot be.
			const std::wstring path = exeDir + L"\\screen_" + std::to_wstring(c) + L".bmp";
			SaveBmp(path, r.screenCrop, r.screenCropW, r.screenCropH);
			wprintf(L"   screen shot  : %s (%dx%d)\n", path.c_str(), r.screenCropW, r.screenCropH);
			printf("   screen area  : %s\n", r.screenWhere.c_str());
		}
		if (g_filmFile && !r.windowShot.empty()) {
			const std::wstring path = exeDir + L"\\window_" + std::to_wstring(c) + L".bmp";
			SaveBmp(path, r.windowShot, r.windowShotW, r.windowShotH);
			wprintf(L"   window shot  : %s (%dx%d)\n", path.c_str(), r.windowShotW, r.windowShotH);
		}
		if (g_filmFile) {
			// What Windows really composed. The filter's own snapshot cannot answer
			// this: it renders into an 8-bit target and, when the output is HDR, puts
			// a PQ-to-SDR correction in front on purpose so the picture is viewable.
			// Tone mapping and Super Resolution are both invisible to it.
			wprintf(L"   screen       : %s\n", r.screenLine.c_str());
		}
		if (g_filmFile && g_filmFrameGen > 0 && (FrameGenRate(g_filmFrameGenTarget) || FrameGenRate(g_filmFrameGenTargetTo))) {
			// The film closed: the filter puts the screen back three seconds later.
			const unsigned closed = ScreenHz();
			Pump(6000);
			printf("   screen       : %u Hz as the film was closed, %u Hz six seconds later\n", closed, ScreenHz());
		}
		if ((g_bAsIs || g_filmFile) && !r.statsAll.empty()) {
			// Whatever this renderer says about itself: the only way to read a filter
			// the bench did not build, since it cannot be asked anything else.
			wprintf(L"--- statistics as the filter reports them ---\n%s\n", r.statsAll.c_str());
		}
		if (g_filmFile && !r.picture.empty()) {
			const std::wstring path = exeDir + L"\\film_" + std::to_wstring(c) + L".bmp";
			SaveBmp(path, r.picture, r.pictureW, r.pictureH);
			wprintf(L"   picture      : %s (%dx%d)\n", path.c_str(), r.pictureW, r.pictureH);
			if (!r.statsPicture.empty()) {
				SaveBmp(exeDir + L"\\film_" + std::to_wstring(c) + L"_stats.bmp", r.statsPicture, r.pictureW, r.pictureH);
			}
		}
		if (g_bScalers) {
			wprintf(L"   processor    : %s\n", r.vprocLine.c_str());
			wprintf(L"   scaling      : %s\n", r.scalingLine.c_str());
			if (!r.prescaleTimes.empty()) {
				wprintf(L"   prescale (ms): %s\n", r.prescaleTimes.c_str());
			}
			if (r.picture.empty()) {
				printf("   FAIL: no displayed picture\n");
				failures++;
			} else {
				const std::wstring path = exeDir + L"\\scalers_" + std::to_wstring(c) + L".bmp";
				SaveBmp(path, r.picture, r.pictureW, r.pictureH);
				if (!r.statsPicture.empty()) {
					SaveBmp(exeDir + L"\\scalers_" + std::to_wstring(c) + L"_stats.bmp", r.statsPicture, r.pictureW, r.pictureH);
				}
				if (firstPicture.empty()) {
					firstPicture = r.picture;
					firstW = r.pictureW;
					firstH = r.pictureH;
				} else if (r.pictureW == firstW && r.pictureH == firstH) {
					// Mean absolute difference over RGB, and the share of values more
					// than 24 levels apart: scalers differ a little, a broken pass a lot.
					double sum = 0;
					size_t beyond = 0;
					for (size_t i = 0; i < r.picture.size(); i += 4) {
						for (int k = 0; k < 3; k++) {
							const int d = std::abs((int)r.picture[i + k] - (int)firstPicture[i + k]);
							sum += d;
							beyond += d > 24;
						}
					}
					const double values = 3.0 * r.picture.size() / 4;
					printf("   against the first: mean difference %.2f levels, %.3f%% of values beyond 24\n",
						sum / values, 100.0 * beyond / values);
				}
				wprintf(L"   picture      : %s\n", path.c_str());
			}
		}
		if (config.bNR) {
			wprintf(L"   DLSS 5 NR    : %s\n", r.nrLine.c_str());
		}
		if (config.bSR) {
			wprintf(L"   DLSS SR      : %s\n", r.srLine.c_str());
			// --dlaa with a window no larger than the picture, stretched to it: DLSS SR at the
			// window's size, after the Downscaling method where the picture shrinks.
			if (g_bDlaa && !g_filmFile && !g_bLetterbox && window.cx <= source.cx && window.cy <= source.cy
					&& r.srLine.find(L"DLAA") == std::wstring::npos) {
				printf("   FAIL: DLAA asked for, the window no larger than the picture, and DLSS SR not running in it\n");
				failures++;
			}
		}
		if (!r.dlssTimes.empty()) {
			wprintf(L"   DLSS (ms)    : %s\n", r.dlssTimes.c_str());
		}
		if (!r.aheadLine.empty()) {
			wprintf(L"   Render ahead : %s\n", r.aheadLine.c_str());
		}
		if (!r.onScreenLine.empty()) {
			wprintf(L"   On screen    : %s\n", r.onScreenLine.c_str());
		}
		if (!r.syncs.empty()) {
			double sum = 0, squares = 0;
			for (int v : r.syncs) {
				sum += v;
				squares += (double)v * v;
			}
			const double mean = sum / r.syncs.size();
			const double sd = std::sqrt(std::max(0.0, squares / r.syncs.size() - mean * mean));
			std::vector<int> sorted = r.syncs;
			std::sort(sorted.begin(), sorted.end());
			printf("   sync offset  : mean %+.1f, sd %.1f, min %+d, p5 %+d, p95 %+d, max %+d  (%zu samples)\n",
				mean, sd, sorted.front(), sorted[sorted.size() * 5 / 100], sorted[sorted.size() * 95 / 100], sorted.back(), sorted.size());
		} else {
			printf("   no Sync offset read\n");
			failures++;
		}
		printf("   frames       : %d shown while measuring, %d skipped\n",
			r.framesAtEnd - r.framesAtStart, r.skippedAtEnd - r.skippedAtStart);
		printf("   state changes: pause %.2f s, run %.2f s, stop %.2f s\n", r.stopSeconds[0], r.stopSeconds[1], r.stopSeconds[2]);
		for (double s : r.stopSeconds) {
			if (s > 1.0) {
				printf("   FAIL: a state change took more than a second\n");
				failures++;
				break;
			}
		}
		printf("\n");
	}

	// --sharpencal: each method's gain against its strength, and the strength each level's
	// gain asks of it, read off the curve between the two strengths around it.
	if (g_bSharpenCal && calGradient.count(0)) {
		const double targets[SHARPEN_LEVEL_MAX] = { 4, 8, 13, 20, 28 };
		printf("the strength for each level's gain in mean gradient (+4, +8, +13, +20, +28 %%)\n");
		int index = 1;
		for (const CalMethod& m : calMethods) {
			std::vector<std::pair<double, double>> curve;   // strength, gain in per cent
			for (float st : m.strengths) {
				if (calGradient.count(index)) {
					curve.emplace_back(st, 100.0 * (calGradient[index] / calGradient[0] - 1));
				}
				index++;
			}
			printf("  %-18s", m.name);
			for (double t : targets) {
				double found = -1;
				for (size_t k = 1; k < curve.size(); k++) {
					const auto [s0, g0] = curve[k - 1];
					const auto [s1, g1] = curve[k];
					if (g0 <= t && t <= g1 && g1 > g0) {
						found = s0 + (t - g0) / (g1 - g0) * (s1 - s0);
						break;
					}
				}
				if (found < 0) {
					printf("   beyond");
				} else {
					printf("   %6.3f", found);
				}
			}
			printf("\n");
		}
		printf("\nthe levels as they ship, read back (gain in mean gradient, levels 1 to 5)\n");
		for (const CalMethod& m : calMethods) {
			printf("  %-18s", m.name);
			for (int level = SHARPEN_LEVEL_MIN; level <= SHARPEN_LEVEL_MAX; level++, index++) {
				if (calGradient.count(index)) {
					printf("  %+6.1f %%", 100.0 * (calGradient[index] / calGradient[0] - 1));
				} else {
					printf("      --");
				}
			}
			printf("\n");
		}
		printf("\n");
	}

	// --clean: each path gains with the cleaning, and alike, since the same planes reach
	// all three; and Super Resolution chosen leaves the picture as it was without it.
	// The other deblockings, on the shaders' path and the processor's: they gain there too, and
	// SPP leaves fewer blocks than PP7 at the same level. The two that keep the picture sharp do not
	// set out to: they are measured on what else they leave (dlssnr_harness --tclean).
	if (g_bClean && only < 0) {
		// The statistics name the method and its level, and the step above them what converts the picture:
		// a run that went by another path than the one it is named after would gain as well.
		const wchar_t* shaders = L"shaders, chroma ";
		const wchar_t* processor = L"D3D11 VP to ";
		const wchar_t* replaced = L"4:2:0 -> 4:4:4 ";
		const auto Said = [&](int run, const wchar_t* what, const wchar_t* path) {
			if (cleanLines[run].find(what) != 0) {
				wprintf(L"   FAIL: the statistics do not say %s\n", what);
				failures++;
			}
			if (cleanPaths[run].find(path) != 0) {
				wprintf(L"   FAIL: the picture was not converted by \"%s\"\n", path);
				failures++;
			}
		};
		const struct { int off, on; const wchar_t* path; } pairs[] = {
			{ 1, 2, shaders }, { 4, 5, processor }, { 6, 7, replaced },
		};
		const struct { int off, on, pp7; const wchar_t* what; const wchar_t* path; bool bFewer; } otherPairs[] = {
			{ 1, 10, 2, L"SPP 3", shaders, true }, { 4, 11, 5, L"SPP 3", processor, true },
			{ 1, 12, 2, L"Grid Deblock 3", shaders, false }, { 4, 13, 5, L"Grid Deblock 3", processor, false },
			{ 1, 14, 2, L"Neural Deblock 3", shaders, false }, { 4, 15, 5, L"Neural Deblock 3", processor, false },
		};
		printf("the artifact removal, path by path\n");
		double lo = 1e9, hi = -1e9;
		for (const auto& p : pairs) {
			if (!cleanScores.count(p.off) || !cleanScores.count(p.on)) {
				printf("   FAIL: runs %d and %d did not both measure\n", p.off, p.on);
				failures++;
				continue;
			}
			const CleanMetrics& a = cleanScores[p.off];
			const CleanMetrics& b = cleanScores[p.on];
			printf("   %-40s psnr %+.2f dB, block %.3f -> %.3f\n", configs[p.on].name, b.psnr - a.psnr, a.block, b.block);
			if (b.block > 0.85 * a.block || b.psnr <= a.psnr) {
				printf("   FAIL: the cleaning did not take the blocks out on this path\n");
				failures++;
			}
			Said(p.on, L"PP7 3", p.path);
			lo = std::min(lo, b.block);
			hi = std::max(hi, b.block);
		}
		if (hi > 1.1 * lo) {
			printf("   FAIL: the paths do not leave the same blocks (%.3f to %.3f)\n", lo, hi);
			failures++;
		}
		// The driver's Super Resolution cleans the picture itself, even at 1:1, so the run
		// it is set against is its own without the cleaning asked for.
		if (cleanScores.count(4) && cleanScores.count(8) && cleanScores.count(9)) {
			const CleanMetrics& n = cleanScores[4];
			const CleanMetrics& a = cleanScores[8];
			const CleanMetrics& b = cleanScores[9];
			printf("   %-40s psnr %+.2f dB, block %.3f -> %.3f\n", configs[8].name, a.psnr - n.psnr, n.block, a.block);
			printf("   %-40s psnr %+.2f dB, block %.3f against %.3f\n", configs[9].name, b.psnr - a.psnr, b.block, a.block);
			if (std::abs(b.block - a.block) > 0.02 * a.block || std::abs(b.psnr - a.psnr) > 0.05
					|| cleanLines[9].find(L"Super Resolution") == std::wstring::npos) {
				printf("   FAIL: the cleaning did not step aside for Super Resolution\n");
				failures++;
			}
		}
		lo = 1e9, hi = -1e9;
		for (const auto& p : otherPairs) {
			if (!cleanScores.count(p.off) || !cleanScores.count(p.on) || !cleanScores.count(p.pp7)) {
				printf("   FAIL: runs %d, %d and %d did not all measure\n", p.off, p.on, p.pp7);
				failures++;
				continue;
			}
			const CleanMetrics& a = cleanScores[p.off];
			const CleanMetrics& b = cleanScores[p.on];
			const CleanMetrics& c = cleanScores[p.pp7];
			printf("   %-40s psnr %+.2f dB, block %.3f -> %.3f (PP7 %+.2f dB, %.3f)\n", configs[p.on].name,
				b.psnr - a.psnr, a.block, b.block, c.psnr - a.psnr, c.block);
			if (b.block > (p.bFewer ? 0.85 : 0.90) * a.block || b.psnr <= a.psnr) {
				printf("   FAIL: it did not take the blocks out on this path\n");
				failures++;
			}
			if (p.bFewer && b.block >= c.block) {
				printf("   FAIL: it left as many blocks as PP7\n");
				failures++;
			}
			Said(p.on, p.what, p.path);
			// Two paths a method, one after the other.
			if ((&p - otherPairs) % 2 == 0) {
				lo = hi = b.block;
			} else if (std::max(hi, b.block) > 1.1 * std::min(lo, b.block)) {
				printf("   FAIL: it does not leave the same blocks on both paths (%.3f and %.3f)\n", lo, b.block);
				failures++;
			}
		}
		printf("\n");
	}

	DestroyWindow(hwnd);
	CoUninitialize();
	printf("%d failure(s)\n", failures);
	return failures ? 1 : 0;
}
