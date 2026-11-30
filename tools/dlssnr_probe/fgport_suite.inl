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

#include "FrameGen/vfg/VfgGenerator.h"

namespace temporal {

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
