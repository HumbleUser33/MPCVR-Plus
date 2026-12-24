// Trains the small network that says, for each point of a picture OccFGv2 makes, which motion brought it and
// which of the two frames shows it (Shaders/d3d11/cs_echo_judge.hlsl), on the processor.
//
//   judge <out.net> <iterations> <judged.bin> <learned.bin>...
//
// The files are the bench's, of film whose pictures between are known (one picture in two is hidden):
//   dlssnr_harness --tfggen --nonr --fggens occ2 --fgsource raw --fgcells 4 --fgfilm <folder> --fgfeatures <file>
// The one it is judged on is of films it does not learn from. A motion's facts are given from one frame's side and then
// from the other's: one network, asked twice. It gives the motion a score and the frame a share; the colours the
// motions bring, weighed by both, are set against the true one, in code levels, an error counting less than its
// square past 4 of them. A minute on eight cores for the shipped one:
//   judge echo.net 1200 judged.bin a.bin b.bin c.bin;  python to_hlsl.py echo.net
// where a and b were sixteen stretches of a film and c eight of others, half of them with a mark laid still over
// the moving picture, as a channel's logo is.
//
// To build it, in a Visual Studio x64 prompt:
//   cl /EHsc /std:c++20 /O2 /arch:AVX2 /fp:fast /openmp /MT judge.cpp
// /DLEARNED for the judge that weighs RIFE's motion too, whose files the bench writes with --fggens occrife, and whose
// 514 weights to_hlsl.py writes into echo_judge_learned.hlsli.
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include <windows.h>
#include <omp.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#ifdef LEARNED                                         // with RIFE's motion among the others: nine each frame's side has, eleven motions
constexpr int kPoints = 16384, kMotions = 11, kOwn = 9;
#else
constexpr int kPoints = 16384, kMotions = 9, kOwn = 7; // a picture's record (fggen_suite.inl, FgFeatures)
#endif
constexpr int kBoth = 11, kIn = 2 * kOwn + kBoth, kValues = kIn + 8;
constexpr int kHidden = 16;                            // cs_echo_judge.hlsl, Net
constexpr int kWeights = kIn * kHidden + 3 * kHidden + 2;   // the layer, its biases, the score's, the share's, their biases
constexpr float kSoft = 4.0f;                          // code levels

struct Set { std::vector<float> truth, facts; size_t n = 0; };

static bool Read(const char* path, Set& s, int every)
{
	FILE* f = fopen(path, "rb");
	if (!f) {
		return false;
	}
	std::vector<float> t(kPoints * 4), r((size_t)kPoints * kMotions * kValues);
	for (int k = 0; fread(t.data(), 4, t.size(), f) == t.size() && fread(r.data(), 4, r.size(), f) == r.size(); k++) {
		if (k % every == 0) {
			s.truth.insert(s.truth.end(), t.begin(), t.end());
			s.facts.insert(s.facts.end(), r.begin(), r.end());
			s.n += kPoints;
		}
	}
	fclose(f);
	return true;
}

static void Ask(const float* w, const float* x, float* h, float* out)
{
	const float* b = w + kIn * kHidden, * score = b + kHidden, * share = score + kHidden;
	for (int j = 0; j < kHidden; j++) {
		h[j] = b[j];
	}
	for (int i = 0; i < kIn; i++) {
		for (int j = 0; j < kHidden; j++) {
			h[j] += x[i] * w[i * kHidden + j];
		}
	}
	out[0] = share[kHidden];
	out[1] = share[kHidden + 1];
	for (int j = 0; j < kHidden; j++) {
		h[j] = std::max(h[j], 0.0f);
		out[0] += h[j] * score[j];
		out[1] += h[j] * share[j];
	}
}

static void Teach(const float* w, const float* x, const float* h, const float* g, float* G)
{
	const int b = kIn * kHidden, score = b + kHidden, share = score + kHidden;
	float dh[kHidden];
	for (int j = 0; j < kHidden; j++) {
		G[score + j] += g[0] * h[j];
		G[share + j] += g[1] * h[j];
		dh[j] = h[j] > 0 ? g[0] * w[score + j] + g[1] * w[share + j] : 0.0f;
		G[b + j] += dh[j];
	}
	G[share + kHidden] += g[0];
	G[share + kHidden + 1] += g[1];
	for (int i = 0; i < kIn; i++) {
		for (int j = 0; j < kHidden; j++) {
			G[i * kHidden + j] += x[i] * dh[j];
		}
	}
}

// One point: its loss; its squared error into se, or its gradient into G.
static double Point(const float* w, const float* truth, const float* facts, float* G, float weight, double* se)
{
	float x[kMotions][2][kIn], h[kMotions][2][kHidden], o[kMotions][2][2], S[kMotions] = {}, top = -1e9f;
	const auto live = [&](int k) { return facts[k * kValues + kIn + 6] > 0.5f; };
	for (int k = 0; k < kMotions; k++) {
		if (!live(k)) {
			continue;
		}
		const float* r = facts + k * kValues;
		for (int m = 0; m < 2; m++) {
			std::copy(r + m * kOwn, r + (m + 1) * kOwn, x[k][m]);
			std::copy(r + (1 - m) * kOwn, r + (2 - m) * kOwn, x[k][m] + kOwn);
			std::copy(r + 2 * kOwn, r + kIn, x[k][m] + 2 * kOwn);
			Ask(w, x[k][m], h[k][m], o[k][m]);
		}
		S[k] = o[k][0][0] + o[k][1][0] + r[kIn + 7];
		top = std::max(top, S[k]);
	}
	if (top < -1e8f) {
		return 0;     // one motion the pictures agree on: nothing to judge
	}
	float e[kMotions] = {}, share[kMotions][2] = {}, part[kMotions][2] = {}, W = 0, sum[3] = {};
	for (int k = 0; k < kMotions; k++) {
		if (!live(k)) {
			continue;
		}
		const float* r = facts + k * kValues;
		e[k] = std::exp(S[k] - top);
		for (int m = 0; m < 2; m++) {
			share[k][m] = 1 / (1 + std::exp(-o[k][m][1]));
			part[k][m] = e[k] * 0.5f * (r[m * kOwn + 2] * share[k][m] + 1e-4f);
			W += part[k][m];
			for (int c = 0; c < 3; c++) {
				sum[c] += part[k][m] * r[kIn + 3 * m + c];
			}
		}
	}
	float out[3], g[3];
	double loss = 0;
	for (int c = 0; c < 3; c++) {
		out[c] = sum[c] / W;
		const float d = (out[c] - truth[c]) * 255, s = std::sqrt(d * d + kSoft * kSoft);
		loss += s - kSoft;
		g[c] = weight * d / s * 255;
		if (se) {
			*se += d * d;
		}
	}
	for (int k = 0; G && k < kMotions; k++) {
		if (!live(k)) {
			continue;
		}
		const float* r = facts + k * kValues;
		float score = 0, side[2];
		for (int m = 0; m < 2; m++) {
			float along = 0;
			for (int c = 0; c < 3; c++) {
				along += g[c] * (r[kIn + 3 * m + c] - out[c]) / W;
			}
			score += along * part[k][m];
			side[m] = along * e[k] * 0.5f * r[m * kOwn + 2] * share[k][m] * (1 - share[k][m]);
		}
		for (int m = 0; m < 2; m++) {
			const float q[2] = { score, side[m] };
			Teach(w, x[k][m], h[k][m], q, G);
		}
	}
	return loss;
}

int main(int argc, char** argv)
{
	if (argc < 5) {
		printf("judge <out.net> <iterations> <judged.bin> <learned.bin>...\n");
		return 1;
	}
	SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
	const int its = atoi(argv[2]);
	Set judged, learned;
	Read(argv[3], judged, 4);
	for (int i = 4; i < argc; i++) {
		Read(argv[i], learned, 2);
	}
	printf("%zu points to learn on, %zu to judge\n", learned.n, judged.n);
	if (!learned.n || !judged.n) {
		return 1;
	}
	std::vector<float> w(kWeights), m(kWeights), v(kWeights), kept;
	std::mt19937 rng(7);
	std::normal_distribution<float> normal(0, 1);
	for (int i = 0; i < kIn * kHidden; i++) {
		w[i] = normal(rng) * std::sqrt(2.0f / kIn) * 0.7f;
	}
	for (int i = 0; i < 2 * kHidden; i++) {
		w[kIn * kHidden + kHidden + i] = normal(rng) * 0.1f;
	}
	kept = w;
	const int batch = 4096, threads = omp_get_max_threads();
	std::vector<std::vector<float>> G(threads, std::vector<float>(kWeights));
	double run = 0;
	int count = 0;
	for (int it = 1; it <= its; it++) {
		std::vector<size_t> pick(batch);
		for (size_t& p : pick) {
			p = (((uint64_t)rng() << 32) | rng()) % learned.n;
		}
		for (auto& g : G) {
			std::fill(g.begin(), g.end(), 0.0f);
		}
		double loss = 0;
#pragma omp parallel for reduction(+:loss)
		for (int b = 0; b < batch; b++) {
			loss += Point(w.data(), &learned.truth[4 * pick[b]], &learned.facts[pick[b] * kMotions * kValues], G[omp_get_thread_num()].data(), 1.0f / batch, nullptr);
		}
		run += loss / batch;
		count++;
		double norm = 0;
		for (int i = 0; i < kWeights; i++) {
			for (int t = 1; t < threads; t++) {
				G[0][i] += G[t][i];
			}
			norm += G[0][i] * G[0][i];
		}
		const float clip = norm > 25 ? (float)(5 / std::sqrt(norm)) : 1.0f;
		const float lr = 3e-3f * std::min(1.0f, it / 200.0f) * (0.02f + 0.98f * 0.5f * (1 + std::cos(3.14159f * it / its)));
		const float c1 = 1 - std::pow(0.9f, (float)it), c2 = 1 - std::pow(0.999f, (float)it);
		for (int i = 0; i < kWeights; i++) {
			const float g = G[0][i] * clip;
			m[i] = 0.9f * m[i] + 0.1f * g;
			v[i] = 0.999f * v[i] + 0.001f * g * g;
			w[i] -= lr * (m[i] / c1) / (std::sqrt(v[i] / c2) + 1e-8f);
			kept[i] = 0.998f * kept[i] + 0.002f * w[i];
		}
		if (it % std::max(its / 5, 1) == 0) {
			double se[2] = {}, n[2] = {};
#pragma omp parallel for
			for (int k = 0; k < (int)judged.n; k++) {
				double s = 0;
				Point(kept.data(), &judged.truth[4 * (size_t)k], &judged.facts[(size_t)k * kMotions * kValues], nullptr, 1, &s);
				const int q = judged.truth[4 * (size_t)k + 3] > 0.5f;
				if (s > 0) {
#pragma omp atomic
					se[q] += s;
#pragma omp atomic
					n[q] += 3;
				}
			}
			printf("%6d  loss %.3f   points taken anywhere %.2f dB, hard ones %.2f dB\n", it, run / count,
				10 * std::log10(65025 * n[1] / se[1]), 10 * std::log10(65025 * n[0] / se[0]));
			fflush(stdout);
			run = 0;
			count = 0;
		}
	}
	FILE* f = fopen(argv[1], "wb");
	if (!f) {
		return 1;
	}
	fwrite(kept.data(), 4, kept.size(), f);
	fclose(f);
	return 0;
}
