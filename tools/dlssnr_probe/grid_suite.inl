// The two deblockings that begin with the codec's own grid (Source/Clean/Deblock.h), as the
// renderer runs them: the filter on that grid and the network. Part of clean_suite.inl, whose
// pictures, scores and report it uses.
//
//   the levels    on every case of the suite, like PP7's and SPP's
//   bit for bit   a picture nobody damaged, and one with film grain, must come out of the filter
//                 as they went in: that is what it is for
//   the port      the measure, the decision and the filter against the same in double precision,
//                 on grids that start anywhere
//   --pairs FILE  real clips through real encoders, with their P and B pictures (deblock_net\clips.py judge
//                 judge makes the file): every method on the same pictures
//
// Two figures beside the decibels, which a blur wins: `kept`, the share of the truth's finest
// detail (the picture less its 3 x 3 binomial) still there, by projection, and `fine`, that
// detail's energy over the truth's, noise included.

#include "resource.h"
#include "Clean/Deblock.h"

namespace temporal {
namespace clean {

class CGridGpu
{
public:
	// bRead: the filter's own network, by the shaders that read any network's weights from a buffer.
	bool Init(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::wstring& netFile = {}, const bool bRead = false)
	{
		m_dev = dev;
		m_ctx = ctx;
		std::vector<char> net;
		if (!netFile.empty()) {
			FILE* f = nullptr;
			if (_wfopen_s(&f, netFile.c_str(), L"rb") || !f) {
				return false;
			}
			fseek(f, 0, SEEK_END);
			net.resize(ftell(f));
			fseek(f, 0, SEEK_SET);
			fread(net.data(), 1, net.size(), f);
			fclose(f);
		} else if (bRead) {
			LPVOID data = nullptr;
			DWORD size = 0;
			if (FAILED(GetDataFromResource(data, size, IDR_DEBLOCK_NET))) {
				return false;
			}
			net.assign((const char*)data, (const char*)data + size);
		}
		return SUCCEEDED(m_grid.Create(dev)) && SUCCEEDED(m_net.Create(dev, net.empty() ? nullptr : net.data(), net.size()));
	}

	// The picture through one of the two. words, if given: the planes' own 16 bits, luma then Cb
	// and Cr, to compare to the bit.
	bool Run(int method, int level, const Planes& in, Planes& out, Clean::GridReading* reading = nullptr,
		std::vector<uint16_t>* words = nullptr)
	{
		if (!Prepare(in.W, in.H)) {
			return false;
		}
		auto up = [&](Tex& t, const std::vector<float>& v, int channels) {
			std::vector<uint16_t> w(v.size());
			for (size_t i = 0; i < v.size(); i++) {
				w[i] = (uint16_t)std::lround(std::clamp(v[i], 0.0f, 1.0f) * 65535.0f);
			}
			m_ctx->UpdateSubresource(t.tex, 0, nullptr, w.data(), (UINT)(2 * channels * t.w), 0);
		};
		up(m_in[0], in.y, 1);
		up(m_in[1], Interleave(in.cb, in.cr), 2);
		m_grid.Forget();
		Dispatch(method, level);
		std::vector<uint16_t> y, c;
		if (!Down(m_out[0], 1, y) || !Down(m_out[1], 2, c)) {
			return false;
		}
		out.W = in.W;
		out.H = in.H;
		out.y.resize(y.size());
		out.cb.resize(c.size() / 2);
		out.cr.resize(c.size() / 2);
		for (size_t i = 0; i < y.size(); i++) {
			out.y[i] = y[i] / 65535.0f;
		}
		for (size_t i = 0; i < c.size() / 2; i++) {
			out.cb[i] = c[2 * i] / 65535.0f;
			out.cr[i] = c[2 * i + 1] / 65535.0f;
		}
		if (words) {
			*words = y;
			words->insert(words->end(), c.begin(), c.end());
		}
		for (int i = 0; reading && i < 2000 && !m_grid.Read(m_ctx, *reading); i++) {
			Sleep(1);
		}
		return true;
	}

	// The network on a picture held in three planes, as I420 films come (YV12's are put in this order
	// by the filter), against the same in two: the largest difference in 16-bit codes, and the largest
	// change it makes, without which the first says nothing. -1: could not run.
	int ThreePlanes(int level, const Planes& in, int& change)
	{
		std::vector<uint16_t> two;
		Planes o;
		Tex src[3], mid[3], dst[3];
		if (!Run(Clean::DeblockNet, level, in, o, nullptr, &two)) {
			return -1;
		}
		Clean::PlaneViews planes[3], between[3];
		const std::vector<float>* const from[3] = { &in.y, &in.cb, &in.cr };
		std::vector<uint16_t> up[3];
		for (int i = 0; i < 3; i++) {
			const int w = i ? in.CW() : in.W, h = i ? in.CH() : in.H;
			if (!Make(src[i], w, h, DXGI_FORMAT_R16_UNORM) || !Make(mid[i], w, h, DXGI_FORMAT_R16_UNORM) || !Make(dst[i], w, h, DXGI_FORMAT_R16_UNORM)) {
				return -1;
			}
			for (const float v : *from[i]) {
				up[i].push_back((uint16_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 65535.0f));
			}
			m_ctx->UpdateSubresource(src[i].tex, 0, nullptr, up[i].data(), (UINT)(2 * w), 0);
			planes[i] = { src[i].srv, dst[i].uav, (UINT)w, (UINT)h, 1 };
			between[i] = { mid[i].srv, mid[i].uav, (UINT)w, (UINT)h, 1 };
		}
		const int k = Clean::LevelIndex(level);
		m_grid.Forget();
		m_grid.Measure(m_ctx, planes, 3, Clean::kDeblockGrid[k], true, true);
		if (!DeblockByNet(m_ctx, m_grid, m_net, planes, between, 3, Clean::kDeblockNet[k], 0)) {
			return -1;
		}
		int worst = 0;
		change = 0;
		const size_t luma = in.y.size();
		for (int i = 0; i < 3; i++) {
			std::vector<uint16_t> v;
			if (!Down(dst[i], 1, v)) {
				return -1;
			}
			for (size_t n = 0; n < v.size(); n++) {
				worst = std::max(worst, std::abs((int)v[n] - (int)two[i ? luma + 2 * n + (i - 1) : n]));
				change = std::max(change, std::abs((int)v[n] - (int)up[i][n]));
			}
		}
		return worst;
	}

	void SetLines(bool bLines) { m_net.SetLines(bLines); }
	ID3D11Device* Device() const { return m_dev; }
	ID3D11DeviceContext* Context() const { return m_ctx; }

	double Cost(int method, int W, int H)
	{
		if (!Prepare(W, H)) {
			return 0;
		}
		// Noise in blocks: a picture that has a grid, so that nothing is let off.
		std::vector<uint16_t> v((size_t)W * H);
		for (int y = 0; y < H; y++) {
			for (int x = 0; x < W; x++) {
				const unsigned b = (unsigned)(x / 8) * 7919u ^ (unsigned)(y / 8) * 104729u;
				v[(size_t)y * W + x] = (uint16_t)(20000 + (b * 2654435761u >> 21));
			}
		}
		m_ctx->UpdateSubresource(m_in[0].tex, 0, nullptr, v.data(), (UINT)(2 * W), 0);
		m_ctx->UpdateSubresource(m_in[1].tex, 0, nullptr, v.data(), (UINT)(2 * W), 0);
		std::vector<uint16_t> sink;
		for (int i = 0; i < 16; i++) {
			Dispatch(method, 3);
		}
		Down(m_out[0], 1, sink);
		const int runs = 48;
		LARGE_INTEGER freq = {}, t0 = {}, t1 = {};
		QueryPerformanceFrequency(&freq);
		double best = 1e9;
		for (int k = 0; k < 3; k++) {
			QueryPerformanceCounter(&t0);
			for (int i = 0; i < runs; i++) {
				Dispatch(method, 3);
			}
			m_ctx->CopyResource(m_probe, m_grid1());
			D3D11_MAPPED_SUBRESOURCE mr = {};
			if (SUCCEEDED(m_ctx->Map(m_probe, 0, D3D11_MAP_READ, 0, &mr))) {
				m_ctx->Unmap(m_probe, 0);
			}
			QueryPerformanceCounter(&t1);
			best = std::min(best, 1000.0 * (double)(t1.QuadPart - t0.QuadPart) / (double)freq.QuadPart / runs);
		}
		return best;
	}

	// A plane pair as Run's, already in the textures' own 16 bits: the bench's own pictures.
	bool RunRaw(const std::vector<uint16_t>& y, const std::vector<uint16_t>& c, int W, int H, int method, int level,
		std::vector<uint16_t>& oy, std::vector<uint16_t>& oc)
	{
		if (!Prepare(W, H)) {
			return false;
		}
		m_ctx->UpdateSubresource(m_in[0].tex, 0, nullptr, y.data(), W * 2, 0);
		m_ctx->UpdateSubresource(m_in[1].tex, 0, nullptr, c.data(), W * 2, 0);
		Dispatch(method, level);
		return Down(m_out[0], 1, oy) && Down(m_out[1], 2, oc);
	}

private:
	struct Tex {
		CComPtr<ID3D11Texture2D> tex, stage;
		CComPtr<ID3D11ShaderResourceView> srv;
		CComPtr<ID3D11UnorderedAccessView> uav;
		int w = 0, h = 0;
	};

	ID3D11Texture2D* m_grid1() { return m_small.tex; }

	void Dispatch(int method, int level)
	{
		const Clean::PlaneViews planes[2] = {
			{ m_in[0].srv, m_out[0].uav, (UINT)m_in[0].w, (UINT)m_in[0].h, 1 },
			{ m_in[1].srv, m_out[1].uav, (UINT)m_in[1].w, (UINT)m_in[1].h, 2 },
		};
		const int k = Clean::LevelIndex(level);
		m_grid.Measure(m_ctx, planes, 2, Clean::kDeblockGrid[k], true, true);
		if (method == Clean::DeblockNet) {
			const Clean::PlaneViews between[2] = {
				{ m_mid[0].srv, m_mid[0].uav, planes[0].width, planes[0].height, 1 },
				{ m_mid[1].srv, m_mid[1].uav, planes[1].width, planes[1].height, 2 },
			};
			DeblockByNet(m_ctx, m_grid, m_net, planes, between, 2, Clean::kDeblockNet[k], 0);
		} else {
			m_grid.Filter(m_ctx, planes, 2, 0);
		}
		// One texel of the result, for Cost to wait on.
		const D3D11_BOX one = { 0, 0, 0, 1, 1, 1 };
		m_ctx->CopySubresourceRegion(m_small.tex, 0, 0, 0, 0, m_out[1].tex, 0, &one);
	}

	bool Make(Tex& t, int w, int h, DXGI_FORMAT fmt)
	{
		t = {};
		t.w = w;
		t.h = h;
		D3D11_TEXTURE2D_DESC d = { (UINT)w, (UINT)h, 1, 1, fmt, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS };
		if (FAILED(m_dev->CreateTexture2D(&d, nullptr, &t.tex)) || FAILED(m_dev->CreateShaderResourceView(t.tex, nullptr, &t.srv))
				|| FAILED(m_dev->CreateUnorderedAccessView(t.tex, nullptr, &t.uav))) {
			return false;
		}
		d.Usage = D3D11_USAGE_STAGING;
		d.BindFlags = 0;
		d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		return SUCCEEDED(m_dev->CreateTexture2D(&d, nullptr, &t.stage));
	}

	bool Prepare(int W, int H)
	{
		if (m_in[0].w == W && m_in[0].h == H) {
			return true;
		}
		const bool ok = Make(m_in[0], W, H, DXGI_FORMAT_R16_UNORM) && Make(m_in[1], W / 2, H / 2, DXGI_FORMAT_R16G16_UNORM)
			&& Make(m_out[0], W, H, DXGI_FORMAT_R16_UNORM) && Make(m_out[1], W / 2, H / 2, DXGI_FORMAT_R16G16_UNORM)
			&& Make(m_mid[0], W, H, DXGI_FORMAT_R16_UNORM) && Make(m_mid[1], W / 2, H / 2, DXGI_FORMAT_R16G16_UNORM)
			&& Make(m_small, 1, 1, DXGI_FORMAT_R16G16_UNORM);
		m_probe = m_small.stage;
		return ok;
	}

	bool Down(Tex& t, int channels, std::vector<uint16_t>& v)
	{
		m_ctx->CopyResource(t.stage, t.tex);
		D3D11_MAPPED_SUBRESOURCE mr = {};
		if (FAILED(m_ctx->Map(t.stage, 0, D3D11_MAP_READ, 0, &mr))) {
			return false;
		}
		v.resize((size_t)t.w * t.h * channels);
		for (int y = 0; y < t.h; y++) {
			memcpy(&v[(size_t)y * t.w * channels], (const BYTE*)mr.pData + (size_t)y * mr.RowPitch, (size_t)t.w * channels * 2);
		}
		m_ctx->Unmap(t.stage, 0);
		return true;
	}

	ID3D11Device* m_dev = nullptr;
	ID3D11DeviceContext* m_ctx = nullptr;
	CGridDeblock m_grid;
	CNetDeblock m_net;
	Tex m_in[2], m_out[2], m_small;
	Tex m_mid[2];                   // the grid's filter's, for the network
	CComPtr<ID3D11Texture2D> m_probe;
};

// ------------------------------------------------------- the reference, in double --

struct GridCpu {
	double limit = 0, beta = 4, gate = 0, ratio = 1;
	int phase[2] = {};
};

static double GridStep(const std::vector<double>& w, int at, int d)
{
	return (9 * (w[at] - w[at - d]) - 3 * (w[at + d] - w[at - 2 * d])) / 16.0;
}

// channels planes of one size in codes; gate < 0: luma, whose own word it is.
static GridCpu GridDecide(const std::vector<std::vector<double>>& planes, int W, int H, double strength, double gate)
{
	double sum[2][8] = {}, n = 0;
	for (int y = 16; y < (H / 16 - 1) * 16; y++) {
		for (int x = 16; x < (W / 16 - 1) * 16; x++) {
			for (int a = 0; a < 2; a++) {
				double v = 0;
				for (const auto& p : planes) {
					v += std::min(std::abs(GridStep(p, y * W + x, a ? W : 1)), 6.0) / planes.size();
				}
				sum[a][(a ? y : x) & 7] += v;
			}
			n += 1.0 / 8;
		}
	}
	GridCpu g;
	double excess = 0;
	for (int a = 0; a < 2; a++) {
		double rest = 0;
		for (int k = 2; k < 7; k++) {
			rest += sum[a][k] / n * 0.2;
		}
		g.ratio *= sum[a][0] / n / std::max(rest, 0.02);
		excess += 0.5 * std::max(sum[a][0] / n - rest, 0.0);
	}
	g.gate = gate < 0 ? std::clamp((g.ratio - 1.16) / 0.20, 0.0, 1.0) : gate;
	g.limit = std::min(strength * excess, 8.0) * g.gate;
	g.limit = g.limit < 0.05 ? 0 : g.limit;
	g.beta = 16 * g.limit + 4;
	return g;
}

// The lines across x (a transposed picture for the others), what decides read from `from`.
static void GridLines(std::vector<double>& pic, const std::vector<double>& from, int W, int H, int dx, int dy, const GridCpu& g)
{
	auto at = [&](int along, int across) { return along * dy + across * dx; };
	const int across = dx == 1 ? W : H, along = dx == 1 ? H : W;
	for (int e = 8; e + 4 < across; e += 8) {
		for (int s = 0; s < along; s += 4) {
			double on = 0, off = 0, act = 0;
			for (int r0 = s; r0 < s + 4; r0++) {
				const int r = std::min(r0, along - 1);
				auto v = [&](int k) { return from[at(r, std::clamp(e + k, 0, across - 1))]; };
				auto d = [&](int k) { return (9 * (v(k) - v(k - 1)) - 3 * (v(k + 1) - v(k - 2))) / 16.0; };
				on += std::abs(d(0)) / 4;
				off += (std::abs(d(-4)) + std::abs(d(-3)) + std::abs(d(3)) + std::abs(d(4))) / 16;
				act += (std::abs(v(-3) - 2 * v(-2) + v(-1)) + std::abs(v(2) - 2 * v(1) + v(0))) / 4;
			}
			const double t0 = g.limit * std::clamp(2 - act / g.beta, 0.0, 1.0) * std::clamp(1.5 * (on - off) / g.limit, 0.0, 1.0);
			for (int r = s; r < std::min(s + 4, along); r++) {
				double* p[6];
				for (int k = 0; k < 6; k++) {
					p[k] = &pic[at(r, e - 3 + k)];
				}
				const double d = (9 * (*p[3] - *p[2]) - 3 * (*p[4] - *p[1])) / 16.0;
				const double t = t0 * std::clamp(2 - std::abs(d) / (5 * g.limit), 0.0, 1.0);
				const double o = std::clamp(d, -t, t);
				const double p1 = std::clamp(((*p[0] + *p[2]) / 2 - *p[1] + o) / 2, -t / 2, t / 2);
				const double q1 = std::clamp(((*p[5] + *p[3]) / 2 - *p[4] - o) / 2, -t / 2, t / 2);
				*p[1] += p1;
				*p[2] += o;
				*p[3] -= o;
				*p[4] += q1;
			}
		}
	}
}

static bool GridPort(CGridGpu& gpu, const Planes& in, int level, const char* what)
{
	Planes out;
	Clean::GridReading reading;
	if (!gpu.Run(Clean::DeblockGrid, level, in, out, &reading)) {
		Check(false, "the grid filter runs");
		return false;
	}
	auto codes = [](const std::vector<float>& v) {
		std::vector<double> o(v.size());
		for (size_t i = 0; i < v.size(); i++) {
			o[i] = std::lround(std::clamp(v[i], 0.0f, 1.0f) * 65535.0f) / 257.0;
		}
		return o;
	};
	const double strength = Clean::kDeblockGrid[Clean::LevelIndex(level)];
	std::vector<double> y = codes(in.y), cb = codes(in.cb), cr = codes(in.cr);
	const GridCpu luma = GridDecide({ y }, in.W, in.H, strength, -1);
	const GridCpu chroma = GridDecide({ cb, cr }, in.CW(), in.CH(), strength, luma.gate);
	double worst = 0;
	auto one = [&](std::vector<double>& v, const std::vector<float>& got, int W, int H, const GridCpu& g) {
		if (g.limit > 0) {
			const std::vector<double> from = v;
			GridLines(v, from, W, H, 1, W, g);
			GridLines(v, from, W, H, W, 1, g);
		}
		for (size_t i = 0; i < v.size(); i++) {
			worst = std::max(worst, std::abs(std::clamp(v[i], 0.0, 255.0) * 257.0 - got[i] * 65535.0));
		}
	};
	one(y, out.y, in.W, in.H, luma);
	one(cb, out.cb, in.CW(), in.CH(), chroma);
	one(cr, out.cr, in.CW(), in.CH(), chroma);
	// A hundredth of a code: the sums are in 1/256 of a code and the shader in single precision.
	const bool ok = worst < 4 && std::abs(reading.limit - luma.limit) < 0.01;
	Out("  %-34s %s  max %.2f R16 steps; the limit %.3f codes, the reference's %.3f\n", what, ok ? "ok  " : "FAIL",
		worst, reading.limit, luma.limit);
	Check(ok, "the grid filter matches its reference");
	return ok;
}

// ----------------------------------------------------------------- finest detail --

static void FineDetail(const std::vector<float>& o, const std::vector<float>& t, int W, int H, double& kept, double& fine)
{
	double ot = 0, tt = 0, oo = 0;
	for (int y = 1; y < H - 1; y++) {
		for (int x = 1; x < W - 1; x++) {
			auto high = [&](const std::vector<float>& v) {
				const float* q = &v[(size_t)y * W + x];
				return 255.0 * (q[0] - (4 * q[0] + 2 * (q[-1] + q[1] + q[-W] + q[W]) + q[-W - 1] + q[-W + 1] + q[W - 1] + q[W + 1]) / 16);
			};
			const double a = high(o), b = high(t);
			ot += a * b;
			tt += b * b;
			oo += a * a;
		}
	}
	kept = tt > 0 ? ot / tt : 1;
	fine = tt > 0 ? oo / tt : 1;
}

// ------------------------------------------------------------- the real clips --

struct ClipPair {
	std::string name;
	Planes truth, decoded;
};

// clips.py judge's file: int32 width, height, pictures; then a picture's encoding (16 bytes), the truth
// and the decoded picture, planar 4:2:0 at 8 bits.
static bool LoadPairs(const std::wstring& path, std::vector<ClipPair>& pairs)
{
	FILE* f = nullptr;
	if (_wfopen_s(&f, path.c_str(), L"rb") || !f) {
		return false;
	}
	int32_t head[3];
	while (fread(head, 4, 3, f) == 3) {
		const size_t ny = (size_t)head[0] * head[1], nc = ny / 4;
		std::vector<uint8_t> raw(ny + 2 * nc);
		for (int i = 0; i < head[2]; i++) {
			char name[17] = {};
			ClipPair p;
			fread(name, 1, 16, f);
			p.name = name;
			for (Planes* t : { &p.truth, &p.decoded }) {
				if (fread(raw.data(), 1, raw.size(), f) != raw.size()) {
					fclose(f);
					return false;
				}
				t->W = head[0];
				t->H = head[1];
				t->y.resize(ny);
				t->cb.resize(nc);
				t->cr.resize(nc);
				for (size_t k = 0; k < ny; k++) t->y[k] = raw[k] / 255.0f;
				for (size_t k = 0; k < nc; k++) t->cb[k] = raw[ny + k] / 255.0f;
				for (size_t k = 0; k < nc; k++) t->cr[k] = raw[ny + nc + k] / 255.0f;
			}
			pairs.push_back(std::move(p));
		}
	}
	fclose(f);
	return !pairs.empty();
}

static int RunPairs(CCleanGpu& gpu, CGridGpu& grid, const std::wstring& path)
{
	std::vector<ClipPair> pairs;
	if (!LoadPairs(path, pairs)) {
		Out("  cannot read %ls: deblock_net\\clips.py judge makes it\n", path.c_str());
		return 1;
	}
	struct Way { const char* name; int method, level; };
	const Way ways[] = {
		{ "none", 0, 0 },
		{ "grid 1", Clean::DeblockGrid, 1 }, { "grid 3", Clean::DeblockGrid, 3 }, { "grid 5", Clean::DeblockGrid, 5 },
		{ "network 1", Clean::DeblockNet, 1 }, { "network 3", Clean::DeblockNet, 3 }, { "network 5", Clean::DeblockNet, 5 },
		{ "PP7 1", Clean::DeblockPP7, 1 }, { "PP7 3", Clean::DeblockPP7, 3 },
		{ "SPP 1", Clean::DeblockSPP, 1 }, { "SPP 3", Clean::DeblockSPP, 3 },
	};
	std::vector<std::string> order;
	std::map<std::string, std::map<std::string, std::array<double, 6>>> sums;
	std::string error;
	for (const ClipPair& p : pairs) {
		if (!sums.count(p.name)) {
			order.push_back(p.name);
		}
		const double truthBlock = Blockiness(p.truth.y, p.truth.W, p.truth.H, 0, 0);
		for (const Way& w : ways) {
			Planes o;
			bool ok = true;
			if (!w.method) {
				o = p.decoded;
			} else if (w.method >= Clean::DeblockGrid) {
				ok = grid.Run(w.method, w.level, p.decoded, o);
			} else {
				const Clean::DeblockShader& sh = Clean::kDeblockShader[w.method];
				const Clean::DeblockLevel& l = Clean::DeblockLevelFor(w.method, w.level);
				ok = DeblockPlanes(gpu, { w.name, sh.mode, sh.shifts, l.mode }, l.qp, p.decoded, o, error);
			}
			if (!ok) {
				Out("  %s failed %s\n", w.name, error.c_str());
				return 1;
			}
			double sy = 0, sc = 0, kept = 0, fine = 0;
			for (size_t i = 0; i < o.y.size(); i++) {
				const double d = (double)o.y[i] - p.truth.y[i];
				sy += d * d;
			}
			for (size_t i = 0; i < o.cb.size(); i++) {
				const double a = (double)o.cb[i] - p.truth.cb[i], b = (double)o.cr[i] - p.truth.cr[i];
				sc += a * a + b * b;
			}
			FineDetail(o.y, p.truth.y, o.W, o.H, kept, fine);
			auto& s = sums[p.name][w.name];
			s[0] += Psnr(sy / o.y.size());
			s[1] += Psnr(sc / (2.0 * o.cb.size()));
			s[2] += kept;
			s[3] += fine;
			s[4] += Blockiness(o.y, o.W, o.H, 0, 0) / truthBlock;
			s[5] += 1;
		}
	}
	Out("\nReal clips through real encoders, %zu pictures; block is over the truth's own.\n", pairs.size());
	auto table = [&](const char* title, auto&& pick) {
		Out("\n  --- %s ---\n", title);
		Out("  %-12s %8s %8s %8s %8s %8s\n", "", "Y", "Cb, Cr", "kept", "fine", "block");
		for (const Way& w : ways) {
			std::array<double, 6> s = {};
			for (const std::string& n : order) {
				if (pick(n)) {
					for (int k = 0; k < 6; k++) {
						s[k] += sums[n][w.name][k];
					}
				}
			}
			Out("  %-12s %8.3f %8.3f %8.3f %8.3f %8.3f\n", w.name, s[0] / s[5], s[1] / s[5], s[2] / s[5], s[3] / s[5], s[4] / s[5]);
		}
	};
	for (const std::string& n : order) {
		table(n == "truth" ? "undamaged" : n.c_str(), [&](const std::string& q) { return q == n; });
	}
	table("every encoding", [&](const std::string& q) { return q != "truth"; });
	return 0;
}

// ------------------------------------------------------------------- the suite --

// The rows --tclean prints of the two, and its checks. pics and score are the suite's.
// What the network keeps of a crease it cannot tell from its patches: a valley two codes deep in the luma and
// four in Cr, a bumper's, across patches a code apart, at an angle; and the patches it leaves, away from it.
// The network by itself, then as it runs, with the lines given back.
static void CreaseKept(CGridGpu& grid, double angle, double depth[2], double patches[2])
{
	const int W = 960, H = 544;
	const double nx = -std::sin(angle), ny = std::cos(angle);
	Planes in;
	in.W = W;
	in.H = H;
	auto across = [&](double x, double y) { return (x - W / 2) * nx + (y - H / 2) * ny; };
	auto patch = [](int x, int y, unsigned salt) { return (double)(((unsigned)(x * 73856093) ^ (unsigned)(y * 19349663) ^ salt) * 2654435761u >> 30) / 3.0 - 0.5; };
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			const double d = across(x + 0.5, y + 0.5);
			in.y.push_back((float)(std::round((25.0 + 2.0 * patch(x / 32, y / 32, 7u) - 2.0 * std::exp(-d * d / 18.0)) * 4.0) / 1020.0));
		}
	}
	for (int y = 0; y < H / 2; y++) {
		for (int x = 0; x < W / 2; x++) {
			const double d = across(2 * x + 1, 2 * y + 1);
			in.cb.push_back((float)((120.0 + patch(x / 16, y / 16, 5u)) / 255.0));
			in.cr.push_back((float)(std::round((160.0 + 2.0 * patch(x / 16, y / 16, 3u) - 4.0 * std::exp(-d * d / 18.0)) * 4.0) / 1020.0));
		}
	}
	for (int k = 0; k < 2; k++) {
		Planes o;
		grid.SetLines(k != 0);
		if (!grid.Run(Clean::DeblockNet, 3, in, o)) {
			depth[k] = patches[k] = 0;
			continue;
		}
		double sum[3] = {}, step = 0;
		int n[3] = {}, steps = 0;
		for (int y = 40; y < H / 2 - 40; y++) {
			for (int x = 60; x < W / 2 - 60; x++) {
				const double d = std::abs(across(2 * x + 1, 2 * y + 1)), v = o.cr[(size_t)y * W / 2 + x] * 255.0;
				const int where = d < 1.5 ? 0 : d > 9.0 && d < 13.0 ? 1 : 2;
				sum[where] += v;
				n[where]++;
				if (d > 60.0 && x % 16 == 0) {
					step += std::abs(o.y[(size_t)(2 * y) * W + 2 * x] - o.y[(size_t)(2 * y) * W + 2 * x - 2]) * 255.0;
					steps++;
				}
			}
		}
		depth[k] = sum[1] / std::max(n[1], 1) - sum[0] / std::max(n[0], 1);
		patches[k] = step / std::max(steps, 1);
	}
	grid.SetLines(true);
}

template <typename CaseIndex>
static int RunGrid(CGridGpu& grid, const std::vector<Picture>& pics, CaseIndex caseIndex)
{
	int rc = 0;
	for (const int method : { (int)Clean::DeblockGrid, (int)Clean::DeblockNet }) {
		const char* mname = method == Clean::DeblockGrid ? "grid" : "network";
		Out("\nThe five deblocking levels as shipped, %s, on every case:\n", mname);
		for (size_t k = 0; k < std::size(kCases); k++) {
			Out("\n  --- %s, %s ---\n", mname, kCases[k].name);
			PrintHead("level", "");
			Score none;
			for (const Picture& p : pics) {
				none.Add(ScorePlanes(p.cases[k], p.truth, p.info, kCases[k].grid, kCases[k].grid));
			}
			PrintRow("none", "-", none.Mean());
			for (int lv = 1; lv <= Clean::kLevels; lv++) {
				Score s;
				for (const Picture& p : pics) {
					Planes o;
					if (!grid.Run(method, lv, p.cases[k], o)) {
						Out("  %s %d could not run\n", mname, lv);
						return 1;
					}
					s.Add(ScorePlanes(o, p.truth, p.info, kCases[k].grid, kCases[k].grid));
				}
				char n[16];
				sprintf_s(n, "%s %d", mname, lv);
				PrintRow(n, "", s.Mean());
			}
		}
	}

	Out("\nOn the codec's grid only: an undamaged picture, to the bit, at the strongest level:\n\n");
	for (const char* c : { "clean", "grain" }) {
		size_t moved = 0;
		float ratio = 0;
		for (const Picture& p : pics) {
			const Planes& in = p.cases[caseIndex(c)];
			Planes o;
			Clean::GridReading reading;
			std::vector<uint16_t> words;
			if (!grid.Run(Clean::DeblockGrid, Clean::kLevels, in, o, &reading, &words)) {
				return 1;
			}
			std::vector<float> want = in.y;
			const std::vector<float> uv = Interleave(in.cb, in.cr);
			want.insert(want.end(), uv.begin(), uv.end());
			size_t here = 0, by = 0;
			for (size_t i = 0; i < want.size(); i++) {
				const int d = std::abs((int)words[i] - (int)std::lround(std::clamp(want[i], 0.0f, 1.0f) * 65535.0f));
				here += d != 0;
				by = std::max(by, (size_t)d);
			}
			if (here) {
				Out("  %-10s %ls: %zu samples moved, by %zu at most\n", c, p.name.c_str(), here, by);
			}
			moved += here;
			ratio = std::max(ratio, reading.ratio);
			if (reading.limit > 0) {
				Out("  %-10s %ls: the grid's steps %.3f times the others, moved by %.2f codes at most\n", c, p.name.c_str(), reading.ratio, reading.limit);
			}
		}
		Out("  %-10s %zu samples moved in %zu pictures; the grid's steps at most %.3f times the others\n", c, moved, pics.size(), ratio);
		char msg[96];
		sprintf_s(msg, "the grid filter leaves a %s picture as it is", c);
		Check(moved == 0, msg);
	}

	Out("\nThe grid filter against its reference in double precision:\n\n");
	for (const char* c : { "mpeg2 q4", "mpeg2 q16", "clean" }) {
		char what[64];
		sprintf_s(what, "%s, level 3", c);
		rc |= GridPort(grid, pics[0].cases[caseIndex(c)], 3, what) ? 0 : 1;
	}

	{
		// A picture without a grid: the chroma's is measured on both together in two planes, a plane at a time in three.
		int change = 0;
		const int worst = grid.ThreePlanes(Clean::kLevels, pics[0].cases[caseIndex("banding 4")], change);
		Out("\nThe network on three planes and on two: %d of 65535 apart at most, where it changes the picture by up to %d\n", worst, change);
		Check(worst >= 0 && worst <= 2 && change > 256, "the network gives three planes what it gives two");
	}

	{
		// The weights written in the filter's shaders, a layer a shader, against the same read from a buffer: on
		// noise in patches of 16, a step or two apart, at sizes that end inside a group and inside a cell of the
		// lower floor.
		CGridGpu own, read;
		int worst = own.Init(grid.Device(), grid.Context()) && read.Init(grid.Device(), grid.Context(), {}, true) ? 0 : 65535, change = 0;
		Out("\nThe network with its weights in its shaders, and read from a buffer:\n\n");
		for (const auto& [W, H] : { std::pair{ 1920, 1080 }, std::pair{ 854, 478 }, std::pair{ 3840, 1606 } }) {
			std::vector<uint16_t> y((size_t)W * H), c((size_t)W * H / 2), out[2][2];
			uint32_t seed = 12345;
			for (size_t i = 0; i < y.size(); i++) {
				seed = seed * 1664525u + 1013904223u;
				const unsigned patch = (unsigned)(i % W / 16) * 7919u ^ (unsigned)(i / W / 16) * 104729u;
				y[i] = (uint16_t)(24000 + (patch * 2654435761u >> 22) + (seed >> 23));
				if (i < c.size()) {
					c[i] = (uint16_t)(32000 + (patch * 2654435761u >> 23) + (seed >> 24));
				}
			}
			int here = 0;
			const bool ok = own.RunRaw(y, c, W, H, Clean::DeblockNet, 3, out[0][0], out[0][1]) && read.RunRaw(y, c, W, H, Clean::DeblockNet, 3, out[1][0], out[1][1]);
			for (int p = 0; p < 2 && ok; p++) {
				const std::vector<uint16_t>& in = p ? c : y;
				for (size_t i = 0; i < in.size(); i++) {
					here = std::max(here, std::abs((int)out[0][p][i] - (int)out[1][p][i]));
					change = std::max(change, std::abs((int)out[0][p][i] - (int)in[i]));
				}
			}
			worst = std::max(worst, ok ? here : 65535);
			Out("  %4d x %4d: %d of 65535 apart at most\n", W, H, ok ? here : -1);
		}
		Check(worst == 0 && change > 64, "the weights in the shaders are those of the network, to the bit");
	}

	{
		Out("\nA crease four codes deep in Cr among patches a code apart, at level 3: its depth, and the patches' steps\n\n");
		Out("  %-22s %10s %10s %14s %10s\n", "", "network", "as it runs", "network", "as it runs");
		double least = 1e9, more = 0;
		for (const int degrees : { 0, 5, 30, 80, 130 }) {
			double depth[2], patches[2];
			CreaseKept(grid, degrees * 3.14159265358979 / 180.0, depth, patches);
			Out("  at %3d degrees         %10.2f %10.2f %14.3f %10.3f\n", degrees, depth[0], depth[1], patches[0], patches[1]);
			least = std::min(least, depth[1] - depth[0]);
			more = std::max(more, patches[1] - patches[0]);
		}
		Check(least > 0.3 && more < 0.02, "a crease comes back, the patches' edges do not");
	}

	Out("\nThe cost of the two, one picture's planes in 4:2:0, on this GPU:\n\n");
	Out("  %-22s %10s %10s\n", "", "1080p", "2160p");
	for (const int method : { (int)Clean::DeblockGrid, (int)Clean::DeblockNet }) {
		const double h = grid.Cost(method, 1920, 1080), u = grid.Cost(method, 3840, 2160);
		Out("  %-22s %7.3f ms %7.3f ms\n", method == Clean::DeblockGrid ? "deblocking, grid" : "deblocking, network", h, u);
		if (method == Clean::DeblockNet) {
			grid.SetLines(false);
			const double less = grid.Cost(method, 1920, 1080), lessU = grid.Cost(method, 3840, 2160);
			Out("  %-22s %7.3f ms %7.3f ms\n", "  the lines, of that", h - less, u - lessU);
			grid.SetLines(true);
		}
	}
	return rc;
}

} // namespace clean
} // namespace temporal

namespace temporal {

// --tclean --netfilm <in.yuv> <width> <height> <level> <out.yuv>: a clip of planar 4:2:0, 8 bits, through the
// network at a level, written planar at 10 bits (16 a sample): for a look, and against the trainer's own
// arithmetic (deblock_net\train.cpp, film).
static int RunNetFilm(ID3D11Device* dev, ID3D11DeviceContext* ctx, const wchar_t* in, int W, int H, int level, const wchar_t* out, const wchar_t* net)
{
	clean::CGridGpu gpu;
	FILE* f = _wfopen(in, L"rb");
	FILE* o = _wfopen(out, L"wb");
	if (!f || !o || !gpu.Init(dev, ctx, net)) {
		printf("cannot start\n");
		return 1;
	}
	const size_t luma = (size_t)W * H;
	std::vector<uint8_t> raw(luma * 3 / 2);
	std::vector<uint16_t> y(luma), c(luma / 2), oy, oc, ten(luma * 3 / 2);
	int n = 0;
	while (fread(raw.data(), 1, raw.size(), f) == raw.size()) {
		for (size_t i = 0; i < luma; i++) {
			y[i] = (uint16_t)(raw[i] * 257);
		}
		for (size_t i = 0; i < luma / 4; i++) {
			c[2 * i] = (uint16_t)(raw[luma + i] * 257);
			c[2 * i + 1] = (uint16_t)(raw[luma + luma / 4 + i] * 257);
		}
		if (!gpu.RunRaw(y, c, W, H, Clean::DeblockNet, level, oy, oc)) {
			printf("picture %d failed\n", n);
			break;
		}
		const auto code = [](uint16_t v) { return (uint16_t)std::lround(v * 4.0 / 257.0); };
		for (size_t i = 0; i < luma; i++) {
			ten[i] = code(oy[i]);
		}
		for (size_t i = 0; i < luma / 4; i++) {
			ten[luma + i] = code(oc[2 * i]);
			ten[luma + luma / 4 + i] = code(oc[2 * i + 1]);
		}
		fwrite(ten.data(), 2, ten.size(), o);
		n++;
	}
	fclose(f);
	fclose(o);
	const double all = gpu.Cost(Clean::DeblockNet, W, H);
	gpu.SetLines(false);
	printf("%d pictures of %dx%d at level %d; %.2f ms each with the measure of the grid, %.2f without the lines given back\n", n, W, H, level, all,
		gpu.Cost(Clean::DeblockNet, W, H));
	return 0;
}

} // namespace temporal
