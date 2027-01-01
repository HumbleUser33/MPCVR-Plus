// --parity <folder> [--filter <another build's .ax>] [--only N]: one still picture through every choice the
// filter offers that shows on it, in a window off the desktop that takes nobody's screen, each picture
// drawn kept as raw BGRA in the folder. Run once on each of two builds, parity_compare.py says
// which choices no longer give the same picture, and by how much: what a refactoring may have
// broken, and what a change was meant to change.
//
// The settings are the filter's defaults, not the registry's, but for the one looked at. The
// source is --chroma's still picture: NV12, P010, or P010 said to be PQ in BT.2020.
// The DLSS passes are not here: what the renderer hands out is drawn without them.

struct ParityCase {
	std::string name;
	SIZE window;                                 // the source is 1280 x 720
	int source;                                  // 8, 10, 2084: PQ
	std::function<void(Settings_t&)> set;
};

static std::vector<ParityCase> ParityCases()
{
	const SIZE even = { 1280, 720 }, large = { 1920, 1080 }, twice = { 2560, 1440 }, less = { 800, 450 }, least = { 480, 270 };
	std::vector<ParityCase> c;
	const auto shaders = [](Settings_t& s) { s.VPFmts = { false, false, false, false }; };
	c.push_back({ "defaults 1:1", even, 8, [](Settings_t&) {} });
	c.push_back({ "defaults enlarged", large, 8, [](Settings_t&) {} });
	c.push_back({ "defaults reduced", less, 8, [](Settings_t&) {} });
	c.push_back({ "defaults, ten bits", large, 10, [](Settings_t&) {} });
	c.push_back({ "defaults, HDR film to SDR", large, 2084, [](Settings_t&) {} });
	c.push_back({ "shaders 1:1", even, 8, shaders });
	c.push_back({ "Direct3D 9", large, 8, [](Settings_t& s) { s.bUseD3D11 = false; } });
	c.push_back({ "Direct3D 9, the shaders", large, 8, [=](Settings_t& s) { s.bUseD3D11 = false; shaders(s); } });
	for (int k = 0; k < UPSCALE_COUNT; k++) {
		for (const SIZE w : { large, twice }) {
			c.push_back({ std::format("upscaling {} to {}", k, w.cx), w, 8, [=](Settings_t& s) { shaders(s); s.bVPScaling = false; s.iUpscaling = k; } });
		}
	}
	for (int k = 0; k < DOWNSCALE_COUNT; k++) {
		for (const SIZE w : { less, least }) {
			c.push_back({ std::format("downscaling {} to {}", k, w.cx), w, 8, [=](Settings_t& s) { shaders(s); s.bVPScaling = false; s.iDownscaling = k; } });
		}
	}
	for (int k = 0; k < CHROMA_COUNT; k++) {
		c.push_back({ std::format("chroma {}", k), even, 8, [=](Settings_t& s) { shaders(s); s.iChromaScaling = k; } });
		c.push_back({ std::format("chroma {} before the processor", k), even, 10, [=](Settings_t& s) { s.bVPReplaceChroma = true; s.iChromaScaling = k; } });
	}
	for (int k = 1; k < SHARPEN_COUNT; k++) {
		for (int level = SHARPEN_LEVEL_MIN; level <= SHARPEN_LEVEL_MAX; level += 2) {
			c.push_back({ std::format("sharpening {} level {}", k, level), large, 8, [=](Settings_t& s) { s.iSharpen = k; s.iSharpenLevel = level; } });
		}
	}
	for (const int k : { (int)DEBLOCK_PP7, (int)DEBLOCK_SPP }) {
		for (const int level : { 1, 3, 5 }) {
			c.push_back({ std::format("deblocking {} level {}", k, level), even, 8, [=](Settings_t& s) { shaders(s); s.iDeblock = k; s.iDeblockLevel = level; } });
			c.push_back({ std::format("deblocking {} level {}, the processor's planes", k, level), even, 8, [=](Settings_t& s) { s.iDeblock = k; s.iDeblockLevel = level; } });
		}
	}
	for (const int level : { 1, 3, 5 }) {
		c.push_back({ std::format("debanding level {}", level), even, 10, [=](Settings_t& s) { shaders(s); s.bDeband = true; s.iDebandLevel = level; } });
	}
	c.push_back({ "deblocking and debanding", large, 10, [=](Settings_t& s) { s.iDeblock = DEBLOCK_PP7; s.bDeband = true; } });
	for (const int fmt : { (int)TEXFMT_8INT, (int)TEXFMT_10INT, (int)TEXFMT_16FLOAT }) {
		c.push_back({ std::format("textures of {}", fmt), large, 10, [=](Settings_t& s) { shaders(s); s.iTexFormat = fmt; } });
	}
	c.push_back({ "no dither", large, 10, [=](Settings_t& s) { shaders(s); s.bUseDither = false; } });
	c.push_back({ "no Interpolate at 50%", { 640, 360 }, 8, [=](Settings_t& s) { shaders(s); s.bInterpolateAt50pct = false; } });
	c.push_back({ "Interpolate at 50%", { 640, 360 }, 8, shaders });
	c.push_back({ "another upscaling under five per cent", { 1320, 742 }, 8, [=](Settings_t& s) { shaders(s); s.bVPScaling = false; s.iUpscaling = UPSCALE_FSRCNNX8AR; s.bUpscalingSmall = true; s.iUpscalingSmall = UPSCALE_CatmullRom; } });
	c.push_back({ "swap effect Discard", large, 8, [](Settings_t& s) { s.iSwapEffect = SWAPEFFECT_Discard; } });
	c.push_back({ "render ahead off", large, 8, [](Settings_t& s) { s.bDlssRenderAhead = false; } });
	c.push_back({ "Super Resolution asked for", large, 8, [](Settings_t& s) { s.iVPSuperRes = SUPERRES_1440p; } });
	for (int k = 0; k < SDRTM_COUNT; k++) {
		c.push_back({ std::format("HDR film to SDR, method {}", k), large, 2084, [=](Settings_t& s) { shaders(s); s.iSdrToneMappingType = k; } });
	}
	c.push_back({ "HDR film to SDR, 200 nits", large, 2084, [=](Settings_t& s) { shaders(s); s.iSDRDisplayNits = 200; } });
	c.push_back({ "HDR film, not converted", large, 2084, [=](Settings_t& s) { shaders(s); s.bConvertToSdr = false; } });
	for (int k = 1; k <= 7; k++) {
		c.push_back({ std::format("HDR film, local tone mapping {}", k), large, 2084, [=](Settings_t& s) { shaders(s); s.bHdrLocalToneMapping = true; s.iHdrLocalToneMappingType = k; } });
	}
	c.push_back({ "HDR film, shaders, reduced", less, 2084, shaders });
	for (int k = 1; k <= 3; k++) {
		c.push_back({ std::format("frame generation {}", k), large, 8, [=](Settings_t& s) { s.iFrameGen = k; } });
	}
	// The network, and the grain over it as the last step, after each of the steps that take the dither
	// on without it: two in a row, none and then level 3, whose difference is the grain and nothing else.
	const std::tuple<const char*, SIZE, int, std::function<void(Settings_t&)>> grained[] = {
		{ "shaders 1:1", even, 8, shaders },
		{ "the processor's planes, enlarged", large, 8, [](Settings_t&) {} },
		{ "chroma before the processor, ten bits", twice, 10, [](Settings_t& s) { s.bVPReplaceChroma = true; } },
		{ "Jinc2m", twice, 8, [=](Settings_t& s) { shaders(s); s.bVPScaling = false; s.iUpscaling = UPSCALE_Jinc2; } },
		{ "FSRCNNX and CAS", twice, 8, [=](Settings_t& s) { shaders(s); s.bVPScaling = false; s.iUpscaling = UPSCALE_FSRCNNX8AR; s.iSharpen = SHARPEN_CAS; } },
		{ "no dither", even, 8, [=](Settings_t& s) { shaders(s); s.bUseDither = false; } },
		{ "HDR film to SDR", large, 2084, shaders },
	};
	for (const auto& [name, window, source, set] : grained) {
		for (const int grain : { 0, 3 }) {
			c.push_back({ std::format("Neural Deblock, {}, grain {}", name, grain), window, source, [=](Settings_t& s) { set(s); s.iDeblock = DEBLOCK_Net; s.iCleanGrain = grain; } });
		}
	}
	// Added since, at the end, so that a case keeps the number an older folder has it under.
	for (const int level : { 1, 3, 5 }) {
		c.push_back({ std::format("Grid Deblock level {}", level), even, 8, [=](Settings_t& s) { shaders(s); s.iDeblock = DEBLOCK_Grid; s.iDeblockLevel = level; } });
		c.push_back({ std::format("Grid Deblock level {}, the processor's planes", level), large, 8, [=](Settings_t& s) { s.iDeblock = DEBLOCK_Grid; s.iDeblockLevel = level; } });
		c.push_back({ std::format("Neural Deblock level {}, the processor's planes", level), large, 8, [=](Settings_t& s) { s.iDeblock = DEBLOCK_Net; s.iDeblockLevel = level; } });
	}
	c.push_back({ "chroma before the processor, which resizes, eight bits", large, 8, [](Settings_t& s) { s.bVPReplaceChroma = true; } });
	c.push_back({ "the processor, ten bits, reduced", less, 10, [](Settings_t&) {} });
	c.push_back({ "the processor, the shaders enlarging", twice, 8, [](Settings_t& s) { s.bVPScaling = false; s.iUpscaling = UPSCALE_FSRCNNX16AR; s.iSharpen = SHARPEN_CAS; } });
	c.push_back({ "the same, ten bits and the chroma replaced", twice, 10, [](Settings_t& s) { s.bVPScaling = false; s.bVPReplaceChroma = true; s.iUpscaling = UPSCALE_FSRCNNX16AR; s.iSharpen = SHARPEN_CAS; } });
	return c;
}

static int RunParity(HMODULE hFilter, const std::wstring& folder, const int only)
{
	CreateDirectoryW(folder.c_str(), nullptr);
	using PFN_DllGetClassObject = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*);
	const auto pfnGetClassObject = (PFN_DllGetClassObject)GetProcAddress(hFilter, "DllGetClassObject");
	const std::vector<ParityCase> cases = ParityCases();
	const int left = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) + 64;
	int failed = 0;
	for (int i = 0; i < (int)cases.size(); i++) {
		if (only >= 0 && i != only) {
			continue;
		}
		const ParityCase& q = cases[i];
		g_bChroma10 = q.source != 8;
		g_bPq = q.source == 2084;
		HWND hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"RenderAheadTest", L"parity", WS_POPUP | WS_CLIPCHILDREN,
			left, 0, q.window.cx, q.window.cy, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
		ShowWindow(hwnd, SW_SHOWNOACTIVATE);
		std::string error;
		std::vector<BYTE> bgra, saved;
		int w = 0, h = 0, sw = 0, sh = 0;
		{
			HRESULT hr = S_OK;
			CComPtr<IFilterGraph2> pGraph;
			CComPtr<IClassFactory> pFactory;
			CComPtr<IBaseFilter> pRenderer;
			pGraph.CoCreateInstance(CLSID_FilterGraph, nullptr, CLSCTX_INPROC_SERVER);
			CComPtr<IBaseFilter> pSource = new CFilmSource(&hr, 1280, 720);
			if (!pGraph || !pfnGetClassObject || FAILED(pfnGetClassObject(CLSID_MpcVideoRenderer, IID_IClassFactory, (LPVOID*)&pFactory))
					|| FAILED(pFactory->CreateInstance(nullptr, IID_IBaseFilter, (void**)&pRenderer))) {
				printf("the renderer could not be created\n");
				return 1;
			}
			CComQIPtr<IVideoRenderer> pVR(pRenderer.p);
			Settings_t sets;
			sets.bUseD3D11 = true;
			sets.bHdrPassthrough = false;
			sets.iHdrToggleDisplay = HDRTD_Disabled;
			q.set(sets);
			pVR->SetSettings(sets);
			pGraph->AddFilter(pSource, L"Still");
			pGraph->AddFilter(pRenderer, L"MPC Video Renderer");
			hr = pGraph->ConnectDirect(GetPin(pSource, PINDIR_OUTPUT), GetPin(pRenderer, PINDIR_INPUT), nullptr);
			if (FAILED(hr)) {
				error = "connection failed";
			} else {
				CComQIPtr<IVideoWindow> pVW(pRenderer.p);
				CComQIPtr<IBasicVideo> pBV(pRenderer.p);
				CComQIPtr<IMediaControl> pMC(pGraph.p);
				pVW->put_Owner((OAHWND)hwnd);
				pVW->put_WindowStyle(WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);
				pVW->SetWindowPosition(0, 0, q.window.cx, q.window.cy);
				pBV->SetDestinationPosition(0, 0, q.window.cx, q.window.cy);
				pMC->Run();
				Pump(900);
				pMC->Pause();
				Pump(250);
				if (!GrabDisplayed(pRenderer, bgra, w, h)) {
					error = "no picture";
				}
				long size = 0;
				if (SUCCEEDED(pBV->GetCurrentImage(&size, nullptr)) && size > (long)sizeof(BITMAPINFOHEADER)) {
					std::vector<BYTE> dib(size);
					if (SUCCEEDED(pBV->GetCurrentImage(&size, reinterpret_cast<long*>(dib.data())))) {
						const auto bih = (const BITMAPINFOHEADER*)dib.data();
						if (bih->biBitCount == 32) {
							sw = bih->biWidth;
							sh = std::abs(bih->biHeight);
							saved.assign(dib.begin() + sizeof(BITMAPINFOHEADER), dib.end());
						}
					}
				}
				pMC->Stop();
				pVW->put_Visible(OAFALSE);
				pVW->put_Owner(0);
			}
			pGraph->RemoveFilter(pRenderer);
			pGraph->RemoveFilter(pSource);
		}
		DestroyWindow(hwnd);
		const auto keep = [&](const wchar_t* what, const std::vector<BYTE>& data, int kw, int kh) {
			if (FILE* f = _wfopen(std::format(L"{}\\{:03}_{}.bgra", folder, i, what).c_str(), L"wb")) {
				const int head[2] = { kw, kh };
				fwrite(head, 4, 2, f);
				fwrite(data.data(), 1, data.size(), f);
				fclose(f);
			}
		};
		keep(L"shown", bgra, w, h);
		keep(L"saved", saved, sw, sh);
		failed += error.empty() ? 0 : 1;
		printf("%3d  %-55s %4dx%-4d saved %4dx%-4d %s\n", i, q.name.c_str(), w, h, sw, sh, error.c_str());
		fflush(stdout);
	}
	printf("%d of %d failed\n", failed, (int)cases.size());
	return failed ? 1 : 0;
}
