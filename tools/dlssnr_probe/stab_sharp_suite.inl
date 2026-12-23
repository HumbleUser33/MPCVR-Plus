// --tstabsharp: the stabilizer's history read by Catmull-Rom instead of a bilinear, on DLSS 5 NR's real
// output (ps_dlss_stabilize.hlsl, SHARP; in the player, MPCVR_STAB_HISTORY=1).
//
//   dlssnr_harness --tstabsharp [--timage <png>]                       scenes of known motion
//   dlssnr_harness --tstabsharp --clip <in.yuv> <w> <h> <first> <n>    a film, planar 4:2:0 of 8 bits
//                  [--save <folder>]                                   and pictures of it, BGRA, every 8th measured
//
// Both histories steady the very same output of the network, given the vectors the filter gives it, so
// that nothing but the read differs. What the network adds to the picture is out - in; of that:
//   fine      the share of its finest part (what a 5x5 mean takes away) that is still there, projected on
//             the network's own: 100 % with no stabilizer
//   whole     the same of all of it
//   shimmer   its change from a picture to the next once blurred over 17 pixels, along the true motion, or on
//             a film where the film itself is still; against the network's own, 1.00 with no stabilizer
//   flicker   the same of its finest part
//   trail     with an object passing: the mean difference from the same scene without it, where it was in the
//             last eight pictures and is no longer, x1000
//   apart     the mean and the 99.9th percentile of the difference between the two, in codes of 8 bits

namespace temporal {
namespace stabsharp {

typedef std::vector<float> Plane;

static void Box(const Plane& in, const int W, const int H, const int r, Plane& out)
{
	Plane mid(in.size());
	out.resize(in.size());
	const float scale = 1.0f / (2 * r + 1);
	for (int y = 0; y < H; y++) {
		const float* a = &in[(size_t)y * W];
		float* o = &mid[(size_t)y * W];
		double sum = 0;
		for (int x = -r; x <= r; x++) {
			sum += a[std::clamp(x, 0, W - 1)];
		}
		for (int x = 0; x < W; x++) {
			o[x] = (float)sum * scale;
			sum += a[std::min(x + r + 1, W - 1)] - a[std::max(x - r, 0)];
		}
	}
	std::vector<double> sums(W, 0.0);
	for (int y = -r; y <= r; y++) {
		const float* a = &mid[(size_t)std::clamp(y, 0, H - 1) * W];
		for (int x = 0; x < W; x++) {
			sums[x] += a[x];
		}
	}
	for (int y = 0; y < H; y++) {
		const float* in1 = &mid[(size_t)std::min(y + r + 1, H - 1) * W];
		const float* out1 = &mid[(size_t)std::max(y - r, 0) * W];
		float* o = &out[(size_t)y * W];
		for (int x = 0; x < W; x++) {
			o[x] = (float)sums[x] * scale;
			sums[x] += in1[x] - out1[x];
		}
	}
}

static bool ReadLuma(ID3D11DeviceContext* ctx, ID3D11Texture2D* stage, ID3D11Texture2D* tex, const int W, const int H, Plane& luma, std::vector<uint8_t>* bgra = nullptr)
{
	ctx->CopyResource(stage, tex);
	D3D11_MAPPED_SUBRESOURCE mr = {};
	if (FAILED(ctx->Map(stage, 0, D3D11_MAP_READ, 0, &mr))) {
		return false;
	}
	luma.resize((size_t)W * H);
	if (bgra) {
		bgra->resize((size_t)W * H * 4);
	}
	std::vector<float> row(4 * (size_t)W);
	for (int y = 0; y < H; y++) {
		DirectX::PackedVector::XMConvertHalfToFloatStream(row.data(), sizeof(float), (const HALF*)((const BYTE*)mr.pData + (size_t)y * mr.RowPitch), sizeof(HALF), row.size());
		for (int x = 0; x < W; x++) {
			const float* p = &row[4 * (size_t)x];
			luma[(size_t)y * W + x] = 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2];
			for (int c = 0; bgra && c < 4; c++) {
				(*bgra)[((size_t)y * W + x) * 4 + c] = c == 3 ? 255 : (uint8_t)std::lround(std::clamp(p[2 - c], 0.0f, 1.0f) * 255.0f);
			}
		}
	}
	ctx->Unmap(stage, 0);
	return true;
}

// mean |now - before taken where it came from|, `margin` in from the sides, where `where` says (all without it)
static double Change(const Plane& now, const Plane& before, const int W, const int H, const float vx, const float vy, const std::vector<uint8_t>* where)
{
	double sum = 0;
	long long n = 0;
	const int margin = 24, x0 = (int)std::floor(-vx), y0 = (int)std::floor(-vy);
	const float tx = -vx - x0, ty = -vy - y0;
	for (int y = margin; y < H - margin; y++) {
		for (int x = margin; x < W - margin; x++) {
			const size_t i = (size_t)y * W + x;
			if (where && !(*where)[i]) {
				continue;
			}
			const float* a = &before[(size_t)(y + y0) * W + x + x0];
			const float b = (a[0] * (1 - tx) + a[1] * tx) * (1 - ty) + (a[W] * (1 - tx) + a[W + 1] * tx) * ty;
			sum += std::abs(now[i] - b);
			n++;
		}
	}
	return n ? sum / n : 0;
}

struct Scene {
	const char* name;
	float vx, vy;           // the picture's motion
	float ux, uy;           // the object's; 0, 0: none
	int without;            // the scene that is this one without its object, or -1
};

struct Sums {
	double fine = 0, whole = 0, shimmer = 0, flicker = 0, trail = 0;
};

static int Run(ID3D11Device* dev, ID3D11DeviceContext* ctx, CDlssNR& dlss, const wchar_t* imagePath, const wchar_t* clip, int W, int H, const int first, const int count, const std::wstring& save)
{
	Head("The stabilizer's history: a bilinear or Catmull-Rom, on DLSS 5 NR's own output");
	const bool bFilm = clip && clip[0];
	if (!bFilm) {
		W = 1920;
		H = 1080;
	}
	const int BW = 2400, BH = 1350, OW = 480, OH = 320, warm = 16;
	const int frames = bFilm ? count : warm + 16;
	static const Scene scenes[] = {
		{ "still",                                        0.0f, 0.0f,  0.0f, 0.0f, -1 },
		{ "(0.5, 0.2) px a picture",                      0.5f, 0.2f,  0.0f, 0.0f, -1 },
		{ "(0.5, 0.5) px a picture",                      0.5f, 0.5f,  0.0f, 0.0f, -1 },
		{ "(3, 1) px a picture",                          3.0f, 1.0f,  0.0f, 0.0f, -1 },
		{ "an object at (12, 4) over (0.5, 0.2)",         0.5f, 0.2f, 12.0f, 4.0f,  1 },
		{ "an object at (4.3, 1.4) over the still one",   0.0f, 0.0f,  4.3f, 1.4f,  0 },
	};
	const int nScenes = bFilm ? 1 : (int)std::size(scenes);

	const HRESULT coInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	CComPtr<IWICImagingFactory> factory;
	CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
	std::vector<float> background, objectPicture;
	std::string error;
	FILE* film = bFilm ? _wfopen(clip, L"rb") : nullptr;
	bool ok = bFilm ? film != nullptr : factory && LoadPicture(factory, imagePath, BW, BH, background, error) && LoadPicture(factory, imagePath, 960, 540, objectPicture, error);
	CStabilizerPasses passes;
	ok = ok && passes.Init(dev, error);
	Tex2D_t texIn, texOut;
	ok = ok && MakeSharedPair(dev, texIn, texOut, W, H);
	CComPtr<ID3D11Texture2D> stage;
	if (ok) {
		D3D11_TEXTURE2D_DESC sd = texOut.desc;
		sd.Usage = D3D11_USAGE_STAGING;
		sd.BindFlags = sd.MiscFlags = 0;
		sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		ok = SUCCEEDED(dev->CreateTexture2D(&sd, nullptr, &stage));
	}
	Check(ok, ("the pictures, the passes and the textures " + error).c_str());

	CDlssNR::Params params;   // the filter's defaults
	params.iStyle = 0;
	params.iPreset = 0;
	params.fIntensity = 1.50f;
	params.fLocalTone = 0.30f;
	params.fLocalStructure = 0.50f;
	params.fSkinStructure = 0.90f;
	params.bUseAutoMask = true;
	params.bNoHistory = false;

	if (ok) {
		Out("  %-44s %-12s %7s %7s %9s %9s %8s\n", "", "history", "fine", "whole", "shimmer", "flicker", "trail");
	}
	std::vector<std::vector<Plane>> kept[3];   // [the network, bilinear, Catmull-Rom] a scene's pictures, for the trail
	for (auto& k : kept) {
		k.resize(std::size(scenes));
	}
	for (int si = 0; si < nScenes && ok; si++) {
		const Scene s = bFilm ? Scene{ "the film", 0, 0, 0, 0, -1 } : scenes[si];
		CDlssStabilizer steady[2];
		for (int k = 0; k < 2; k++) {
			steady[k].SetSharpHistory(k == 1);
			ok = ok && SUCCEEDED(steady[k].Create(dev, ctx, W, H, passes.InputLayout(), passes.VertexShader(), passes.SamplerPoint(), passes.SamplerLinear(), false, CDlssStabilizer::ForDlssNR(0)))
				&& steady[k].HasFlow();
		}
		dlss.ReleaseFeature();
		CDlssNR::Guides guides;
		guides.pMVec = steady[0].GetMotionVectors();
		ok = ok && dlss.SetGuides(guides) && dlss.CreateFeature(texIn.pTexture, texOut.pTexture, W, H, params);
		Check(ok, "the network and the two stabilizers");
		if (!ok) {
			break;
		}
		dlss.RequestReset();

		Sums sums[3];
		double fineNorm = 0, wholeNorm = 0, apart = 0;
		long long apartCount = 0;
		std::vector<uint32_t> histogram(4096, 0);   // of the difference, a 16th of a code each
		int measured = 0, changes = 0, trails = 0;
		Plane yIn, yShown[3], effect, lpWas[3], hpWas[3], inWas;
		std::vector<float> rgba(4 * (size_t)W * H);
		std::vector<HALF> half(rgba.size());
		std::vector<uint8_t> raw((size_t)W * H * 3 / 2), bgra;
		const bool bWithout = !bFilm && std::any_of(std::begin(scenes), std::end(scenes), [si](const Scene& o) { return o.without == si; });
		for (int t = 0; t < frames; t++) {
			if (bFilm) {
				if (_fseeki64(film, (long long)(first + t) * raw.size(), SEEK_SET) || fread(raw.data(), 1, raw.size(), film) != raw.size()) {
					break;
				}
				const uint8_t* cb = &raw[(size_t)W * H], * cr = cb + (size_t)(W / 2) * (H / 2);
				for (int y = 0; y < H; y++) {
					for (int x = 0; x < W; x++) {
						const size_t c = (size_t)(y / 2) * (W / 2) + x / 2;
						const float l = (raw[(size_t)y * W + x] - 16) / 219.0f, u = (cb[c] - 128) / 224.0f, v = (cr[c] - 128) / 224.0f;
						float* o = &rgba[4 * ((size_t)y * W + x)];
						o[0] = std::clamp(l + 1.5748f * v, 0.0f, 1.0f);
						o[1] = std::clamp(l - 0.1873f * u - 0.4681f * v, 0.0f, 1.0f);
						o[2] = std::clamp(l + 1.8556f * u, 0.0f, 1.0f);
						o[3] = 1.0f;
					}
				}
			} else {
				WindowRgba(background, BW, BH, 400.0f - s.vx * t, 240.0f - s.vy * t, W, H, rgba);
				if (s.ux || s.uy) {
					const float px = 300 + s.ux * t, py = 300 + s.uy * t;
					for (int y = (int)std::ceil(py); y < std::min((int)py + OH - 1, H); y++) {
						for (int x = (int)std::ceil(px); x < std::min((int)px + OW - 1, W); x++) {
							const float lx = x - px, ly = y - py;
							const int x0 = (int)lx, y0 = (int)ly;
							const float tx = lx - x0, ty = ly - y0;
							const float* a = &objectPicture[4 * ((size_t)(y0 + 110) * 960 + x0 + 240)], * c = a + 4 * 960;
							for (int k = 0; k < 3; k++) {
								rgba[4 * ((size_t)y * W + x) + k] = (a[k] * (1 - tx) + a[k + 4] * tx) * (1 - ty) + (c[k] * (1 - tx) + c[k + 4] * tx) * ty;
							}
						}
					}
				}
				Rng r(0xC0FFEEu + (uint32_t)t * 7919u);
				for (size_t i = 0; i < rgba.size(); i += 4) {
					const float n = r.Gauss() * (1.2f / 255);
					for (int k = 0; k < 3; k++) {
						rgba[i + k] = std::round(std::clamp(rgba[i + k] + n, 0.0f, 1.0f) * 255) / 255;
					}
				}
			}
			DirectX::PackedVector::XMConvertFloatToHalfStream(half.data(), sizeof(HALF), rgba.data(), sizeof(float), rgba.size());
			ctx->UpdateSubresource(texIn.pTexture, 0, nullptr, half.data(), 4 * sizeof(HALF) * W, 0);
			for (auto& k : steady) {
				k.PrepareMotion(ctx, texIn.pShaderResource);
			}
			if (!dlss.Evaluate(params)) {
				Check(false, "the network's pass");
				ok = false;
				break;
			}
			for (auto& k : steady) {
				k.Stabilize(ctx, texIn.pShaderResource, texOut.pShaderResource, 1.0f, true);
			}
			if (t < warm - 1) {
				continue;
			}
			const bool bSave = !save.empty() && t >= warm && (t - warm) % 8 == 0;
			ok = ReadLuma(ctx, stage, texIn.pTexture, W, H, yIn, bSave ? &bgra : nullptr);
			const auto keep = [&](const wchar_t* what) {
				if (FILE* f = bSave ? _wfopen(std::format(L"{}\\{}_{:03}.bgra", save, what, first + t).c_str(), L"wb") : nullptr) {
					fwrite(bgra.data(), 1, bgra.size(), f);
					fclose(f);
				}
			};
			keep(L"in");
			ok = ok && ReadLuma(ctx, stage, texOut.pTexture, W, H, yShown[0], bSave ? &bgra : nullptr);
			keep(L"network");
			ok = ok && ReadLuma(ctx, stage, steady[0].GetResult()->pTexture, W, H, yShown[1], bSave ? &bgra : nullptr);
			keep(L"bilinear");
			ok = ok && ReadLuma(ctx, stage, steady[1].GetResult()->pTexture, W, H, yShown[2], bSave ? &bgra : nullptr);
			keep(L"sharp");
			if (!ok) {
				break;
			}
			// where a film is still: its own change, blurred, under half a code
			std::vector<uint8_t> still;
			if (bFilm && !inWas.empty()) {
				Plane d(yIn.size()), dl;
				for (size_t i = 0; i < d.size(); i++) {
					d[i] = std::abs(yIn[i] - inWas[i]);
				}
				Box(d, W, H, 6, dl);
				still.resize(d.size());
				for (size_t i = 0; i < d.size(); i++) {
					still[i] = dl[i] < 0.7f / 255;
				}
			}
			Plane netFine, netWhole;
			for (int k = 0; k < 3; k++) {
				effect.resize(yIn.size());
				for (size_t i = 0; i < yIn.size(); i++) {
					effect[i] = yShown[k][i] - yIn[i];
				}
				Plane low, fine, blurred, lp;
				Box(effect, W, H, 2, low);
				fine.resize(low.size());
				for (size_t i = 0; i < low.size(); i++) {
					fine[i] = effect[i] - low[i];
				}
				Box(effect, W, H, 4, blurred);
				Box(blurred, W, H, 4, lp);
				if (t >= warm) {
					double f = 0, w = 0, ff = 0, ww = 0;
					if (k == 0) {
						netFine = fine;
						netWhole = effect;
					}
					for (size_t i = 0; i < fine.size(); i++) {
						f += (double)fine[i] * netFine[i];
						w += (double)effect[i] * netWhole[i];
						ff += (double)netFine[i] * netFine[i];
						ww += (double)netWhole[i] * netWhole[i];
					}
					sums[k].fine += f;
					sums[k].whole += w;
					if (k == 0) {
						fineNorm += ff;
						wholeNorm += ww;
					}
					const std::vector<uint8_t>* const where = bFilm ? &still : nullptr;
					sums[k].shimmer += Change(lp, lpWas[k], W, H, s.vx, s.vy, where);
					sums[k].flicker += Change(fine, hpWas[k], W, H, s.vx, s.vy, where);
				}
				lpWas[k] = std::move(lp);
				hpWas[k] = std::move(fine);
				if (t >= warm && bWithout) {
					kept[k][si].push_back(yShown[k]);
				}
				if (t >= warm && s.without >= 0 && (size_t)(t - warm) < kept[k][s.without].size()) {
					const Plane& without = kept[k][s.without][t - warm];
					double sum = 0;
					long long n = 0;
					const auto inside = [&](const int x, const int y, const int at, const int grow) {
						const float px = 300 + s.ux * at, py = 300 + s.uy * at;
						return x >= px - grow && y >= py - grow && x < px + OW + grow && y < py + OH + grow;
					};
					for (int y = 1; y < H - 1; y++) {
						for (int x = 1; x < W - 1; x++) {
							if (!inside(x, y, t, 3) && [&] { for (int b = 1; b <= 8; b++) { if (inside(x, y, t - b, 0)) { return true; } } return false; }()) {
								sum += std::abs(yShown[k][(size_t)y * W + x] - without[(size_t)y * W + x]);
								n++;
							}
						}
					}
					sums[k].trail += n ? sum / n : 0;
					trails += k == 0;
				}
			}
			if (t >= warm) {
				for (size_t i = 0; i < yIn.size(); i++) {
					const double d = std::abs(yShown[2][i] - yShown[1][i]) * 255.0;
					apart += d;
					histogram[std::min((size_t)(d * 16), histogram.size() - 1)]++;
				}
				apartCount += yIn.size();
				measured++;
				changes++;
			}
			inWas = yIn;
		}
		dlss.SetGuides(CDlssNR::Guides{});
		if (!measured) {
			continue;
		}
		static const char* const names[3] = { "none", "bilinear", "Catmull-Rom" };
		for (int k = 0; k < 3; k++) {
			Out("  %-44s %-12s %5.1f %% %5.1f %% %9.2f %9.2f", k ? "" : s.name, names[k], 100 * sums[k].fine / fineNorm, 100 * sums[k].whole / wholeNorm,
				sums[k].shimmer / sums[0].shimmer, sums[k].flicker / sums[0].flicker);
			if (trails) {
				Out(" %8.3f", 1000 * sums[k].trail / trails);
			}
			Out("\n");
		}
		long long past = 0;
		size_t bin = histogram.size() - 1;
		for (; bin > 0 && past + histogram[bin] < apartCount / 1000; bin--) {
			past += histogram[bin];
		}
		Out("  %-44s apart by %.3f codes on average, %.2f at the 99.9th percentile; %d pictures\n", "", apart / apartCount, (bin + 1) / 16.0, measured);
	}

	// What each costs, on a texture of noise, the motion given.
	for (const auto [w, h] : { std::pair{ 1920, 1080 }, std::pair{ 3840, 2160 } }) {
		Tex2D_t in, out;
		CDlssStabilizer steady[2];
		bool bCost = ok && MakeSharedPair(dev, in, out, w, h);
		for (int k = 0; k < 2 && bCost; k++) {
			steady[k].SetSharpHistory(k == 1);
			bCost = SUCCEEDED(steady[k].Create(dev, ctx, w, h, passes.InputLayout(), passes.VertexShader(), passes.SamplerPoint(), passes.SamplerLinear(), false, CDlssStabilizer::ForDlssNR(0)));
			if (bCost) {
				steady[k].PrepareMotion(ctx, in.pShaderResource);
				steady[k].PrepareMotion(ctx, in.pShaderResource);
			}
		}
		double ms[2] = {};
		for (int round = 0; round < 3 && bCost; round++) {
			for (int k = 0; k < 2; k++) {
				const double now = GpuMs(dev, ctx, 40, [&] { steady[k].Stabilize(ctx, in.pShaderResource, out.pShaderResource, 1.0f, true); });
				ms[k] = round ? std::min(ms[k], now) : now;
			}
		}
		Check(bCost, "the cost");
		Out("  GPU, %dx%d: the pass %.3f ms with the bilinear, %.3f ms with Catmull-Rom\n", w, h, ms[0], ms[1]);
	}
	if (film) {
		fclose(film);
	}
	dlss.ReleaseFeature();
	factory.Release();
	if (SUCCEEDED(coInit)) {
		CoUninitialize();
	}
	return ok && !g_failures ? 0 : 1;
}

} // namespace stabsharp
} // namespace temporal
