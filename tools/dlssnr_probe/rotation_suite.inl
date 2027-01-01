// --rotate <picture>: a film the player turns, as it does one a telephone took upright.
//
// The same still picture at 0, 90, 180 and 270 degrees through each of the paths that turn it:
// the processor's own rotation, the shaders', and the turn given to what the processor writes
// where the shaders rebuilt the chroma for it. Each is read where the renderer leaves it and
// compared with the picture unturned on the same path, turned here pixel by pixel: whatever a
// path does to a picture it does to both, and what is left is the turning's own.
//
// Nothing of it needs the screen: --offdesktop keeps the window out of it.

// The picture turned clockwise, as the processor turns it.
static std::vector<BYTE> TurnPicture(const std::vector<BYTE>& in, int w, int h, int degrees)
{
	std::vector<BYTE> out(in.size());
	const bool bQuarter = degrees == 90 || degrees == 270;
	const int ow = bQuarter ? h : w, oh = bQuarter ? w : h;
	for (int y = 0; y < oh; y++) {
		for (int x = 0; x < ow; x++) {
			const int sx = degrees == 90 ? y : degrees == 180 ? w - 1 - x : degrees == 270 ? w - 1 - y : x;
			const int sy = degrees == 90 ? h - 1 - x : degrees == 180 ? h - 1 - y : degrees == 270 ? x : y;
			memcpy(&out[4 * ((size_t)y * ow + x)], &in[4 * ((size_t)sy * w + sx)], 4);
		}
	}
	return out;
}

// Over R, G and B, leaving out a border where a resampling's edge differs with its direction.
static double PicturePsnr(const std::vector<BYTE>& a, const std::vector<BYTE>& b, int w, int h, int border)
{
	double sum = 0;
	size_t n = 0;
	for (int y = border; y < h - border; y++) {
		for (int x = border; x < w - border; x++) {
			for (int k = 0; k < 3; k++) {
				const double d = (double)a[4 * ((size_t)y * w + x) + k] - b[4 * ((size_t)y * w + x) + k];
				sum += d * d;
				n++;
			}
		}
	}
	return !n ? 0 : sum <= 0 ? 99.99 : std::min(99.98, 10.0 * std::log10(255.0 * 255.0 * n / sum));   // 99.99: the same to the bit
}

struct RotationPath {
	const char* name;
	bool bProcessor;        // the video processor takes the picture
	bool bReplaceChroma;    // in 4:4:4, its chroma rebuilt by the shaders
	bool bProcessorResizes;
	bool bNR;               // DLSS 5 NR at the source's size
	double least;           // dB under which the turned picture is not the picture turned
};

static int RunRotationSuite(HMODULE hFilter, HWND hwnd, SIZE source, int only, const wchar_t* exeDir, bool bSave)
{
	// The network does not see a picture and the same one turned alike, so its paths are only
	// asked for the same scene. The resamplings of the others are the same both ways.
	static const RotationPath paths[] = {
		{ "the shaders",                                         false, false, false, false, 60 },
		{ "the processor, which resizes",                        true,  false, true,  false, 60 },
		{ "the processor, the shaders resize",                   true,  false, false, false, 60 },
		{ "the processor, chroma by the shaders, it resizes",    true,  true,  true,  false, 60 },
		{ "the processor, chroma by the shaders, they resize",   true,  true,  false, false, 60 },
		{ "the processor, DLSS 5 NR, the shaders resize",        true,  false, false, true,  37 },
		{ "the processor, chroma by the shaders, DLSS 5 NR",     true,  true,  false, true,  37 },
		{ "the same, the processor resizes after the network",   true,  true,  true,  true,  37 },
	};
	int failures = 0;

	using PFN_DllGetClassObject = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*);
	const auto pfnGetClassObject = (PFN_DllGetClassObject)GetProcAddress(hFilter, "DllGetClassObject");
	CComPtr<IClassFactory> pFactory;
	if (!pfnGetClassObject || FAILED(pfnGetClassObject(CLSID_MpcVideoRenderer, IID_IClassFactory, (LPVOID*)&pFactory))) {
		printf("the renderer could not be created\n\n1 failure(s)\n");
		return 1;
	}

	printf("psnr: the displayed picture against the same path's at 0 degrees turned pixel by pixel, in dB,\n");
	printf("its 16 outermost pixels left out. In a window of the picture's own size, of 1.5 and 0.6 times it.\n");

	{
		const bool bTenBits = g_bChroma10;
		printf("\n  %-52s %5s  %7s %7s %7s   %s\n", bTenBits ? "ten bits (P010, Y410)" : "eight bits (NV12, AYUV)",
			"size", "90", "180", "270", "at 90 degrees: processor, scaling, DLSS 5 NR");
		for (const RotationPath& path : paths) {
			if (only >= 0 && only != (int)(&path - paths)) {
				continue;
			}
			CComPtr<IFilterGraph2> pGraph;
			CComPtr<IBaseFilter> pRenderer;
			if (FAILED(pGraph.CoCreateInstance(CLSID_FilterGraph, nullptr, CLSCTX_INPROC_SERVER))
					|| FAILED(pFactory->CreateInstance(nullptr, IID_IBaseFilter, (void**)&pRenderer))) {
				printf("  FAIL: %s: no graph\n", path.name);
				failures++;
				continue;
			}
			CComQIPtr<IVideoRenderer> pVR(pRenderer.p);
			CComQIPtr<IExFilterConfig> pConfig(pRenderer.p);
			Settings_t sets;
			sets.SetDefault();   // and not the registry's: the report is not the machine's
			sets.bUseD3D11 = true;
			sets.bShowStats = false;
			sets.bExclusiveFS = false;
			sets.bHdrPassthrough = false;
			sets.iHdrToggleDisplay = HDRTD_Disabled;
			sets.VPFmts = { path.bProcessor, path.bProcessor, path.bProcessor, path.bProcessor };
			sets.bVPReplaceChroma = path.bReplaceChroma;
			sets.iChromaScaling = CHROMA_Bilinear;
			sets.bVPScaling = path.bProcessorResizes;
			sets.iVPSuperRes = SUPERRES_Disable;
			sets.bVPRTXVideoHDR = false;
			sets.iUpscaling = UPSCALE_CatmullRom;
			sets.bUpscalingSmall = false;
			sets.iDownscaling = DOWNSCALE_Spline36;
			sets.iSharpen = SHARPEN_Disabled;
			sets.bUseDither = false;
			sets.iDeblock = DEBLOCK_Off;
			sets.bDeband = false;
			sets.bDlssNR = path.bNR;
			sets.bDlssNRAfterUpscale = false;
			sets.iDlssNRWorkingScale = DLSSNR_SCALE_MAX;
			sets.iDlssNRStabilizer = 0;
			sets.bDlssSR = false;
			pVR->SetSettings(sets);

			HRESULT hr = S_OK;
			CComPtr<IBaseFilter> pSource = new CFilmSource(&hr, source.cx, source.cy);
			pGraph->AddFilter(pSource, L"Film source");
			pGraph->AddFilter(pRenderer, L"MPC Video Renderer");
			if (FAILED(pGraph->ConnectDirect(GetPin(pSource, PINDIR_OUTPUT), GetPin(pRenderer, PINDIR_INPUT), nullptr))) {
				printf("  FAIL: %s: connection failed\n", path.name);
				failures++;
				continue;
			}
			CComQIPtr<IVideoWindow> pVW(pRenderer.p);
			CComQIPtr<IBasicVideo> pBV(pRenderer.p);
			CComQIPtr<IMediaControl> pMC(pGraph.p);
			pVW->put_Owner((OAHWND)hwnd);
			pVW->put_WindowStyle(WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);

			// As the player has it: the angle, and the window the turned picture wants.
			const auto Turn = [&](int degrees, int percent) {
				const bool bQuarter = degrees == 90 || degrees == 270;
				const long w = (bQuarter ? source.cy : source.cx) * percent / 100;
				const long h = (bQuarter ? source.cx : source.cy) * percent / 100;
				pConfig->Flt_SetInt("rotation", degrees);
				SetWindowPos(hwnd, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
				pVW->SetWindowPosition(0, 0, w, h);
				pBV->SetDestinationPosition(0, 0, w, h);
			};
			// The picture as it stands, twice the same before it is taken.
			const auto Grab = [&](std::vector<BYTE>& picture, int& w, int& h) {
				Pump(path.bNR ? 1000 : 300);
				std::vector<BYTE> previous;
				for (int attempt = 0; attempt < 8; attempt++) {
					GrabDisplayed(pRenderer, picture, w, h);
					if (!picture.empty() && picture == previous) {
						return true;
					}
					previous = picture;
					Pump(120);
				}
				return !picture.empty() && path.bNR;
			};

			Turn(0, 100);
			pMC->Run();
			Pump(path.bNR ? 4000 : 800);   // the network's session, or the first pictures

			for (const int percent : { 100, 150, 60 }) {
				if (percent == 60 && path.bNR) {
					continue;
				}
				std::vector<BYTE> straight;
				int w = 0, h = 0;
				Turn(0, percent);
				const bool bStraight = Grab(straight, w, h);
				printf("  %-52s %4d%%", path.name, percent);
				if (!bStraight || w != source.cx * percent / 100 || h != source.cy * percent / 100) {
					printf("  FAIL: no picture at 0 degrees (%dx%d)\n", w, h);
					failures++;
					continue;
				}
				bool bLow = false;
				std::wstring how;
				// The colour against the film's own, at the film's size: a path that puts the chroma
				// beside its place on a turned picture is not seen against a picture that has it too.
				const bool bColour = percent == 100 && !path.bNR;
				double colour[4] = { bColour ? ScoreChroma(straight, g_refPicture, w, h).psnrChroma : 0 };
				// What the network changes of the picture, at this angle: nothing where it was left out,
				// which the statistics, whose times are the last ones measured, do not show.
				const auto NetworkChange = [&](const std::vector<BYTE>& with, int nw, int nh) {
					Settings_t without = sets;
					without.bDlssNR = false;
					pVR->SetSettings(without);
					std::vector<BYTE> plain;
					int pw = 0, ph = 0;
					Grab(plain, pw, ph);
					pVR->SetSettings(sets);
					Pump(3000);
					return (pw == nw && ph == nh && !plain.empty()) ? PicturePsnr(with, plain, nw, nh, 16) : 0.0;
				};
				const double networkStraight = path.bNR ? NetworkChange(straight, w, h) : 0;
				for (const int degrees : { 90, 180, 270 }) {
					std::vector<BYTE> turned;
					int tw = 0, th = 0;
					Turn(degrees, percent);
					const bool bTurned = Grab(turned, tw, th);
					const bool bQuarter = degrees != 180;
					if (!bTurned || tw != (bQuarter ? h : w) || th != (bQuarter ? w : h)) {
						printf("  %7s", "none");
						bLow = true;
						continue;
					}
					const std::vector<BYTE> wanted = TurnPicture(straight, w, h, degrees);
					const double psnr = PicturePsnr(turned, wanted, tw, th, 16);
					printf(" %7.2f", psnr);
					bLow = bLow || psnr < path.least;
					if (bColour) {
						double& c = colour[degrees / 90];
						c = ScoreChroma(turned, TurnPicture(g_refPicture, w, h, degrees), tw, th).psnrChroma;
						bLow = bLow || c < colour[0] - 1;
					}
					if (degrees == 90) {
						const std::wstring stats = StatsText(pRenderer);
						how = StepLine(stats, L"Processor") + L" | " + StepLine(stats, L"Scaling");
						if (path.bNR) {
							const double network = NetworkChange(turned, tw, th);
							how += std::format(L" | the network's change {:.2f}, {:.2f} at 0", network, networkStraight);
							bLow = bLow || network > 60 || network <= 0 || std::abs(network - networkStraight) > 2;
						}
					}
					if (bSave) {
						const std::wstring file = std::format(L"{}\\rotate_{}_{}_{}_{}", exeDir, bTenBits ? 10 : 8,
							(int)(&path - paths), percent, degrees);
						SaveBmp(file + L".bmp", turned, tw, th);
						SaveBmp(file + L"_wanted.bmp", wanted, tw, th);
					}
				}
				if (bColour) {
					how += std::format(L" | Cb/Cr against the film's {:.2f}, turned {:.2f} {:.2f} {:.2f}", colour[0], colour[1], colour[2], colour[3]);
				}
				wprintf(L"   %s%s\n", how.c_str(), bLow ? L"   FAIL" : L"");
				failures += bLow;
			}

			// The settings changed on a turned picture, which makes the processor again: the
			// angle has to come back with it. And a snapshot of it, which the player may ask for.
			if (path.bProcessor && !path.bNR) {
				std::vector<BYTE> before, after, back;
				int w = 0, h = 0, aw = 0, ah = 0, bw = 0, bh = 0;
				Turn(90, 100);
				Grab(before, w, h);
				Settings_t other = sets;
				other.bVPReplaceChroma = !sets.bVPReplaceChroma;
				pVR->SetSettings(other);
				Grab(after, aw, ah);
				pVR->SetSettings(sets);
				Grab(back, bw, bh);
				const double changed = (aw == w && ah == h && !after.empty()) ? PicturePsnr(after, before, w, h, 16) : 0;
				const double again = (bw == w && bh == h && !back.empty()) ? PicturePsnr(back, before, w, h, 16) : 0;

				double snapshot = 0;
				long size = 0;
				pMC->Pause();
				Pump(300);
				if (SUCCEEDED(pBV->GetCurrentImage(&size, nullptr)) && size > 0) {
					std::vector<BYTE> dib(size);
					if (SUCCEEDED(pBV->GetCurrentImage(&size, (long*)dib.data()))) {
						const auto bih = (const BITMAPINFOHEADER*)dib.data();
						if (bih->biBitCount == 32 && bih->biWidth == w && std::abs(bih->biHeight) == h) {
							std::vector<BYTE> shot(dib.begin() + sizeof(BITMAPINFOHEADER), dib.end());
							if (shot.size() >= before.size()) {
								snapshot = PicturePsnr(shot, before, w, h, 16);
							}
						}
					}
				}
				const bool bBad = changed < 40 || again < 60 || snapshot < 50;
				printf("  %-52s at 90: chroma changed hands %.2f, and back %.2f; a snapshot %.2f%s\n", "", changed, again, snapshot,
					bBad ? "   FAIL" : "");
				failures += bBad;
			}
			pMC->Stop();
			pVW->put_Visible(OAFALSE);
			pVW->put_Owner(0);
		}
	}
	printf("\n%d failure(s)\n", failures);
	return failures ? 1 : 0;
}
