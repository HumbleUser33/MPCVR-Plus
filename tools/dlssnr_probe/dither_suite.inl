// --tdither: the dither before output, the shader that ships against its arithmetic, and
// what it is worth, and what half floats cost where Auto takes them (HDR output).
//
// The filter dithers in one place, ps_final_pass.hlsl (and the same ending in the
// sharpening passes that take it on): floor(value * Q + threshold) / Q, the threshold
// read from a 32x32 matrix, Q 255 for an 8-bit swap chain and 1023 for a 10-bit one. It
// runs only where the picture holds more than the swap chain can: an 8-bit swap chain
// behind deeper textures, or a 10-bit one behind 16-bit float textures. Behind 10-bit
// integer textures every step writes ten bits and rounds, and nothing dithers.
//
// So the questions are the arithmetic -- the compiled objects the filter embeds
// (_bin\shaders\ps_final_pass*.cso), run with the filter's own matrix and samplers,
// against the same sum on the CPU -- and then, on smooth ramps the swap chain cannot
// hold, what the dither buys over rounding, what ten-bit textures cost against half
// floats on the way to a 10-bit output, and what a pattern that moves from one picture
// to the next adds -- the filter's pattern moved the way the filter moves it. Banding is
// error at the scale of a band, not of a pixel: it is
// read as the error averaged over 16x16 blocks, where a dither's noise has gone and a
// step has not. --study also writes every picture for CAMBI (clean_refs.py --cambi
// --listing dither_out\cambi.txt).

namespace temporal {

namespace {

constexpr int kDitherSize = 32;
constexpr int kDitherW = 1920;
constexpr int kDitherH = 1080;
constexpr int kDitherBlock = 16;

struct DitherRamp {
	const char* name;   // for the report
	const char* id;     // for the file names
	double from;        // the encoded value at the left edge
	int codes;          // how many steps of the output it climbs across the width
	int Q;              // 255 or 1023: the output's depth
};

// The ramps climb a few output steps across the whole width, the worst case there is:
// bands 160 pixels wide. The two PQ ones sit where 10-bit PQ is
// coarsest for the eye (the shadows, 0.25 is about 5 nits) and where half floats are
// coarsest for the dither (0.70, about 620 nits: a half float carries one bit more
// than ten there, and no more).
const DitherRamp kRamps[] = {
	{ "SDR, to 8 bits",            "sdr8",  0.30, 12, 255 },
	{ "PQ shadows, to 10 bits",    "pq10lo", 0.25, 12, 1023 },
	{ "PQ highlights, to 10 bits", "pq10hi", 0.70, 12, 1023 },
};

// A pass in between, the same for both chains: every value moved a little, as a resize
// or a tone curve does, so that what was a code no longer is.
constexpr double kPassGain = 0.9375;
constexpr double kPassOffset = 0.03;

float DitherHalf(float v)
{
	return DirectX::PackedVector::XMConvertHalfToFloat(DirectX::PackedVector::XMConvertFloatToHalf(v));
}

struct DitherScore {
	double bias = 0;     // mean signed error, in output steps
	double rms = 0;      // per pixel
	double blockRms = 0; // over 16x16 block means: the banding
	double blockMax = 0; // the worst block
	int levels = 0;      // distinct output values
};

DitherScore ScoreDither(const std::vector<double>& codes, const std::vector<double>& truth)
{
	DitherScore s;
	double sum = 0, sq = 0;
	std::vector<char> seen(4096, 0);
	for (size_t i = 0; i < codes.size(); i++) {
		const double e = codes[i] - truth[i];
		sum += e;
		sq += e * e;
		const int c = (int)std::lround(codes[i]);
		if (c >= 0 && c < (int)seen.size() && std::abs(codes[i] - c) < 1e-9 && !seen[c]) {
			seen[c] = 1;
			s.levels++;
		}
	}
	s.bias = sum / codes.size();
	s.rms = std::sqrt(sq / codes.size());
	double bsq = 0;
	int blocks = 0;
	for (int by = 0; by + kDitherBlock <= kDitherH; by += kDitherBlock) {
		for (int bx = 0; bx + kDitherBlock <= kDitherW; bx += kDitherBlock) {
			double be = 0;
			for (int y = by; y < by + kDitherBlock; y++) {
				for (int x = bx; x < bx + kDitherBlock; x++) {
					const size_t i = (size_t)y * kDitherW + x;
					be += codes[i] - truth[i];
				}
			}
			be /= kDitherBlock * kDitherBlock;
			bsq += be * be;
			s.blockMax = std::max(s.blockMax, std::abs(be));
			blocks++;
		}
	}
	s.blockRms = std::sqrt(bsq / blocks);
	return s;
}

bool LoadDitherMatrix(std::vector<uint16_t>& halfs, std::vector<float>& values)
{
	FILE* f = nullptr;
	if (_wfopen_s(&f, L"..\\..\\Source\\res\\dither32x32float16.bin", L"rb") || !f) {
		return false;
	}
	halfs.resize(kDitherSize * kDitherSize);
	const size_t n = fread(halfs.data(), sizeof(uint16_t), halfs.size(), f);
	fclose(f);
	if (n != halfs.size()) {
		return false;
	}
	values.resize(halfs.size());
	for (size_t i = 0; i < halfs.size(); i++) {
		values[i] = DirectX::PackedVector::XMConvertHalfToFloat(halfs[i]);
	}
	return true;
}

bool LoadPixelShaderObject(ID3D11Device* dev, const wchar_t* file, CComPtr<ID3D11PixelShader>& ps)
{
	FILE* f = nullptr;
	if (_wfopen_s(&f, file, L"rb") || !f) {
		return false;
	}
	std::vector<BYTE> code;
	BYTE buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
		code.insert(code.end(), buf, buf + n);
	}
	fclose(f);
	return !code.empty() && SUCCEEDED(dev->CreatePixelShader(code.data(), code.size(), nullptr, &ps));
}

// The final pass as the filter runs it, on a half-float picture, into the swap chain's
// format; the codes read back. (ox, oy): where the matrix starts, in whole cells, as the
// filter moves it each picture (CDX11VideoProcessor::NextDitherOffset).
bool FinalPassOnGpu(ID3D11Device* dev, ID3D11DeviceContext* ctx, CUpscalePasses& passes, ID3D11PixelShader* ps,
                    ID3D11ShaderResourceView* matrix, ID3D11SamplerState* matrixSampler,
                    const std::vector<uint16_t>& picture, int Q, std::vector<int>& codes, int ox = 0, int oy = 0)
{
	D3D11_TEXTURE2D_DESC d = {};
	d.Width = kDitherW;
	d.Height = kDitherH;
	d.MipLevels = 1;
	d.ArraySize = 1;
	d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	d.SampleDesc.Count = 1;
	d.Usage = D3D11_USAGE_DEFAULT;
	d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	const D3D11_SUBRESOURCE_DATA init = { picture.data(), kDitherW * 4 * sizeof(uint16_t), 0 };
	CComPtr<ID3D11Texture2D> tex;
	CComPtr<ID3D11ShaderResourceView> srv;
	if (FAILED(dev->CreateTexture2D(&d, &init, &tex)) || FAILED(dev->CreateShaderResourceView(tex, nullptr, &srv))) {
		return false;
	}
	const DXGI_FORMAT outFormat = Q == 1023 ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
	Target out;
	if (!MakeTarget(dev, kDitherW, kDitherH, false, out, outFormat)) {
		return false;
	}
	D3D11_BUFFER_DESC bd = {};
	bd.ByteWidth = 16;
	bd.Usage = D3D11_USAGE_DEFAULT;
	bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	// The filter's own block: the matrix's scale over the picture it reads, and where it starts.
	const float constants[4] = { (float)kDitherW / kDitherSize, (float)kDitherH / kDitherSize,
		(float)ox / kDitherSize, (float)oy / kDitherSize };
	const D3D11_SUBRESOURCE_DATA cbInit = { constants, 0, 0 };
	CComPtr<ID3D11Buffer> cb;
	if (FAILED(dev->CreateBuffer(&bd, &cbInit, &cb))) {
		return false;
	}

	ctx->PSSetShaderResources(1, 1, &matrix);
	ctx->PSSetSamplers(1, 1, &matrixSampler);
	passes.Apply(ctx, ps, srv, out.rtv, kDitherW, kDitherH, cb);
	ID3D11ShaderResourceView* none = nullptr;
	ctx->PSSetShaderResources(1, 1, &none);

	D3D11_TEXTURE2D_DESC sd = {};
	out.tex->GetDesc(&sd);
	sd.Usage = D3D11_USAGE_STAGING;
	sd.BindFlags = 0;
	sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	sd.MiscFlags = 0;
	CComPtr<ID3D11Texture2D> stage;
	if (FAILED(dev->CreateTexture2D(&sd, nullptr, &stage))) {
		return false;
	}
	ctx->CopyResource(stage, out.tex);
	D3D11_MAPPED_SUBRESOURCE mr = {};
	if (FAILED(ctx->Map(stage, 0, D3D11_MAP_READ, 0, &mr))) {
		return false;
	}
	codes.resize((size_t)kDitherW * kDitherH);
	for (int y = 0; y < kDitherH; y++) {
		const BYTE* row = (const BYTE*)mr.pData + (size_t)y * mr.RowPitch;
		for (int x = 0; x < kDitherW; x++) {
			const uint32_t px = ((const uint32_t*)row)[x];
			codes[(size_t)y * kDitherW + x] = Q == 1023 ? (int)(px & 0x3ff) : (int)(px & 0xff);
		}
	}
	ctx->Unmap(stage, 0);
	return true;
}

// The shader's sum, in the float it is done in. The matrix moves by (ox, oy) for a
// pattern that changes from one picture to the next.
int DitherCode(float v, float threshold, int Q)
{
	const float t = v * (float)Q + threshold;
	return std::clamp((int)std::floor(t), 0, Q);
}

void WriteDitherYuv(const std::wstring& path, const std::vector<double>& codes, int bits)
{
	FILE* f = nullptr;
	if (_wfopen_s(&f, path.c_str(), L"wb") || !f) {
		return;
	}
	const int mid = bits == 10 ? 512 : 128;
	const size_t lumaCount = (size_t)kDitherW * kDitherH, chromaCount = lumaCount / 2;
	if (bits == 10) {
		std::vector<uint16_t> plane(lumaCount);
		for (size_t i = 0; i < lumaCount; i++) {
			plane[i] = (uint16_t)std::clamp((int)std::lround(codes[i]), 0, 1023);
		}
		fwrite(plane.data(), 2, plane.size(), f);
		std::vector<uint16_t> chroma(chromaCount, (uint16_t)mid);
		fwrite(chroma.data(), 2, chroma.size(), f);
	} else {
		std::vector<uint8_t> plane(lumaCount);
		for (size_t i = 0; i < lumaCount; i++) {
			plane[i] = (uint8_t)std::clamp((int)std::lround(codes[i]), 0, 255);
		}
		fwrite(plane.data(), 1, plane.size(), f);
		std::vector<uint8_t> chroma(chromaCount, (uint8_t)mid);
		fwrite(chroma.data(), 1, chroma.size(), f);
	}
	fclose(f);
}

} // namespace

// The steps that put the dither on themselves where nothing follows them (dither_tail.hlsli),
// against the same step in half floats and ps_final_pass.hlsl's sum on what it wrote. The two agree
// but where the half float had rounded the value across a threshold: a level apart, on few pixels.
// The matrix is started off its corner, as it is for most pictures of a film: read from another
// cell, a third of the values or more would differ.
void CheckDitherTails(ID3D11Device* dev, ID3D11DeviceContext* ctx, CUpscalePasses& passes,
                      const std::vector<float>& matrix, ID3D11ShaderResourceView* matrixSrv)
{
	struct Tail { const char* name; const wchar_t* plain; const wchar_t* dither; const wchar_t* dither10; bool enlarges; };
	const Tail tails[] = {
		{ "Jinc2m",        L"..\\..\\_bin\\shaders\\ps_resizer_jinc2.cso", L"..\\..\\_bin\\shaders\\ps_resizer_jinc2_dither.cso",
			L"..\\..\\_bin\\shaders\\ps_resizer_jinc2_dither10.cso", true },
		{ "the HDR curve", L"..\\..\\_bin\\shaders\\ps_hdr_curve.cso", L"..\\..\\_bin\\shaders\\ps_hdr_curve_dither.cso",
			L"..\\..\\_bin\\shaders\\ps_hdr_curve_dither10.cso", false },
	};
	const int ox = 11 * 5 % kDitherSize, oy = 19 * 5 % kDitherSize;
	const auto Buffer = [&](const float (&v)[8], CComPtr<ID3D11Buffer>& cb) {
		D3D11_BUFFER_DESC bd = { sizeof(v), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
		const D3D11_SUBRESOURCE_DATA init = { v, 0, 0 };
		return SUCCEEDED(dev->CreateBuffer(&bd, &init, &cb));
	};
	CComPtr<ID3D11Buffer> cell, curve;
	const bool bBuffers = Buffer({ (float)ox, (float)oy }, cell)
		&& Buffer({ 0.4f, 10.0f, 1.1f, 1000.0f, 300.0f, 500.0f, 700.0f, 0.0f }, curve);
	printf("\n  the dither put on by the last step, the matrix started at (%d, %d)\n", ox, oy);
	for (const Tail& t : tails) {
		const int w = t.enlarges ? 1280 : kDitherW, h = t.enlarges ? 720 : kDitherH;
		std::vector<uint16_t> picture((size_t)w * h * 4);
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				for (int k = 0; k < 4; k++) {
					const double v = 0.45 + 0.35 * std::sin(x * (0.011 + 0.003 * k)) * std::cos(y * 0.017 + k);
					picture[((size_t)y * w + x) * 4 + k] = DirectX::PackedVector::XMConvertFloatToHalf(k == 3 ? 1.0f : (float)v);
				}
			}
		}
		D3D11_TEXTURE2D_DESC d = { (UINT)w, (UINT)h, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
		const D3D11_SUBRESOURCE_DATA init = { picture.data(), (UINT)w * 8, 0 };
		CComPtr<ID3D11Texture2D> tex;
		CComPtr<ID3D11ShaderResourceView> srv;
		bool ok = bBuffers && SUCCEEDED(dev->CreateTexture2D(&d, &init, &tex)) && SUCCEEDED(dev->CreateShaderResourceView(tex, nullptr, &srv));
		const auto Run = [&](const wchar_t* file, DXGI_FORMAT format, std::vector<BYTE>& bytes, UINT& pitch) {
			CComPtr<ID3D11PixelShader> ps;
			Target out;
			if (!LoadPixelShaderObject(dev, file, ps) || !MakeTarget(dev, kDitherW, kDitherH, false, out, format)) {
				return false;
			}
			ctx->PSSetShaderResources(1, 1, &matrixSrv);
			ctx->PSSetConstantBuffers(1, 1, &cell.p);
			if (t.enlarges) {
				passes.Enlarge(ctx, ps, srv, w, h, out.rtv, kDitherW, kDitherH);
			} else {
				passes.Apply(ctx, ps, srv, out.rtv, w, h, curve);
			}
			ID3D11ShaderResourceView* none = nullptr;
			ctx->PSSetShaderResources(1, 1, &none);
			D3D11_TEXTURE2D_DESC sd = {};
			out.tex->GetDesc(&sd);
			sd.Usage = D3D11_USAGE_STAGING;
			sd.BindFlags = 0;
			sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			sd.MiscFlags = 0;
			CComPtr<ID3D11Texture2D> stage;
			D3D11_MAPPED_SUBRESOURCE mr = {};
			if (FAILED(dev->CreateTexture2D(&sd, nullptr, &stage))) {
				return false;
			}
			ctx->CopyResource(stage, out.tex);
			if (FAILED(ctx->Map(stage, 0, D3D11_MAP_READ, 0, &mr))) {
				return false;
			}
			pitch = mr.RowPitch;
			bytes.assign((const BYTE*)mr.pData, (const BYTE*)mr.pData + (size_t)mr.RowPitch * kDitherH);
			ctx->Unmap(stage, 0);
			return true;
		};
		std::vector<BYTE> half;
		UINT halfPitch = 0;
		ok = ok && Run(t.plain, DXGI_FORMAT_R16G16B16A16_FLOAT, half, halfPitch);
		for (const int Q : { 255, 1023 }) {
			std::vector<BYTE> codes;
			UINT pitch = 0;
			if (!ok || !Run(Q == 1023 ? t.dither10 : t.dither, Q == 1023 ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM, codes, pitch)) {
				printf("    %s, Q %d: could not be run\n", t.name, Q);
				g_failures++;
				continue;
			}
			size_t apart = 0;
			int worst = 0;
			for (int y = 0; y < kDitherH; y++) {
				const uint16_t* a = (const uint16_t*)(half.data() + (size_t)y * halfPitch);
				const uint32_t* b = (const uint32_t*)(codes.data() + (size_t)y * pitch);
				for (int x = 0; x < kDitherW; x++) {
					const float threshold = matrix[((y + oy) % kDitherSize) * kDitherSize + (x + ox) % kDitherSize];
					for (int k = 0; k < 3; k++) {
						const int want = DitherCode(DirectX::PackedVector::XMConvertHalfToFloat(a[x * 4 + k]), threshold, Q);
						const int got = Q == 1023 ? (int)(b[x] >> (10 * k) & 0x3ff) : (int)(b[x] >> (8 * k) & 0xff);
						apart += want != got;
						worst = std::max(worst, std::abs(want - got));
					}
				}
			}
			const double part = 100.0 * apart / ((double)kDitherW * kDitherH * 3);
			printf("    %-14s to %2d bits: %5.2f %% of the values a level apart, %d at worst\n", t.name, Q == 1023 ? 10 : 8, part, worst);
			Check(worst <= 1 && part < (Q == 1023 ? 20.0 : 5.0), "the step's own dither is the final pass's");
		}
	}
	ID3D11Buffer* none = nullptr;
	ctx->PSSetConstantBuffers(1, 1, &none);
}

int RunDither(ID3D11Device* dev, ID3D11DeviceContext* ctx, bool study)
{
	Head("The dither before output");

	std::vector<uint16_t> matrixHalfs;
	std::vector<float> matrix;
	if (!LoadDitherMatrix(matrixHalfs, matrix)) {
		printf("  the filter's matrix, Source\\res\\dither32x32float16.bin, cannot be read\n");
		g_failures++;
		return 1;
	}
	CUpscalePasses passes;
	std::string error;
	if (!passes.Init(dev, error)) {
		printf("  passes: %s\n", error.c_str());
		g_failures++;
		return 1;
	}
	CComPtr<ID3D11PixelShader> ps8, ps10;
	if (!LoadPixelShaderObject(dev, L"..\\..\\_bin\\shaders\\ps_final_pass.cso", ps8)
			|| !LoadPixelShaderObject(dev, L"..\\..\\_bin\\shaders\\ps_final_pass_10.cso", ps10)) {
		printf("  _bin\\shaders\\ps_final_pass*.cso cannot be loaded: build the filter first\n");
		g_failures++;
		return 1;
	}

	// The matrix as the filter makes it: the same half in all four channels, point
	// sampled and wrapped.
	CComPtr<ID3D11Texture2D> matrixTex;
	CComPtr<ID3D11ShaderResourceView> matrixSrv;
	CComPtr<ID3D11SamplerState> matrixSampler;
	{
		std::vector<uint16_t> rgba(kDitherSize * kDitherSize * 4);
		for (size_t i = 0; i < matrixHalfs.size(); i++) {
			for (int k = 0; k < 4; k++) {
				rgba[i * 4 + k] = matrixHalfs[i];
			}
		}
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = d.Height = kDitherSize;
		d.MipLevels = 1;
		d.ArraySize = 1;
		d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		d.SampleDesc.Count = 1;
		d.Usage = D3D11_USAGE_DEFAULT;
		d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		const D3D11_SUBRESOURCE_DATA init = { rgba.data(), kDitherSize * 4 * sizeof(uint16_t), 0 };
		D3D11_SAMPLER_DESC sd = {};
		sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
		sd.AddressU = sd.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
		sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
		sd.MaxLOD = D3D11_FLOAT32_MAX;
		if (FAILED(dev->CreateTexture2D(&d, &init, &matrixTex))
				|| FAILED(dev->CreateShaderResourceView(matrixTex, nullptr, &matrixSrv))
				|| FAILED(dev->CreateSamplerState(&sd, &matrixSampler))) {
			printf("  the matrix's texture cannot be made\n");
			g_failures++;
			return 1;
		}
	}

	printf("  %dx%d ramps climbing %d output steps across the width; errors in output steps. Banding\n",
		kDitherW, kDitherH, kRamps[0].codes);
	printf("  is the error of %dx%d block means, where a dither's noise averages out and a step does not.\n",
		kDitherBlock, kDitherBlock);
	printf("  The pass in between: v * %.4f + %.2f, the same for both chains.\n", kPassGain, kPassOffset);

	std::wstring outDir;
	FILE* listing = nullptr;
	if (study) {
		outDir = L"dither_out";
		CreateDirectoryW(outDir.c_str(), nullptr);
		_wfopen_s(&listing, (outDir + L"\\cambi.txt").c_str(), L"w");
	}

	CheckDitherTails(dev, ctx, passes, matrix, matrixSrv);

	for (const DitherRamp& ramp : kRamps) {
		const int Q = ramp.Q;
		const size_t count = (size_t)kDitherW * kDitherH;
		std::vector<uint16_t> picture(count * 4);
		std::vector<float> asHalf(count);
		std::vector<double> truth(count);
		for (int y = 0; y < kDitherH; y++) {
			for (int x = 0; x < kDitherW; x++) {
				const double v = ramp.from + (x + 0.5) / kDitherW * ramp.codes / Q;
				const size_t i = (size_t)y * kDitherW + x;
				const uint16_t h = DirectX::PackedVector::XMConvertFloatToHalf((float)v);
				for (int k = 0; k < 4; k++) {
					picture[i * 4 + k] = h;
				}
				asHalf[i] = DirectX::PackedVector::XMConvertHalfToFloat(h);
				truth[i] = v * Q;
			}
		}

		// 1. The shader that ships, against the CPU's sum.
		std::vector<int> gpu;
		if (!FinalPassOnGpu(dev, ctx, passes, Q == 1023 ? ps10 : ps8, matrixSrv, matrixSampler, picture, Q, gpu)) {
			printf("\n  %s: the final pass could not be run\n", ramp.name);
			g_failures++;
			continue;
		}
		size_t mismatches = 0;
		std::vector<double> dithered(count), rounded(count), halfRounded(count);
		for (int y = 0; y < kDitherH; y++) {
			for (int x = 0; x < kDitherW; x++) {
				const size_t i = (size_t)y * kDitherW + x;
				const float threshold = matrix[(y % kDitherSize) * kDitherSize + (x % kDitherSize)];
				const int c = DitherCode(asHalf[i], threshold, Q);
				mismatches += c != gpu[i];
				dithered[i] = gpu[i];
				rounded[i] = std::clamp(std::nearbyint(truth[i]), 0.0, (double)Q);
				halfRounded[i] = std::clamp(std::nearbyint((double)asHalf[i] * Q), 0.0, (double)Q);
			}
		}
		printf("\n  %s, from %.2f\n", ramp.name, ramp.from);
		printf("    the final pass that ships (%s) against the same sum on the CPU: %zu of %zu pixels differ\n",
			Q == 1023 ? "ps_final_pass_10.cso" : "ps_final_pass.cso", mismatches, count);
		Check(mismatches * 10000 <= count, "the final pass is the sum it claims");

		// 2. What it is worth.
		struct Row { const char* name; const char* id; std::vector<double> codes; std::vector<double> truth; };
		std::vector<Row> rows;
		rows.push_back({ "rounded, the ramp itself", "round", rounded, truth });
		rows.push_back({ "half floats, rounded", "halfround", halfRounded, truth });
		rows.push_back({ "half floats, the dither", "dither", dithered, truth });

		// The two chains to a 10-bit output, through one pass that moves every value:
		// ten-bit textures round at every write and nothing dithers; half floats round
		// to a half at every write and the final pass dithers.
		if (Q == 1023) {
			std::vector<double> chainTruth(count), chainInt(count), chainHalf(count);
			for (int y = 0; y < kDitherH; y++) {
				for (int x = 0; x < kDitherW; x++) {
					const size_t i = (size_t)y * kDitherW + x;
					chainTruth[i] = (truth[i] / Q * kPassGain + kPassOffset) * Q;
					const double c1 = std::nearbyint((double)asHalf[i] * Q);
					chainInt[i] = std::clamp(std::nearbyint((c1 / Q * kPassGain + kPassOffset) * Q), 0.0, (double)Q);
					const float h2 = DitherHalf((float)((double)asHalf[i] * kPassGain + kPassOffset));
					const float threshold = matrix[(y % kDitherSize) * kDitherSize + (x % kDitherSize)];
					chainHalf[i] = DitherCode(h2, threshold, Q);
				}
			}
			rows.push_back({ "a pass in 10-bit textures, no dither", "chain10", chainInt, chainTruth });
			rows.push_back({ "a pass in half floats, the dither", "chainhalf", chainHalf, chainTruth });
		}

		printf("    %-38s %8s %7s %9s %9s %7s\n", "", "bias", "rms", "banding", "worst", "levels");
		std::vector<DitherScore> scores;
		for (const Row& r : rows) {
			const DitherScore s = ScoreDither(r.codes, r.truth);
			scores.push_back(s);
			printf("    %-38s %+8.4f %7.4f %9.4f %9.4f %7d\n", r.name, s.bias, s.rms, s.blockRms, s.blockMax, s.levels);
			if (listing) {
				const std::wstring file = outDir + L"\\" + std::wstring(ramp.id, ramp.id + strlen(ramp.id)) + L"_"
					+ std::wstring(r.id, r.id + strlen(r.id)) + L".yuv";
				WriteDitherYuv(file, r.codes, Q == 1023 ? 10 : 8);
				fwprintf(listing, L"dither.%S\t%S\t%s\t%d\t%d\t%d\n", ramp.id, r.name, file.c_str(), kDitherW, kDitherH,
					Q == 1023 ? 10 : 8);
			}
		}
		Check(std::abs(scores[2].bias) < 0.01, "the dither adds no offset");
		Check(scores[2].blockRms < scores[1].blockRms, "the dither leaves less banding than rounding");

		// 3. A pattern that moves: what eight pictures in a row average to, pixel by
		// pixel, which is what the eye sees of a still ramp at 24 to 60 pictures a
		// second. Held still, the pattern is the same in all eight; moved, it is the
		// shader that ships run with the filter's first eight offsets, and each picture
		// must be the sum it claims there too.
		std::vector<double> still(count), moving(count, 0.0);
		size_t movedMismatches = 0;
		bool movedRan = true;
		for (int frame = 0; frame < 8 && movedRan; frame++) {
			const int ox = (frame * 11) % kDitherSize, oy = (frame * 19) % kDitherSize;
			std::vector<int> moved;
			movedRan = FinalPassOnGpu(dev, ctx, passes, Q == 1023 ? ps10 : ps8, matrixSrv, matrixSampler, picture, Q,
				moved, ox, oy);
			for (int y = 0; y < kDitherH && movedRan; y++) {
				for (int x = 0; x < kDitherW; x++) {
					const size_t i = (size_t)y * kDitherW + x;
					const float threshold = matrix[((y + oy) % kDitherSize) * kDitherSize + ((x + ox) % kDitherSize)];
					movedMismatches += DitherCode(asHalf[i], threshold, Q) != moved[i];
					moving[i] += moved[i] / 8.0;
				}
			}
		}
		Check(movedRan, "the final pass runs with the pattern moved");
		printf("    the same, its pattern moved as the filter moves it, eight pictures: %zu of %zu pixels differ\n",
			movedMismatches, count * 8);
		Check(movedMismatches * 10000 <= count * 8, "the moved pattern is the sum it claims");
		for (size_t i = 0; i < count; i++) {
			still[i] = dithered[i];
		}
		const DitherScore sStill = ScoreDither(still, truth), sMoving = ScoreDither(moving, truth);
		printf("    eight pictures averaged, pixel by pixel: rms %.4f with the pattern held still, %.4f with it\n"
			"    moved each picture\n", sStill.rms, sMoving.rms);
	}

	// 4. What the half floats cost where Auto takes them, HDR output: a 1080p picture
	// enlarged to 4K by Catmull-Rom, as the filter does it. In 10-bit textures it goes
	// straight into the 10-bit back buffer; in half floats it goes into one more texture
	// and the dither takes it from there to the back buffer. GPU time, the mean of 60
	// runs after 10. The video processor's own write is not in it. The picture is a film
	// frame, upscale_refs\4K1.png reduced by two: a flat one is compressed by the GPU in
	// memory and costs next to nothing to read, whatever its format.
	{
		const UINT sw = 1920, sh = 1080, dw = 3840, dh = 2160;
		int catmull = -1;
		for (int m = 0; m < passes.MethodCount(); m++) {
			if (!strcmp(passes.GetMethod(m).name, "Catmull-Rom")) {
				catmull = m;
			}
		}
		Target src10, srcHalf, mid, back;
		bool ok = catmull >= 0
			&& MakeTarget(dev, sw, sh, false, src10, DXGI_FORMAT_R10G10B10A2_UNORM)
			&& MakeTarget(dev, sw, sh, false, srcHalf, DXGI_FORMAT_R16G16B16A16_FLOAT)
			&& MakeTarget(dev, dw, dh, false, mid, DXGI_FORMAT_R16G16B16A16_FLOAT)
			&& MakeTarget(dev, dw, dh, false, back, DXGI_FORMAT_R10G10B10A2_UNORM);
		CComPtr<ID3D11Buffer> cb;
		bool film = false;
		if (ok) {
			const HRESULT coInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
			UpscaleRef ref;
			std::string loadError;
			std::vector<float> low;
			bool loaded = false;
			{
				// Gone before COM is: released after CoUninitialize, it crashed.
				CComPtr<IWICImagingFactory> factory;
				loaded = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))
					&& LoadReference(factory, L"upscale_refs\\4K1.png", ref, loadError);
			}
			if (loaded && ref.W >= 2 && ref.H >= 2) {
				DownscaleBox(ref.rgba, ref.W, ref.H, 2, low);
				const int lw = ref.W / 2, lh = ref.H / 2;
				std::vector<uint16_t> halfs((size_t)sw * sh * 4);
				std::vector<uint32_t> packed((size_t)sw * sh);
				for (UINT y = 0; y < sh; y++) {
					for (UINT x = 0; x < sw; x++) {
						const float* p = &low[4 * ((size_t)(y % lh) * lw + (x % lw))];
						const size_t i = (size_t)y * sw + x;
						uint32_t word = 3u << 30;
						for (int c = 0; c < 3; c++) {
							const float v = std::clamp(p[c], 0.0f, 1.0f);
							halfs[i * 4 + c] = DirectX::PackedVector::XMConvertFloatToHalf(v);
							word |= (uint32_t)std::lround(v * 1023.0f) << (10 * c);
						}
						halfs[i * 4 + 3] = DirectX::PackedVector::XMConvertFloatToHalf(1.0f);
						packed[i] = word;
					}
				}
				ctx->UpdateSubresource(srcHalf.tex, 0, nullptr, halfs.data(), sw * 4 * sizeof(uint16_t), 0);
				ctx->UpdateSubresource(src10.tex, 0, nullptr, packed.data(), sw * sizeof(uint32_t), 0);
				film = true;
			}
			if (SUCCEEDED(coInit)) {
				CoUninitialize();
			}
			D3D11_BUFFER_DESC bd = {};
			bd.ByteWidth = 16;
			bd.Usage = D3D11_USAGE_DEFAULT;
			bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
			const float constants[4] = { (float)dw / kDitherSize, (float)dh / kDitherSize, 0, 0 };
			const D3D11_SUBRESOURCE_DATA cbInit = { constants, 0, 0 };
			ok = film && SUCCEEDED(dev->CreateBuffer(&bd, &cbInit, &cb));
		}
		CComPtr<ID3D11Query> disjoint, t0, t1;
		if (ok) {
			D3D11_QUERY_DESC qd = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
			ok = SUCCEEDED(dev->CreateQuery(&qd, &disjoint));
			qd.Query = D3D11_QUERY_TIMESTAMP;
			ok = ok && SUCCEEDED(dev->CreateQuery(&qd, &t0)) && SUCCEEDED(dev->CreateQuery(&qd, &t1));
		}
		const auto timed = [&](const std::function<void()>& work) {
			for (int i = 0; i < 10; i++) {
				work();
			}
			ctx->Begin(disjoint);
			ctx->End(t0);
			for (int i = 0; i < 60; i++) {
				work();
			}
			ctx->End(t1);
			ctx->End(disjoint);
			D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {};
			UINT64 a = 0, b = 0;
			while (ctx->GetData(disjoint, &dj, sizeof(dj), 0) == S_FALSE) {
				Sleep(0);
			}
			while (ctx->GetData(t0, &a, sizeof(a), 0) == S_FALSE) {
				Sleep(0);
			}
			while (ctx->GetData(t1, &b, sizeof(b), 0) == S_FALSE) {
				Sleep(0);
			}
			return (!dj.Disjoint && dj.Frequency) ? double(b - a) * 1000.0 / dj.Frequency / 60.0 : -1.0;
		};
		double ms10 = -1, msHalf = -1;
		if (ok) {
			const auto& method = passes.GetMethod(catmull);
			ms10 = timed([&]() {
				passes.Resize(dev, ctx, method, src10.srv, sw, sh, back.rtv, dw, dh);
			});
			msHalf = timed([&]() {
				passes.Resize(dev, ctx, method, srcHalf.srv, sw, sh, mid.rtv, dw, dh);
				ctx->PSSetShaderResources(1, 1, &matrixSrv.p);
				ctx->PSSetSamplers(1, 1, &matrixSampler.p);
				passes.Apply(ctx, ps10, mid.srv, back.rtv, dw, dh, cb);
				ID3D11ShaderResourceView* none = nullptr;
				ctx->PSSetShaderResources(1, 1, &none);
			});
		}
		Check(ok && ms10 > 0 && msHalf > 0, "the cost of half floats is measured (upscale_refs\\4K1.png)");
		if (ok && ms10 > 0 && msHalf > 0) {
			printf("\n  What half floats cost for HDR output, a film frame from 1080p to 4K by Catmull-Rom, GPU per picture:\n"
				"    10-bit textures, straight to the 10-bit back buffer   %6.3f ms\n"
				"    half floats, then the dither to the back buffer       %6.3f ms (%+.3f)\n", ms10, msHalf, msHalf - ms10);
		}
	}

	if (listing) {
		fclose(listing);
		printf("\n  pictures and dither_out\\cambi.txt written: python clean_refs.py --cambi --listing dither_out\\cambi.txt\n");
	}
	return g_failures ? 1 : 0;
}

} // namespace temporal
