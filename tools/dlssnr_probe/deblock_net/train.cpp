// Trains the deblocking network on the processor (AVX2, all cores), and scores it.
//
//   train check
//   train train <out.net> <iterations> <folder>...     what it learns on is each folder's soft_*.bin and seg_*.bin,
//                                                      what it is judged on its judge_*.bin
//   train eval  <folder> <net> [level]                 the judge_*.bin of the folder; level 0 to 1, each clip's own without it
//   train film  <in.yuv> <width> <height> <first> <count> <step> <net> <level> <out.yuv>    pictures of a clip, 8 bits in, 10 out
//
// Cells of 2 x 2 luma pixels and their Cb and Cr, and a second floor of 2 x 2 cells where most of the layers are: a pixel
// there sees 40 and more on every side, which a codec's block of 32 needs.
//   e = relu(conv(shown))                    24 features, cells
//   m = relu(conv 2 x 2, stride 2 (e))       32, a quarter of the cells
//   m = relu(conv 3 x 3, dilated (m)) ...    32; the last with the first of them added
//   u = conv 1 x 1 (m)                       24, enlarged by two, bilinear
//   d = relu(conv(e + u));  y = x + kOut * conv(d)
// Every layer's biases move with the level, b = b0 + level * b1: at 0 the film is hardly damaged, at 1 it is ruined. Each clip
// is given the level its own error says, give or take a quarter, so that the network also goes by what it sees.
//
// To build it, in a Visual Studio x64 prompt:
//   cl /EHsc /std:c++20 /O2 /arch:AVX2 /fp:fast /openmp /MT /DNOMINMAX train.cpp
//
// The network the filter embeds, from clips.py's soft and learn, on eight cores, about two hours:
//   TEX=0.05                      train train a.net 13300 soft          (of a run asked for 40000)
//   FROM=a.net LR=1e-3 TEX=0.15 CLEAN=1.5   train train b.net 30000 soft learn
//   python to_resource.py b.net
// TEX is the weight of keeping the texture's energy, GRAD that of the steps between neighbours, LOW that of the picture
// smoothed (Loss), CLEAN how dear a change to an undamaged picture is.
//
// Two things were learned the hard way. Shown the samples themselves, the network could not see a block one code
// off: it learned nothing on luma in 2000 iterations. And judged by the plain error it had no reason to: the grain a codec
// wipes out, which nothing brings back, weighs more than the blocks it leaves. Hence Show and the smoothed part of Loss.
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

constexpr float kOut = 2.0f;
constexpr int kIO = 8;  // a cell's values, and the network's answer (six of them)
constexpr int kIn = 16; // what the network is shown of a cell (Show)

typedef std::vector<float> Vec;
template <class T> struct Aligned {
	T* p = nullptr;
	size_t n = 0;
	void Size(size_t m)
	{
		if (m > n) {
			_aligned_free(p);
			p = (T*)_aligned_malloc(m * sizeof(T), 64);
			n = m;
		}
	}
	T* data()
	{
		return p;
	}
};

struct Layer {
	int k = 3, ci = 0, co = 0, d = 1;
	Vec w, b, s; // w[ky][kx][ci][co], the biases, and what the level adds to them
	void Init(int kk, int i, int o, int dd)
	{
		k = kk;
		ci = i;
		co = o;
		d = dd;
		w.assign((size_t)k * k * i * o, 0);
		b.assign(o, 0);
		s.assign(o, 0);
	}
};

struct Net {
	int C1 = 24, C2 = 32;
	std::string dil = "12421";
	std::vector<Layer> l; // enc, down (1x1 on the unshuffled), mids, up (1x1), dec, out
	void Init(int a, int c, const std::string& d)
	{
		C1 = a;
		C2 = c;
		dil = d;
		l.clear();
		l.resize(5 + d.size());
		l[0].Init(3, kIn, C1, 1);
		l[1].Init(1, 4 * C1, C2, 1);
		for (size_t i = 0; i < d.size(); i++) {
			l[2 + i].Init(3, C2, C2, d[i] - '0');
		}
		l[2 + d.size()].Init(1, C2, C1, 1);
		l[3 + d.size()].Init(3, C1, C1, 1);
		l[4 + d.size()].Init(3, C1, kIO, 1);
	}
	size_t Params() const
	{
		size_t n = 0;
		for (auto& q : l) {
			n += q.w.size() + 2 * q.b.size();
		}
		return n;
	}
	double Macs() const
	{
		double n = 0;
		const int M = (int)dil.size();
		for (int i = 0; i < (int)l.size(); i++) {
			n += l[i].w.size() * ((i >= 1 && i <= 2 + M) ? 0.25 : 1.0);
		}
		return n;
	}
};

// ------------------------------------------------------------- convolutions --
template <int R, int B, int K> static inline void Kernel(const float* x, ptrdiff_t rowX, int d, int ci, const float* w, const float* b, float* y)
{
	__m256 a[B][R];
	for (int k = 0; k < B; k++) {
		for (int r = 0; r < R; r++) {
			a[k][r] = _mm256_loadu_ps(b + 8 * r);
		}
	}
	for (int ky = 0; ky < K; ky++) {
		for (int kx = 0; kx < K; kx++) {
			const float* q = x + ky * d * rowX + kx * d * ci;
			for (int i = 0; i < ci; i++) {
				__m256 ww[R];
				for (int r = 0; r < R; r++) {
					ww[r] = _mm256_loadu_ps(w + 8 * r);
				}
				for (int k = 0; k < B; k++) {
					const __m256 v = _mm256_broadcast_ss(q + k * ci + i);
					for (int r = 0; r < R; r++) {
						a[k][r] = _mm256_fmadd_ps(v, ww[r], a[k][r]);
					}
				}
				w += 8 * R;
			}
		}
	}
	for (int k = 0; k < B; k++) {
		for (int r = 0; r < R; r++) {
			_mm256_storeu_ps(y + k * 8 * R + 8 * r, a[k][r]);
		}
	}
}
template <int R, int B, int K> static void ConvR(const float* x, int H, int W, int d, int ci, const float* w, const float* b, float* y)
{
	const int e = d * (K - 1);
	const ptrdiff_t rowX = (ptrdiff_t)(W + e) * ci;
	for (int j = 0; j < H; j++) {
		int i = 0;
		for (; i + B <= W; i += B) {
			Kernel<R, B, K>(x + j * rowX + i * ci, rowX, d, ci, w, b, y + ((size_t)j * W + i) * 8 * R);
		}
		for (; i < W; i++) {
			Kernel<R, 1, K>(x + j * rowX + i * ci, rowX, d, ci, w, b, y + ((size_t)j * W + i) * 8 * R);
		}
	}
}
template <int K> static void ConvK(const float* x, int H, int W, int d, int ci, int co, const float* w, const float* b, float* y)
{
	switch (co) {
	case 8: ConvR<1, 8, K>(x, H, W, d, ci, w, b, y); break;
	case 16: ConvR<2, 6, K>(x, H, W, d, ci, w, b, y); break;
	case 24: ConvR<3, 4, K>(x, H, W, d, ci, w, b, y); break;
	case 32: ConvR<4, 3, K>(x, H, W, d, ci, w, b, y); break;
	case 40: ConvR<5, 2, K>(x, H, W, d, ci, w, b, y); break;
	case 48: ConvR<6, 2, K>(x, H, W, d, ci, w, b, y); break;
	case 64: ConvR<8, 1, K>(x, H, W, d, ci, w, b, y); break;
	case 96: ConvR<12, 1, K>(x, H, W, d, ci, w, b, y); break;
	case 128: ConvR<16, 1, K>(x, H, W, d, ci, w, b, y); break;
	default: abort();
	}
}
static void Conv(int K, const float* x, int H, int W, int d, int ci, int co, const float* w, const float* b, float* y)
{
	if (K == 3) {
		ConvK<3>(x, H, W, d, ci, co, w, b, y);
	} else {
		ConvK<1>(x, H, W, d, ci, co, w, b, y);
	}
}

template <int R, int K> static void GradR(const float* x, int H, int W, int d, int ci, const float* g, float* gw, float* gb)
{
	const int co = 8 * R;
	const ptrdiff_t rowX = (ptrdiff_t)(W + d * (K - 1)) * ci;
	constexpr int I = R <= 2 ? 4 : R <= 5 ? 2 : 1;
	for (int ky = 0; ky < K; ky++) {
		for (int kx = 0; kx < K; kx++) {
			for (int i = 0; i < ci; i += I) {
				__m256 a[I][R];
				for (int q = 0; q < I; q++) {
					for (int r = 0; r < R; r++) {
						a[q][r] = _mm256_setzero_ps();
					}
				}
				for (int j = 0; j < H; j++) {
					const float* px = x + (j + ky * d) * rowX + kx * d * ci + i;
					const float* pg = g + (size_t)j * W * co;
					for (int c = 0; c < W; c++, px += ci, pg += co) {
						for (int r = 0; r < R; r++) {
							const __m256 gg = _mm256_loadu_ps(pg + 8 * r);
							for (int q = 0; q < I; q++) {
								a[q][r] = _mm256_fmadd_ps(_mm256_broadcast_ss(px + q), gg, a[q][r]);
							}
						}
					}
				}
				for (int q = 0; q < I; q++) {
					for (int r = 0; r < R; r++) {
						float* o = gw + ((size_t)(ky * K + kx) * ci + i + q) * co + 8 * r;
						_mm256_storeu_ps(o, _mm256_add_ps(_mm256_loadu_ps(o), a[q][r]));
					}
				}
			}
		}
	}
	for (int p = 0; p < H * W; p++) {
		for (int c = 0; c < co; c++) {
			gb[c] += g[(size_t)p * co + c];
		}
	}
}
template <int K> static void GradK(const float* x, int H, int W, int d, int ci, int co, const float* g, float* gw, float* gb)
{
	switch (co) {
	case 8: GradR<1, K>(x, H, W, d, ci, g, gw, gb); break;
	case 16: GradR<2, K>(x, H, W, d, ci, g, gw, gb); break;
	case 24: GradR<3, K>(x, H, W, d, ci, g, gw, gb); break;
	case 32: GradR<4, K>(x, H, W, d, ci, g, gw, gb); break;
	case 40: GradR<5, K>(x, H, W, d, ci, g, gw, gb); break;
	case 48: GradR<6, K>(x, H, W, d, ci, g, gw, gb); break;
	default: abort();
	}
}

static void Border(const float* a, int H, int W, int n, int c, bool repeat, float* o)
{
	const size_t row = (size_t)(W + 2 * n) * c;
	for (int j = -n; j < H + n; j++) {
		float* d = o + (size_t)(j + n) * row;
		if ((j < 0 || j >= H) && !repeat) {
			memset(d, 0, row * sizeof(float));
			continue;
		}
		const float* s = a + (size_t)std::clamp(j, 0, H - 1) * W * c;
		memcpy(d + (size_t)n * c, s, (size_t)W * c * sizeof(float));
		for (int k = 0; k < n; k++) {
			float* l = d + (size_t)k * c;
			float* r = d + (size_t)(W + n + k) * c;
			if (repeat) {
				memcpy(l, s, c * sizeof(float));
				memcpy(r, s + (size_t)(W - 1) * c, c * sizeof(float));
			} else {
				memset(l, 0, c * sizeof(float));
				memset(r, 0, c * sizeof(float));
			}
		}
	}
}
static void Relu(float* a, size_t n)
{
	const __m256 z = _mm256_setzero_ps();
	for (size_t i = 0; i < n; i += 8) {
		_mm256_storeu_ps(a + i, _mm256_max_ps(_mm256_loadu_ps(a + i), z));
	}
}

static void Unshuffle(const float* a, int H, int W, int c, float* o)
{
	const int h = H / 2, w = W / 2;
	for (int j = 0; j < h; j++) {
		for (int i = 0; i < w; i++) {
			for (int s = 0; s < 4; s++) {
				memcpy(o + (((size_t)j * w + i) * 4 + s) * c, a + ((size_t)(2 * j + s / 2) * W + 2 * i + s % 2) * c, c * sizeof(float));
			}
		}
	}
}
static void Shuffle(const float* a, int H, int W, int c, float* o) // its inverse
{
	const int h = H / 2, w = W / 2;
	for (int j = 0; j < h; j++) {
		for (int i = 0; i < w; i++) {
			for (int s = 0; s < 4; s++) {
				memcpy(o + ((size_t)(2 * j + s / 2) * W + 2 * i + s % 2) * c, a + (((size_t)j * w + i) * 4 + s) * c, c * sizeof(float));
			}
		}
	}
}
// Bilinear by two, as a sampler at the cells' centres: 9 3 3 1 sixteenths of the four nearest.
static void Up(const float* a, int H, int W, int c, float* o, bool transpose) // H, W: the large one's; transpose: a is large, o small, added
{
	const int h = H / 2, w = W / 2;
	for (int j = 0; j < H; j++) {
		const int y0 = j / 2, y1 = std::clamp(y0 + (j & 1 ? 1 : -1), 0, h - 1);
		for (int i = 0; i < W; i++) {
			const int x0 = i / 2, x1 = std::clamp(x0 + (i & 1 ? 1 : -1), 0, w - 1);
			const int at[4] = {y0 * w + x0, y0 * w + x1, y1 * w + x0, y1 * w + x1};
			static const float f[4] = {0.5625f, 0.1875f, 0.1875f, 0.0625f};
			if (!transpose) {
				float* q = o + ((size_t)j * W + i) * c;
				for (int k = 0; k < c; k++) {
					q[k] = f[0] * a[(size_t)at[0] * c + k] + f[1] * a[(size_t)at[1] * c + k] + f[2] * a[(size_t)at[2] * c + k] +
					       f[3] * a[(size_t)at[3] * c + k];
				}
			} else {
				const float* q = a + ((size_t)j * W + i) * c;
				for (int t = 0; t < 4; t++) {
					float* r = o + (size_t)at[t] * c;
					for (int k = 0; k < c; k++) {
						r[k] += f[t] * q[k];
					}
				}
			}
		}
	}
}

struct Work {
	std::vector<Aligned<float>> in, out;
	Aligned<float> bias, gb, g, wT;
	Vec up, un, gUp, gE, gM, gU;
};

static void Run(const Layer& q, const float* x, int H, int W, float level, Aligned<float>& in, Aligned<float>& out, bool relu, const float* plus)
{
	float b[128];
	for (int c = 0; c < q.co; c++) {
		b[c] = q.b[c] + level * q.s[c];
	}
	const int n = q.k == 3 ? q.d : 0;
	in.Size((size_t)(H + 2 * n) * (W + 2 * n) * q.ci);
	out.Size((size_t)H * W * q.co);
	Border(x, H, W, n, q.ci, true, in.data());
	Conv(q.k, in.data(), H, W, q.d, q.ci, q.co, q.w.data(), b, out.data());
	if (plus) {
		for (size_t p = 0; p < (size_t)H * W * q.co; p++) {
			out.data()[p] += plus[p];
		}
	}
	if (relu) {
		Relu(out.data(), (size_t)H * W * q.co);
	}
}

// A block one code off is nothing beside the picture's own range, so a cell is shown by its differences, in
// codes and squeezed past 8 of them: each pixel from the cell's mean, that mean and the colours from the mean
// of what is round them (16 x 16 pixels, enlarged bilinear) and from that of 4 x 4 cells; then the grid, and how bright it is.
static float Squeeze(float v)
{
	return v / (1.0f + std::abs(v) * 0.125f) * 0.5f;
}
static void Show(const float* x, int H, int W, Vec& o)
{
	static thread_local Vec m, p, q, u, v;
	const int C = 4;
	m.assign((size_t)H * W * C, 0.0f);
	o.assign((size_t)H * W * kIn, 0.0f);
	for (size_t i = 0; i < (size_t)H * W; i++) {
		const float* a = &x[i * kIO];
		m[i * C] = 16 * (a[0] + a[1] + a[2] + a[3]);
		m[i * C + 1] = a[4] * 64;
		m[i * C + 2] = a[5] * 64;
	}
	auto down = [&](const Vec& a, int h, int w, Vec& b) {
		const int hh = (h + 1) / 2, ww = (w + 1) / 2;
		b.assign((size_t)hh * ww * C, 0.0f);
		for (int j = 0; j < hh; j++) {
			for (int i = 0; i < ww; i++) {
				for (int k = 0; k < C; k++) {
					b[((size_t)j * ww + i) * C + k] =
					    0.25f * (a[((size_t)(2 * j) * w + 2 * i) * C + k] + a[((size_t)(2 * j) * w + std::min(2 * i + 1, w - 1)) * C + k] +
					             a[((size_t)std::min(2 * j + 1, h - 1) * w + 2 * i) * C + k] +
					             a[((size_t)std::min(2 * j + 1, h - 1) * w + std::min(2 * i + 1, w - 1)) * C + k]);
				}
			}
		}
	};
	auto sample = [&](const Vec& a, int h, int w, float y, float x_, float* r) {
		const float fy = std::clamp(y - 0.5f, 0.0f, h - 1.0f), fx = std::clamp(x_ - 0.5f, 0.0f, w - 1.0f);
		const int j = std::min((int)fy, std::max(h - 2, 0)), i = std::min((int)fx, std::max(w - 2, 0));
		const float b = fy - j, c = fx - i;
		const int j1 = std::min(j + 1, h - 1), i1 = std::min(i + 1, w - 1);
		for (int k = 0; k < 3; k++) {
			r[k] = (1 - b) * ((1 - c) * a[((size_t)j * w + i) * C + k] + c * a[((size_t)j * w + i1) * C + k]) +
			       b * ((1 - c) * a[((size_t)j1 * w + i) * C + k] + c * a[((size_t)j1 * w + i1) * C + k]);
		}
	};
	down(m, H, W, p);
	const int h2 = (H + 1) / 2, w2 = (W + 1) / 2;
	down(p, h2, w2, q);
	const int h4 = (h2 + 1) / 2, w4 = (w2 + 1) / 2;
	down(q, h4, w4, u);
	const int h8 = (h4 + 1) / 2, w8 = (w4 + 1) / 2;
	for (int j = 0; j < H; j++) {
		for (int i = 0; i < W; i++) {
			const size_t at = (size_t)j * W + i;
			const float* a = &x[at * kIO];
			const float* c = &m[at * C];
			float* d = &o[at * kIn];
			float n4[3], n8[3];
			sample(q, h4, w4, (j + 0.5f) / 4, (i + 0.5f) / 4, n4);
			sample(u, h8, w8, (j + 0.5f) / 8, (i + 0.5f) / 8, n8);
			for (int k = 0; k < 4; k++) {
				d[k] = Squeeze(a[k] * 64 - c[0]);
			}
			for (int k = 0; k < 3; k++) {
				d[4 + k] = Squeeze(c[k] - n8[k]);
				d[8 + k] = Squeeze(c[k] - n4[k]);
			}
			d[7] = c[0] * (1.0f / 64);
			d[11] = a[6];
			d[12] = a[7];
		}
	}
}
static float* Forward(const Net& n, const float* cells, int H, int W, float level, Work& k)
{
	static thread_local Vec shown;
	Show(cells, H, W, shown);
	const float* x = shown.data();
	const int L = (int)n.l.size(), M = (int)n.dil.size(), h = H / 2, w = W / 2;
	k.in.resize(L);
	k.out.resize(L);
	Run(n.l[0], x, H, W, level, k.in[0], k.out[0], true, nullptr);
	k.un.resize((size_t)h * w * 4 * n.C1);
	Unshuffle(k.out[0].data(), H, W, n.C1, k.un.data());
	Run(n.l[1], k.un.data(), h, w, level, k.in[1], k.out[1], true, nullptr);
	for (int i = 0; i < M; i++) {
		Run(n.l[2 + i], k.out[1 + i].data(), h, w, level, k.in[2 + i], k.out[2 + i], true, i == M - 1 ? k.out[1].data() : nullptr);
	}
	Run(n.l[2 + M], k.out[1 + M].data(), h, w, level, k.in[2 + M], k.out[2 + M], false, nullptr);
	k.up.resize((size_t)H * W * n.C1);
	Up(k.out[2 + M].data(), H, W, n.C1, k.up.data(), false);
	for (size_t p = 0; p < k.up.size(); p++) {
		k.up[p] += k.out[0].data()[p];
	}
	Run(n.l[3 + M], k.up.data(), H, W, level, k.in[3 + M], k.out[3 + M], true, nullptr);
	Run(n.l[4 + M], k.out[3 + M].data(), H, W, level, k.in[4 + M], k.out[4 + M], false, nullptr);
	return k.out[4 + M].data();
}

// g: the gradient on the layer's output (after its relu, which is taken off here); returns the one on its input in k.g.
static void Pull(const Layer& q, Work& k, int i, Vec& g, int H, int W, float level, bool relu, Layer& o, bool want)
{
	const size_t px = (size_t)H * W;
	if (relu) {
		const float* a = k.out[i].data();
		for (size_t p = 0; p < px * q.co; p++) {
			if (a[p] <= 0) {
				g[p] = 0;
			}
		}
	}
	Vec gb(q.co, 0.0f);
	if (q.k == 3) {
		GradK<3>(k.in[i].data(), H, W, q.d, q.ci, q.co, g.data(), o.w.data(), gb.data());
	} else {
		GradK<1>(k.in[i].data(), H, W, q.d, q.ci, q.co, g.data(), o.w.data(), gb.data());
	}
	for (int c = 0; c < q.co; c++) {
		o.b[c] += gb[c];
		o.s[c] += level * gb[c];
	}
	if (!want) {
		return;
	}
	static thread_local Vec zero(256, 0.0f);
	const int K = q.k, n = K == 3 ? q.d : 0;
	k.wT.Size((size_t)K * K * q.ci * q.co);
	for (int ky = 0; ky < K; ky++) {
		for (int kx = 0; kx < K; kx++) {
			for (int a = 0; a < q.ci; a++) {
				for (int b = 0; b < q.co; b++) {
					k.wT.data()[((size_t)((K - 1 - ky) * K + K - 1 - kx) * q.co + b) * q.ci + a] = q.w[((size_t)(ky * K + kx) * q.ci + a) * q.co + b];
				}
			}
		}
	}
	k.gb.Size((size_t)(H + 2 * n) * (W + 2 * n) * q.co);
	Border(g.data(), H, W, n, q.co, false, k.gb.data());
	k.g.Size(px * q.ci);
	Conv(K, k.gb.data(), H, W, q.d, q.co, q.ci, k.wT.data(), zero.data(), k.g.data());
}

static void Backward(const Net& n, int H, int W, float level, Work& k, const float* gy, Net& gn)
{
	const int M = (int)n.dil.size(), h = H / 2, w = W / 2;
	const size_t px = (size_t)H * W, pq = (size_t)h * w;
	Vec g(gy, gy + px * kIO);
	Pull(n.l[4 + M], k, 4 + M, g, H, W, level, false, gn.l[4 + M], true);
	g.assign(k.g.data(), k.g.data() + px * n.C1);
	Pull(n.l[3 + M], k, 3 + M, g, H, W, level, true, gn.l[3 + M], true);
	g.assign(k.g.data(), k.g.data() + px * n.C1);
	Vec ge = g; // to e, straight across
	Vec gu(pq * n.C1, 0.0f);
	Up(g.data(), H, W, n.C1, gu.data(), true);
	Pull(n.l[2 + M], k, 2 + M, gu, h, w, level, false, gn.l[2 + M], true);
	Vec gm(k.g.data(), k.g.data() + pq * n.C2), skip;
	for (int i = M - 1; i >= 0; i--) {
		if (i == M - 1) {
			const float* a = k.out[2 + i].data();
			for (size_t p = 0; p < gm.size(); p++) {
				if (a[p] <= 0) {
					gm[p] = 0;
				}
			}
			skip = gm;
		}
		Pull(n.l[2 + i], k, 2 + i, gm, h, w, level, true, gn.l[2 + i], true);
		gm.assign(k.g.data(), k.g.data() + pq * n.C2);
	}
	for (size_t p = 0; p < gm.size(); p++) {
		gm[p] += skip[p];
	}
	Pull(n.l[1], k, 1, gm, h, w, level, true, gn.l[1], true);
	Vec back(px * n.C1);
	Shuffle(k.g.data(), H, W, n.C1, back.data());
	for (size_t p = 0; p < ge.size(); p++) {
		ge[p] += back[p];
	}
	Pull(n.l[0], k, 0, ge, H, W, level, true, gn.l[0], false);
}

// ----------------------------------------------------------------------- loss --
// In code levels. Where the film is flat an error of one code is a block one sees, in a texture it is not: each
// error counts over the texture round it. Beside it the error of the steps between neighbours, and the energy of
// the texture, which the error alone would have wiped out.
struct Weights {
	float tex = 0.1f, grad = 1.0f, low = 3.0f;
};
// The mean of 5 x 5: what a codec's block is made of, once the grain it wiped out is averaged away. Zero outside, and its own transpose.
static void Box(const Vec& a, Vec& o, int w, int h)
{
	static thread_local Vec m;
	m.assign(a.size(), 0);
	o.assign(a.size(), 0);
	for (int j = 0; j < h; j++) {
		for (int i = 2; i < w - 2; i++) {
			const float* q = &a[(size_t)j * w + i];
			m[(size_t)j * w + i] = (q[-2] + q[-1] + q[0] + q[1] + q[2]) * 0.2f;
		}
	}
	for (int j = 2; j < h - 2; j++) {
		for (int i = 0; i < w; i++) {
			const float* q = &m[(size_t)j * w + i];
			o[(size_t)j * w + i] = (q[-2 * w] + q[-w] + q[0] + q[w] + q[2 * w]) * 0.2f;
		}
	}
}
constexpr int kMargin = 12;
static double Loss(const float* x, const float* t, const float* r, int H, int W, const Weights& lw, float scale, float* gr, double* parts)
{
	const int M = kMargin, h = 2 * H, w = 2 * W;
	static thread_local Vec e, yt, yo, go, mask, tmp, hp, ht;
	e.assign((size_t)h * w, 0);
	yt = e;
	yo = e;
	go = e;
	memset(gr, 0, (size_t)H * W * kIO * sizeof(float));
	for (int j = 0; j < H; j++) {
		for (int i = 0; i < W; i++) {
			const size_t p = ((size_t)j * W + i) * kIO;
			for (int c = 0; c < 4; c++) {
				const size_t at = (size_t)(2 * j + c / 2) * w + 2 * i + c % 2;
				yo[at] = x[p + c] * 64 + kOut * r[p + c];
				yt[at] = t[p + c] * 64;
				e[at] = yo[at] - yt[at];
			}
		}
	}
	// the truth's activity, a mean of 9 x 9 of its steps
	mask.assign(e.size(), 0);
	tmp = mask;
	{
		static thread_local Vec soft;
		Box(yt, soft, w, h);
		Vec& a = tmp;
		for (int j = 0; j < h - 1; j++) {
			for (int i = 0; i < w - 1; i++) {
				const size_t q = (size_t)j * w + i;
				a[q] = (j < 3 || i < 3 || j > h - 5 || i > w - 5) ? 0.0f : 0.5f * (std::abs(soft[q + 1] - soft[q]) + std::abs(soft[q + w] - soft[q]));
			}
		}
		Vec b(a.size(), 0.0f);
		for (int j = 0; j < h; j++) {
			float s = 0;
			for (int i = -4; i < w; i++) {
				if (i + 4 < w) {
					s += a[(size_t)j * w + i + 4];
				}
				if (i - 5 >= 0) {
					s -= a[(size_t)j * w + i - 5];
				}
				if (i >= 0) {
					b[(size_t)j * w + i] = s;
				}
			}
		}
		Vec col(w, 0.0f);
		for (int j = -4; j < h; j++) {
			for (int i = 0; i < w; i++) {
				if (j + 4 < h) {
					col[i] += b[(size_t)(j + 4) * w + i];
				}
				if (j - 5 >= 0) {
					col[i] -= b[(size_t)(j - 5) * w + i];
				}
				if (j >= 0) {
					mask[(size_t)j * w + i] = 1.0f / (0.35f + col[i] / 81.0f);
				}
			}
		}
	}
	const double px = 4.0 * (H - 2 * M) * (W - 2 * M);
	const float e2 = 0.25f;
	double lp = 0, lg = 0, lt = 0;
	const float ip = (float)(scale / px);
	for (int j = 2 * M; j < h - 2 * M; j++) {
		for (int i = 2 * M; i < w - 2 * M; i++) {
			const size_t q = (size_t)j * w + i;
			const float m = mask[q];
			{
				const float s = std::sqrt(e[q] * e[q] + e2);
				lp += m * (s - 0.5f);
				go[q] += m * e[q] / s * ip;
			}
			for (int a = 0; a < 2; a++) {
				const size_t o = q + (a ? w : 1);
				const float d = e[o] - e[q], s = std::sqrt(d * d + 0.04f), k = lw.grad * m;
				lg += k * (s - 0.2f);
				const float v = k * d / s * ip;
				go[o] += v;
				go[q] -= v;
			}
		}
	}
	lp /= px;
	{ // the same of the picture smoothed: the block's level, and its step against what lies 4 pixels on
		static thread_local Vec b, gl, gb;
		Box(e, b, w, h);
		gl.assign(e.size(), 0);
		double ll = 0;
		for (int j = 2 * M; j < h - 2 * M; j++) {
			for (int i = 2 * M; i < w - 2 * M; i++) {
				const size_t q = (size_t)j * w + i;
				const float m = mask[q] * lw.low;
				{
					const float s = std::sqrt(b[q] * b[q] + 0.01f);
					ll += m * 0.5f * (s - 0.1f);
					gl[q] += 0.5f * m * b[q] / s * ip;
				}
				for (int a = 0; a < 2; a++) {
					const size_t o = q + 4 * (a ? w : 1);
					const float d = b[o] - b[q], s = std::sqrt(d * d + 0.01f);
					ll += m * (s - 0.1f);
					const float v = m * d / s * ip;
					gl[o] += v;
					gl[q] -= v;
				}
			}
		}
		Box(gl, gb, w, h);
		for (size_t q = 0; q < go.size(); q++) {
			go[q] += gb[q];
		}
		lg += ll;
	}
	lg /= px;
	double lc = 0;
	for (int j = M; j < H - M; j++) {
		for (int i = M; i < W - M; i++) {
			const size_t p = ((size_t)j * W + i) * kIO;
			const float m = mask[(size_t)(2 * j) * w + 2 * i];
			for (int c = 4; c < 6; c++) {
				const float v = (x[p + c] - t[p + c]) * 64 + kOut * r[p + c], s = std::sqrt(v * v + e2), k = 1.5f * (0.4f + 0.6f * m);
				lc += k * (s - 0.5f);
				gr[p + c] += k * v / s * kOut * ip;
			}
		}
	}
	lp += lc / px;
	if (lw.tex > 0) {
		auto high = [&](const Vec& a, Vec& o) {
			o.assign(a.size(), 0);
			for (int j = 1; j < h - 1; j++) {
				for (int i = 1; i < w - 1; i++) {
					const float* q = &a[(size_t)j * w + i];
					o[(size_t)j * w + i] = q[0] - (q[-w - 1] + q[-w] + q[-w + 1] + q[-1] + q[0] + q[1] + q[w - 1] + q[w] + q[w + 1]) * (1.0f / 9);
				}
			}
		};
		high(yo, hp);
		high(yt, ht);
		Vec gh(hp.size(), 0.0f);
		const int S = 8, nw = ((h - 4 * M) / S) * ((w - 4 * M) / S);
		for (int by = 2 * M; by + S <= h - 2 * M; by += S) {
			for (int bx = 2 * M; bx + S <= w - 2 * M; bx += S) {
				float a = 0, b = 0;
				for (int j = 0; j < S; j++) {
					for (int i = 0; i < S; i++) {
						const size_t at = (size_t)(by + j) * w + bx + i;
						a += hp[at] * hp[at];
						b += ht[at] * ht[at];
					}
				}
				const float sa = std::sqrt(a / 64 + 0.04f), sb = std::sqrt(b / 64 + 0.04f), d = sa - sb, q = std::sqrt(d * d + 0.01f),
				            m = 1.0f / (0.5f + sb);
				lt += m * (q - 0.1f);
				const float k = scale * lw.tex * m * d / q / (sa * 64) / nw;
				for (int j = 0; j < S; j++) {
					for (int i = 0; i < S; i++) {
						const size_t at = (size_t)(by + j) * w + bx + i;
						gh[at] = k * hp[at];
					}
				}
			}
		}
		lt /= nw;
		for (int j = 1; j < h - 1; j++) {
			for (int i = 1; i < w - 1; i++) {
				const float v = gh[(size_t)j * w + i];
				if (v == 0) {
					continue;
				}
				float* q = &go[(size_t)j * w + i];
				q[0] += v;
				for (int dy = -1; dy <= 1; dy++) {
					for (int dx = -1; dx <= 1; dx++) {
						q[dy * w + dx] -= v * (1.0f / 9);
					}
				}
			}
		}
	}
	for (int j = 0; j < H; j++) {
		for (int i = 0; i < W; i++) {
			for (int c = 0; c < 4; c++) {
				gr[((size_t)j * W + i) * kIO + c] += kOut * go[(size_t)(2 * j + c / 2) * w + 2 * i + c % 2];
			}
		}
	}
	if (parts) {
		parts[0] += lp;
		parts[1] += lg;
		parts[2] += lt;
	}
	return scale * (lp + lg + lw.tex * lt);
}

// ----------------------------------------------------------------------- data --
struct Pair {
	int w, h;
	const uint16_t* truth;
	const uint16_t* dec;
	std::string name;
	float rmse = 0, grid = 0;
};
static std::vector<std::vector<uint8_t>> g_files;

// clips.py's learn and judge: width, height, pictures, whole pictures of 8 bits, with a name before each in judge's. What is learned on
// is one window of 512 x 320 a picture, on the lines of 64 a codec's largest blocks stand on; what is judged, the whole of it.
static bool LoadBytes(const std::string& path, std::vector<Pair>& out)
{
	std::vector<uint8_t> d = std::move(g_files.back());
	g_files.pop_back();
	const bool named = std::filesystem::path(path).filename().string().rfind("judge", 0) == 0;
	static std::mt19937 rng(3);
	std::vector<uint8_t> kept;
	struct Row {
		size_t at;
		std::string name;
		float rmse;
		int w, h;
	};
	std::vector<Row> rows;
	size_t at = 0;
	while (at + 12 <= d.size()) {
		int32_t head[3];
		memcpy(head, &d[at], 12);
		at += 12;
		const int w = head[0], h = head[1];
		const size_t size = (size_t)w * h * 3 / 2;
		for (int i = 0; i < head[2]; i++) {
			std::string name = "old";
			if (named) {
				name.assign((const char*)&d[at], strnlen((const char*)&d[at], 16));
				at += 16;
			}
			if (at + 2 * size > d.size()) {
				return false;
			}
			const uint8_t* const planes[2] = {&d[at], &d[at + size]};
			at += 2 * size;
			if (!named && (w < 512 || h < 320)) {
				continue;
			}
			const int cw = named ? w : 512, ch = named ? h : 320;
			const int x = named ? 0 : (int)(rng() % ((w - cw) / 64 + 1)) * 64, y = named ? 0 : (int)(rng() % ((h - ch) / 64 + 1)) * 64;
			double e = 0;
			for (size_t p = 0; p < (size_t)w * h; p++) {
				const double q = (double)planes[0][p] - planes[1][p];
				e += q * q;
			}
			rows.push_back({kept.size(), name, (float)std::sqrt(e / ((double)w * h)), cw, ch});
			for (const uint8_t* s : planes) {
				const auto put = [&](const uint8_t* from, int pw, int px, int py, int n, int m) {
					for (int j = 0; j < m; j++) {
						for (int k = 0; k < n; k++) {
							const uint16_t v = from[(size_t)(py + j) * pw + px + k] * 4;
							kept.push_back((uint8_t)v);
							kept.push_back((uint8_t)(v >> 8));
						}
					}
				};
				put(s, w, x, y, cw, ch);
				for (int c = 0; c < 2; c++) {
					put(s + (size_t)w * h + (size_t)c * (w / 2) * (h / 2), w / 2, x / 2, y / 2, cw / 2, ch / 2);
				}
			}
		}
	}
	g_files.push_back(std::move(kept));
	for (const Row& r : rows) {
		Pair p{r.w, r.h};
		p.truth = (const uint16_t*)&g_files.back()[r.at];
		p.dec = p.truth + (size_t)r.w * r.h * 3 / 2;
		p.name = r.name;
		p.rmse = r.rmse;
		out.push_back(p);
	}
	return true;
}

static bool LoadPairs(const std::string& path, std::vector<Pair>& out)
{
	FILE* f = nullptr;
	if (fopen_s(&f, path.c_str(), "rb") || !f) {
		return false;
	}
	_fseeki64(f, 0, SEEK_END);
	const size_t n = (size_t)_ftelli64(f);
	_fseeki64(f, 0, SEEK_SET);
	g_files.emplace_back(n);
	auto& d = g_files.back();
	const bool ok = fread(d.data(), 1, n, f) == n;
	fclose(f);
	int32_t head[4];
	if (!ok || n < 16) {
		return false;
	}
	memcpy(head, d.data(), 16);
	if (head[0] != 0x324B4244) {
		return LoadBytes(path, out);
	}
	size_t at = 16;
	const size_t size = (size_t)head[1] * head[2] * 3;
	for (int i = 0; i < head[3]; i++) {
		if (at + 20 + 2 * size > n) {
			return false;
		}
		Pair p{head[1], head[2]};
		p.name.assign((const char*)&d[at], strnlen((const char*)&d[at], 16));
		memcpy(&p.rmse, &d[at + 16], 4);
		p.truth = (const uint16_t*)&d[at + 20];
		p.dec = (const uint16_t*)&d[at + 20 + size];
		at += 20 + 2 * size;
		out.push_back(p);
	}
	return true;
}
static float GridAt(int i)
{
	const int p = i & 7;
	return p == 0 ? 1.0f : p == 4 ? 0.5f : p == 7 ? -1.0f : p == 3 ? -0.5f : 0.0f;
}
static float GridGate(const uint16_t* y, int w, int h)
{
	double s[2][8] = {}, n[2][8] = {};
	for (int j = 8; j < h - 8; j++) {
		for (int i = 8; i < w - 8; i++) {
			const uint16_t* q = y + (size_t)j * w + i;
			for (int a = 0; a < 2; a++) {
				const int d = a ? w : 1;
				s[a][(a ? j : i) & 7] += std::min(std::abs(9 * (q[0] - q[-d]) - 3 * (q[d] - q[-2 * d])) / 64.0, 6.0);
				n[a][(a ? j : i) & 7]++;
			}
		}
	}
	double P = 1;
	for (int a = 0; a < 2; a++) {
		double rest = 0;
		for (int k = 2; k < 7; k++) {
			rest += s[a][k] / n[a][k] / 5;
		}
		P *= s[a][0] / n[a][0] / std::max(rest, 0.02);
	}
	return (float)std::clamp((P - 1.10) / 0.20, 0.0, 1.0);
}
static void Cells(const uint16_t* yuv, int w, int h, int x0, int y0, int W, int H, float* o, float grid)
{
	const uint16_t* cb = yuv + (size_t)w * h;
	const uint16_t* cr = cb + (size_t)(w / 2) * (h / 2);
	for (int j = 0; j < H; j++) {
		for (int i = 0; i < W; i++) {
			float* p = o + ((size_t)j * W + i) * kIO;
			const int X = x0 + i, Y = y0 + j;
			const uint16_t* q = yuv + (size_t)(2 * Y) * w + 2 * X;
			p[0] = q[0];
			p[1] = q[1];
			p[2] = q[w];
			p[3] = q[w + 1];
			p[4] = cb[(size_t)Y * (w / 2) + X];
			p[5] = cr[(size_t)Y * (w / 2) + X];
			for (int c = 0; c < 6; c++) {
				p[c] = (p[c] - 512) * (1.0f / 256);
			}
			p[6] = grid * GridAt(X);
			p[7] = grid * GridAt(Y);
		}
	}
}
static void Turn(Vec& a, int P, int how)
{
	if (!how) {
		return;
	}
	Vec o(a.size());
	for (int j = 0; j < P; j++) {
		for (int i = 0; i < P; i++) {
			int y = j, x = i;
			if (how & 1) {
				x = P - 1 - x;
			}
			if (how & 2) {
				y = P - 1 - y;
			}
			if (how & 4) {
				std::swap(x, y);
			}
			const float* s = &a[((size_t)y * P + x) * kIO];
			float* d = &o[((size_t)j * P + i) * kIO];
			for (int c = 0; c < 4; c++) {
				int cy = c / 2, cx = c % 2;
				if (how & 1) {
					cx = 1 - cx;
				}
				if (how & 2) {
					cy = 1 - cy;
				}
				if (how & 4) {
					std::swap(cx, cy);
				}
				d[c] = s[cy * 2 + cx];
			}
			d[4] = s[4];
			d[5] = s[5];
			d[6] = (how & 1 ? -1 : 1) * s[how & 4 ? 7 : 6];
			d[7] = (how & 2 ? -1 : 1) * s[how & 4 ? 6 : 7];
		}
	}
	a.swap(o);
}
static float LevelOf(float rmse)
{
	return std::clamp(std::log2(std::max(rmse, 0.01f) / 0.7f) / 3.0f, 0.0f, 1.0f);
}

static bool Save(const Net& n, const std::string& path)
{
	FILE* f = nullptr;
	if (fopen_s(&f, path.c_str(), "wb") || !f) {
		return false;
	}
	const int32_t head[4] = {0x334E4244, n.C1, n.C2, atoi(n.dil.c_str())};
	fwrite(head, 4, 4, f);
	for (auto& q : n.l) {
		fwrite(q.w.data(), 4, q.w.size(), f);
		fwrite(q.b.data(), 4, q.b.size(), f);
		fwrite(q.s.data(), 4, q.s.size(), f);
	}
	return fclose(f) == 0;
}
static bool Load(Net& n, const std::string& path)
{
	FILE* f = nullptr;
	if (fopen_s(&f, path.c_str(), "rb") || !f) {
		return false;
	}
	int32_t head[4] = {};
	bool ok = fread(head, 4, 4, f) == 4 && head[0] == 0x334E4244;
	if (ok) {
		n.Init(head[1], head[2], std::to_string(head[3]));
		for (auto& q : n.l) {
			ok = ok && fread(q.w.data(), 4, q.w.size(), f) == q.w.size() && fread(q.b.data(), 4, q.b.size(), f) == q.b.size() &&
			     fread(q.s.data(), 4, q.s.size(), f) == q.s.size();
		}
	}
	fclose(f);
	return ok;
}
static void InitWeights(Net& n, unsigned seed)
{
	std::mt19937 rng(seed);
	const int L = (int)n.l.size();
	for (int i = 0; i < L; i++) {
		Layer& q = n.l[i];
		const bool last = i == L - 1, up = i == L - 3;
		std::normal_distribution<float> d(0, std::sqrt(2.0f / (q.k * q.k * q.ci)) * (last ? 0.05f : up ? 0.3f : i ? 0.7f : 1.0f));
		for (size_t a = 0; a < q.w.size(); a++) {
			q.w[a] = (last && (int)(a % q.co) >= 6) ? 0.0f : d(rng);
		}
	}
}

// ------------------------------------------------------------------------ eval --
// Steps across the lines of 16 against those of the rest where the truth is flat, an error of blocks no psnr tells.
struct Score {
	double psnr = 0, flat = 0, step = 0, tex = 0;
};
static Score Rate(const Vec& y, const uint16_t* t, int w, int h)
{
	Score s;
	double se = 0, sf = 0, nf = 0, st = 0, ta = 0, tb = 0;
	Vec e(y.size()), tt(y.size()), b, ts;
	for (size_t j = 0; j < y.size(); j++) {
		tt[j] = t[j] * 0.25f;
		e[j] = y[j] - tt[j];
		se += (double)e[j] * e[j];
	}
	Box(e, b, w, h);
	Box(tt, ts, w, h);
	const int B = 16;
	for (int by = 16; by + B <= h - 16; by += B) {
		for (int bx = 16; bx + B <= w - 16; bx += B) {
			double act = 0;
			for (int j = 0; j < B; j++) {
				for (int i = 0; i < B; i++) {
					const float* q = &ts[(size_t)(by + j) * w + bx + i];
					act += std::abs(q[1] - q[0]) + std::abs(q[w] - q[0]);
				}
			}
			act /= 2.0 * B * B;
			for (int j = 0; j < B; j++) {
				for (int i = 0; i < B; i++) {
					const size_t q = (size_t)(by + j) * w + bx + i;
					if (act < 0.35) {
						const double d = b[q], dx = d - b[q - 4], dy = d - b[q - 4 * w];
						sf += d * d;
						st += dx * dx + dy * dy;
						nf++;
					} else {
						auto hi = [&](auto&& f) {
							return f(q) - 0.25 * (f(q - 1) + f(q + 1) + f(q - w) + f(q + w));
						};
						const double a = hi([&](size_t k) { return (double)y[k]; }), c = hi([&](size_t k) { return (double)tt[k]; });
						ta += a * a;
						tb += c * c;
					}
				}
			}
		}
	}
	s.psnr = 10 * std::log10(65025.0 / std::max(se / (w * h), 1e-6));
	s.flat = nf ? std::sqrt(sf / nf) : 0;
	s.step = nf ? std::sqrt(st / nf) : 0;
	s.tex = tb > 0 ? ta / tb : 1;
	return s;
}
static void Apply(const Net& n, const uint16_t* dec, int w, int h, float grid, float level, Vec& y, Vec& c, Work& k)
{
	const int H = h / 2, W = w / 2;
	Vec x((size_t)H * W * kIO);
	Cells(dec, w, h, 0, 0, W, H, x.data(), grid);
	const float* r = Forward(n, x.data(), H, W, level, k);
	y.resize((size_t)w * h);
	c.resize((size_t)W * H * 2);
	auto q = [](float v) {
		return std::clamp(std::round(v * 4) * 0.25f, 0.0f, 255.75f);
	};
	for (int j = 0; j < H; j++) {
		for (int i = 0; i < W; i++) {
			const size_t a = ((size_t)j * W + i) * kIO;
			for (int s = 0; s < 4; s++) {
				y[(size_t)(2 * j + s / 2) * w + 2 * i + s % 2] = q(x[a + s] * 64 + 128 + kOut * r[a + s]);
			}
			for (int s = 0; s < 2; s++) {
				c[(size_t)s * W * H + (size_t)j * W + i] = q(x[a + 4 + s] * 64 + 128 + kOut * r[a + 4 + s]);
			}
		}
	}
}
static void Eval(const Net* n, const std::vector<Pair>& e, float level, bool brief) // level < 0: each picture's own
{
	std::vector<Score> a(e.size()), b(e.size());
	std::vector<double> ca(e.size()), cb(e.size());
#pragma omp parallel for schedule(dynamic)
	for (int i = 0; i < (int)e.size(); i++) {
		const Pair& p = e[i];
		static thread_local Work k;
		Vec y, c, yd((size_t)p.w * p.h);
		for (size_t q = 0; q < yd.size(); q++) {
			yd[q] = p.dec[q] * 0.25f;
		}
		a[i] = Rate(yd, p.truth, p.w, p.h);
		Apply(*n, p.dec, p.w, p.h, p.grid, level < 0 ? LevelOf(p.rmse) : level, y, c, k);
		b[i] = Rate(y, p.truth, p.w, p.h);
		double s0 = 0, s1 = 0;
		const uint16_t *tc = p.truth + yd.size(), *dc = p.dec + yd.size();
		for (size_t q = 0; q < c.size(); q++) {
			const double d0 = (dc[q] - tc[q]) * 0.25, d1 = c[q] - tc[q] * 0.25;
			s0 += d0 * d0;
			s1 += d1 * d1;
		}
		ca[i] = 10 * std::log10(65025.0 * c.size() / std::max(s0, 1e-6));
		cb[i] = 10 * std::log10(65025.0 * c.size() / std::max(s1, 1e-6));
	}
	struct R {
		double v[10] = {};
		int n = 0;
	};
	std::map<std::string, R> all;
	R m;
	for (size_t i = 0; i < e.size(); i++) {
		const double v[10] = {a[i].psnr, b[i].psnr, a[i].flat, b[i].flat, a[i].step, b[i].step, a[i].tex, b[i].tex, ca[i], cb[i]};
		for (R* r : {&all[e[i].name], &m}) {
			for (int k = 0; k < 10; k++) {
				r->v[k] += v[k];
			}
			r->n++;
		}
	}
	auto line = [](const char* s, const R& r) {
		double v[10];
		for (int k = 0; k < 10; k++) {
			v[k] = r.v[k] / r.n;
		}
		printf("%-12s %6.2f %+5.2f | flat error %.3f -> %.3f | steps %.3f -> %.3f | texture %.2f -> %.2f | chroma %+5.2f\n", s, v[0], v[1] - v[0],
		       v[2], v[3], v[4], v[5], v[6], v[7], v[9] - v[8]);
	};
	if (!brief) {
		for (auto& r : all) {
			line(r.first.c_str(), r.second);
		}
	}
	line("mean", m);
	fflush(stdout);
}

static int Check()
{
	Net n, g;
	n.Init(16, 24, "12");
	InitWeights(n, 3);
	g.Init(16, 24, "12");
	for (auto& q : n.l) {
		for (auto& b : q.b) {
			b = 0.05f;
		}
		for (auto& b : q.s) {
			b = 0.02f;
		}
	}
	const int P = 40;
	std::mt19937 rng(9);
	std::uniform_real_distribution<float> u(-1.5f, 1.5f);
	Vec x((size_t)P * P * kIO, 0.0f), t = x, gr = x;
	for (int p = 0; p < P * P; p++) {
		for (int c = 0; c < 6; c++) {
			x[p * kIO + c] = u(rng);
			t[p * kIO + c] = x[p * kIO + c] + 0.03f * u(rng);
		}
	}
	Work k;
	const Weights lw{0.5f, 1.0f, 1.0f};
	const float lv = 0.6f;
	Loss(x.data(), t.data(), Forward(n, x.data(), P, P, lv, k), P, P, lw, 1.0f, gr.data(), nullptr);
	Backward(n, P, P, lv, k, gr.data(), g);
	double dot = 0, nn = 0, aa = 0;
	for (size_t li = 0; li < n.l.size(); li++) {
		for (int part = 0; part < 3; part++) {
			auto pick = [&](Net& q) -> Vec& {
				return part == 0 ? q.l[li].w : part == 1 ? q.l[li].b : q.l[li].s;
			};
			Vec &w = pick(n), &gw = pick(g);
			std::vector<size_t> o(w.size());
			for (size_t i = 0; i < o.size(); i++) {
				o[i] = i;
			}
			std::sort(o.begin(), o.end(), [&](size_t a, size_t b) { return std::abs(gw[a]) > std::abs(gw[b]); });
			double d = 0, a2 = 0, b2 = 0;
			Vec tmp(gr.size());
			for (int i = 0; i < std::min<int>(10, (int)o.size()); i++) {
				const size_t at = o[i];
				const float keep = w[at], h = 4e-3f;
				w[at] = keep + h;
				const double a = Loss(x.data(), t.data(), Forward(n, x.data(), P, P, lv, k), P, P, lw, 1, tmp.data(), nullptr);
				w[at] = keep - h;
				const double b = Loss(x.data(), t.data(), Forward(n, x.data(), P, P, lv, k), P, P, lw, 1, tmp.data(), nullptr);
				w[at] = keep;
				const double num = (a - b) / (2.0 * h);
				d += num * gw[at];
				a2 += num * num;
				b2 += (double)gw[at] * gw[at];
			}
			printf("layer %zu part %d: cosine %.5f ratio %.4f\n", li, part, d / std::sqrt(a2 * b2 + 1e-30), std::sqrt(b2 / (a2 + 1e-30)));
			dot += d;
			nn += a2;
			aa += b2;
		}
	}
	printf("cosine %.6f, ratio %.6f\n", dot / std::sqrt(nn * aa), std::sqrt(aa / nn));
	return 0;
}

static float Env(const char* s, float d)
{
	const char* v = getenv(s);
	return v ? (float)atof(v) : d;
}
// One file in `every` of those whose names begin so.
static void LoadFolder(const std::string& data, const char* start, std::vector<Pair>& out, int every = 1)
{
	std::vector<std::string> files;
	for (auto& f : std::filesystem::directory_iterator(data)) {
		if (f.path().extension() == ".bin" && f.path().filename().string().rfind(start, 0) == 0) {
			files.push_back(f.path().string());
		}
	}
	std::sort(files.begin(), files.end());
	for (size_t i = 0; i < files.size(); i += every) {
		LoadPairs(files[i], out);
	}
}
static void Gates(std::vector<Pair>& v)
{
#pragma omp parallel for schedule(dynamic)
	for (int i = 0; i < (int)v.size(); i++) {
		v[i].grid = GridGate(v[i].dec, v[i].w, v[i].h);
	}
}

int main(int argc, char** argv)
{
	SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS);
	const std::string mode = argc > 1 ? argv[1] : "";
	if (mode == "check") {
		return Check();
	}
	g_files.reserve(8192);
	if (mode == "eval" && argc > 3) {
		std::vector<Pair> e;
		Net n;
		LoadFolder(argv[2], "judge", e);
		if (e.empty() || !Load(n, argv[3])) {
			return 1;
		}
		Gates(e);
		Eval(&n, e, argc > 4 ? (float)atof(argv[4]) : -1.0f, false);
		return 0;
	}
	if (mode == "film" && argc > 10) {
		const int w = atoi(argv[3]), h = atoi(argv[4]), first = atoi(argv[5]), count = atoi(argv[6]), step = atoi(argv[7]);
		Net n;
		if (!Load(n, argv[8])) {
			return 1;
		}
		const float level = (float)atof(argv[9]);
		FILE* o = fopen(argv[10], "wb");
		const size_t size = (size_t)w * h * 3 / 2;
		std::vector<std::vector<uint16_t>> res(count);
#pragma omp parallel for schedule(dynamic) num_threads(6)
		for (int i = 0; i < count; i++) {
			std::vector<uint8_t> a(size);
			FILE* f = fopen(argv[2], "rb");
			_fseeki64(f, (long long)size * (first + i * step), SEEK_SET);
			fread(a.data(), 1, size, f);
			fclose(f);
			std::vector<uint16_t> d(size);
			for (size_t q = 0; q < size; q++) {
				d[q] = a[q] * 4;
			}
			Vec y, c;
			static thread_local Work k;
			Apply(n, d.data(), w, h, GridGate(d.data(), w, h), level, y, c, k);
			for (size_t q = 0; q < y.size(); q++) {
				d[q] = (uint16_t)(y[q] * 4);
			}
			for (size_t q = 0; q < c.size(); q++) {
				d[y.size() + q] = (uint16_t)(c[q] * 4);
			}
			res[i].swap(d);
		}
		for (auto& r : res) {
			fwrite(r.data(), 2, r.size(), o);
		}
		fclose(o);
		return 0;
	}
	if (mode != "train" || argc < 5) {
		printf("train | eval | film | check\n");
		return 1;
	}
	const std::string out = argv[2];
	const int its = atoi(argv[3]);
	std::vector<Pair> pairs, eval;
	for (int i = 4; i < argc; i++) {
		LoadFolder(argv[i], "soft", pairs);
		LoadFolder(argv[i], "seg", pairs, 3);
		LoadFolder(argv[i], "judge", eval);
	}
	std::erase_if(pairs, [](const Pair& p) { return p.w < 160 || p.h < 160 || p.rmse < 0.2f || p.rmse > 14; });
	Gates(pairs);
	Gates(eval);
	const Weights lw{Env("TEX", 0.1f), Env("GRAD", 0.3f), Env("LOW", 3.0f)};
	const float cleanWeight = Env("CLEAN", 1.0f), lr0 = Env("LR", 1.5e-3f);
	Net n;
	const char* from = getenv("FROM");
	const char* shape = getenv("SHAPE");
	if (from) {
		if (!Load(n, from)) {
			return 1;
		}
	} else {
		int a = 24, c = 32;
		char d[16] = "12421";
		if (shape) {
			sscanf(shape, "%d,%d,%15s", &a, &c, d);
		}
		n.Init(a, c, d);
		InitWeights(n, 1);
	}
	printf("%zu pairs, %zu to judge on, %zu weights, %.0f products a cell\n", pairs.size(), eval.size(), n.Params(), n.Macs());
	fflush(stdout);
	const int P = (int)Env("PATCH", 72), batch = (int)Env("BATCH", 24), threads = (int)Env("THREADS", (float)omp_get_max_threads());
	omp_set_num_threads(threads);
	std::vector<Net> grads(threads);
	std::vector<Work> works(threads);
	std::vector<std::mt19937> rngs;
	for (int t = 0; t < threads; t++) {
		grads[t].Init(n.C1, n.C2, n.dil);
		rngs.emplace_back((unsigned)Env("SEED", 1000) + t);
	}
	Net m, v, ema = n;
	m.Init(n.C1, n.C2, n.dil);
	v.Init(n.C1, n.C2, n.dil);
	double run[3] = {};
	int cnt = 0;
	const ULONGLONG t0 = GetTickCount64();
	for (int it = 1; it <= its; it++) {
		double parts[3] = {};
#pragma omp parallel
		{
			const int id = omp_get_thread_num();
			Net& g = grads[id];
			for (auto& q : g.l) {
				std::fill(q.w.begin(), q.w.end(), 0.0f);
				std::fill(q.b.begin(), q.b.end(), 0.0f);
				std::fill(q.s.begin(), q.s.end(), 0.0f);
			}
			Vec x((size_t)P * P * kIO), t(x.size()), gr(x.size());
			double mine[3] = {};
#pragma omp for schedule(dynamic, 1)
			for (int b = 0; b < batch; b++) {
				auto& rng = rngs[id];
				const Pair& p = pairs[rng() % pairs.size()];
				const int X = (int)(rng() % ((p.w / 2 - P) / 2 + 1)) * 2, Y = (int)(rng() % ((p.h / 2 - P) / 2 + 1)) * 2, how = (int)(rng() % 8);
				const bool clean = rng() % 8 == 0;
				const float grid = clean ? 0.0f : p.grid;
				const float jit = std::uniform_real_distribution<float>(-0.25f, 0.25f)(rng), any = std::uniform_real_distribution<float>(0, 1)(rng);
				const float level = std::clamp(clean ? any * 0.7f : LevelOf(p.rmse) + jit, 0.0f, 1.0f);
				Cells(p.truth, p.w, p.h, X, Y, P, P, t.data(), grid);
				Cells(clean ? p.truth : p.dec, p.w, p.h, X, Y, P, P, x.data(), grid);
				Turn(x, P, how);
				Turn(t, P, how);
				Loss(x.data(), t.data(), Forward(n, x.data(), P, P, level, works[id]), P, P, lw, clean ? cleanWeight : 1.0f, gr.data(),
				     clean ? nullptr : mine);
				Backward(n, P, P, level, works[id], gr.data(), g);
			}
#pragma omp critical
			for (int k = 0; k < 3; k++) {
				parts[k] += mine[k];
			}
		}
		for (int k = 0; k < 3; k++) {
			run[k] += parts[k] / batch;
		}
		cnt++;
		const float prog = (float)it / its, lr = lr0 * std::min(1.0f, it / 300.0f) * (0.01f + 0.99f * 0.5f * (1 + std::cos(3.14159265f * prog)));
		const float b1 = 0.9f, b2 = 0.999f, c1 = 1 - std::pow(b1, (float)it), c2 = 1 - std::pow(b2, (float)it),
		            keep = std::min(0.999f, (1.0f + it) / (10.0f + it));
		double norm = 0;
		auto each = [&](auto&& f) {
			for (size_t i = 0; i < n.l.size(); i++) {
				for (int part = 0; part < 3; part++) {
					f([=](Net& q) -> Vec& { return part == 0 ? q.l[i].w : part == 1 ? q.l[i].b : q.l[i].s; });
				}
			}
		};
		each([&](auto pick) {
			Vec& acc = pick(grads[0]);
			for (int t = 1; t < threads; t++) {
				Vec& o = pick(grads[t]);
				for (size_t k = 0; k < acc.size(); k++) {
					acc[k] += o[k];
				}
			}
			for (float& g : acc) {
				g /= batch;
				norm += (double)g * g;
			}
		});
		const float clip = norm > 1.0 ? (float)(1.0 / std::sqrt(norm)) : 1.0f;
		each([&](auto pick) {
			Vec &w = pick(n), &g = pick(grads[0]), &mm = pick(m), &vv = pick(v), &ee = pick(ema);
			for (size_t k = 0; k < w.size(); k++) {
				const float gg = g[k] * clip;
				mm[k] = b1 * mm[k] + (1 - b1) * gg;
				vv[k] = b2 * vv[k] + (1 - b2) * gg * gg;
				w[k] -= lr * (mm[k] / c1) / (std::sqrt(vv[k] / c2) + 1e-8f);
				ee[k] = keep * ee[k] + (1 - keep) * w[k];
			}
		});
		if (it % std::max(its / 12, 250) == 0 || it == its) {
			printf("%6d %5.0f s  error %.4f steps %.4f texture %.4f  ", it, (GetTickCount64() - t0) / 1000.0, run[0] / cnt, run[1] / cnt,
			       run[2] / cnt);
			run[0] = run[1] = run[2] = 0;
			cnt = 0;
			Eval(&ema, eval, -1.0f, it != its);
			Save(ema, out);
		}
	}
	return 0;
}
