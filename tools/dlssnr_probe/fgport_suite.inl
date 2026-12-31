// --tfgport: the filter's NVIDIA VFG (CVfgGenerator, its textures handed to CUDA on the GPU)
// against the bench's (CFgVfg, the same pictures uploaded from the host), on a pair of the
// film of --tfggen, at 1080p and at 4K.
//
// Included by harness.cpp after fggen_suite.inl. The same pair, the same model (medium), its
// own cut test off in both: the picture half way must come out the same to the bit. Then the
// instant as the filter gives it, Timestep, against the bench's multiplier and index, at 2/5:
// how far apart. Then what the filter's costs: the model's loading, and the GPU a picture made,
// read from CUDA's events as the renderer reads them. Then the lines its motion is measured on
// (CVfgGenerator::Ensure), each model on a quarter, a third, a half, two thirds of a 1080p film's
// picture and the whole of it: that the number is taken, again and again in one process, that
// its own comes back to the bit, and that the environment is left as it was. The runtime is the
// wheel's, beside the
// harness (external\nvidia-vfx), named to the filter's class by MPCVR_VFX_DIR.
//
// With MPCVR_VFG_TEST in the environment, a GPU older than those VFG is made for instead, imitated:
// 86, the runtime takes it all the same and the pictures are made; 86,fail, it refuses it. What the
// class then says, that it is not tried twice in a process, and what the try took and left behind.
// "miss3": one of its pictures in three fails, through the renderer's frame maker.

#include <psapi.h>
#include "FrameGen/vfg/VfgGenerator.h"

namespace temporal {

static int RunFgOlder(ID3D11Device* dev, const std::wstring& test)
{
	const bool bOlder = _wtoi(test.c_str()) > 0 && _wtoi(test.c_str()) < 89;
	const bool bRefuses = test.find(L"fail") != std::wstring::npos;
	Out("  MPCVR_VFG_TEST=%s: %s GPU, whose model %s\n", (const char*)CW2A(test.c_str()),
		bOlder ? "an older" : "this", bRefuses ? "is refused" : "loads");
	const std::wstring runtime = CVfgGenerator::FindRuntime();
	CComPtr<IDXGIDevice> dxgi;
	CComPtr<IDXGIAdapter> adapter;
	if (runtime.empty() || FAILED(dev->QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter))) {
		Check(false, "the VFG runtime beside the harness, and the adapter");
		return 1;
	}
	const auto PrivateMB = []() {
		PROCESS_MEMORY_COUNTERS_EX pmc = {};
		GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof(pmc));
		return pmc.PrivateUsage / 1048576.0;
	};
	const auto VideoMB = [&adapter]() {
		DXGI_QUERY_VIDEO_MEMORY_INFO info = {};
		CComQIPtr<IDXGIAdapter3> adapter3(adapter);
		return adapter3 && SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)) ? info.CurrentUsage / 1048576.0 : -1.0;
	};
	int failures = 0;
	const auto Must = [&failures](const bool ok, const std::string& what) {
		Check(ok, what.c_str());
		failures += ok ? 0 : 1;
	};
	Must(CVfgGenerator::RuledOut(adapter, L"") == bOlder, "without the runtime, an older GPU is ruled out, and another is not");
	Must(!CVfgGenerator::RuledOut(adapter, runtime), "with it, neither is before it has been tried");
	Out("  before: %.0f MB of the process's own memory, %.0f of video memory\n", PrivateMB(), VideoMB());
	CVfgGenerator vfg;
	for (int film = 0; film < 3; film++) {
		// As CFrameMaker::StartVfg has it.
		LARGE_INTEGER start, end, frequency;
		QueryPerformanceCounter(&start);
		bool ok = vfg.Init(dev) && vfg.Ensure(1920, 1080, DXGI_FORMAT_B8G8R8A8_UNORM, CVfgGenerator::Medium);
		const double warmMs = ok ? vfg.WarmUp() : -1.0;
		ok = ok && !vfg.Refused();
		QueryPerformanceCounter(&end);
		QueryPerformanceFrequency(&frequency);
		const double ms = 1000.0 * (end.QuadPart - start.QuadPart) / frequency.QuadPart;
		const std::wstring status = vfg.Status(), detail = vfg.Detail();
		const double heldMB = PrivateMB(), heldVideoMB = VideoMB();
		vfg.Release();
		Out("  film %d: %s in %.1f ms (%.2f ms a picture), \"%s\"%s%s; %.0f MB and %.0f of video memory, %.0f and %.0f once let go\n",
			film + 1, ok ? "it runs" : "it does not", ms, warmMs, (const char*)CW2A(status.c_str()), detail.empty() ? "" : ", ",
			(const char*)CW2A(detail.c_str()), heldMB, heldVideoMB, PrivateMB(), VideoMB());
		Must(ok == !bRefuses, bRefuses ? "it is refused" : "it runs");
		if (bRefuses) {
			Must(status == (bOlder ? L"no VFG compatible GPU" : L"VFG failed to load, error -1999"), "and the statistics' words say so");
			Must(CVfgGenerator::RuledOut(adapter, runtime) == bOlder, "an older GPU is ruled out from there on, another is not");
			Must(film == 0 || !bOlder || ms < 5.0, "and is not tried again");
		} else {
			Must(!CVfgGenerator::RuledOut(adapter, runtime), "and is not ruled out");
		}
	}
	return failures;
}

// VFG loaded and failing on some of its pictures: each is made all the same, by OccFGv3, and counted, the
// Motion line staying VFG's; and VFG left, what its stand-in then makes and says, and its coming back once it
// is asked for again. When it is left is the renderer's to say (CDX11VideoProcessor::VfgFails).
static int RunFgMisses(ID3D11Device* dev, ID3D11DeviceContext* ctx, const int every)
{
	int failures = 0;
	const auto Must = [&failures](const bool ok, const std::string& what) {
		Check(ok, what.c_str());
		failures += ok ? 0 : 1;
	};
	constexpr int W = 1280, H = 720;
	std::vector<uint8_t> a((size_t)4 * W * H), b(a.size());
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			for (int c = 0; c < 4; c++) {   // waves, the second picture's 12 pixels on
				const auto at = [&](const int px) { return (uint8_t)(128 + 60 * std::sin(px * 0.071 + c) + 50 * std::sin(y * 0.053 + px * 0.017)); };
				a[4 * ((size_t)y * W + x) + c] = c == 3 ? 255 : at(x);
				b[4 * ((size_t)y * W + x) + c] = c == 3 ? 255 : at(x - 12);
			}
		}
	}
	Tex2D_t texA, texB;
	CStabilizerPasses sp;
	std::string error;
	CFrameMaker maker;
	using Gen = CFrameMaker::Generator;
	using Own = CFrameMaker::Own;
	const CRect whole(0, 0, W, H);
	const auto Take = [&](const int n) {
		bool bStarted = false;
		return maker.Take(dev, ctx, (n & 1 ? texB : texA).pTexture, whole, bStarted);
	};
	const auto Prepare = [&] {
		return maker.Prepare(dev, ctx, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(), sp.SamplerLinear());
	};
	const auto Loaded = [&] {
		for (int i = 0; i < 100 && Prepare() && maker.VfgLoading(); i++) {
			Sleep(100);
		}
		return maker.MakesVfg();
	};
	maker.SetGenerator(Gen::Vfg, CVfgGenerator::Medium, Own::OccFGv3);
	bool ok = SUCCEEDED(texA.Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader))
		&& SUCCEEDED(texB.Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader)) && sp.Init(dev, error);
	if (ok) {
		ctx->UpdateSubresource(texA.pTexture, 0, nullptr, a.data(), 4 * W, 0);
		ctx->UpdateSubresource(texB.pTexture, 0, nullptr, b.data(), 4 * W, 0);
		ok = Take(0) && Take(1) && Loaded();
	}
	Must(ok, "the frame maker with VFG loaded");
	if (!ok) {
		return failures;
	}
	// Twelve pairs, a picture of each: whoever makes it, it is nearer the two drawn ones than they are
	// to each other, and not left as the one before had it.
	const auto Near = [&](const int index) {
		std::vector<uint8_t> made;
		if (!ReadTexture(dev, ctx, maker.Made(index).pTexture, 4, made)) {
			return false;
		}
		// VFG's are in the drawn pictures' format, OccFGv3's in R8G8B8A8.
		const size_t swap = maker.Made(index).desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM ? 2 : 0;
		double toA = 0, toB = 0, apart = 0;
		for (size_t i = 0; i < made.size(); i++) {
			if ((i & 3) != 3) {
				const size_t from = (i & 1) ? i : i ^ swap;
				toA += std::abs((int)made[from] - (int)a[i]);
				toB += std::abs((int)made[from] - (int)b[i]);
				apart += std::abs((int)b[i] - (int)a[i]);
			}
		}
		return std::max(toA, toB) < 0.7 * apart;
	};
	constexpr int kPictures = 12;
	int made = 0, own = 0, between = 0, line = 0;
	unsigned longest = 0;
	for (int k = 0; k < kPictures; k++) {
		made += maker.Make(ctx, 0.5f, 0, nullptr, 0, false) ? 1 : 0;
		own += maker.LastMotion() == CFrameMaker::Motion::Vfg ? 0 : 1;
		between += Near(0) ? 1 : 0;
		line += maker.MotionText().find(L"NVIDIA VFG's own") == 0 && maker.PairMotionMs() < 0 ? 1 : 0;
		longest = std::max(longest, maker.VfgMissedInARow());
		Take(k);
	}
	const int asked = kPictures / every;
	Out("  one in %d of VFG's fails: %d of %d frames made, %d by OccFGv3, %u counted (%s), %u in a row at most; \"%s\"\n", every, made, kPictures, own,
		maker.VfgMissed(), (const char*)CW2A(maker.VfgError().c_str()), longest, (const char*)CW2A(maker.VfgDetail().c_str()));
	Must(made == kPictures && between == kPictures, "every frame is made, and is one between the two");
	Must(own == asked && maker.VfgMissed() == (unsigned)asked && longest == (every == 1 ? (unsigned)kPictures : asked ? 1u : 0u), "those VFG fails on are OccFGv3's, and counted");
	Must(asked == 0 || maker.VfgError() == L"error -1999", "with the error's number");
	Must(line == kPictures, "the Motion line stays VFG's");
	Must(maker.MakesVfg() && maker.VfgWhyNot().empty(), "and VFG is not left by the frame maker itself");

	const std::wstring why = L"VFG " + maker.VfgError();
	maker.LeaveVfg(why);
	const bool bMade = maker.Make(ctx, 0.5f, 0, nullptr, 0, false);
	Out("  left: %s, \"%s\", motion \"%s\"\n", (const char*)CW2A(maker.OwnName()), (const char*)CW2A(maker.VfgWhyNot().c_str()),
		(const char*)CW2A(maker.MotionText().c_str()));
	Must(bMade && Near(0) && !maker.MakesVfg() && maker.Wanted() == Gen::OccFGv3 && maker.SteppedOffVfg() && maker.VfgWhyNot() == why
		&& maker.MotionText().find(L"for OccFGv3") != std::wstring::npos, "left, OccFGv3 makes the frames and VFG's error is the reason given");
	maker.SetGenerator(Gen::Vfg, CVfgGenerator::Medium, Own::OccFGv3);
	Must(Loaded() && maker.VfgMissed() == 0 && maker.VfgWhyNot().empty(), "asked for again, VFG is loaded again and its count starts anew");
	return failures;
}

static int RunFgPort(ID3D11Device* dev, ID3D11DeviceContext* ctx)
{
	Head("NVIDIA VFG: the filter's against the bench's");
	g_report = _wfopen(L"temporal_results_fgport.txt", L"w");
	const HRESULT coInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	CComPtr<IWICImagingFactory> factory;
	CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
	wchar_t libs[MAX_PATH] = {};
	GetFullPathNameW(L"..\\..\\external\\nvidia-vfx\\wheel\\nvvfx\\libs", MAX_PATH, libs, nullptr);
	SetEnvironmentVariableW(L"MPCVR_VFX_DIR", libs);
	wchar_t test[32] = {};
	if (GetEnvironmentVariableW(L"MPCVR_VFG_TEST", test, (DWORD)std::size(test))) {
		const wchar_t* const miss = wcsstr(test, L"miss");
		const int older = miss ? RunFgMisses(dev, ctx, std::max(_wtoi(miss + 4), 1)) : RunFgOlder(dev, test);
		factory.Release();
		if (g_report) {
			fclose(g_report);
			g_report = nullptr;
		}
		if (SUCCEEDED(coInit)) {
			CoUninitialize();
		}
		return older;
	}
	int failures = 0;
	const bool bRuntime = !CVfgGenerator::FindRuntime().empty();
	if (!bRuntime) {
		Out("  (the VFG runtime is not beside the harness, external\\nvidia-vfx: not measured)\n");
	}

	for (const auto [W, H] : { std::pair{ 1920, 1080 }, std::pair{ 3840, 2160 } }) {
		if (!bRuntime) {
			break;
		}
		std::vector<FgSegment> segs;
		std::string error;
		if (!factory || !LoadFgSegments(factory, W, H, segs, error) || segs.empty() || segs[0].pics.size() < 6) {
			Check(false, ("the film's pictures: " + error).c_str());
			failures++;
			break;
		}
		const std::vector<uint8_t>& before = segs[0].pics[2];
		const std::vector<uint8_t>& truth = segs[0].pics[3];
		const std::vector<uint8_t>& now = segs[0].pics[4];
		FgPair p;
		p.W = W;
		p.H = H;
		p.before = &before;
		p.now = &now;

		// The bench's, from the host: half way, as a multiplier of 2 and the first index.
		CFgVfg bench(1, false);
		std::vector<uint8_t> benchHalf, benchTwoFifths;
		double benchMs = 0;
		bool ok = bench.Make(dev, ctx, p, 0.5f, 1, 1, benchHalf, benchMs, error)
			&& bench.Make(dev, ctx, p, 0.4f, 2, 4, benchTwoFifths, benchMs, error);
		Check(ok, std::format("the bench's VFG at {}x{}{}", W, H, ok ? "" : ": " + error).c_str());
		if (!ok) {
			failures++;
			continue;
		}

		// The filter's, on textures.
		CVfgGenerator vfg;
		Tex2D_t texBefore, texNow, texOut;
		ok = vfg.Init(dev) && vfg.Ensure(W, H, DXGI_FORMAT_B8G8R8A8_UNORM, CVfgGenerator::Medium)
			&& SUCCEEDED(texBefore.Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader))
			&& SUCCEEDED(texNow.Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader))
			&& SUCCEEDED(texOut.Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader));
		Check(ok, std::format("the filter's VFG at {}x{} ({})", W, H, (const char*)CW2A(vfg.Status().c_str())).c_str());
		if (!ok) {
			failures++;
			continue;
		}
		ctx->UpdateSubresource(texBefore.pTexture, 0, nullptr, before.data(), 4 * W, 0);
		ctx->UpdateSubresource(texNow.pTexture, 0, nullptr, now.data(), 4 * W, 0);
		std::vector<uint8_t> half, twoFifths;
		ok = vfg.Make(ctx, texBefore.pTexture, texNow.pTexture, true, false, 0.5f, texOut.pTexture)
			&& ReadTexture(dev, ctx, texOut.pTexture, 4, half)
			&& vfg.Make(ctx, texBefore.pTexture, texNow.pTexture, false, false, 0.4f, texOut.pTexture)
			&& ReadTexture(dev, ctx, texOut.pTexture, 4, twoFifths);
		Check(ok, std::format("the filter's VFG made its pictures at {}x{} ({})", W, H, (const char*)CW2A(vfg.Status().c_str())).c_str());
		if (!ok) {
			failures++;
			continue;
		}
		const auto Apart = [&](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int& worst) {
			size_t n = 0;
			worst = 0;
			for (size_t i = 0; i < a.size() && i < b.size(); i++) {
				if ((i & 3) == 3) {
					continue;
				}
				const int d = std::abs((int)a[i] - (int)b[i]);
				n += d ? 1 : 0;
				worst = std::max(worst, d);
			}
			return n;
		};
		int worstHalf = 0, worstFifths = 0;
		const size_t apartHalf = Apart(half, benchHalf, worstHalf);
		const size_t apartFifths = Apart(twoFifths, benchTwoFifths, worstFifths);
		Out("\n  %dx%d: half way, %zu values apart from the bench's, by %d at most; PSNR against the picture truly there %.2f dB (the bench's %.2f)\n",
			W, H, apartHalf, worstHalf, FgPsnr(truth, half, W, H, false, 0, 0), FgPsnr(truth, benchHalf, W, H, false, 0, 0));
		Out("  at 2/5, Timestep against a multiplier of 5 and index 2: %zu values apart, by %d at most\n", apartFifths, worstFifths);
		Check(apartHalf == 0, std::format("the filter's VFG makes the bench's picture to the bit at {}x{}", W, H).c_str());
		failures += apartHalf == 0 ? 0 : 1;

		// What it costs: the model's loading, then the GPU for a picture made, alternately a new
		// pair and the same one at another instant, as CUDA's events give it.
		std::vector<double> times;
		for (int k = 0; k < 12; k++) {
			if (!vfg.Make(ctx, texBefore.pTexture, texNow.pTexture, (k & 1) == 0, false, (k & 1) ? 0.6f : 0.4f, texOut.pTexture)) {
				break;
			}
			double ms = -1;
			for (int wait = 0; wait < 1000 && ms < 0; wait++) {
				ms = vfg.ReadMs();
				if (ms < 0) {
					Sleep(1);
				}
			}
			if (k >= 2 && ms >= 0) {
				times.push_back(ms);
			}
		}
		std::sort(times.begin(), times.end());
		Out("  the model loaded in %.0f ms; a picture made, median %.2f ms of GPU over %zu\n",
			vfg.LoadMs(), times.empty() ? -1.0 : times[times.size() / 2], times.size());
		// The lines its motion is measured on. Two pictures of two different numbers of lines are
		// never the same; the model's own, asked for again after them, is the one above.
		const auto Env = [](const char* name) {
			const auto get = reinterpret_cast<char* (__cdecl*)(const char*)>(GetProcAddress(GetModuleHandleW(L"ucrtbase.dll"), "getenv"));
			const char* value = get ? get(name) : nullptr;
			return std::string(value ? value : "");
		};
		Out("  the lines the motion is measured on, %dx%d: PSNR of the picture half way, and the GPU's median\n", W, H);
		for (const unsigned mode : { (unsigned)CVfgGenerator::Low, (unsigned)CVfgGenerator::Medium }) {
			std::vector<uint8_t> own, last;
			bool bTaken = true, bBack = true;
			for (const UINT lines : { 0u, 270u, 360u, 540u, 720u, 1080u, 0u }) {
				std::vector<uint8_t> made;
				ok = vfg.Ensure(W, H, DXGI_FORMAT_B8G8R8A8_UNORM, mode, lines)
					&& vfg.Make(ctx, texBefore.pTexture, texNow.pTexture, true, false, 0.5f, texOut.pTexture)
					&& ReadTexture(dev, ctx, texOut.pTexture, 4, made);
				times.clear();
				for (int k = 0; ok && k < 12; k++) {
					vfg.Make(ctx, texBefore.pTexture, texNow.pTexture, true, false, 0.5f, texOut.pTexture);
					double ms = -1;
					for (int wait = 0; wait < 1000 && ms < 0; wait++) {
						ms = vfg.ReadMs();
						if (ms < 0) {
							Sleep(1);
						}
					}
					if (k >= 2 && ms >= 0) {
						times.push_back(ms);
					}
				}
				std::sort(times.begin(), times.end());
				Out("    %-7s %4u lines%s  %6.2f dB  %6.2f ms\n", mode == CVfgGenerator::Low ? "low" : "medium", lines,
					lines ? "" : " (its own)", ok ? FgPsnr(truth, made, W, H, false, 0, 0) : 0.0, times.empty() ? -1.0 : times[times.size() / 2]);
				int worst = 0;
				if (lines == 0 && own.empty()) {
					own = made;
				} else if (lines == 0) {
					bBack = Apart(own, made, worst) == 0;
				} else if (lines == 540) {
					bTaken = bTaken && Apart(own, made, worst) == 0;   // what its own is
				} else {
					bTaken = bTaken && Apart(own, made, worst) > 0 && (last.empty() || Apart(last, made, worst) > 0);
				}
				last = made;
			}
			const char* name = mode == CVfgGenerator::Low ? "low" : "medium";
			Check(ok && bTaken, std::format("VFG's {} model takes the lines its motion is measured on, 540 being its own, at {}x{}", name, W, H).c_str());
			Check(ok && bBack, std::format("VFG's {} model asked for its own again makes the same picture at {}x{}", name, W, H).c_str());
			failures += ok && bTaken && bBack ? 0 : 1;
		}
		// What each model costs on an HDR picture of that size and of a wide film's: its loading,
		// its first pictures, then a new pair and another instant of the same one, on their own.
		Out("  what each model costs, 10 bits: the loading, the first picture on the CPU and on the GPU, the next four, the median; a pair's second picture\n");
		for (const int h : { H, W * 5 / 12 }) {
			Tex2D_t tb, tn, to;
			if (FAILED(tb.Create(dev, DXGI_FORMAT_R10G10B10A2_UNORM, W, h, Tex2D_DefaultShader))
					|| FAILED(tn.Create(dev, DXGI_FORMAT_R10G10B10A2_UNORM, W, h, Tex2D_DefaultShader))
					|| FAILED(to.Create(dev, DXGI_FORMAT_R10G10B10A2_UNORM, W, h, Tex2D_DefaultShader))) {
				break;
			}
			ctx->UpdateSubresource(tb.pTexture, 0, nullptr, before.data(), 4 * W, 0);
			ctx->UpdateSubresource(tn.pTexture, 0, nullptr, now.data(), 4 * W, 0);
			for (const unsigned mode : { (unsigned)CVfgGenerator::Low, (unsigned)CVfgGenerator::Medium, (unsigned)CVfgGenerator::High }) {
				for (const UINT lines : { 0u, 800u }) {
					if (lines && (mode == CVfgGenerator::High || H < 2160)) {
						continue;
					}
					vfg.Unregister();
					if (!vfg.Ensure(W, h, DXGI_FORMAT_R10G10B10A2_UNORM, mode, lines)) {
						Out("    %s at %dx%d: %s\n", mode == 0 ? "low" : mode == 1 ? "medium" : "high", W, h, (const char*)CW2A(vfg.Status().c_str()));
						continue;
					}
					std::vector<double> first, fresh, second;
					double cpuFirst = 0;
					for (int k = 0; k < 25; k++) {
						const bool bNew = k < 5 || (k & 1);
						LARGE_INTEGER a = {}, b = {}, f = {};
						QueryPerformanceFrequency(&f);
						QueryPerformanceCounter(&a);
						if (!vfg.Make(ctx, tb.pTexture, tn.pTexture, bNew, false, bNew ? 0.4f : 0.6f, to.pTexture)) {
							break;
						}
						QueryPerformanceCounter(&b);
						if (k == 0) {
							cpuFirst = (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)f.QuadPart;
						}
						double ms = -1;
						for (int wait = 0; wait < 2000 && ms < 0; wait++) {
							ms = vfg.ReadMs();
							if (ms < 0) {
								Sleep(1);
							}
						}
						(k < 5 ? first : bNew ? fresh : second).push_back(ms);
					}
					std::sort(fresh.begin(), fresh.end());
					std::sort(second.begin(), second.end());
					Out("    %-6s %4dx%d%s  loaded in %4.0f ms; first %6.1f ms of CPU, GPU", mode == 0 ? "low" : mode == 1 ? "medium" : "high", W, h,
						lines ? ", 800 lines" : "           ", vfg.LoadMs(), cpuFirst);
					for (const double ms : first) {
						Out(" %.1f", ms);
					}
					Out("; median %.2f, second %.2f ms\n", fresh.empty() ? -1.0 : fresh[fresh.size() / 2], second.empty() ? -1.0 : second[second.size() / 2]);
				}
			}
			vfg.Unregister();
		}
		// A pair's pictures one after another, as the renderer asks for them at 120Hz from a 24 fps
		// film: at 1/5 to 4/5, as instants (Timestep) and as the indices of a multiplier of 5. Does
		// VFG keep anything between the pictures of one pair when it is told they are of one
		// multiplication? Each picture's GPU time, the effect's run and all of it (the copies in,
		// on a pair's first, and out); and the two ways' pictures against each other.
		if (H == 2160) {
			const int h = W * 5 / 12;
			Out("  a pair's four pictures at 1/5 to 4/5, %dx%d, 10 bits: the run and all of it, ms of GPU, medians over 8 pairs\n", W, h);
			Tex2D_t tb, tn, to;
			if (SUCCEEDED(tb.Create(dev, DXGI_FORMAT_R10G10B10A2_UNORM, W, h, Tex2D_DefaultShader))
					&& SUCCEEDED(tn.Create(dev, DXGI_FORMAT_R10G10B10A2_UNORM, W, h, Tex2D_DefaultShader))
					&& SUCCEEDED(to.Create(dev, DXGI_FORMAT_R10G10B10A2_UNORM, W, h, Tex2D_DefaultShader))) {
				ctx->UpdateSubresource(tb.pTexture, 0, nullptr, before.data(), 4 * W, 0);
				ctx->UpdateSubresource(tn.pTexture, 0, nullptr, now.data(), 4 * W, 0);
				for (const unsigned mode : { (unsigned)CVfgGenerator::Low, (unsigned)CVfgGenerator::Medium }) {
					vfg.Unregister();
					if (!vfg.Ensure(W, h, DXGI_FORMAT_R10G10B10A2_UNORM, mode, 0)) {
						continue;
					}
					std::vector<uint8_t> asInstant[4], asIndex[4];
					for (const bool bIndexed : { false, true }) {
						std::vector<double> run[4], all[4];
						for (int pair = 0; pair < 10; pair++) {
							for (int k = 1; k <= 4; k++) {
								if (!vfg.Make(ctx, tb.pTexture, tn.pTexture, k == 1, false, k / 5.0f, to.pTexture, bIndexed ? 5 : 0, bIndexed ? k : 0)) {
									break;
								}
								double ms = -1;
								for (int wait = 0; wait < 2000 && ms < 0; wait++) {
									ms = vfg.ReadMs();
									if (ms < 0) {
										Sleep(1);
									}
								}
								if (pair >= 2) {
									run[k - 1].push_back(ms);
									all[k - 1].push_back(vfg.LastAllMs());
								}
								if (pair == 9) {
									ReadTexture(dev, ctx, to.pTexture, 4, bIndexed ? asIndex[k - 1] : asInstant[k - 1]);
								}
							}
						}
						Out("    %-6s %-12s", mode == 0 ? "low" : "medium", bIndexed ? "as indices" : "as instants");
						for (int k = 0; k < 4; k++) {
							std::sort(run[k].begin(), run[k].end());
							std::sort(all[k].begin(), all[k].end());
							Out("  %d/5: %5.2f, %5.2f", k + 1, run[k].empty() ? -1.0 : run[k][run[k].size() / 2], all[k].empty() ? -1.0 : all[k][all[k].size() / 2]);
						}
						Out("\n");
					}
					Out("    %-6s the two ways' pictures, values apart:", mode == 0 ? "low" : "medium");
					for (int k = 0; k < 4; k++) {
						int worst = 0;
						Out(" %zu (by %d)", Apart(asInstant[k], asIndex[k], worst), worst);
					}
					Out("\n");
					// A pair that follows the last one, its picture before not copied again: the
					// same picture as the pair copied whole, and the copies' time.
					Tex2D_t tc;
					std::vector<uint8_t> whole, followed;
					std::vector<double> allWhole, allFollowed;
					if (SUCCEEDED(tc.Create(dev, DXGI_FORMAT_R10G10B10A2_UNORM, W, h, Tex2D_DefaultShader))) {
						const std::vector<uint8_t>& later = segs[0].pics[5];
						ctx->UpdateSubresource(tc.pTexture, 0, nullptr, later.data(), 4 * W, 0);
						for (int round = 0; round < 10; round++) {
							for (const bool bFollow : { false, true }) {
								// (before, now), then (now, later), followed or copied whole.
								bool made = vfg.Make(ctx, tb.pTexture, tn.pTexture, true, false, 0.5f, to.pTexture);
								double ms = -1;
								for (int wait = 0; wait < 2000 && ms < 0; wait++) {
									ms = vfg.ReadMs();
									Sleep(ms < 0 ? 1 : 0);
								}
								made = made && vfg.Make(ctx, tn.pTexture, tc.pTexture, true, false, 0.5f, to.pTexture, 0, 0, bFollow);
								ms = -1;
								for (int wait = 0; wait < 2000 && ms < 0; wait++) {
									ms = vfg.ReadMs();
									Sleep(ms < 0 ? 1 : 0);
								}
								if (made && round >= 2) {
									(bFollow ? allFollowed : allWhole).push_back(vfg.LastAllMs() - ms);
								}
								if (made && round == 9) {
									ReadTexture(dev, ctx, to.pTexture, 4, bFollow ? followed : whole);
								}
							}
						}
						std::sort(allWhole.begin(), allWhole.end());
						std::sort(allFollowed.begin(), allFollowed.end());
						int worst = 0;
						const size_t apart = Apart(whole, followed, worst);
						Out("    %-6s a pair that follows: the copies %.2f ms, %.2f copied whole; the picture %zu values apart (by %d)\n",
							mode == 0 ? "low" : "medium", allFollowed.empty() ? -1.0 : allFollowed[allFollowed.size() / 2],
							allWhole.empty() ? -1.0 : allWhole[allWhole.size() / 2], apart, worst);
						Check(!whole.empty() && apart == 0, std::format("VFG's {} model, a pair that follows, makes the picture of the pair copied whole",
							mode == 0 ? "low" : "medium").c_str());
						failures += !whole.empty() && apart == 0 ? 0 : 1;
					}
				}
				vfg.Unregister();
			}
		}
		vfg.Ensure(W, H, DXGI_FORMAT_B8G8R8A8_UNORM, CVfgGenerator::Low, 270);
		const bool bPut = Env("FGX_FLOW_RESOLUTION") == "270" && Env("FGX_LARGE_FLOW_RESOLUTION") == "270";
		vfg.Release();
		const bool bEnv = bPut && Env("FGX_FLOW_RESOLUTION").empty() && Env("FGX_LARGE_FLOW_RESOLUTION").empty();
		Check(bEnv, "the environment is left as it was once VFG is let go");
		failures += bEnv ? 0 : 1;
	}

	if (g_report) {
		fclose(g_report);
		g_report = nullptr;
	}
	factory.Release();   // before COM goes
	if (SUCCEEDED(coInit)) {
		CoUninitialize();
	}
	return failures ? 1 : 0;
}

} // namespace temporal
