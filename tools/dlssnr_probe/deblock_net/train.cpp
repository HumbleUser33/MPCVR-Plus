// Trains the small deblocking network on the processor (AVX2, all cores), and scores it.
//
//   train check
//   train train <data folder> <out.net> <channels> <dilations> <iterations> [lambda] [from.net]
//   train eval  <eval.bin> <net> [strength] [dump folder]
//
// The network works on cells of 2 x 2 luma pixels and their Cb and Cr: 6 values in, 6 changes out.
//   f0 = relu(conv(x));  h = relu(conv(f0)) ...;  g = relu(conv(h) + f0);  y = x + kOut * conv(g)
// 3 x 3 convolutions, C features. Values are (code - 128) / 64; the changes are in code levels.
//
// To build it, in a Visual Studio x64 prompt:
//   cl /EHsc /std:c++20 /O2 /arch:AVX2 /fp:fast /openmp /MT /DNOMINMAX train.cpp
//
// The network the filter embeds, from clips.py's learn and learn --grain in one folder and judge's
// file there as eval.bin; about an hour on eight cores:
//   CLEAN=0.5 train train clips a.net 24 12321 30000 0.3
//   CLEAN=4   train train clips b.net 24 12321 15000 0.3 a.net
//   CLEAN=4   train train clips c.net 24 12321 40000 0.1 b.net
//   python to_resource.py c.net
// CLEAN is how dear a change to an undamaged picture is. Dear from the start, the network learns to
// change nothing; lambda is the weight of keeping the texture's energy against the plain error, and
// at 0.3 to the end it sharpened good encodings past the film.
#include <immintrin.h>
#include <omp.h>
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <random>
#include <string>
#include <vector>

constexpr float kOut = 4.0f;       // code levels a unit of the network's output is worth
constexpr int kIO = 8;             // in: the 6 values, then where the codec's grid is, across and down; out: 6 used

template <class T> struct Aligned {
	T* p = nullptr;
	size_t n = 0;
	void Size(size_t m) { if (m > n) { _aligned_free(p); p = (T*)_aligned_malloc(m * sizeof(T), 64); n = m; } }
	T* data() { return p; }
};

struct Layer {
	int ci = 0, co = 0, d = 1;     // d: its dilation
	std::vector<float> w, b;       // w[ky][kx][ci][co]
	void Init(int i, int o) { ci = i; co = o; w.assign((size_t)9 * i * o, 0); b.assign(o, 0); }
};

struct Net {
	int C = 0, mid = 0, dil = 0;   // dil: the layers' dilations, a decimal digit each
	std::vector<Layer> l;          // first, mid middle ones, last
	void Init(int c, int m, int dd) {
		C = c; mid = m; dil = dd;
		l.resize(m + 2);
		l[0].Init(kIO, c);
		for (int i = 1; i <= m; i++) l[i].Init(c, c);
		l[m + 1].Init(c, kIO);
		for (int i = m + 1, q = dd; i >= 0; i--, q /= 10) l[i].d = std::max(1, q % 10);
	}
	size_t Params() const { size_t n = 0; for (auto& q : l) n += q.w.size() + q.b.size(); return n; }
};

// ---------------------------------------------------------------- convolution --
// x: (H + 2d) x (W + 2d) x ci, its border included. y: H x W x co.

template <int R, int B>
static inline void Kernel(const float* x, ptrdiff_t rowX, int d, int ci, const float* w, const float* b, float* y)
{
	__m256 a[B][R];
	for (int k = 0; k < B; k++) for (int r = 0; r < R; r++) a[k][r] = _mm256_loadu_ps(b + 8 * r);
	for (int ky = 0; ky < 3; ky++) {
		for (int kx = 0; kx < 3; kx++) {
			const float* q = x + ky * d * rowX + kx * d * ci;
			for (int i = 0; i < ci; i++) {
				__m256 ww[R];
				for (int r = 0; r < R; r++) ww[r] = _mm256_loadu_ps(w + 8 * r);
				for (int k = 0; k < B; k++) {
					const __m256 v = _mm256_broadcast_ss(q + k * ci + i);
					for (int r = 0; r < R; r++) a[k][r] = _mm256_fmadd_ps(v, ww[r], a[k][r]);
				}
				w += 8 * R;
			}
		}
	}
	for (int k = 0; k < B; k++) for (int r = 0; r < R; r++) _mm256_storeu_ps(y + k * 8 * R + 8 * r, a[k][r]);
}

template <int R, int B>
static void ConvR(const float* x, int H, int W, int d, int ci, const float* w, const float* b, float* y)
{
	const ptrdiff_t rowX = (ptrdiff_t)(W + 2 * d) * ci;
	for (int j = 0; j < H; j++) {
		int i = 0;
		for (; i + B <= W; i += B) Kernel<R, B>(x + j * rowX + i * ci, rowX, d, ci, w, b, y + ((size_t)j * W + i) * 8 * R);
		for (; i < W; i++) Kernel<R, 1>(x + j * rowX + i * ci, rowX, d, ci, w, b, y + ((size_t)j * W + i) * 8 * R);
	}
}

static void Conv(const float* x, int H, int W, int d, int ci, int co, const float* w, const float* b, float* y)
{
	switch (co) {
	case 8:  ConvR<1, 8>(x, H, W, d, ci, w, b, y); break;
	case 16: ConvR<2, 6>(x, H, W, d, ci, w, b, y); break;
	case 24: ConvR<3, 4>(x, H, W, d, ci, w, b, y); break;
	case 32: ConvR<4, 3>(x, H, W, d, ci, w, b, y); break;
	default: abort();
	}
}

// gw += sum over the picture of x (bordered) times g (H x W x co)
template <int R>
static void GradR(const float* x, int H, int W, int d, int ci, const float* g, float* gw, float* gb)
{
	const int co = 8 * R;
	const ptrdiff_t rowX = (ptrdiff_t)(W + 2 * d) * ci;
	constexpr int I = R <= 2 ? 4 : 2;
	for (int ky = 0; ky < 3; ky++) for (int kx = 0; kx < 3; kx++) {
		for (int i = 0; i < ci; i += I) {
			__m256 a[I][R];
			for (int q = 0; q < I; q++) for (int r = 0; r < R; r++) a[q][r] = _mm256_setzero_ps();
			for (int j = 0; j < H; j++) {
				const float* px = x + (j + ky * d) * rowX + kx * d * ci + i;
				const float* pg = g + (size_t)j * W * co;
				for (int c = 0; c < W; c++, px += ci, pg += co) {
					for (int r = 0; r < R; r++) {
						const __m256 gg = _mm256_loadu_ps(pg + 8 * r);
						for (int q = 0; q < I; q++) a[q][r] = _mm256_fmadd_ps(_mm256_broadcast_ss(px + q), gg, a[q][r]);
					}
				}
			}
			for (int q = 0; q < I; q++) for (int r = 0; r < R; r++) {
				float* o = gw + ((size_t)(ky * 3 + kx) * ci + i + q) * co + 8 * r;
				_mm256_storeu_ps(o, _mm256_add_ps(_mm256_loadu_ps(o), a[q][r]));
			}
		}
	}
	for (int p = 0; p < H * W; p++) for (int c = 0; c < co; c++) gb[c] += g[(size_t)p * co + c];
}

static void Grad(const float* x, int H, int W, int d, int ci, int co, const float* g, float* gw, float* gb)
{
	switch (co) {
	case 8:  GradR<1>(x, H, W, d, ci, g, gw, gb); break;
	case 16: GradR<2>(x, H, W, d, ci, g, gw, gb); break;
	case 24: GradR<3>(x, H, W, d, ci, g, gw, gb); break;
	case 32: GradR<4>(x, H, W, d, ci, g, gw, gb); break;
	default: abort();
	}
}

// The border: the edge repeated, as the shader's clamped loads. For gradients: zeros.
static void Border(const float* a, int H, int W, int n, int c, bool repeat, float* o)
{
	const size_t row = (size_t)(W + 2 * n) * c;
	for (int j = -n; j < H + n; j++) {
		float* d = o + (size_t)(j + n) * row;
		if ((j < 0 || j >= H) && !repeat) { memset(d, 0, row * sizeof(float)); continue; }
		const float* s = a + (size_t)std::clamp(j, 0, H - 1) * W * c;
		memcpy(d + (size_t)n * c, s, (size_t)W * c * sizeof(float));
		for (int k = 0; k < n; k++) {
			float* l = d + (size_t)k * c; float* r = d + (size_t)(W + n + k) * c;
			if (repeat) { memcpy(l, s, c * sizeof(float)); memcpy(r, s + (size_t)(W - 1) * c, c * sizeof(float)); }
			else { memset(l, 0, c * sizeof(float)); memset(r, 0, c * sizeof(float)); }
		}
	}
}

static void Relu(float* a, size_t n) { const __m256 z = _mm256_setzero_ps(); for (size_t i = 0; i < n; i += 8) _mm256_storeu_ps(a + i, _mm256_max_ps(_mm256_loadu_ps(a + i), z)); }

struct Work {
	std::vector<Aligned<float>> in, out;   // each layer's bordered input, and its output (after relu)
	Aligned<float> gb, g, wT;
};

// x: H x W x 8. Returns the last layer's output (H x W x 8, units of kOut code levels).
static float* Forward(const Net& n, const float* x, int H, int W, Work& k)
{
	const int L = (int)n.l.size();
	k.in.resize(L); k.out.resize(L);
	const size_t px = (size_t)H * W;
	const float* prev = x;
	for (int i = 0; i < L; i++) {
		const Layer& q = n.l[i];
		k.in[i].Size((size_t)(H + 2 * q.d) * (W + 2 * q.d) * q.ci);
		k.out[i].Size(px * q.co);
		Border(prev, H, W, q.d, q.ci, true, k.in[i].data());
		Conv(k.in[i].data(), H, W, q.d, q.ci, q.co, q.w.data(), q.b.data(), k.out[i].data());
		if (i == L - 2 && i > 0) { float* a = k.out[i].data(); const float* f = k.out[0].data(); for (size_t p = 0; p < px * q.co; p++) a[p] += f[p]; }
		if (i < L - 1) Relu(k.out[i].data(), px * q.co);
		prev = k.out[i].data();
	}
	return k.out[L - 1].data();
}

// gy: the loss's gradient on the last layer's output. Adds to gn. The border's repeated edge is taken
// as constant, which costs a pixel at the edge of a patch whose edge the loss leaves out.
static void Backward(const Net& n, int H, int W, Work& k, const float* gy, Net& gn)
{
	const int L = (int)n.l.size();
	const size_t px = (size_t)H * W;
	std::vector<float> g(gy, gy + px * kIO), skip;
	static thread_local std::vector<float> zero(64, 0.0f);
	for (int i = L - 1; i >= 0; i--) {
		const Layer& q = n.l[i];
		if (i < L - 1) {
			if (i == 0) for (size_t p = 0; p < px * q.co; p++) g[p] += skip[p];
			const float* a = k.out[i].data();
			for (size_t p = 0; p < px * q.co; p++) if (a[p] <= 0) g[p] = 0;
			if (i == L - 2 && i > 0) skip = g;            // f0 was added before this relu
		}
		Grad(k.in[i].data(), H, W, q.d, q.ci, q.co, g.data(), gn.l[i].w.data(), gn.l[i].b.data());
		if (!i) break;
		k.wT.Size((size_t)9 * q.ci * q.co);
		for (int ky = 0; ky < 3; ky++) for (int kx = 0; kx < 3; kx++) for (int a = 0; a < q.ci; a++) for (int b = 0; b < q.co; b++)
			k.wT.data()[((size_t)((2 - ky) * 3 + 2 - kx) * q.co + b) * q.ci + a] = q.w[((size_t)(ky * 3 + kx) * q.ci + a) * q.co + b];
		k.gb.Size((size_t)(H + 2 * q.d) * (W + 2 * q.d) * q.co);
		Border(g.data(), H, W, q.d, q.co, false, k.gb.data());
		k.g.Size(px * q.ci);
		Conv(k.gb.data(), H, W, q.d, q.co, q.ci, k.wT.data(), zero.data(), k.g.data());
		g.assign(k.g.data(), k.g.data() + px * q.ci);
	}
}

// ----------------------------------------------------------------------- loss --
// In code levels. x, t: H x W x 8 cells; r: the network's output. Returns the loss, writes its gradient.
// The pixels' part is Charbonnier; the texture's compares, a window of 8 x 8 at a time, the energy
// of what a 3 x 3 mean leaves: the error alone is least when fine detail is wiped out, and that is
// what a deblocking must not do.
static double Loss(const float* x, const float* t, const float* r, int H, int W, float lambda, float* gr, double* parts)
{
	const float e2 = lambda > 0 ? 4.0f : 0.25f;           // a clean picture's (lambda 0): any change counts
	const int M = 8;                                      // cells left out round the patch
	const int h = 2 * H, w = 2 * W;
	static thread_local std::vector<float> yo, yt, go, hp, ht, gh;
	yo.assign((size_t)h * w, 0); yt = yo; go = yo;
	memset(gr, 0, (size_t)H * W * kIO * sizeof(float));
	double lp = 0, lt = 0;
	const double cells = (double)(H - 2 * M) * (W - 2 * M);
	for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) {
		const size_t p = ((size_t)j * W + i) * kIO;
		for (int c = 0; c < 4; c++) {
			const size_t at = (size_t)(2 * j + c / 2) * w + 2 * i + c % 2;
			yo[at] = x[p + c] * 64 + kOut * r[p + c];
			yt[at] = t[p + c] * 64;
		}
		if (j < M || j >= H - M || i < M || i >= W - M) continue;
		for (int c = 0; c < 6; c++) {
			const float e = (x[p + c] - t[p + c]) * 64 + kOut * r[p + c];
			const float s = std::sqrt(e * e + e2), a = 0.25f;
			lp += a * (s - std::sqrt(e2));
			gr[p + c] += (float)(a * e / s * kOut / cells);
		}
	}
	lp /= cells;
	if (lambda > 0) {
		auto high = [&](const std::vector<float>& a, std::vector<float>& o) {
			o.assign(a.size(), 0);
			for (int j = 1; j < h - 1; j++) for (int i = 1; i < w - 1; i++) {
				const float* q = &a[(size_t)j * w + i];
				o[(size_t)j * w + i] = q[0] - (q[-w - 1] + q[-w] + q[-w + 1] + q[-1] + q[0] + q[1] + q[w - 1] + q[w] + q[w + 1]) * (1.0f / 9);
			}
		};
		high(yo, hp); high(yt, ht);
		gh.assign(hp.size(), 0);
		const int S = 8;
		const int nw = ((h - 4 * M) / S) * ((w - 4 * M) / S);
		for (int by = 2 * M; by + S <= h - 2 * M; by += S) for (int bx = 2 * M; bx + S <= w - 2 * M; bx += S) {
			float a = 0, b = 0;
			for (int j = 0; j < S; j++) for (int i = 0; i < S; i++) {
				const size_t at = (size_t)(by + j) * w + bx + i;
				a += hp[at] * hp[at]; b += ht[at] * ht[at];
			}
			const float sa = std::sqrt(a / (S * S) + 0.04f), sb = std::sqrt(b / (S * S) + 0.04f), d = sa - sb;
			const float q = std::sqrt(d * d + 0.01f);
			lt += q - 0.1f;
			const float k = lambda * d / q / (sa * S * S) / nw;
			for (int j = 0; j < S; j++) for (int i = 0; i < S; i++) {
				const size_t at = (size_t)(by + j) * w + bx + i;
				gh[at] = k * hp[at];
			}
		}
		lt /= nw;
		for (int j = 1; j < h - 1; j++) for (int i = 1; i < w - 1; i++) {
			const float v = gh[(size_t)j * w + i];
			if (v == 0) continue;
			float* q = &go[(size_t)j * w + i];
			q[0] += v;
			for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) q[dy * w + dx] -= v * (1.0f / 9);
		}
		for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) for (int c = 0; c < 4; c++)
			gr[((size_t)j * W + i) * kIO + c] += kOut * go[(size_t)(2 * j + c / 2) * w + 2 * i + c % 2];
	}
	if (parts) { parts[0] += lp; parts[1] += lt; }
	return lp + lambda * lt;
}

// ----------------------------------------------------------------------- data --

struct Pair { int w, h; const uint8_t* truth; const uint8_t* dec; std::string name; float grid = 0; };   // grid: how sure the picture itself is of its 8 x 8 grid, 0 to 1
static std::vector<std::vector<uint8_t>> g_files;

static bool LoadPairs(const std::string& path, std::vector<Pair>& out, bool named)
{
	FILE* f = nullptr;
	if (fopen_s(&f, path.c_str(), "rb") || !f) return false;
	_fseeki64(f, 0, SEEK_END);
	const long long n = _ftelli64(f);
	_fseeki64(f, 0, SEEK_SET);
	g_files.emplace_back((size_t)n);
	auto& d = g_files.back();
	const bool ok = fread(d.data(), 1, d.size(), f) == d.size();
	fclose(f);
	size_t at = 0;
	while (ok && at + 12 <= d.size()) {
		int32_t head[3];
		memcpy(head, &d[at], 12);
		at += 12;
		const size_t size = (size_t)head[0] * head[1] * 3 / 2;
		for (int i = 0; i < head[2]; i++) {
			Pair p{ head[0], head[1], nullptr, nullptr, "" };
			if (named) { p.name.assign((const char*)&d[at], strnlen((const char*)&d[at], 16)); at += 16; }
			if (at + 2 * size > d.size()) return false;
			p.truth = &d[at]; p.dec = &d[at + size];
			at += 2 * size;
			out.push_back(p);
		}
	}
	return ok;
}

// Where the codec's 8 x 8 lines run: a cell on the right of one +, on its left -; whole on a line of the
// chroma's blocks too, half on one of the luma's alone. Nought where nobody knows (a resized film).
static float GridAt(int i) { const int p = i & 7; return p == 0 ? 1.0f : p == 4 ? 0.5f : p == 7 ? -1.0f : p == 3 ? -0.5f : 0.0f; }

// The filter's own measure of the grid (cs_deblock_grid.hlsl): HEVC's offset across each line, capped at
// 6 codes, its mean on the grid over its mean off it, both ways multiplied.
static float GridGate(const uint8_t* y, int w, int h)
{
	double s[2][8] = {}, n[2][8] = {};
	for (int j = 8; j < h - 8; j++) for (int i = 8; i < w - 8; i++) {
		const uint8_t* q = y + (size_t)j * w + i;
		for (int a = 0; a < 2; a++) {
			const int d = a ? w : 1;
			s[a][(a ? j : i) & 7] += std::min(std::abs(9 * (q[0] - q[-d]) - 3 * (q[d] - q[-2 * d])) / 16.0, 6.0);
			n[a][(a ? j : i) & 7]++;
		}
	}
	double P = 1;
	for (int a = 0; a < 2; a++) {
		double rest = 0;
		for (int k = 2; k < 7; k++) rest += s[a][k] / n[a][k] / 5;
		P *= s[a][0] / n[a][0] / std::max(rest, 0.02);
	}
	return (float)std::clamp((P - 1.10) / 0.20, 0.0, 1.0);
}

static void Cells(const uint8_t* yuv, int w, int h, int x0, int y0, int W, int H, float* o, float grid)
{
	const uint8_t* y = yuv; const uint8_t* cb = yuv + (size_t)w * h; const uint8_t* cr = cb + (size_t)(w / 2) * (h / 2);
	for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) {
		float* p = o + ((size_t)j * W + i) * kIO;
		const int X = x0 + i, Y = y0 + j;
		const uint8_t* q = y + (size_t)(2 * Y) * w + 2 * X;
		p[0] = q[0]; p[1] = q[1]; p[2] = q[w]; p[3] = q[w + 1];
		p[4] = cb[(size_t)Y * (w / 2) + X]; p[5] = cr[(size_t)Y * (w / 2) + X];
		for (int c = 0; c < 6; c++) p[c] = (p[c] - 128) * (1.0f / 64);
		p[6] = grid * GridAt(X); p[7] = grid * GridAt(Y);
	}
}

static void Turn(std::vector<float>& a, int P, int how)
{
	if (!how) return;
	std::vector<float> o(a.size());
	for (int j = 0; j < P; j++) for (int i = 0; i < P; i++) {
		int y = j, x = i;
		if (how & 1) x = P - 1 - x;
		if (how & 2) y = P - 1 - y;
		if (how & 4) std::swap(x, y);
		const float* s = &a[((size_t)y * P + x) * kIO];
		float* d = &o[((size_t)j * P + i) * kIO];
		for (int c = 0; c < 4; c++) {
			int cy = c / 2, cx = c % 2;
			if (how & 1) cx = 1 - cx;
			if (how & 2) cy = 1 - cy;
			if (how & 4) std::swap(cx, cy);
			d[c] = s[cy * 2 + cx];
		}
		d[4] = s[4]; d[5] = s[5];
		d[6] = (how & 1 ? -1 : 1) * s[how & 4 ? 7 : 6]; d[7] = (how & 2 ? -1 : 1) * s[how & 4 ? 6 : 7];
	}
	a.swap(o);
}

static bool Save(const Net& n, const std::string& path)
{
	FILE* f = nullptr;
	if (fopen_s(&f, path.c_str(), "wb") || !f) return false;
	const int32_t head[4] = { 0x324E4244, n.C, n.mid, n.dil };
	fwrite(head, 4, 4, f);
	for (auto& q : n.l) { fwrite(q.w.data(), 4, q.w.size(), f); fwrite(q.b.data(), 4, q.b.size(), f); }
	return fclose(f) == 0;
}

static bool Load(Net& n, const std::string& path)
{
	FILE* f = nullptr;
	if (fopen_s(&f, path.c_str(), "rb") || !f) return false;
	int32_t head[4] = {};
	bool ok = fread(head, 4, 4, f) == 4 && head[0] == 0x324E4244;
	if (ok) {
		n.Init(head[1], head[2], head[3]);
		for (auto& q : n.l) ok = ok && fread(q.w.data(), 4, q.w.size(), f) == q.w.size() && fread(q.b.data(), 4, q.b.size(), f) == q.b.size();
	}
	fclose(f);
	return ok;
}

static void InitWeights(Net& n, unsigned seed)
{
	std::mt19937 rng(seed);
	for (size_t i = 0; i < n.l.size(); i++) {
		Layer& q = n.l[i];
		const bool last = i + 1 == n.l.size();
		const int fan = i ? q.ci : 8;
		std::normal_distribution<float> d(0, std::sqrt(2.0f / (9 * fan)) * (last ? 0.05f : i ? 0.7f : 1.0f));
		for (int k = 0; k < 9; k++) for (int a = 0; a < q.ci; a++) for (int b = 0; b < q.co; b++)
			q.w[((size_t)k * q.ci + a) * q.co + b] = (last && b >= 6) ? 0.0f : d(rng);
	}
}

// ------------------------------------------------------------------------ eval --

static double Texture(const std::vector<float>& y, int w, int h)
{
	double s = 0;
	for (int j = 1; j < h - 1; j++) for (int i = 1; i < w - 1; i++) {
		const float* q = &y[(size_t)j * w + i];
		const float d = q[0] - (q[-w - 1] + q[-w] + q[-w + 1] + q[-1] + q[0] + q[1] + q[w - 1] + q[w] + q[w + 1]) * (1.0f / 9);
		s += d * d;
	}
	return s / ((double)(h - 2) * (w - 2));
}

static double Blocks(const std::vector<float>& y, int w, int h)
{
	double s[2][2] = {}, n[2][2] = {};
	for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
		if (i) { const int g = i % 8 == 0; s[0][g] += std::abs(y[(size_t)j * w + i] - y[(size_t)j * w + i - 1]); n[0][g]++; }
		if (j) { const int g = j % 8 == 0; s[1][g] += std::abs(y[(size_t)j * w + i] - y[(size_t)(j - 1) * w + i]); n[1][g]++; }
	}
	return 0.5 * ((s[0][1] / n[0][1]) / (s[0][0] / n[0][0]) + (s[1][1] / n[1][1]) / (s[1][0] / n[1][0]));
}

static bool g_grid = true;

static void Apply(const Net& n, const Pair& p, float strength, std::vector<float>& y, std::vector<float>& c)
{
	const int H = p.h / 2, W = p.w / 2;
	std::vector<float> x((size_t)H * W * kIO);
	Cells(p.dec, p.w, p.h, 0, 0, W, H, x.data(), g_grid ? p.grid : 0.0f);
	static thread_local Work k;
	const float* r = Forward(n, x.data(), H, W, k);
	y.resize((size_t)p.w * p.h); c.resize((size_t)W * H * 2);
	auto q8 = [](float v) { return std::clamp(std::round(v), 0.0f, 255.0f); };
	for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) {
		const size_t a = ((size_t)j * W + i) * kIO;
		for (int s = 0; s < 4; s++) y[(size_t)(2 * j + s / 2) * p.w + 2 * i + s % 2] = q8(x[a + s] * 64 + 128 + strength * kOut * r[a + s]);
		for (int s = 0; s < 2; s++) c[(size_t)s * W * H + (size_t)j * W + i] = q8(x[a + 4 + s] * 64 + 128 + strength * kOut * r[a + 4 + s]);
	}
}

static double Psnr(const std::vector<float>& a, const uint8_t* t)
{
	double s = 0;
	for (size_t i = 0; i < a.size(); i++) { const double d = a[i] - t[i]; s += d * d; }
	return 10 * std::log10(255.0 * 255.0 / std::max(s / a.size(), 1e-6));
}

static void Eval(const Net& n, const std::vector<Pair>& e, float strength, bool brief, const char* dump = nullptr)
{
	struct Row { double v[8] = {}; int n = 0; };
	std::vector<Row> per(e.size());
#pragma omp parallel for schedule(dynamic)
	for (int i = 0; i < (int)e.size(); i++) {
		const Pair& p = e[i];
		std::vector<float> y, c, yd((size_t)p.w * p.h), yt = yd, cd((size_t)p.w * p.h / 2);
		for (size_t q = 0; q < yd.size(); q++) { yd[q] = p.dec[q]; yt[q] = p.truth[q]; }
		for (size_t q = 0; q < cd.size(); q++) cd[q] = p.dec[yd.size() + q];
		Apply(n, p, strength, y, c);
		const double tt = Texture(yt, p.w, p.h), tb = Blocks(yt, p.w, p.h);
		double* v = per[i].v;
		v[0] = Psnr(yd, p.truth); v[1] = Texture(yd, p.w, p.h) / tt; v[2] = Blocks(yd, p.w, p.h) / tb;
		v[3] = Psnr(y, p.truth) - v[0]; v[4] = Texture(y, p.w, p.h) / tt; v[5] = Blocks(y, p.w, p.h) / tb;
		v[6] = Psnr(cd, p.truth + yd.size()); v[7] = Psnr(c, p.truth + yd.size()) - v[6];
		if (dump) {
			FILE* f = nullptr;
			if (!fopen_s(&f, (std::string(dump) + "\\" + std::to_string(i) + "_" + p.name + ".yuv").c_str(), "wb") && f) {
				for (float q : y) fputc((int)q, f);
				for (float q : c) fputc((int)q, f);
				fclose(f);
			}
		}
	}
	std::vector<std::string> order; std::map<std::string, Row> all;
	Row mean;
	for (size_t i = 0; i < e.size(); i++) {
		if (!all.count(e[i].name)) order.push_back(e[i].name);
		Row& r = all[e[i].name];
		for (int k = 0; k < 8; k++) { r.v[k] += per[i].v[k]; if (e[i].name != "truth") mean.v[k] += per[i].v[k]; }
		r.n++; mean.n += e[i].name != "truth";
	}
	if (!brief) {
		printf("encoding    psnr  tex  blk |    net   tex   blk | chroma    net\n");
		for (auto& o : order) { const Row& r = all[o]; double v[8]; for (int k = 0; k < 8; k++) v[k] = r.v[k] / r.n;
			printf("%-10s %6.2f %4.2f %4.2f | %+6.2f  %4.2f  %4.2f | %6.2f %+6.2f\n", o.c_str(), v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]); }
	}
	double v[8]; for (int k = 0; k < 8; k++) v[k] = mean.v[k] / std::max(mean.n, 1);
	printf("%-10s %6.2f %4.2f %4.2f | %+6.3f  %4.2f  %4.2f | %6.2f %+6.3f\n", "mean", v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
	fflush(stdout);
}

// ------------------------------------------------------------------------- main --

static int Check()
{
	Net n; n.Init(16, 2, 1221); InitWeights(n, 3);
	for (auto& q : n.l) for (auto& b : q.b) b = 0.05f;
	const int P = 32;
	std::mt19937 rng(9);
	std::uniform_real_distribution<float> u(-1.5f, 1.5f);
	std::vector<float> x((size_t)P * P * kIO, 0), t = x, gr = x;
	for (int p = 0; p < P * P; p++) for (int c = 0; c < 6; c++) { x[p * kIO + c] = u(rng); t[p * kIO + c] = x[p * kIO + c] + 0.03f * u(rng); }
	Work k; Net g; g.Init(16, 2, 1221);
	const float lam = 0.7f;
	const float* r = Forward(n, x.data(), P, P, k);
	Loss(x.data(), t.data(), r, P, P, lam, gr.data(), nullptr);
	Backward(n, P, P, k, gr.data(), g);
	double worst = 0, dot = 0, nn = 0, aa = 0;
	auto at2 = [&](std::vector<float>& w, size_t at, float h) {
		std::vector<float> tmp(gr.size());
		const float keep = w[at];
		w[at] = keep + h; const double a = Loss(x.data(), t.data(), Forward(n, x.data(), P, P, k), P, P, lam, tmp.data(), nullptr);
		w[at] = keep - h; const double b = Loss(x.data(), t.data(), Forward(n, x.data(), P, P, k), P, P, lam, tmp.data(), nullptr);
		w[at] = keep;
		return (a - b) / (2.0 * h);
	};
	for (size_t li = 0; li < n.l.size(); li++) for (int part = 0; part < 2; part++) {
		auto& w = part ? n.l[li].b : n.l[li].w;
		auto& gw = part ? g.l[li].b : g.l[li].w;
		std::vector<size_t> order(w.size());
		for (size_t i = 0; i < order.size(); i++) order[i] = i;
		std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return std::abs(gw[a]) > std::abs(gw[b]); });
		double lw = 0;
		for (int i = 0; i < std::min<int>(12, (int)order.size()); i++) {
			const size_t at = order[i];
			if (std::abs(gw[at]) < 1e-6) continue;
			const double num = at2(w, at, 4e-3f), err = std::abs(num - gw[at]) / std::abs(gw[at]);
			lw = std::max(lw, err);
			dot += num * gw[at]; nn += num * num; aa += (double)gw[at] * gw[at];
		}
		printf("layer %zu %s: largest gradient %.5f, worst relative difference %.4f\n", li, part ? "bias   " : "weights", gw[order[0]], lw);
		worst = std::max(worst, lw);
	}
	printf("cosine %.6f, ratio of norms %.6f\n", dot / std::sqrt(nn * aa), std::sqrt(aa / nn));
	printf("worst relative difference %.4f\n", worst);
	return 0;
}

int main(int argc, char** argv)
{
	SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS);   // the machine is somebody's
	const std::string mode = argc > 1 ? argv[1] : "";
	if (mode == "check") return Check();
	if (mode == "eval" && argc > 3) {
		std::vector<Pair> e; Net n;
		if (!LoadPairs(argv[2], e, true) || !Load(n, argv[3])) { printf("cannot read\n"); return 1; }
		for (auto& p : e) p.grid = GridGate(p.dec, p.w, p.h);
		Eval(n, e, argc > 4 ? (float)atof(argv[4]) : 1.0f, false, argc > 5 ? argv[5] : nullptr);
		g_grid = false;
		printf("without the grid:\n");
		Eval(n, e, argc > 4 ? (float)atof(argv[4]) : 1.0f, true, nullptr);
		return 0;
	}
	if (mode != "train" || argc < 7) { printf("train | eval | check\n"); return 1; }
	const std::string data = argv[2], out = argv[3];
	const int C = atoi(argv[4]), dil = atoi(argv[5]), mid = (int)strlen(argv[5]) - 2, its = atoi(argv[6]);
	const float lambda = argc > 7 ? (float)atof(argv[7]) : 0.0f;
	// CLEAN: how dear a change to a clean picture is. Dear from the start, the network learns to do
	// nothing: first to repair, then to leave alone.
	const char* cw = getenv("CLEAN");
	const float cleanWeight = cw ? (float)atof(cw) : 1.0f;
	std::vector<Pair> pairs, eval;
	g_files.reserve(4096);
	for (auto& f : std::filesystem::directory_iterator(data)) if (f.path().extension() == ".bin") {
		if (f.path().filename() == "eval.bin") LoadPairs(f.path().string(), eval, true);
		else {
			const std::string seg = f.path().filename().string().substr(0, 7);
			const size_t first = pairs.size();
			LoadPairs(f.path().string(), pairs, false);
			for (size_t i = first; i < pairs.size(); i++) pairs[i].name = seg;
		}
	}
	{
#pragma omp parallel for schedule(dynamic)
		for (int i = 0; i < (int)pairs.size(); i++) pairs[i].grid = GridGate(pairs[i].dec, pairs[i].w, pairs[i].h);
#pragma omp parallel for schedule(dynamic)
		for (int i = 0; i < (int)eval.size(); i++) eval[i].grid = GridGate(eval[i].dec, eval[i].w, eval[i].h);
		int some = 0; for (auto& p : pairs) some += p.grid > 0;
		std::map<std::string, std::pair<double, int>> by; for (auto& p : eval) { by[p.name].first += p.grid; by[p.name].second++; }
		printf("%d pairs of %zu show their grid;", some, pairs.size());
		for (auto& q : by) printf(" %s %.2f", q.first.c_str(), q.second.first / q.second.second);
		printf("\n");
	}
	std::erase_if(pairs, [](const Pair& p) { return p.w < 128 || p.h < 128; });
	Net n;
	if (argc > 8) { if (!Load(n, argv[8])) return 1; } else { n.Init(C, mid, dil); InitWeights(n, 1); }
	printf("%zu pairs, %zu to judge on, %zu weights, lambda %.2f\n", pairs.size(), eval.size(), n.Params(), lambda);
	fflush(stdout);
	const int P = 48, batch = 32, threads = omp_get_max_threads();
	std::vector<Net> grads(threads);
	std::vector<Work> works(threads);
	std::vector<std::mt19937> rngs;
	for (int t = 0; t < threads; t++) { grads[t].Init(n.C, n.mid, n.dil); rngs.emplace_back(1000 + t); }
	Net m, v, ema = n;
	m.Init(n.C, n.mid, n.dil); v.Init(n.C, n.mid, n.dil);
	const float lr0 = argc > 8 ? 4e-4f : 1.5e-3f;
	double run[2] = {}; int cnt = 0;
	const ULONGLONG t0 = GetTickCount64();
	for (int it = 1; it <= its; it++) {
		double parts[2] = {};
#pragma omp parallel
		{
			const int id = omp_get_thread_num();
			Net& g = grads[id];
			for (auto& q : g.l) { std::fill(q.w.begin(), q.w.end(), 0.0f); std::fill(q.b.begin(), q.b.end(), 0.0f); }
			std::vector<float> x((size_t)P * P * kIO), t(x.size()), gr(x.size());
			double mine[2] = {};
#pragma omp for schedule(dynamic, 1)
			for (int b = 0; b < batch; b++) {
				auto& rng = rngs[id];
				const Pair& p = pairs[rng() % pairs.size()];
				const int X = (int)(rng() % (p.w / 2 - P)), Y = (int)(rng() % (p.h / 2 - P)), how = (int)(rng() % 8);
				const bool clean = rng() % 6 == 0;                        // a picture nobody damaged is to come out as it went in
				const float grid = clean ? 0.0f : p.grid;     // a clean picture shows none
				Cells(p.truth, p.w, p.h, X, Y, P, P, t.data(), grid);
				Cells(clean ? p.truth : p.dec, p.w, p.h, X, Y, P, P, x.data(), grid);
				Turn(x, P, how); Turn(t, P, how);
				const float* r = Forward(n, x.data(), P, P, works[id]);
				// Nothing to win on a clean one, so nothing but the change itself, and dearer.
				if (clean) { double none[2]; Loss(x.data(), t.data(), r, P, P, 0.0f, gr.data(), none); for (float& q : gr) q *= cleanWeight; }
				else Loss(x.data(), t.data(), r, P, P, lambda, gr.data(), mine);
				Backward(n, P, P, works[id], gr.data(), g);
			}
#pragma omp critical
			{ parts[0] += mine[0]; parts[1] += mine[1]; }
		}
		run[0] += parts[0] * 1.2 / batch; run[1] += parts[1] * 1.2 / batch; cnt++;
		const float prog = (float)it / its;
		const float lr = lr0 * std::min(1.0f, it / 300.0f) * (0.01f + 0.99f * 0.5f * (1 + std::cos(3.14159265f * prog)));
		const float b1 = 0.9f, b2 = 0.999f;
		const float c1 = 1 - std::pow(b1, (float)it), c2 = 1 - std::pow(b2, (float)it);
		const float keep = std::min(0.999f, (1.0f + it) / (10.0f + it));
		double norm = 0;
		for (size_t i = 0; i < n.l.size(); i++) for (int part = 0; part < 2; part++) {
			auto pick = [&](Net& q) -> std::vector<float>& { return part ? q.l[i].b : q.l[i].w; };
			auto& acc = pick(grads[0]);
			for (int t = 1; t < threads; t++) { auto& o = pick(grads[t]); for (size_t k = 0; k < acc.size(); k++) acc[k] += o[k]; }
			for (float& g : acc) { g /= batch; norm += (double)g * g; }
		}
		const float clip = norm > 1.0 ? (float)(1.0 / std::sqrt(norm)) : 1.0f;
		for (size_t i = 0; i < n.l.size(); i++) for (int part = 0; part < 2; part++) {
			auto pick = [&](Net& q) -> std::vector<float>& { return part ? q.l[i].b : q.l[i].w; };
			auto &w = pick(n), &g = pick(grads[0]), &mm = pick(m), &vv = pick(v), &ee = pick(ema);
			for (size_t k = 0; k < w.size(); k++) {
				const float gg = g[k] * clip;
				mm[k] = b1 * mm[k] + (1 - b1) * gg;
				vv[k] = b2 * vv[k] + (1 - b2) * gg * gg;
				w[k] -= lr * (mm[k] / c1) / (std::sqrt(vv[k] / c2) + 1e-8f);
				ee[k] = keep * ee[k] + (1 - keep) * w[k];
			}
		}
		if (it % std::max(its / 12, 500) == 0 || it == its) {
			printf("%6d  %5.0f s  pixels %.4f  texture %.4f   ", it, (GetTickCount64() - t0) / 1000.0, run[0] / cnt, run[1] / cnt);
			run[0] = run[1] = 0; cnt = 0;
			if (!eval.empty()) Eval(ema, eval, 1.0f, it != its); else printf("\n");
			Save(ema, out);
		}
	}
	return Save(ema, out) ? 0 : 1;
}
