// --tdlaa: DLSS at a ratio of one -- the DLAA -- as a picture cleaner on grained film, and
// what the vectors it is given are worth to it.
//
// Included by harness.cpp after motionshare_suite.inl. It uses sr_suite.inl's uploads,
// readbacks and timings, upscale_suite.inl's references, grain, metrics and resize passes,
// sr_still_suite.inl's motion reader and fgmotion_suite.inl's sampler.
//
// A 4K film frame is the world, and a camera moves over it: holding still, weaving as film
// does, panning slowly, panning, zooming in, and holding or panning while an object crosses
// the picture. Each picture is drawn from the frame at the screen's size, 3200x1800 (every
// pixel the mean of four bilinear samples), and halved into the film, 1600x900: both clean,
// and the true motion of every pixel known exactly. The film is then grained as film is
// (AddFilmGrain): as most of the four grained films the grain was read off are, as the
// heaviest of them is, and that also compressed after, so that its blocks change with the
// grain.
//
// The cleaner at the film's size: DLSS takes the grained film at a ratio of one, with the
// vectors of each row --
//   exact      the truth: the most that better vectors could bring
//   zero       none
//   raw        the shared stage's Optical Flow as it comes (Given to DLSS: Raw)
//   cleaned    the same, cleaned (Given to DLSS: Cleaned, the default)
// with the DLL's default preset, then exact and cleaned with each of J, K, L and M. The
// grained film itself is the first row. 28 pictures a scene, the last 14 measured against the
// clean film, on the luma, 16 pixels in from the edges:
//   psnr       the whole picture; detail, the same on its most detailed quarter
//   noise      what is left of the grain: the error's RMS once its 4x4 means are taken out
//   wob        the error's 4x4 means changing from one picture to the next, followed to where
//              the content went: the vapour
//   flick      the rest of the error changing so: grain that dances. To be read across the
//              rows of one scene only: the bilinear that follows a move by part of a pixel
//              softens what it follows.
//   trail      PSNR in a band 12 pixels either side of the object's edge: the ghost
//   mv         the vectors' endpoint error where the truth is known, film pixels: mean, median.
//              Raw vectors are close in the median and far in the mean: on flat, grained
//              areas Optical Flow matches the grain, anywhere within its reach.
// noise, wob and flick x1000.
//
// Before or after the scaling: the film enlarged twice to the screen by Catmull-Rom, with the
// DLAA on the film before it or on the screen's picture after it, exact and cleaned vectors,
// and DLSS SR enlarging the film itself; against the clean screen picture, on the still
// picture, the pan and the object on a pan, at both grain levels. Then what each costs at
// 1080p and at 4K.
//
// --srrefs N: the first N 4K references (one by default). --tdlaapart a or b: one part only.

#include <thread>

namespace temporal {

namespace {

constexpr int kDlaaFW = 1600, kDlaaFH = 900;      // the film
constexpr int kDlaaSW = 3200, kDlaaSH = 1800;     // the screen
constexpr int kDlaaFrames = 28, kDlaaFrom = 14;   // pictures a scene; measured from
constexpr int kDlaaMargin = 16;                   // film pixels left out along the edges
constexpr int kDlaaObjW = 240, kDlaaObjH = 160;   // the object, film pixels
constexpr int kDlaaObjX = 400, kDlaaObjY = 225;   // where it starts
constexpr int kDlaaBand = 12;                     // the trail's band, film pixels either side
constexpr float kDlaaZoom = 0.0025f;              // the zoom's growth a picture
const int kDlaaScreenAt[] = { 16, 20, 24, 27 };   // the pictures the screen's size is measured on

struct DlaaScene {
	const char* name;
	int camera;        // 0 holds, 1 weaves, 2 pans, 3 zooms in
	float vx, vy;      // the pan, film pixels a picture
	bool bObject;
	float ux, uy;      // the object's own move, film pixels a picture (whole screen pixels)
	bool bScreen;      // measured before and after the scaling too
};

const DlaaScene kDlaaScenes[] = {
	{ "still",                     0, 0.0f,   0.0f,  false, 0.0f,  0.0f, true  },
	{ "weave",                     1, 0.0f,   0.0f,  false, 0.0f,  0.0f, false },
	{ "slow pan 0.37 x -0.21",     2, 0.37f, -0.21f, false, 0.0f,  0.0f, false },
	{ "pan 3.5 x 1.25",            2, 3.5f,   1.25f, false, 0.0f,  0.0f, true  },
	{ "zoom in 0.25 %",            3, 0.0f,   0.0f,  false, 0.0f,  0.0f, false },
	{ "object on still",           0, 0.0f,   0.0f,  true,  5.5f,  3.0f, false },
	{ "object on a pan",           2, 0.75f,  0.25f, true, -4.5f,  2.5f, true  },
};

struct DlaaGrain {
	const char* name;
	float sigma, size, jpeg;
	bool bScreen;      // measured before and after the scaling too
};

const DlaaGrain kDlaaGrains[] = {
	{ "film grain",                   0.012f, 0.8f, 0.0f, true  },
	{ "heavy film grain",             0.018f, 1.1f, 0.0f, true  },
	{ "heavy film grain, compressed", 0.018f, 1.1f, 0.7f, false },
};

struct DlaaRow {
	const char* name;
	int motion;        // -1 the grained film itself, 0 exact, 1 zero, 2 raw, 3 cleaned
	unsigned preset;
	int variant;       // the stage's settings (DlaaFlow); kDlaaNearer with exact vectors
	const char* tag;   // for --tdlaarows
};

// The exact vectors, and a depth that puts the object nearer than the background: DLSS takes a
// constant depth from the filter, a video having none, and this says what one would be worth.
constexpr int kDlaaNearer = 100;

const DlaaRow kDlaaRows[] = {
	{ "grained film",          -1, NGX_DLSS_PRESET_Default, 0, "film" },
	{ "exact",                  0, NGX_DLSS_PRESET_Default, 0, "exact" },
	{ "exact, object nearer",   0, NGX_DLSS_PRESET_Default, kDlaaNearer, "xdepth" },
	{ "zero",                   1, NGX_DLSS_PRESET_Default, 0, "zero" },
	{ "raw",                    2, NGX_DLSS_PRESET_Default, 0, "raw" },
	{ "cleaned",                3, NGX_DLSS_PRESET_Default, 0, "now" },
	{ "global only",            3, NGX_DLSS_PRESET_Default, 1, "global" },
	{ "global, 8 steps",        3, NGX_DLSS_PRESET_Default, 2, "global8" },
	{ "global, blurred 1",      3, NGX_DLSS_PRESET_Default, 3, "gb1" },
	{ "global, blurred 2.5",    3, NGX_DLSS_PRESET_Default, 4, "gb25" },
	{ "global, blur, camera",   3, NGX_DLSS_PRESET_Default, 5, "gcam" },
	{ "cleaned, blur, camera",  3, NGX_DLSS_PRESET_Default, 6, "ncam" },
	{ "blur, camera, proof 2",  3, NGX_DLSS_PRESET_Default, 7, "new" },
	{ "blur, camera, proof 1.3", 3, NGX_DLSS_PRESET_Default, 8, "new13" },
	{ "J, exact",               0, NGX_DLSS_PRESET_J,       0, "Jx" },
	{ "J, cleaned",             3, NGX_DLSS_PRESET_J,       0, "J" },
	{ "K, exact",               0, NGX_DLSS_PRESET_K,       0, "Kx" },
	{ "K, cleaned",             3, NGX_DLSS_PRESET_K,       0, "K" },
	{ "L, exact",               0, NGX_DLSS_PRESET_L,       0, "Lx" },
	{ "L, cleaned",             3, NGX_DLSS_PRESET_L,       0, "L" },
	{ "M, exact",               0, NGX_DLSS_PRESET_M,       0, "Mx" },
	{ "M, cleaned",             3, NGX_DLSS_PRESET_M,       0, "M" },
};

// The stage's settings for a row. 0: the renderer's for the DLAA or DLSS SR on this film,
// DLSS SR's with the box a pixel wider and 450 lines of flow (MotionFlowFactor). The others
// change one thing at a time, to see what it is worth.
CMotionStage::FlowSettings DlaaFlow(int variant)
{
	CMotionStage::FlowSettings flow = CDlssStabilizer::ForDlssSR();
	flow.flowBlur = 1;
	flow.flowFactor = 2.0f;
	switch (variant) {
	case 1:   // no block keeps its own vector: what the global motion alone is worth
	case 2:   // the same, refined in 8 steps rather than 2
	case 3:   // the same, refined on frames blurred 1 flow pixel (FlowSettings::globalBlur)
	case 4:   // 2.5
	case 5:   // 2.5, and a zoom and a rotation with it (FlowSettings::globalModel)
		flow.snapLow = 100.0f;
		flow.snapHigh = 200.0f;
		flow.globalRefine = variant == 2 ? 8 : 2;
		flow.globalBlur = variant == 3 ? 1.0f : variant >= 4 ? 2.5f : 0.0f;
		flow.globalModel = variant == 5 ? 1 : 0;
		break;
	case 6:   // the whole cleaning on that global motion
	case 7:   // and a kept vector proved on the frames (FlowSettings::vectorProof)
	case 8:   // proved less strictly
		flow.globalBlur = 2.5f;
		flow.globalModel = 1;
		flow.vectorProof = variant == 7 ? 2.0f : variant == 8 ? 1.3f : 0.0f;
		break;
	}
	return flow;
}

// Whether item i, or the row tagged tag, is in a comma list; an empty list takes everything.
bool DlaaPicked(const wchar_t* list, size_t i)
{
	if (!list || !*list) {
		return true;
	}
	const std::wstring l = std::wstring(L",") + list + L",";
	return l.find(L"," + std::to_wstring(i) + L",") != std::wstring::npos;
}

bool DlaaRowPicked(const wchar_t* list, const char* tag)
{
	if (!list || !*list) {
		return true;
	}
	const std::wstring l = std::wstring(L",") + list + L",";
	std::wstring t;
	for (const char* c = tag; *c; c++) {
		t += (wchar_t)*c;
	}
	return l.find(L"," + t + L",") != std::wstring::npos;
}

struct DlaaScreenRow {
	const char* name;
	int kind;          // 0 enlarged alone, 1 DLAA before, 2 DLAA after, 3 DLSS SR
	bool bExact;
	int variant = 0;   // the stage's settings (DlaaFlow)
};

const DlaaScreenRow kDlaaScreenRows[] = {
	{ "Catmull-Rom alone",        0, false },
	{ "DLAA before, exact",       1, true  },
	{ "DLAA before, cleaned",     1, false },
	{ "DLAA after, exact",        2, true  },
	{ "DLAA after, cleaned",      2, false },
	{ "DLSS SR, exact",           3, true  },
	{ "DLSS SR, cleaned",         3, false },
	{ "DLAA before, new",         1, false, 7 },
	{ "DLAA after, new",          2, false, 7 },
	{ "DLSS SR, new",             3, false, 7 },
};

// Rows of a picture over the machine's threads.
template <class F>
void DlaaParallel(int n, F&& f)
{
	const int threads = std::clamp((int)std::thread::hardware_concurrency(), 1, 32);
	std::vector<std::thread> pool;
	for (int k = 0; k < threads; k++) {
		pool.emplace_back([&, k] {
			for (int i = k; i < n; i += threads) {
				f(i);
			}
		});
	}
	for (std::thread& t : pool) {
		t.join();
	}
}

// Where the camera is at picture t: a point p of the screen shows the reference's
// centre + z (p - the screen's centre) + o.
struct DlaaCamera {
	float z = 1, ox = 0, oy = 0;
};

DlaaCamera DlaaCameraAt(const DlaaScene& s, int t)
{
	const float m = t - 0.5f * (kDlaaFrames - 1);
	DlaaCamera c;
	if (s.camera == 1) {
		// A film's weave: part of a pixel, no direction, never the same twice.
		c.ox = 2.0f * (0.30f * std::sin(1.9f * t) + 0.12f * std::sin(4.7f * t + 1.0f));
		c.oy = 2.0f * (0.22f * std::sin(2.6f * t + 0.5f) + 0.10f * std::sin(5.3f * t + 2.0f));
	} else if (s.camera == 2) {
		c.ox = 2.0f * s.vx * m;
		c.oy = 2.0f * s.vy * m;
	} else if (s.camera == 3) {
		c.z = std::exp(-std::log1p(kDlaaZoom) * m);
	}
	return c;
}

// The object's corner at picture t, film pixels.
void DlaaObjectAt(const DlaaScene& s, int t, float& x0, float& y0)
{
	x0 = kDlaaObjX + s.ux * t;
	y0 = kDlaaObjY + s.uy * t;
}

// The clean picture t at the screen's size, from the reference (BW x BH).
void DlaaDrawScreen(const std::vector<float>& big, int BW, int BH, const DlaaScene& s, int t, std::vector<float>& out)
{
	out.assign(4 * (size_t)kDlaaSW * kDlaaSH, 0.0f);
	const DlaaCamera c = DlaaCameraAt(s, t);
	const float bcx = 0.5f * BW, bcy = 0.5f * BH, scx = 0.5f * kDlaaSW, scy = 0.5f * kDlaaSH;
	float ox0 = 0, oy0 = 0;
	DlaaObjectAt(s, t, ox0, oy0);
	const float sx0 = 2 * ox0, sy0 = 2 * oy0, sx1 = sx0 + 2 * kDlaaObjW, sy1 = sy0 + 2 * kDlaaObjH;
	DlaaParallel(kDlaaSH, [&](int j) {
		for (int i = 0; i < kDlaaSW; i++) {
			float acc[4] = {};
			for (int b = 0; b < 2; b++) {
				for (int a = 0; a < 2; a++) {
					const float px = i + 0.25f + 0.5f * a, py = j + 0.25f + 0.5f * b;
					float rgba[4];
					if (s.bObject && px >= sx0 && px < sx1 && py >= sy0 && py < sy1) {
						// Another part of the reference, mirrored so that it is nowhere else in
						// the picture, carried along.
						FgSample(big, BW, BH, 160.0f + (sx1 - px), 160.0f + (py - sy0), rgba);
					} else {
						FgSample(big, BW, BH, bcx + c.z * (px - scx) + c.ox, bcy + c.z * (py - scy) + c.oy, rgba);
					}
					for (int k = 0; k < 4; k++) {
						acc[k] += 0.25f * rgba[k];
					}
				}
			}
			std::copy_n(acc, 4, &out[4 * ((size_t)j * kDlaaSW + i)]);
		}
	});
}

// What is known of picture t at a size (the film's, or the screen's at scale 2): every
// pixel's true vector, current -> previous, in that size's pixels, and its kind.
enum : uint8_t { DlaaInside = 1, DlaaCounted = 2, DlaaDetail = 4, DlaaBand = 8, DlaaObject = 16 };

struct DlaaTruth {
	int W = 0, H = 0;
	std::vector<float> vx, vy;
	std::vector<uint8_t> kind;
};

void DlaaTruthAt(const DlaaScene& s, int t, int scale, DlaaTruth& tr)
{
	const int W = kDlaaFW * scale, H = kDlaaFH * scale;
	tr.W = W;
	tr.H = H;
	tr.vx.assign((size_t)W * H, 0.0f);
	tr.vy.assign((size_t)W * H, 0.0f);
	tr.kind.assign((size_t)W * H, 0);
	const DlaaCamera now = DlaaCameraAt(s, t), before = DlaaCameraAt(s, std::max(t - 1, 0));
	const float scx = 0.5f * kDlaaSW, scy = 0.5f * kDlaaSH;
	const float toScreen = 2.0f / scale;   // screen pixels a pixel of this size
	float nx0 = 0, ny0 = 0, px0 = 0, py0 = 0;
	DlaaObjectAt(s, t, nx0, ny0);
	DlaaObjectAt(s, std::max(t - 1, 0), px0, py0);
	const float k = (float)scale;
	const float margin = (float)kDlaaMargin * scale;
	DlaaParallel(H, [&](int y) {
		for (int x = 0; x < W; x++) {
			const size_t i = (size_t)y * W + x;
			const float fx = (x + 0.5f) / k, fy = (y + 0.5f) / k;   // film pixels
			const bool inNow = s.bObject && fx >= nx0 && fx < nx0 + kDlaaObjW && fy >= ny0 && fy < ny0 + kDlaaObjH;
			const bool inBefore = s.bObject && fx >= px0 && fx < px0 + kDlaaObjW && fy >= py0 && fy < py0 + kDlaaObjH;
			float vx = 0, vy = 0;
			if (inNow) {
				vx = -s.ux * k;
				vy = -s.uy * k;
			} else {
				const float sx = (x + 0.5f) * toScreen, sy = (y + 0.5f) * toScreen;
				const float bx = now.z * (sx - scx) + now.ox - before.ox, by = now.z * (sy - scy) + now.oy - before.oy;
				vx = (scx + bx / before.z - sx) / toScreen;
				vy = (scy + by / before.z - sy) / toScreen;
			}
			tr.vx[i] = vx;
			tr.vy[i] = vy;
			const bool inside = x >= margin && x < W - margin && y >= margin && y < H - margin;
			uint8_t kd = inside ? DlaaInside : 0;
			if (inNow) {
				kd |= DlaaObject;
			}
			if (s.bObject) {
				// Within two film pixels of the object's edge, now or before, and what it uncovers,
				// are not counted; the band either side of its edge is the trail's.
				const auto dist = [&](float x0, float y0) {
					const float dx = std::max({ x0 - fx, fx - (x0 + kDlaaObjW), 0.0f });
					const float dy = std::max({ y0 - fy, fy - (y0 + kDlaaObjH), 0.0f });
					const float out = std::max(dx, dy);
					const float in = std::min({ fx - x0, x0 + kDlaaObjW - fx, fy - y0, y0 + kDlaaObjH - fy });
					return out > 0 ? out : in;   // distance to the edge, from either side
				};
				const float dNow = dist(nx0, ny0), dBefore = dist(px0, py0);
				const bool uncovered = !inNow && inBefore;
				if (inside && dNow > 2 && dBefore > 2 && !uncovered) {
					kd |= DlaaCounted;
				}
				if (inside && dNow <= kDlaaBand) {
					kd |= DlaaBand;
				}
			} else if (inside) {
				kd |= DlaaCounted;
			}
			if (kd & DlaaCounted) {
				const float wx = x + vx, wy = y + vy;   // where it was, in the picture before
				if (wx < 2 || wx >= W - 3 || wy < 2 || wy >= H - 3) {
					kd &= ~DlaaCounted;
				}
			}
			tr.kind[i] = kd;
		}
	});
}

// The most detailed quarter of the clean picture, in 32-pixel tiles inside the margin.
void DlaaMarkDetail(const std::vector<float>& yc, DlaaTruth& tr)
{
	const int W = tr.W, H = tr.H, tile = 32, m = kDlaaMargin * (W / kDlaaFW);
	struct Tile { double e; int x, y; };
	std::vector<Tile> tiles;
	for (int ty = m; ty + tile <= H - m; ty += tile) {
		for (int tx = m; tx + tile <= W - m; tx += tile) {
			double e = 0;
			for (int y = ty + 1; y < ty + tile; y++) {
				for (int x = tx + 1; x < tx + tile; x++) {
					const size_t i = (size_t)y * W + x;
					e += std::abs(yc[i] - yc[i - 1]) + std::abs(yc[i] - yc[i - W]);
				}
			}
			tiles.push_back({ e, tx, ty });
		}
	}
	std::sort(tiles.begin(), tiles.end(), [](const Tile& a, const Tile& b) { return a.e > b.e; });
	for (size_t t = 0; t < tiles.size() / 4; t++) {
		for (int y = tiles[t].y; y < tiles[t].y + tile; y++) {
			for (int x = tiles[t].x; x < tiles[t].x + tile; x++) {
				tr.kind[(size_t)y * W + x] |= DlaaDetail;
			}
		}
	}
}

void DlaaLuma(const std::vector<float>& rgba, std::vector<float>& y)
{
	y.resize(rgba.size() / 4);
	for (size_t i = 0; i < y.size(); i++) {
		y[i] = Luma(&rgba[4 * i]);
	}
}

void DlaaLumaHalf(const std::vector<HALF>& rgba, std::vector<float>& y)
{
	std::vector<float> f(rgba.size());
	DirectX::PackedVector::XMConvertHalfToFloatStream(f.data(), sizeof(float), rgba.data(), sizeof(HALF), rgba.size());
	DlaaLuma(f, y);
}

// One row's sums over a scene's measured pictures.
struct DlaaScore {
	double psnr = 0, detail = 0, noise = 0, wob = 0, flick = 0, trail = 0, mv = 0, mvMedian = 0, gm = 0, kept = 0, keptErr = 0;
	int n = 0, nSteady = 0, nTrail = 0, nMv = 0, nGm = 0, nKept = 0, nKeptErr = 0;
	void Merge(const DlaaScore& o)
	{
		psnr += o.psnr; detail += o.detail; noise += o.noise; wob += o.wob; flick += o.flick; trail += o.trail; mv += o.mv;
		mvMedian += o.mvMedian; gm += o.gm; kept += o.kept; keptErr += o.keptErr;
		n += o.n; nSteady += o.nSteady; nTrail += o.nTrail; nMv += o.nMv; nGm += o.nGm; nKept += o.nKept; nKeptErr += o.nKeptErr;
	}
	double Gm() const { return nGm ? gm / nGm : -1; }
	double Kept() const { return nKept ? kept / nKept : -1; }
	double KeptErr() const { return nKeptErr ? keptErr / nKeptErr : -1; }
	double Psnr() const { return n ? psnr / n : -1; }
	double Detail() const { return n ? detail / n : -1; }
	double Noise() const { return n ? noise / n : -1; }
	double Wob() const { return nSteady ? wob / nSteady : -1; }
	double Flick() const { return nSteady ? flick / nSteady : -1; }
	double Trail() const { return nTrail ? trail / nTrail : -1; }
	double Mv() const { return nMv ? mv / nMv : -1; }
	double MvMedian() const { return nMv ? mvMedian / nMv : -1; }
};

double DlaaDb(double mse)
{
	return mse > 0 ? 10.0 * std::log10(1.0 / mse) : 99.0;
}

// One picture's error against the clean one (err keeps it, for the next picture's steadiness).
void DlaaScoreFrame(const std::vector<float>& yo, const std::vector<float>& yc, const DlaaTruth& tr,
	std::vector<float>& err, const std::vector<float>& prevErr, bool bCount, DlaaScore& s)
{
	const int W = tr.W, H = tr.H;
	err.resize(yo.size());
	for (size_t i = 0; i < err.size(); i++) {
		err[i] = yo[i] - yc[i];
	}
	if (!bCount) {
		return;
	}
	double se = 0, seDetail = 0, seBand = 0, resid = 0, wob = 0, flick = 0;
	long long n = 0, nDetail = 0, nBand = 0, nResid = 0, nBlocks = 0, nPixels = 0;
	for (size_t i = 0; i < err.size(); i++) {
		const uint8_t k = tr.kind[i];
		const double e2 = (double)err[i] * err[i];
		if (k & DlaaInside) {
			se += e2;
			n++;
		}
		if (k & DlaaDetail) {
			seDetail += e2;
			nDetail++;
		}
		if (k & DlaaBand) {
			seBand += e2;
			nBand++;
		}
	}
	const auto warped = [&](int x, int y) {
		const size_t i = (size_t)y * W + x;
		const float px = std::clamp(x + tr.vx[i], 0.0f, W - 1.001f), py = std::clamp(y + tr.vy[i], 0.0f, H - 1.001f);
		const int x0 = (int)px, y0 = (int)py;
		const float fx = px - x0, fy = py - y0;
		const float* r0 = &prevErr[(size_t)y0 * W + x0];
		const float* r1 = r0 + W;
		return (r0[0] * (1 - fx) + r0[1] * fx) * (1 - fy) + (r1[0] * (1 - fx) + r1[1] * fx) * fy;
	};
	for (int by = 0; by + 4 <= H; by += 4) {
		for (int bx = 0; bx + 4 <= W; bx += 4) {
			bool inside = true, counted = true;
			float mc = 0, mw = 0, wv[16];
			for (int j = 0; j < 4; j++) {
				for (int i = 0; i < 4; i++) {
					const size_t p = (size_t)(by + j) * W + bx + i;
					inside = inside && (tr.kind[p] & DlaaInside);
					counted = counted && (tr.kind[p] & DlaaCounted);
					mc += err[p];
				}
			}
			if (!inside) {
				continue;
			}
			mc /= 16.0f;
			for (int j = 0; j < 4; j++) {
				for (int i = 0; i < 4; i++) {
					const double d = err[(size_t)(by + j) * W + bx + i] - mc;
					resid += d * d;
					nResid++;
				}
			}
			if (!counted || prevErr.empty()) {
				continue;
			}
			for (int j = 0; j < 4; j++) {
				for (int i = 0; i < 4; i++) {
					wv[4 * j + i] = warped(bx + i, by + j);
					mw += wv[4 * j + i];
				}
			}
			mw /= 16.0f;
			wob += std::abs(mc - mw);
			nBlocks++;
			for (int j = 0; j < 4; j++) {
				for (int i = 0; i < 4; i++) {
					flick += std::abs((err[(size_t)(by + j) * W + bx + i] - mc) - (wv[4 * j + i] - mw));
					nPixels++;
				}
			}
		}
	}
	s.psnr += DlaaDb(n ? se / n : 0);
	s.detail += DlaaDb(nDetail ? seDetail / nDetail : 0);
	s.noise += 1000.0 * std::sqrt(nResid ? resid / nResid : 0);
	s.n++;
	if (nBand) {
		s.trail += DlaaDb(seBand / nBand);
		s.nTrail++;
	}
	if (nBlocks) {
		s.wob += 1000.0 * wob / nBlocks;
		s.flick += 1000.0 * flick / nPixels;
		s.nSteady++;
	}
}

// The vectors' endpoint error where the truth is counted: its mean, and its median.
double DlaaVectorError(const std::vector<float>& v, const DlaaTruth& tr, double& median)
{
	std::vector<float> e;
	e.reserve(tr.kind.size());
	double sum = 0;
	for (size_t i = 0; i < tr.kind.size(); i++) {
		if (tr.kind[i] & DlaaCounted) {
			e.push_back(std::hypot(v[2 * i] - tr.vx[i], v[2 * i + 1] - tr.vy[i]));
			sum += e.back();
		}
	}
	median = -1;
	if (e.empty()) {
		return -1;
	}
	std::nth_element(e.begin(), e.begin() + e.size() / 2, e.end());
	median = e[e.size() / 2];
	return sum / e.size();
}

// What the stage made of the background, the object left out: how far the global motion lies
// from the truth there (film pixels), the share of blocks that kept a vector of their own, %,
// and how far those lie from the truth.
void DlaaStageDiag(ID3D11Device* dev, ID3D11DeviceContext* ctx, const CMotionStage& stage, const DlaaTruth& tr, DlaaScore& s)
{
	std::vector<BYTE> raw;
	int w = 0, h = 0;
	const float f = stage.GetFlowFactor();
	if (stage.GetGlobalMotion() && ReadRaw(dev, ctx, stage.GetGlobalMotion(), 16, raw, w, h)) {
		const float* g = (const float*)raw.data();
		const float gx = g[0] * f, gy = g[1] * f;
		// With the camera model, its zoom and rotation about the flow frame's centre
		// (cs_dlss_global_refine.hlsl), at each pixel.
		const float zoom = w > 1 ? g[4] : 0.0f, turn = w > 1 ? g[5] : 0.0f;
		const float flowW = (float)stage.GetFlow().Width(), flowH = (float)stage.GetFlow().Height();
		double sum = 0;
		size_t n = 0;
		for (size_t i = 0; i < tr.kind.size(); i += 7) {
			if ((tr.kind[i] & DlaaCounted) && !(tr.kind[i] & DlaaObject)) {
				const float px = ((float)(i % tr.W) + 0.5f) / f, py = ((float)(i / tr.W) + 0.5f) / f;
				const float dx = (px - 0.5f * flowW) / (0.5f * flowH), dy = (py - 0.5f * flowH) / (0.5f * flowH);
				const float mx = gx + (zoom * dx - turn * dy) * f, my = gy + (zoom * dy + turn * dx) * f;
				sum += std::hypot(mx - tr.vx[i], my - tr.vy[i]);
				n++;
			}
		}
		if (n) {
			s.gm += sum / n;
			s.nGm++;
		}
	}
	ID3D11Texture2D* field = stage.GetBlockField();
	if (field && ReadRaw(dev, ctx, field, 16, raw, w, h)) {
		const float* b = (const float*)raw.data();
		const float block = (float)stage.Settings().gridSize * f;   // working pixels a block
		size_t n = 0, kept = 0;
		double err = 0;
		for (int by = 0; by < h; by++) {
			for (int bx = 0; bx < w; bx++) {
				const int x = (int)((bx + 0.5f) * block), y = (int)((by + 0.5f) * block);
				if (x >= tr.W || y >= tr.H) {
					continue;
				}
				const size_t i = (size_t)y * tr.W + x;
				if (!(tr.kind[i] & DlaaCounted) || (tr.kind[i] & DlaaObject)) {
					continue;
				}
				n++;
				const float* p = b + 4 * ((size_t)by * w + bx);
				if (p[2] > 0.5f) {
					kept++;
					err += std::hypot(p[0] * f - tr.vx[i], p[1] * f - tr.vy[i]);
				}
			}
		}
		if (n) {
			s.kept += 100.0 * kept / n;
			s.nKept++;
		}
		if (kept) {
			s.keptErr += err / kept;
			s.nKeptErr++;
		}
	}
}

void DlaaUploadTruth(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, const DlaaTruth& tr)
{
	std::vector<float> v(2 * (size_t)tr.W * tr.H);
	for (size_t i = 0; i < tr.vx.size(); i++) {
		v[2 * i] = tr.vx[i];
		v[2 * i + 1] = tr.vy[i];
	}
	std::vector<HALF> half(v.size());
	DirectX::PackedVector::XMConvertFloatToHalfStream(half.data(), sizeof(HALF), v.data(), sizeof(float), v.size());
	ctx->UpdateSubresource(tex, 0, nullptr, half.data(), 2 * sizeof(HALF) * tr.W, 0);
}

void DlaaCell(double v, const char* fmt = "%8.2f")
{
	if (v < 0) {
		Out("%8s", "-");
	} else {
		Out(fmt, v);
	}
}

// Nothing of the harness's may still hold what NGX binds.
void DlaaUnbind(ID3D11DeviceContext* ctx)
{
	ID3D11ShaderResourceView* nullSRVs[8] = {};
	ctx->PSSetShaderResources(0, (UINT)std::size(nullSRVs), nullSRVs);
	ctx->CSSetShaderResources(0, (UINT)std::size(nullSRVs), nullSRVs);
	ID3D11UnorderedAccessView* nullUAVs[4] = {};
	ctx->CSSetUnorderedAccessViews(0, (UINT)std::size(nullUAVs), nullUAVs, nullptr);
	ctx->OMSetRenderTargets(0, nullptr, nullptr);
}

} // namespace

static int RunDlaa(ID3D11Device* dev, ID3D11DeviceContext* ctx, const wchar_t* dllPath, int maxRefs, int part,
	const wchar_t* rows, const wchar_t* scenes, const wchar_t* grains)
{
	Head("The DLAA as a picture cleaner on grained film, and the vectors it is given");
	const HRESULT coInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	int rc = 0;
	{
		CComPtr<IWICImagingFactory> factory;
		Check(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))), "WIC factory");

		std::vector<std::wstring> files;
		{
			WIN32_FIND_DATAW fd = {};
			HANDLE h = FindFirstFileW(L"upscale_refs\\*.png", &fd);
			if (h != INVALID_HANDLE_VALUE) {
				do {
					files.push_back(std::wstring(L"upscale_refs\\") + fd.cFileName);
				} while (FindNextFileW(h, &fd));
				FindClose(h);
			}
			std::sort(files.begin(), files.end());
		}

		std::string error;
		CStabilizerPasses sp;
		CUpscalePasses passes;
		if (!factory || !sp.Init(dev, error) || !passes.Init(dev, error)) {
			printf("  %s\n", error.c_str());
			rc = 1;
		}
		const CUpscalePasses::Method* pCatmull = nullptr;
		for (int i = 0; !rc && i < passes.MethodCount(); i++) {
			if (!strcmp(passes.GetMethod(i).name, "Catmull-Rom")) {
				pCatmull = &passes.GetMethod(i);
			}
		}
		Check(rc || pCatmull, "Catmull-Rom among the resize methods");
		rc = rc || !pCatmull;

		CDlssSR sr;
		if (!rc && !sr.Init(dev, dllPath)) {
			printf("%S", sr.GetInfoBlock().c_str());
			rc = 1;
		}

		// The shared stage as the renderer makes it for the DLAA or DLSS SR on this film: DLSS
		// SR's settings, the box a pixel wider, 450 lines of flow (MotionFlowFactor).
		CMotionStage stage;
		const auto makeStage = [&](int variant) {
			return stage.Create(dev, ctx, kDlaaFW, kDlaaFH, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(),
				sp.SamplerLinear(), DlaaFlow(variant));
		};
		if (!rc) {
			const HRESULT hr = makeStage(0);
			if (FAILED(hr) || !stage.HasFlow()) {
				printf("  Optical Flow: %S\n", stage.GetStatusLine().c_str());
				rc = 1;
			}
		}
		CMotionStage::Work work;
		work.bClean = true;
		work.bCut = true;

		Tex2D_t exactFilm, exactScreen;
		if (!rc) {
			rc = FAILED(exactFilm.Create(dev, DXGI_FORMAT_R16G16_FLOAT, kDlaaFW, kDlaaFH, Tex2D_DefaultShaderRTarget))
				|| FAILED(exactScreen.Create(dev, DXGI_FORMAT_R16G16_FLOAT, kDlaaSW, kDlaaSH, Tex2D_DefaultShaderRTarget));
		}

		if (!rc) {
			g_report = fopen("temporal_results_dlaa.txt", "w");
			Out("\nDLSS at a ratio of one (%S) on grained film: a camera over a 4K frame, the screen 3200x1800,\n", sr.GetDllPath().c_str());
			Out("the film 1600x900, the truth of every pixel's motion known. 28 pictures a scene, the last 14 measured,\n");
			Out("16 pixels in from the edges, on the luma against the clean film. noise: the grain left (RMS without the\n");
			Out("4x4 means); wob: the 4x4 means of the error changing where the content went, the vapour; flick: the rest\n");
			Out("changing so (x1000); trail: PSNR 12 px either side of the object's edge; mv: the vectors' mean error, px.\n");
		}

		struct Totals {
			DlaaScore rows[std::size(kDlaaRows)];
		};
		std::vector<Totals> totals(std::size(kDlaaGrains));
		std::map<std::pair<int, int>, std::vector<UpscaleMetrics>> screenTotals;   // (grain, row) -> per scene sums
		std::map<std::pair<int, int>, int> screenCounts;

		int refsDone = 0;
		const int wantRefs = maxRefs > 0 ? maxRefs : 1;
		for (size_t fi = 0; !rc && fi < files.size() && refsDone < wantRefs; fi++) {
			UpscaleRef ref;
			if (!LoadReference(factory, files[fi].c_str(), ref, error) || ref.W < 3840 || ref.H < 2160) {
				continue;
			}
			ref.name = files[fi].substr(files[fi].find_last_of(L'\\') + 1);
			refsDone++;
			Out("\n%S\n", ref.name.c_str());

			for (size_t si = 0; si < std::size(kDlaaScenes); si++) {
				const DlaaScene& scene = kDlaaScenes[si];
				if (rc) {
					break;
				}
				if (!DlaaPicked(scenes, si)) {
					continue;
				}
				// The clean pictures: the film's, every one; the screen's, those measured there.
				std::vector<std::vector<HALF>> clean(kDlaaFrames);
				std::map<int, std::vector<HALF>> screenClean;
				{
					std::vector<float> screen, film;
					for (int t = 0; t < kDlaaFrames; t++) {
						DlaaDrawScreen(ref.rgba, ref.W, ref.H, scene, t, screen);
						DownscaleBox(screen, kDlaaSW, kDlaaSH, 2, film);
						clean[t].resize(film.size());
						DirectX::PackedVector::XMConvertFloatToHalfStream(clean[t].data(), sizeof(HALF), film.data(), sizeof(float), film.size());
						if (scene.bScreen && std::find(std::begin(kDlaaScreenAt), std::end(kDlaaScreenAt), t) != std::end(kDlaaScreenAt)) {
							std::vector<HALF>& h = screenClean[t];
							h.resize(screen.size());
							DirectX::PackedVector::XMConvertFloatToHalfStream(h.data(), sizeof(HALF), screen.data(), sizeof(float), screen.size());
						}
					}
				}
				// What is known of each picture, at the film's size; the clean luma of the measured ones.
				std::vector<DlaaTruth> truths(kDlaaFrames);
				std::vector<std::vector<float>> cleanY(kDlaaFrames);
				for (int t = 0; t < kDlaaFrames; t++) {
					DlaaTruthAt(scene, t, 1, truths[t]);
					if (t >= kDlaaFrom - 1) {
						DlaaLumaHalf(clean[t], cleanY[t]);
						DlaaMarkDetail(cleanY[t], truths[t]);
					}
				}

				for (size_t gi = 0; !rc && gi < std::size(kDlaaGrains); gi++) {
					const DlaaGrain& grain = kDlaaGrains[gi];
					if (!DlaaPicked(grains, gi)) {
						continue;
					}
					// Grained anew on every picture.
					std::vector<std::vector<HALF>> grained(kDlaaFrames);
					std::vector<std::vector<float>> scratch(kDlaaFrames);
					DlaaParallel(kDlaaFrames, [&](int t) {
						scratch[t].resize(clean[t].size());
						DirectX::PackedVector::XMConvertHalfToFloatStream(scratch[t].data(), sizeof(float), clean[t].data(), sizeof(HALF), clean[t].size());
						AddFilmGrain(scratch[t], kDlaaFW, kDlaaFH, grain.sigma, grain.size, 0x6A1A0000u + 97u * (uint32_t)t + 7919u * (uint32_t)gi);
					});
					for (int t = 0; t < kDlaaFrames && !rc; t++) {
						if (grain.jpeg > 0 && !JpegRoundTrip(factory, scratch[t], kDlaaFW, kDlaaFH, grain.jpeg, error)) {
							printf("  %s\n", error.c_str());
							rc = 1;
						}
						grained[t].resize(scratch[t].size());
						DirectX::PackedVector::XMConvertFloatToHalfStream(grained[t].data(), sizeof(HALF), scratch[t].data(), sizeof(float), scratch[t].size());
						std::vector<float>().swap(scratch[t]);
					}

					if (part != 2) {
						Out("\n  %s, %s\n", scene.name, grain.name);
						Out("  %-22s %8s %8s %8s %8s %8s %8s %8s %8s %8s %8s %8s\n", "", "psnr", "detail", "noise", "wob", "flick", "trail", "mv", "mv med", "gm", "kept %", "kept mv");
					}
					for (size_t ri = 0; !rc && part != 2 && ri < std::size(kDlaaRows); ri++) {
						const DlaaRow& row = kDlaaRows[ri];
						if (!DlaaRowPicked(rows, row.tag)) {
							continue;
						}
						DlaaScore score;
						std::vector<float> out, yo, err, prevErr, vec;
						if (row.motion < 0) {
							for (int t = kDlaaFrom - 1; t < kDlaaFrames; t++) {
								DlaaLumaHalf(grained[t], yo);
								DlaaScoreFrame(yo, cleanY[t], truths[t], err, prevErr, t >= kDlaaFrom, score);
								prevErr.swap(err);
							}
						} else {
							if (row.motion >= 2 && (FAILED(makeStage(row.variant)) || !stage.HasFlow())) {
								Out("  %-22s Optical Flow: %S\n", row.name, stage.GetStatusLine().c_str());
								rc = 1;
								break;
							}
							bool ok = sr.CreateFeature(kDlaaFW, kDlaaFH, kDlaaFW, kDlaaFH, row.preset);
							sr.RequestReset();
							stage.Reset();
							std::vector<float> depth((size_t)kDlaaFW * kDlaaFH, 0.5f);
							if (ok && sr.GetDepth()) {
								ctx->UpdateSubresource(sr.GetDepth(), 0, nullptr, depth.data(), sizeof(float) * kDlaaFW, 0);
							}
							for (int t = 0; ok && t < kDlaaFrames; t++) {
								ctx->UpdateSubresource(sr.GetInput()->pTexture, 0, nullptr, grained[t].data(), 4 * sizeof(HALF) * kDlaaFW, 0);
								if (row.variant == kDlaaNearer && sr.GetDepth()) {
									// The object nearer than the background, where it is now.
									for (size_t i = 0; i < depth.size(); i++) {
										depth[i] = (truths[t].kind[i] & DlaaObject) ? 0.2f : 0.5f;
									}
									ctx->UpdateSubresource(sr.GetDepth(), 0, nullptr, depth.data(), sizeof(float) * kDlaaFW, 0);
								}
								ID3D11Texture2D* pMotion = nullptr;
								if (row.motion == 0) {
									DlaaUploadTruth(ctx, exactFilm.pTexture, truths[t]);
									pMotion = exactFilm.pTexture;
								} else if (row.motion >= 2) {
									stage.Measure(ctx, sr.GetInput()->pShaderResource, work);
									CMotionStage::Output o;
									o.kind = row.motion == 3 ? CMotionStage::Kind::Cleaned : CMotionStage::Kind::Raw;
									o.width = kDlaaFW;
									o.height = kDlaaFH;
									o.bCut = true;
									pMotion = stage.Vectors(ctx, 0, o);
								}
								DlaaUnbind(ctx);
								ok = sr.Evaluate(pMotion, 41.7f);
								if (!ok || t < kDlaaFrom - 1) {
									continue;
								}
								ok = ReadTexture(dev, ctx, sr.GetOutput()->pTexture, out);
								if (!ok) {
									break;
								}
								DlaaLuma(out, yo);
								DlaaScoreFrame(yo, cleanY[t], truths[t], err, prevErr, t >= kDlaaFrom, score);
								prevErr.swap(err);
								if (t >= kDlaaFrom && pMotion && row.motion != 1) {
									int vw = 0, vh = 0;
									if (ReadMotion(dev, ctx, pMotion, vec, vw, vh) && vw == kDlaaFW && vh == kDlaaFH) {
										double median = 0;
										score.mv += DlaaVectorError(vec, truths[t], median);
										score.mvMedian += median;
										score.nMv++;
									}
									if (row.motion == 3) {
										DlaaStageDiag(dev, ctx, stage, truths[t], score);
									}
								}
							}
							if (!ok) {
								Out("  %-22s DLSS failed: %S\n", row.name, sr.GetInfoBlock().c_str());
								rc = 1;
								break;
							}
						}
						totals[gi].rows[ri].Merge(score);
						Out("  %-22s", row.name);
						DlaaCell(score.Psnr());
						DlaaCell(score.Detail());
						DlaaCell(score.Noise());
						DlaaCell(score.Wob());
						DlaaCell(score.Flick());
						DlaaCell(score.Trail());
						DlaaCell(score.Mv(), "%8.3f");
						DlaaCell(score.MvMedian(), "%8.3f");
						DlaaCell(score.Gm(), "%8.3f");
						DlaaCell(score.Kept(), "%8.1f");
						DlaaCell(score.KeptErr(), "%8.3f");
						Out("\n");
					}

					// Before or after the scaling.
					if (rc || part == 1 || !scene.bScreen || !grain.bScreen) {
						continue;
					}
					Out("\n  %s, %s: at the screen's size, against the clean screen picture\n", scene.name, grain.name);
					Out("  %-24s %8s %8s %8s %8s %8s\n", "", "psnr", "detail", "ssim", "sharp", "grain");
					// The truth at the screen's size, for the DLAA after the scaling.
					for (size_t ri = 0; !rc && ri < std::size(kDlaaScreenRows); ri++) {
						const DlaaScreenRow& row = kDlaaScreenRows[ri];
						const bool bScreenFeature = row.kind == 2;
						bool ok = true;
						if (row.kind == 1) {
							ok = sr.CreateFeature(kDlaaFW, kDlaaFH, kDlaaFW, kDlaaFH, NGX_DLSS_PRESET_Default);
						} else if (row.kind == 2) {
							ok = sr.CreateFeature(kDlaaSW, kDlaaSH, kDlaaSW, kDlaaSH, NGX_DLSS_PRESET_Default);
						} else if (row.kind == 3) {
							ok = sr.CreateFeature(kDlaaFW, kDlaaFH, kDlaaSW, kDlaaSH, NGX_DLSS_PRESET_Default);
						}
						sr.RequestReset();
						if (FAILED(makeStage(row.variant)) || !stage.HasFlow()) {
							rc = 1;
							break;
						}
						stage.Reset();
						UpscaleMetrics sum;
						int n = 0;
						std::vector<float> film, big, out, screenRef;
						DlaaTruth screenTruth;
						for (int t = 0; ok && t < kDlaaFrames; t++) {
							const bool bMeasured = std::find(std::begin(kDlaaScreenAt), std::end(kDlaaScreenAt), t) != std::end(kDlaaScreenAt);
							film.resize(grained[t].size());
							DirectX::PackedVector::XMConvertHalfToFloatStream(film.data(), sizeof(float), grained[t].data(), sizeof(HALF), grained[t].size());
							if (row.kind == 0) {
								if (!bMeasured) {
									continue;
								}
								ok = ResizeOnGpu(dev, ctx, passes, *pCatmull, film, kDlaaFW, kDlaaFH, kDlaaSW, kDlaaSH, out);
							} else {
								if (bScreenFeature) {
									ok = ResizeOnGpu(dev, ctx, passes, *pCatmull, film, kDlaaFW, kDlaaFH, kDlaaSW, kDlaaSH, big);
									ok = ok && UploadRgba(ctx, sr.GetInput()->pTexture, big, kDlaaSW);
								} else {
									ok = UploadRgba(ctx, sr.GetInput()->pTexture, film, kDlaaFW);
								}
								// The vectors: measured on the film's picture, drawn at the size DLSS takes.
								ID3D11Texture2D* pMotion = nullptr;
								if (row.bExact) {
									if (bScreenFeature) {
										DlaaTruthAt(scene, t, 2, screenTruth);
										DlaaUploadTruth(ctx, exactScreen.pTexture, screenTruth);
										pMotion = exactScreen.pTexture;
									} else {
										DlaaUploadTruth(ctx, exactFilm.pTexture, truths[t]);
										pMotion = exactFilm.pTexture;
									}
								} else {
									// The film's picture into the stage: DLSS's own input when it takes the film.
									Tex2D_t* pFilmPic = nullptr;
									Tex2D_t filmTex;
									if (bScreenFeature) {
										ok = ok && SUCCEEDED(filmTex.Create(dev, DXGI_FORMAT_R16G16B16A16_FLOAT, kDlaaFW, kDlaaFH, Tex2D_DefaultShader));
										if (ok) {
											ctx->UpdateSubresource(filmTex.pTexture, 0, nullptr, grained[t].data(), 4 * sizeof(HALF) * kDlaaFW, 0);
										}
										pFilmPic = &filmTex;
									} else {
										pFilmPic = sr.GetInput();
									}
									if (ok) {
										stage.Measure(ctx, pFilmPic->pShaderResource, work);
										CMotionStage::Output o;
										o.kind = CMotionStage::Kind::Cleaned;
										o.width = bScreenFeature ? kDlaaSW : kDlaaFW;
										o.height = bScreenFeature ? kDlaaSH : kDlaaFH;
										o.bCut = true;
										pMotion = stage.Vectors(ctx, 0, o);
									}
								}
								DlaaUnbind(ctx);
								ok = ok && sr.Evaluate(pMotion, 41.7f);
								if (!ok || !bMeasured) {
									continue;
								}
								ok = ReadTexture(dev, ctx, sr.GetOutput()->pTexture, out);
								if (ok && row.kind == 1) {
									std::vector<float> filmOut;
									filmOut.swap(out);
									ok = ResizeOnGpu(dev, ctx, passes, *pCatmull, filmOut, kDlaaFW, kDlaaFH, kDlaaSW, kDlaaSH, out);
								}
							}
							if (!ok) {
								break;
							}
							screenRef.resize(screenClean[t].size());
							DirectX::PackedVector::XMConvertHalfToFloatStream(screenRef.data(), sizeof(float), screenClean[t].data(), sizeof(HALF), screenClean[t].size());
							const UpscaleMetrics m = Measure(out, screenRef, kDlaaSW, kDlaaSH);
							sum.psnr += m.psnr;
							sum.psnrDetail += m.psnrDetail;
							sum.ssim += m.ssim;
							sum.sharp += m.sharp;
							sum.grain += m.grain;
							n++;
						}
						if (!ok || !n) {
							Out("  %-24s failed: %S\n", row.name, sr.GetInfoBlock().c_str());
							rc = 1;
							break;
						}
						Out("  %-24s %8.2f %8.2f %8.4f %8.3f %8.2f\n", row.name, sum.psnr / n, sum.psnrDetail / n, sum.ssim / n,
							sum.sharp / n, sum.grain / n);
						std::vector<UpscaleMetrics>& acc = screenTotals[{ (int)gi, (int)ri }];
						acc.push_back(sum);
						screenCounts[{ (int)gi, (int)ri }] += n;
					}
				}
			}
		}
		Check(!rc && refsDone > 0, "the DLAA's rows on a 4K reference");

		// Every scene together.
		if (!rc && part != 2) {
			Out("\nOver every scene\n");
			for (size_t gi = 0; gi < std::size(kDlaaGrains); gi++) {
				Out("\n  %s\n", kDlaaGrains[gi].name);
				Out("  %-22s %8s %8s %8s %8s %8s %8s %8s %8s %8s %8s %8s\n", "", "psnr", "detail", "noise", "wob", "flick", "trail", "mv", "mv med", "gm", "kept %", "kept mv");
				for (size_t ri = 0; ri < std::size(kDlaaRows); ri++) {
					const DlaaScore& s = totals[gi].rows[ri];
					if (!s.n) {
						continue;   // not run (--tdlaarows)
					}
					Out("  %-22s", kDlaaRows[ri].name);
					DlaaCell(s.Psnr());
					DlaaCell(s.Detail());
					DlaaCell(s.Noise());
					DlaaCell(s.Wob());
					DlaaCell(s.Flick());
					DlaaCell(s.Trail());
					DlaaCell(s.Mv(), "%8.3f");
					DlaaCell(s.MvMedian(), "%8.3f");
					DlaaCell(s.Gm(), "%8.3f");
					DlaaCell(s.Kept(), "%8.1f");
					DlaaCell(s.KeptErr(), "%8.3f");
					Out("\n");
				}
			}
		}
		if (!rc && part != 1) {
			Out("\nBefore or after the scaling, over the scenes measured there\n");
			for (size_t gi = 0; gi < std::size(kDlaaGrains); gi++) {
				if (!kDlaaGrains[gi].bScreen) {
					continue;
				}
				Out("\n  %s\n", kDlaaGrains[gi].name);
				Out("  %-24s %8s %8s %8s %8s %8s\n", "", "psnr", "detail", "ssim", "sharp", "grain");
				for (size_t ri = 0; ri < std::size(kDlaaScreenRows); ri++) {
					UpscaleMetrics s;
					for (const UpscaleMetrics& m : screenTotals[{ (int)gi, (int)ri }]) {
						s.psnr += m.psnr; s.psnrDetail += m.psnrDetail; s.ssim += m.ssim; s.sharp += m.sharp; s.grain += m.grain;
					}
					const int n = std::max(1, screenCounts[{ (int)gi, (int)ri }]);
					Out("  %-24s %8.2f %8.2f %8.4f %8.3f %8.2f\n", kDlaaScreenRows[ri].name, s.psnr / n, s.psnrDetail / n, s.ssim / n,
						s.sharp / n, s.grain / n);
				}
			}

			// What each costs, at the film's and the screen's usual sizes.
			Out("\nWhat it costs, GPU ms a picture\n");
			struct Cost { const char* name; UINT iw, ih, ow, oh; };
			const Cost costs[] = {
				{ "DLAA at 1920x1080",           1920, 1080, 1920, 1080 },
				{ "DLAA at 3840x2160",           3840, 2160, 3840, 2160 },
				{ "DLSS SR 1920x1080 to 4K",     1920, 1080, 3840, 2160 },
			};
			for (const Cost& c : costs) {
				double ms = -1;
				if (sr.CreateFeature(c.iw, c.ih, c.ow, c.oh, NGX_DLSS_PRESET_Default)) {
					DlaaUnbind(ctx);
					ms = GpuMs(dev, ctx, 30, [&] { sr.Evaluate(nullptr, 41.7f); });
				}
				Out("  %-28s %8.2f\n", c.name, ms);
			}
			{
				Tex2D_t in;
				Target outT;
				double ms = -1;
				if (SUCCEEDED(in.Create(dev, DXGI_FORMAT_R16G16B16A16_FLOAT, 1920, 1080, Tex2D_DefaultShader))
						&& MakeTarget(dev, 3840, 2160, false, outT, DXGI_FORMAT_R16G16B16A16_FLOAT)) {
					ms = GpuMs(dev, ctx, 30, [&] { passes.Resize(dev, ctx, *pCatmull, in.pShaderResource, 1920, 1080, outT.rtv, 3840, 2160); });
				}
				Out("  %-28s %8.2f\n", "Catmull-Rom 1920x1080 to 4K", ms);
			}
		}

		if (g_report) {
			fclose(g_report);
			g_report = nullptr;
		}
		factory.Release();   // before COM goes
	}
	if (SUCCEEDED(coInit)) {
		CoUninitialize();
	}
	return rc;
}

} // namespace temporal
