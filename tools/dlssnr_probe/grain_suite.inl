// --tgrain: the grain laid where the cleaning took the codec's patches out, the filter's own class
// (Clean/Grain.cpp) and the shaders that ship. What it must do: nothing on an undamaged picture, to the
// code; on a repaired place, bring the fine texture to the level's; count what is there already; fall
// in the right place of a picture cropped, enlarged, turned or flipped; be the same for the same
// picture and another for the next; and come to the same on a picture that leaves in PQ.
//
// --tgrain --film <decoded.yuv> <cleaned.yuv> <width> <height> <step> <count> <level> <out.bgra>
// lays it on a film at its own size: the decoded planes in 8 bits, one picture in <step>, and what the
// network made of them in 10 (dlssnr_harness --tclean --netfilm writes it).

#include <random>
#include "Clean/CleanParams.h"
#include "Clean/Grain.h"

namespace temporal {

namespace {

struct GrainPicture {
	int w = 0, h = 0;
	std::vector<BYTE> px;   // the target's 32-bit pixels
	bool b10 = false;
	double At(int x, int y, int c) const   // in codes of 8 bits
	{
		const uint32_t v = ((const uint32_t*)px.data())[(size_t)y * w + x];
		return b10 ? ((v >> (10 * c)) & 1023) * 255.0 / 1023 : (v >> (c == 1 ? 8 : c == 0 ? 16 : 0)) & 255;
	}
};

class CGrainBench
{
public:
	bool Init(ID3D11Device* dev, ID3D11DeviceContext* ctx, std::string& error)
	{
		m_dev = dev;
		m_ctx = ctx;
		std::vector<uint16_t> halfs;
		std::vector<float> values;
		if (!m_passes.Init(dev, error) || FAILED(m_grain.Create(dev)) || !LoadDitherMatrix(halfs, values)) {
			return false;
		}
		std::vector<uint16_t> rgba;
		for (const uint16_t v : halfs) {
			rgba.insert(rgba.end(), 4, v);
		}
		return Texture(rgba.data(), kDitherSize, kDitherSize, DXGI_FORMAT_R16G16B16A16_FLOAT, 8, m_matrix);
	}

	bool Texture(const void* data, int w, int h, DXGI_FORMAT format, int bytes, CComPtr<ID3D11ShaderResourceView>& srv)
	{
		D3D11_TEXTURE2D_DESC d = { (UINT)w, (UINT)h, 1, 1, format, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
		const D3D11_SUBRESOURCE_DATA init = { data, (UINT)(w * bytes), 0 };
		CComPtr<ID3D11Texture2D> tex;
		srv.Release();
		return SUCCEEDED(m_dev->CreateTexture2D(&d, &init, &tex)) && SUCCEEDED(m_dev->CreateShaderResourceView(tex, nullptr, &srv));
	}

	// The two lumas in codes of 8 bits.
	bool Measure(const std::vector<float>& decoded, const std::vector<float>& cleaned, int w, int h, float level, float scale)
	{
		CComPtr<ID3D11ShaderResourceView> a, b;
		std::vector<uint16_t> v[2];
		for (int k = 0; k < 2; k++) {
			for (const float x : k ? cleaned : decoded) {
				v[k].push_back((uint16_t)std::lround(std::clamp(x / 255.0f, 0.0f, 1.0f) * 65535.0f));
			}
		}
		return Texture(v[0].data(), w, h, DXGI_FORMAT_R16_UNORM, 2, a) && Texture(v[1].data(), w, h, DXGI_FORMAT_R16_UNORM, 2, b)
			&& m_grain.Measure(m_ctx, a, b, w, h, level, scale);
	}

	// rgb: the picture at the size it is shown at, encoded, 0 to 1.
	bool Draw(const std::vector<float>& rgb, int w, int h, CCleanGrain::Draw draw, GrainPicture& out, bool bDither = true)
	{
		std::vector<uint16_t> half((size_t)w * h * 4);
		for (size_t i = 0; i < (size_t)w * h; i++) {
			for (int c = 0; c < 4; c++) {
				half[4 * i + c] = DirectX::PackedVector::XMConvertFloatToHalf(c == 3 ? 1.0f : rgb[3 * i + c]);
			}
		}
		CComPtr<ID3D11ShaderResourceView> src;
		Target target;
		if (!Texture(half.data(), w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, 8, src)
				|| !MakeTarget(m_dev, w, h, false, target, draw.b10 ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM)) {
			return false;
		}
		Lay(src, target.rtv, w, h, draw, bDither);
		out.w = w;
		out.h = h;
		out.b10 = draw.b10;
		D3D11_TEXTURE2D_DESC sd = {};
		target.tex->GetDesc(&sd);
		sd.Usage = D3D11_USAGE_STAGING;
		sd.BindFlags = sd.MiscFlags = 0;
		sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		CComPtr<ID3D11Texture2D> stage;
		D3D11_MAPPED_SUBRESOURCE mr = {};
		if (FAILED(m_dev->CreateTexture2D(&sd, nullptr, &stage))) {
			return false;
		}
		m_ctx->CopyResource(stage, target.tex);
		if (FAILED(m_ctx->Map(stage, 0, D3D11_MAP_READ, 0, &mr))) {
			return false;
		}
		out.px.resize((size_t)w * h * 4);
		for (int y = 0; y < h; y++) {
			memcpy(out.px.data() + (size_t)y * w * 4, (const BYTE*)mr.pData + (size_t)y * mr.RowPitch, (size_t)w * 4);
		}
		m_ctx->Unmap(stage, 0);
		return true;
	}

	void Lay(ID3D11ShaderResourceView* src, ID3D11RenderTargetView* rtv, int w, int h, CCleanGrain::Draw draw, bool bDither)
	{
		if (draw.dst.right == draw.dst.left) {
			draw.dst = { 0, 0, w, h };
		}
		draw.pDither = bDither ? m_matrix.p : nullptr;
		ID3D11Buffer* constants = nullptr;
		ID3D11PixelShader* const ps = m_grain.Begin(m_ctx, draw, &constants);
		m_passes.Apply(m_ctx, ps, src, rtv, w, h, constants);
		m_grain.End(m_ctx);
	}

	CCleanGrain& Grain() { return m_grain; }

private:
	ID3D11Device* m_dev = nullptr;
	ID3D11DeviceContext* m_ctx = nullptr;
	CUpscalePasses m_passes;
	CCleanGrain m_grain;
	CComPtr<ID3D11ShaderResourceView> m_matrix;
};

// The luma's fine texture over a part of the picture: what a pixel has more than its mean of 3 x 3.
double FineRms(const GrainPicture& p, int x0, int y0, int x1, int y1, int channel = -1)
{
	const auto v = [&](int x, int y) {
		return channel >= 0 ? p.At(x, y, channel) : (0.2126 * p.At(x, y, 0) + 0.7152 * p.At(x, y, 1) + 0.0722 * p.At(x, y, 2)) * 219 / 255;
	};
	double sum = 0;
	for (int y = y0 + 1; y < y1 - 1; y++) {
		for (int x = x0 + 1; x < x1 - 1; x++) {
			double mean = 0;
			for (int j = -1; j <= 1; j++) {
				for (int i = -1; i <= 1; i++) {
					mean += v(x + i, y + j) / 9;
				}
			}
			sum += (v(x, y) - mean) * (v(x, y) - mean);
		}
	}
	return std::sqrt(sum / ((double)(x1 - x0 - 2) * (y1 - y0 - 2)));
}

} // namespace

int RunGrainFilm(CGrainBench& bench, wchar_t** a)
{
	const int W = _wtoi(a[2]), H = _wtoi(a[3]), step = _wtoi(a[4]), count = _wtoi(a[5]), level = _wtoi(a[6]);
	const size_t luma = (size_t)W * H, samples = luma * 3 / 2;
	FILE *fd = nullptr, *fc = nullptr, *fo = nullptr;
	if (_wfopen_s(&fd, a[0], L"rb") || _wfopen_s(&fc, a[1], L"rb") || _wfopen_s(&fo, a[7], L"wb")) {
		printf("  a file will not open\n");
		return 1;
	}
	std::vector<uint8_t> d(samples);
	std::vector<uint16_t> c(samples);
	for (int k = 0; k < count; k++) {
		_fseeki64(fd, (long long)samples * step * k, SEEK_SET);
		if (fread(d.data(), 1, samples, fd) != samples || fread(c.data(), 2, samples, fc) != samples) {
			break;
		}
		std::vector<float> yd(d.begin(), d.begin() + luma), yc(luma), rgb(3 * luma);
		for (size_t i = 0; i < luma; i++) {
			yc[i] = c[i] / 4.0f;
			const size_t q = (i / W / 2) * (W / 2) + i % W / 2;
			const float y = (yc[i] - 16) / 219, u = (c[luma + q] / 4.0f - 128) / 224, v = (c[luma + luma / 4 + q] / 4.0f - 128) / 224;
			rgb[3 * i] = std::clamp(y + 1.5748f * v, 0.0f, 1.0f);
			rgb[3 * i + 1] = std::clamp(y - 0.1873f * u - 0.4681f * v, 0.0f, 1.0f);
			rgb[3 * i + 2] = std::clamp(y + 1.8556f * u, 0.0f, 1.0f);
		}
		GrainPicture out;
		CCleanGrain::Draw draw;
		draw.src = { 0, 0, W, H };
		draw.seed = 1000u + 40u * k;
		if (!level) {
			bench.Grain().Nothing();
		} else if (!bench.Measure(yd, yc, W, H, Clean::kGrain[Clean::LevelIndex(level)], 1)) {
			return 1;
		}
		if (!bench.Draw(rgb, W, H, draw, out)) {
			return 1;
		}
		fwrite(out.px.data(), 1, out.px.size(), fo);
	}
	fclose(fd);
	fclose(fc);
	fclose(fo);
	return 0;
}

int RunGrain(ID3D11Device* dev, ID3D11DeviceContext* ctx, wchar_t** film)
{
	Head("The grain where the cleaning took patches out (Clean/Grain.cpp)");
	CGrainBench bench;
	std::string error;
	if (!bench.Init(dev, ctx, error)) {
		Check(false, "the shaders and the matrix");
		return 1;
	}
	if (film) {
		return RunGrainFilm(bench, film);
	}

	// The film: a wall at 90, its left half made of patches of 16 pixels a code or none apart, which the
	// cleaning takes out; the right half sound. Along its foot, leaves the cleaning leaves alone.
	constexpr int W = 640, H = 360, LEAVES = 300;
	std::mt19937 rng(7);
	std::normal_distribution<float> normal(0, 1);
	std::vector<float> decoded((size_t)W * H, 90.0f), cleaned = decoded;
	std::vector<float> patch(W * H);
	for (float& v : patch) {
		v = (float)(rng() & 1);
	}
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			const size_t i = (size_t)y * W + x;
			const float leaves = y >= LEAVES ? 6 * normal(rng) : 0;
			const float step = x < W / 2 ? patch[(y / 16) * W + x / 16] - 0.5f : 0;
			decoded[i] = 90 + leaves + step;
			cleaned[i] = 90 + leaves;
		}
	}
	const auto Grey = [](int w, int h, float v) { return std::vector<float>((size_t)w * h * 3, v); };
	constexpr float kGrey = (90.0f - 16) / 219;
	CCleanGrain::Draw draw;
	draw.src = { 0, 0, W, H };
	draw.seed = 1234;
	GrainPicture out, plain;

	printf("  the level a repaired wall is brought to, and what it reads in luma: fine texture, codes of 8 bits\n");
	bool bLevels = true, bSound = true;
	for (int level = 1; level <= Clean::kLevels; level++) {
		const float want = Clean::kGrain[level - 1];
		draw.b10 = true;   // the 8-bit target's own rounding would be counted
		if (!bench.Measure(decoded, cleaned, W, H, want, 1) || !bench.Draw(Grey(W, H, kGrey), W, H, draw, out)) {
			Check(false, "a drawing");
			return 1;
		}
		bench.Grain().Nothing();
		bench.Draw(Grey(W, H, kGrey), W, H, draw, plain);
		const double got = FineRms(out, 32, 32, W / 2 - 40, LEAVES - 40);
		int moved = 0;
		int leaves = 0;
		for (int y = 0; y < H; y++) {
			for (int x = 0; x < W; x++) {
				for (int c = 0; c < 3; c++) {
					const bool bMoved = out.At(x, y, c) != plain.At(x, y, c);
					moved += bMoved && x >= W / 2 + 40;
					leaves += bMoved && x < W / 2 + 40 && y >= LEAVES + 24;
				}
			}
		}
		printf("    level %d: %.2f, %.2f | values moved: %d in the sound half, %d in the leaves\n", level, want, got, moved, leaves);
		bLevels = bLevels && std::abs(got / want - 1) < 0.12;
		bSound = bSound && moved == 0 && leaves == 0;
	}
	Check(bLevels, "each level brings the wall to its own");
	Check(bSound, "nothing on what the cleaning left alone, to the code");

	// The film's own grain counted in: a wall that kept 0.4 of it.
	std::vector<float> grainy = cleaned, grainyDecoded = decoded;
	for (size_t i = 0; i < grainy.size(); i++) {
		const float g = 0.424f * normal(rng);
		grainy[i] += g;
		grainyDecoded[i] += g;
	}
	double own[2] = {};
	for (int k = 0; k < 2; k++) {
		bench.Measure(grainyDecoded, grainy, W, H, 0.6f, k ? 2.0f : 1.0f);
		bench.Draw(Grey(W, H, kGrey), W, H, draw, out);
		own[k] = FineRms(out, 32, 32, W / 2 - 40, LEAVES - 40);
	}
	printf("  a wall that kept 0.40 of its own, asked for 0.60: given %.2f (0.45 wanted), %.2f enlarged twice (0.57)\n", own[0], own[1]);
	Check(std::abs(own[0] - 0.447) < 0.05 && std::abs(own[1] - 0.566) < 0.05, "what the film has of its own is counted");

	// The same picture again, the next one, and the three channels between them.
	bench.Measure(decoded, cleaned, W, H, 0.8f, 1);
	GrainPicture again, next;
	bench.Draw(Grey(W, H, kGrey), W, H, draw, out);
	bench.Draw(Grey(W, H, kGrey), W, H, draw, again);
	CCleanGrain::Draw other = draw;
	other.seed = 1276;
	bench.Draw(Grey(W, H, kGrey), W, H, other, next);
	const auto Link = [&](const GrainPicture& p, int c, const GrainPicture& q, int e) {
		double pq = 0, pp = 0, qq = 0;
		for (int y = 32; y < LEAVES - 40; y++) {
			for (int x = 32; x < W / 2 - 40; x++) {
				const double u = p.At(x, y, c) - 255 * kGrey, v = q.At(x, y, e) - 255 * kGrey;
				pq += u * v;
				pp += u * u;
				qq += v * v;
			}
		}
		return pq / std::sqrt(pp * qq);
	};
	const double channels = Link(out, 0, out, 1), pictures = Link(out, 1, next, 1);
	printf("  between two channels %.2f (0.65 in RTX VSR's), between two pictures %.3f\n", channels, pictures);
	Check(out.px == again.px, "a picture drawn again is the same, to the bit");
	Check(std::abs(pictures) < 0.03 && std::abs(channels - 0.65) < 0.06, "another picture has another grain, its channels partly their own");

	// Where it falls: the film cropped by its first 64 columns, enlarged twice and put at (100, 40), as it
	// stands, turned and flipped. The repaired half has to be found where the picture shows it.
	bool bPlace = true;
	for (const int rotation : { 0, 90, 180, 270 }) {
		for (const bool bFlip : { false, true }) {
			const bool bTurned = rotation == 90 || rotation == 270;
			const int w = bTurned ? 900 : 1360, h = bTurned ? 1300 : 800;
			CCleanGrain::Draw d = draw;
			d.src = { 64, 0, W, LEAVES };   // the leaves out of it
			d.dst = { 100, 40, 100 + (bTurned ? 2 * LEAVES : 2 * (W - 64)), 40 + (bTurned ? 2 * (W - 64) : 2 * LEAVES) };
			d.rotation = rotation;
			d.bFlip = bFlip;
			bench.Measure(decoded, cleaned, W, H, 0.8f, 2);
			bench.Draw(Grey(w, h, kGrey), w, h, d, out);
			// The repaired part is the first (320 - 64) / 576 of the width shown; which end of the screen that
			// is, by the renderer's own turn of the drawing (FillVertices, CMotionStage::Place).
			const auto Shown = [&](double u, double v, int& X, int& Y) {
				if (bFlip) u = 1 - u;
				double p = u, q = v;
				if (rotation == 90)  { p = 1 - v; q = u; }
				if (rotation == 180) { p = 1 - u; q = 1 - v; }
				if (rotation == 270) { p = v; q = 1 - u; }
				X = (int)(d.dst.left + p * (d.dst.right - d.dst.left));
				Y = (int)(d.dst.top + q * (d.dst.bottom - d.dst.top));
			};
			int X, Y;
			Shown(0.2, 0.5, X, Y);
			const double in = FineRms(out, X - 40, Y - 40, X + 40, Y + 40, 1);
			Shown(0.75, 0.5, X, Y);
			const double off = FineRms(out, X - 40, Y - 40, X + 40, Y + 40, 1);
			const bool ok = in > 0.6 && off < 0.2;
			if (!ok) {
				printf("    turned %d%s: %.2f where it was repaired, %.2f where not\n", rotation, bFlip ? ", flipped" : "", in, off);
			}
			bPlace = bPlace && ok;
		}
	}
	Check(bPlace, "it falls where the film was repaired: cropped, enlarged, turned, flipped");

	// In PQ: the same wall at the light its codes have with white at 203 nits, brought back to codes.
	const auto PQ = [](double nits) {
		const double p = std::pow(nits / 10000, 2610.0 / 16384);
		return std::pow((3424.0 / 4096 + 2413.0 / 128 * p) / (1 + 2392.0 / 128 * p), 2523.0 / 32);
	};
	const auto Nits = [](double pq) {
		const double p = std::pow(pq, 32 / 2523.0);
		return 10000 * std::pow(std::max(p - 3424.0 / 4096, 0.0) / (2413.0 / 128 - 2392.0 / 128 * p), 16384 / 2610.0);
	};
	printf("  in PQ, the grain of 0.60 on a wall of light, read back as a channel's codes (0.80 in SDR):\n   ");
	bool bPQ = true;
	for (const double code : { 0.15, 0.34, 0.6, 0.9 }) {
		CCleanGrain::Draw d = draw;
		d.bPQ = true;
		bench.Measure(decoded, cleaned, W, H, 0.6f, 1);
		bench.Draw(Grey(W, H, (float)PQ(203 * std::pow(code, 2.2))), W, H, d, out);
		double mean = 0, sq = 0;
		int n = 0;
		for (int y = 40; y < LEAVES - 40; y++) {
			for (int x = 40; x < W / 2 - 40; x++, n++) {
				const double v = 255 * std::pow(Nits(out.At(x, y, 1) / 255) / 203, 1 / 2.2);
				mean += v;
				sq += v * v;
			}
		}
		mean /= n;
		const double rms = std::sqrt(sq / n - mean * mean);
		printf(" %.2f at %.0f nits", rms, 203 * std::pow(code, 2.2));
		bPQ = bPQ && std::abs(rms - 0.8) < 0.2 && std::abs(mean - 255 * code) < 0.15;   // ten bits of PQ are coarse up there
	}
	printf("\n");
	Check(bPQ, "the same to the eye on a picture that leaves in PQ, its light unmoved");

	// What it costs: 1080p and 2160p films on a 4K screen.
	for (const auto [w, h] : { std::pair{ 1920, 1080 }, std::pair{ 3840, 2160 } }) {
		std::vector<float> a((size_t)w * h, 90.0f), b = a;
		for (size_t i = 0; i < a.size(); i++) {
			a[i] += (float)((i / 16) & 1);
		}
		CComPtr<ID3D11ShaderResourceView> src;
		Target target;
		std::vector<uint32_t> px((size_t)3840 * 2160, 0x40404040);
		std::vector<uint16_t> va, vb;
		for (size_t i = 0; i < a.size(); i++) {
			va.push_back((uint16_t)(a[i] * 257));
			vb.push_back((uint16_t)(b[i] * 257));
		}
		CComPtr<ID3D11ShaderResourceView> sa, sb;
		CComPtr<ID3D11Query> disjoint, t[3];
		D3D11_QUERY_DESC qd = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
		bool ok = bench.Texture(px.data(), 3840, 2160, DXGI_FORMAT_R10G10B10A2_UNORM, 4, src)
			&& bench.Texture(va.data(), w, h, DXGI_FORMAT_R16_UNORM, 2, sa) && bench.Texture(vb.data(), w, h, DXGI_FORMAT_R16_UNORM, 2, sb)
			&& MakeTarget(dev, 3840, 2160, false, target, DXGI_FORMAT_R10G10B10A2_UNORM) && SUCCEEDED(dev->CreateQuery(&qd, &disjoint));
		qd.Query = D3D11_QUERY_TIMESTAMP;
		for (auto& q : t) {
			ok = ok && SUCCEEDED(dev->CreateQuery(&qd, &q));
		}
		double best[2] = { 1e9, 1e9 };
		for (int run = 0; ok && run < 40; run++) {
			CCleanGrain::Draw d = draw;
			d.src = { 0, 0, w, h };
			d.b10 = true;
			d.bPQ = run & 1;
			ctx->Begin(disjoint);
			ctx->End(t[0]);
			bench.Grain().Measure(ctx, sa, sb, w, h, 0.6f, 3840.0f / w);
			ctx->End(t[1]);
			bench.Lay(src, target.rtv, 3840, 2160, d, true);
			ctx->End(t[2]);
			ctx->End(disjoint);
			ctx->Flush();
			D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {};
			UINT64 at[3] = {};
			while (ctx->GetData(disjoint, &dj, sizeof(dj), 0) == S_FALSE) {
				Sleep(0);
			}
			for (int k = 0; k < 3; k++) {
				while (ctx->GetData(t[k], &at[k], sizeof(at[k]), 0) == S_FALSE) {
					Sleep(0);
				}
			}
			if (!dj.Disjoint && dj.Frequency) {
				best[0] = std::min(best[0], 1000.0 * (at[1] - at[0]) / dj.Frequency);
				if (run & 1) best[1] = std::min(best[1], 1000.0 * (at[2] - at[1]) / dj.Frequency);
			}
		}
		printf("  a %dx%d film on a 4K screen: measured in %.2f ms of GPU, laid with the dither in %.2f, in PQ\n", w, h, best[0], best[1]);
	}
	return 0;
}

} // namespace temporal
