// --tfggen: every frame generator on the same film, against the pictures truly there.
//
// Included by harness.cpp after fgmotion_suite.inl, whose sources of motion it uses. The
// film is fg_truth's (an interlaced film deinterlaced a picture a field, 50 a second),
// taken one picture in two -- or in four -- as the renderer would play it; the pictures
// between are the truth. Each generator is given the pictures it would be given (and, if
// it takes them, the vectors of one of the sources, measured by the filter's code) and
// makes the picture half way -- or at a quarter, half and three quarters. Its PSNR against
// the truth is printed, over the whole picture, along its edges and inside them, beside the
// plain blend; a pair a cut lies between is counted apart. Then the GPU time of a picture
// made, the generator's own, without the copies between the APIs the filter would add.
//
//   --tfggen [--fggens vfg,echo,...] [--fgsize 1080|2160] [--fgstep 2|4] [--fgsource sr|raw|combined|...]
//            [--fgvfgmode 0|1|2]
//
// The generators, each only where its runtime is found (none is the project's to ship):
// - echo: EchoFG, the filter's CEchoSynth11, on the source's vectors;
// - vfg: NVIDIA Video Frame Generation (VFX SDK 1.3.0, the nvidia-vfx wheel's runtime in
//   external\nvidia-vfx\wheel\nvvfx\libs), its own motion, through the CUDA driver API:
//   the two pictures copied into device memory, the one made copied back out;
// - blend: the two pictures mixed by where the made one lies, what a generator that finds
//   no motion makes.

#include <memory>

namespace temporal {

namespace {

struct FgPair {
	int W = 0, H = 0;
	const std::vector<uint8_t>* before = nullptr;   // BGRA
	const std::vector<uint8_t>* now = nullptr;
	ID3D11ShaderResourceView* beforeView = nullptr; // the same on the harness's device
	ID3D11ShaderResourceView* nowView = nullptr;
	ID3D11ShaderResourceView* vectors = nullptr;    // now -> before, pixels (RG16F), the source's
	bool bReset = false;                            // the first pair of a stretch
};

class IFgGenerator
{
public:
	virtual ~IFgGenerator() = default;
	virtual const char* Name() const = 0;
	// The picture at t (index of count between the two, 1-based) into out as BGRA bytes,
	// and the GPU time it took.
	virtual bool Make(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FgPair& p, float t, int index, int count,
		std::vector<uint8_t>& out, double& ms, std::string& error) = 0;
};

class CFgBlend : public IFgGenerator
{
public:
	const char* Name() const override { return "plain blend"; }
	bool Make(ID3D11Device*, ID3D11DeviceContext*, const FgPair& p, float t, int, int, std::vector<uint8_t>& out, double& ms, std::string&) override
	{
		out.resize(p.before->size());
		for (size_t i = 0; i < out.size(); i++) {
			out[i] = (uint8_t)std::lround((1.0f - t) * (*p.before)[i] + t * (*p.now)[i]);
		}
		ms = 0;
		return true;
	}
};

// EchoFG, the filter's: soften 0.6 as the renderer, no grain (it lowers every PSNR alike).
class CFgEcho : public IFgGenerator
{
public:
	const char* Name() const override { return "EchoFG"; }
	bool Make(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FgPair& p, float t, int, int, std::vector<uint8_t>& out, double& ms, std::string& error) override
	{
		if (m_W != p.W || m_H != p.H) {
			m_synth = std::make_unique<CEchoSynth11>();
			m_uav.Release();
			if (!m_synth->Init(dev) || !m_synth->Ensure(dev, p.W, p.H) || FAILED(m_out.Create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, p.W, p.H, Tex2D_DefaultShaderRTargetUAV))
					|| FAILED(dev->CreateUnorderedAccessView(m_out.pTexture, nullptr, &m_uav))) {
				error = "EchoFG: " + std::string(CW2A(m_synth->Status().c_str()));
				return false;
			}
			m_W = p.W;
			m_H = p.H;
		}
		bool ok = true;
		ms = GpuMs(dev, ctx, 1, [&] { ok = m_synth->Make(ctx, p.beforeView, p.nowView, p.vectors, m_uav, t, 0, 203.0f, 0.6f, 0.0f); });
		std::vector<uint8_t> rgba;
		if (!ok || !ReadTexture(dev, ctx, m_out.pTexture, 4, rgba)) {
			error = "EchoFG made nothing";
			return false;
		}
		out.resize(rgba.size());
		for (size_t i = 0; i < rgba.size(); i += 4) {
			out[i] = rgba[i + 2];
			out[i + 1] = rgba[i + 1];
			out[i + 2] = rgba[i];
			out[i + 3] = 255;
		}
		return true;
	}

private:
	std::unique_ptr<CEchoSynth11> m_synth;
	Tex2D_t m_out;
	CComPtr<ID3D11UnorderedAccessView> m_uav;
	int m_W = 0, m_H = 0;
};

// NVIDIA's Video Frame Generation. Its C interface is not in the wheel: the calls are
// declared here as Veyra declares them (NvCVImage wrapped round our own device memory with
// NvCVImage_Create then NvCVImage_Init, the parameters by name).
class CFgVfg : public IFgGenerator
{
	typedef int CUresult;
	typedef int CUdevice;
	typedef struct CUctx_st* CUcontext;
	typedef struct CUstream_st* CUstream;
	typedef struct CUevent_st* CUevent;
	typedef unsigned long long CUdeviceptr;

public:
	// mode 0 low, 1 medium, 2 high; bAutoCut: the SDK's own test for a cut between the two
	// pictures (on by default there), which copies the picture now instead of making one.
	CFgVfg(unsigned mode, bool bAutoCut) : m_mode(mode), m_bAutoCut(bAutoCut)
	{
		m_name = std::format("NVIDIA VFG, {}{}", mode == 0 ? "low" : mode == 1 ? "medium" : "high", bAutoCut ? "" : ", no cut test");
	}
	~CFgVfg() override { Release(); }
	const char* Name() const override { return m_name.c_str(); }

	bool Make(ID3D11Device*, ID3D11DeviceContext*, const FgPair& p, float t, int index, int count, std::vector<uint8_t>& out, double& ms, std::string& error) override
	{
		if ((m_W != p.W || m_H != p.H) && !Start(p.W, p.H, error)) {
			return false;
		}
		const size_t bytes = 4 * (size_t)p.W * p.H;
		if (!Cu(cuCtxPushCurrent(m_ctx), "cuCtxPushCurrent", error)) {
			return false;
		}
		bool ok = true;
		if (p.before != m_lastBefore || p.now != m_lastNow) {
			ok = Cu(cuMemcpyHtoD(m_in[0], p.before->data(), bytes), "cuMemcpyHtoD", error) && Cu(cuMemcpyHtoD(m_in[1], p.now->data(), bytes), "cuMemcpyHtoD", error);
			m_lastBefore = p.before;
			m_lastNow = p.now;
		}
		// The instant as the SDK takes it: the multiplier and the index of the one wanted.
		ok = ok && Cv(setU32(m_effect, "FrameMultiplier", (unsigned)(count + 1)), "FrameMultiplier", error)
			&& Cv(setU32(m_effect, "FrameIndex", (unsigned)index), "FrameIndex", error)
			&& Cu(cuEventRecord(m_ev[0], m_stream), "cuEventRecord", error)
			&& Cv(run(m_effect, 0), "NvVFX_Run", error)
			&& Cu(cuEventRecord(m_ev[1], m_stream), "cuEventRecord", error)
			&& Cu(cuEventSynchronize(m_ev[1]), "cuEventSynchronize", error);
		float elapsed = 0;
		ok = ok && Cu(cuEventElapsedTime(&elapsed, m_ev[0], m_ev[1]), "cuEventElapsedTime", error);
		out.resize(bytes);
		ok = ok && Cu(cuMemcpyDtoH(out.data(), m_out, bytes), "cuMemcpyDtoH", error);
		CUcontext popped = nullptr;
		cuCtxPopCurrent(&popped);
		ms = elapsed;
		(void)t;
		return ok;
	}

private:
	bool Cu(CUresult r, const char* what, std::string& error)
	{
		if (r != 0) {
			error = std::format("CUDA {}: error {}", what, r);
		}
		return r == 0;
	}
	bool Cv(int r, const char* what, std::string& error)
	{
		if (r != 0) {
			error = std::format("VFX {}: {} ({})", what, r, errorString ? errorString(r) : "");
		}
		return r == 0;
	}
	template <class T>
	bool Bind(HMODULE m, const char* name, T& fn)
	{
		fn = reinterpret_cast<T>(GetProcAddress(m, name));
		return fn != nullptr;
	}

	bool Load(std::string& error)
	{
		if (m_bLoaded) {
			return true;
		}
		const std::wstring dir = L"..\\..\\external\\nvidia-vfx\\wheel\\nvvfx\\libs\\";
		wchar_t full[MAX_PATH] = {};
		GetFullPathNameW(dir.c_str(), MAX_PATH, full, nullptr);
		HMODULE cuda = LoadLibraryW(L"nvcuda.dll");
		HMODULE core = nullptr, image = nullptr;
		for (const wchar_t* name : { L"cudart64_12.dll", L"NVCVImage.dll", L"nvngxruntime.dll", L"NVVideoEffects.dll", L"nvVFXVideoFrameGeneration.dll" }) {
			const std::wstring path = std::wstring(full) + name;
			HMODULE h = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
			if (!h) {
				error = std::format("VFG: {} not loaded ({}): the nvidia-vfx wheel goes in external\\nvidia-vfx\\wheel", (const char*)CW2A(name), GetLastError());
				return false;
			}
			if (!wcscmp(name, L"NVVideoEffects.dll")) {
				core = h;
			} else if (!wcscmp(name, L"NVCVImage.dll")) {
				image = h;
			}
		}
		const bool ok = cuda && Bind(cuda, "cuInit", cuInit) && Bind(cuda, "cuDeviceGet", cuDeviceGet)
			&& Bind(cuda, "cuDevicePrimaryCtxRetain", cuDevicePrimaryCtxRetain) && Bind(cuda, "cuDevicePrimaryCtxRelease_v2", cuDevicePrimaryCtxRelease)
			&& Bind(cuda, "cuCtxPushCurrent_v2", cuCtxPushCurrent) && Bind(cuda, "cuCtxPopCurrent_v2", cuCtxPopCurrent)
			&& Bind(cuda, "cuMemAlloc_v2", cuMemAlloc) && Bind(cuda, "cuMemFree_v2", cuMemFree)
			&& Bind(cuda, "cuMemcpyHtoD_v2", cuMemcpyHtoD) && Bind(cuda, "cuMemcpyDtoH_v2", cuMemcpyDtoH)
			&& Bind(cuda, "cuStreamCreate", cuStreamCreate) && Bind(cuda, "cuStreamDestroy_v2", cuStreamDestroy)
			&& Bind(cuda, "cuEventCreate", cuEventCreate) && Bind(cuda, "cuEventRecord", cuEventRecord)
			&& Bind(cuda, "cuEventSynchronize", cuEventSynchronize) && Bind(cuda, "cuEventElapsedTime", cuEventElapsedTime)
			&& Bind(cuda, "cuEventDestroy_v2", cuEventDestroy)
			&& Bind(core, "NvVFX_GetVersion", getVersion) && Bind(core, "NvVFX_CreateEffect", create) && Bind(core, "NvVFX_DestroyEffect", destroy)
			&& Bind(core, "NvVFX_SetU32", setU32) && Bind(core, "NvVFX_SetImage", setImage) && Bind(core, "NvVFX_SetCudaStream", setStream)
			&& Bind(core, "NvVFX_Load", loadEffect) && Bind(core, "NvVFX_Run", run)
			&& Bind(image, "NvCVImage_Create", imageCreate) && Bind(image, "NvCVImage_Destroy", imageDestroy)
			&& Bind(image, "NvCVImage_Init", imageInit) && Bind(image, "NvCVImage_FromD3DFormat", fromD3D)
			&& Bind(image, "NvCV_GetErrorStringFromCode", errorString);
		if (!ok) {
			error = "VFG: an entry point is missing from the CUDA driver or the VFX runtime";
			return false;
		}
		m_bLoaded = true;
		return true;
	}

	bool Start(int W, int H, std::string& error)
	{
		Release();
		if (!Load(error)) {
			return false;
		}
		unsigned version = 0;
		if (!Cu(cuInit(0), "cuInit", error) || !Cu(cuDeviceGet(&m_device, 0), "cuDeviceGet", error)
				|| !Cu(cuDevicePrimaryCtxRetain(&m_ctx, m_device), "cuDevicePrimaryCtxRetain", error)) {
			return false;
		}
		m_bRetained = true;
		if (!Cu(cuCtxPushCurrent(m_ctx), "cuCtxPushCurrent", error)) {
			return false;
		}
		int format = 0, type = 0;
		unsigned char layout = 0;
		const size_t bytes = 4 * (size_t)W * H;
		bool ok = Cu(cuStreamCreate(&m_stream, 0), "cuStreamCreate", error) && Cu(cuEventCreate(&m_ev[0], 0), "cuEventCreate", error)
			&& Cu(cuEventCreate(&m_ev[1], 0), "cuEventCreate", error)
			&& Cu(cuMemAlloc(&m_in[0], bytes), "cuMemAlloc", error) && Cu(cuMemAlloc(&m_in[1], bytes), "cuMemAlloc", error)
			&& Cu(cuMemAlloc(&m_out, bytes), "cuMemAlloc", error)
			&& Cv(getVersion(&version), "NvVFX_GetVersion", error)
			&& Cv(fromD3D(DXGI_FORMAT_B8G8R8A8_UNORM, &format, &type, &layout), "NvCVImage_FromD3DFormat", error);
		CUdeviceptr const pixels[3] = { m_in[0], m_in[1], m_out };
		for (int i = 0; i < 3 && ok; i++) {
			ok = Cv(imageCreate(1, 1, format, type, layout, 0, 1, &m_image[i]), "NvCVImage_Create", error)
				&& Cv(imageInit(m_image[i], W, H, 4 * W, (void*)pixels[i], format, type, layout, 1), "NvCVImage_Init", error);
		}
		ok = ok && Cv(create("VideoFrameGeneration", &m_effect), "NvVFX_CreateEffect", error)
			&& Cv(setStream(m_effect, "CudaStream", m_stream), "CudaStream", error)
			&& Cv(setU32(m_effect, "InputWidth", W), "InputWidth", error) && Cv(setU32(m_effect, "InputHeight", H), "InputHeight", error)
			&& Cv(setU32(m_effect, "Mode", m_mode), "Mode", error)
			&& Cv(setU32(m_effect, "AutomaticShotChangeDetectionEnabled", m_bAutoCut ? 1u : 0u), "AutomaticShotChangeDetectionEnabled", error)
			&& Cv(setImage(m_effect, "SrcImage0", m_image[0]), "SrcImage0", error) && Cv(setImage(m_effect, "SrcImage1", m_image[1]), "SrcImage1", error)
			&& Cv(loadEffect(m_effect), "NvVFX_Load", error)
			&& Cv(setImage(m_effect, "DstImage0", m_image[2]), "DstImage0", error)
			&& Cv(setU32(m_effect, "FrameMultiplier", 2), "FrameMultiplier", error);
		CUcontext popped = nullptr;
		cuCtxPopCurrent(&popped);
		if (ok) {
			m_W = W;
			m_H = H;
			Out("  (VFG: VFX SDK 0x%08X, model %u, %dx%d)\n", version, m_mode, W, H);
		}
		return ok;
	}

	void Release()
	{
		if (!m_bLoaded) {
			return;
		}
		if (m_ctx) {
			cuCtxPushCurrent(m_ctx);
		}
		if (m_effect) {
			destroy(m_effect);
			m_effect = nullptr;
		}
		for (void*& img : m_image) {
			if (img) {
				imageDestroy(img);
				img = nullptr;
			}
		}
		for (CUdeviceptr* d : { &m_in[0], &m_in[1], &m_out }) {
			if (*d) {
				cuMemFree(*d);
				*d = 0;
			}
		}
		for (CUevent& e : m_ev) {
			if (e) {
				cuEventDestroy(e);
				e = nullptr;
			}
		}
		if (m_stream) {
			cuStreamDestroy(m_stream);
			m_stream = nullptr;
		}
		if (m_ctx) {
			CUcontext popped = nullptr;
			cuCtxPopCurrent(&popped);
		}
		if (m_bRetained) {
			cuDevicePrimaryCtxRelease(m_device);
			m_bRetained = false;
			m_ctx = nullptr;
		}
		m_W = m_H = 0;
		m_lastBefore = m_lastNow = nullptr;
	}

	CUresult (__stdcall* cuInit)(unsigned) = nullptr;
	CUresult (__stdcall* cuDeviceGet)(CUdevice*, int) = nullptr;
	CUresult (__stdcall* cuDevicePrimaryCtxRetain)(CUcontext*, CUdevice) = nullptr;
	CUresult (__stdcall* cuDevicePrimaryCtxRelease)(CUdevice) = nullptr;
	CUresult (__stdcall* cuCtxPushCurrent)(CUcontext) = nullptr;
	CUresult (__stdcall* cuCtxPopCurrent)(CUcontext*) = nullptr;
	CUresult (__stdcall* cuMemAlloc)(CUdeviceptr*, size_t) = nullptr;
	CUresult (__stdcall* cuMemFree)(CUdeviceptr) = nullptr;
	CUresult (__stdcall* cuMemcpyHtoD)(CUdeviceptr, const void*, size_t) = nullptr;
	CUresult (__stdcall* cuMemcpyDtoH)(void*, CUdeviceptr, size_t) = nullptr;
	CUresult (__stdcall* cuStreamCreate)(CUstream*, unsigned) = nullptr;
	CUresult (__stdcall* cuStreamDestroy)(CUstream) = nullptr;
	CUresult (__stdcall* cuEventCreate)(CUevent*, unsigned) = nullptr;
	CUresult (__stdcall* cuEventRecord)(CUevent, CUstream) = nullptr;
	CUresult (__stdcall* cuEventSynchronize)(CUevent) = nullptr;
	CUresult (__stdcall* cuEventElapsedTime)(float*, CUevent, CUevent) = nullptr;
	CUresult (__stdcall* cuEventDestroy)(CUevent) = nullptr;
	int (__cdecl* getVersion)(unsigned*) = nullptr;
	int (__cdecl* create)(const char*, void**) = nullptr;
	void (__cdecl* destroy)(void*) = nullptr;
	int (__cdecl* setU32)(void*, const char*, unsigned) = nullptr;
	int (__cdecl* setImage)(void*, const char*, void*) = nullptr;
	int (__cdecl* setStream)(void*, const char*, CUstream) = nullptr;
	int (__cdecl* loadEffect)(void*) = nullptr;
	int (__cdecl* run)(void*, int) = nullptr;
	int (__cdecl* imageCreate)(unsigned, unsigned, int, int, unsigned, unsigned, unsigned, void**) = nullptr;
	void (__cdecl* imageDestroy)(void*) = nullptr;
	int (__cdecl* imageInit)(void*, unsigned, unsigned, int, void*, int, int, unsigned, unsigned) = nullptr;
	int (__cdecl* fromD3D)(DXGI_FORMAT, int*, int*, unsigned char*) = nullptr;
	const char* (__cdecl* errorString)(int) = nullptr;

	unsigned m_mode;
	bool m_bAutoCut;
	std::string m_name;
	bool m_bLoaded = false, m_bRetained = false;
	CUdevice m_device = 0;
	CUcontext m_ctx = nullptr;
	CUstream m_stream = nullptr;
	CUevent m_ev[2] = {};
	CUdeviceptr m_in[2] = {}, m_out = 0;
	void* m_image[3] = {};
	void* m_effect = nullptr;
	int m_W = 0, m_H = 0;
	const std::vector<uint8_t>* m_lastBefore = nullptr;
	const std::vector<uint8_t>* m_lastNow = nullptr;
};

struct FgSegment {
	std::vector<std::vector<uint8_t>> pics;   // BGRA
	std::vector<bool> cutAfter;
};

bool LoadFgSegments(IWICImagingFactory* factory, int W, int H, std::vector<FgSegment>& out, std::string& error)
{
	for (int i = 1; i <= 16; i++) {
		const std::wstring dir = std::format(L"upscale_refs\\fg_truth\\seg{}", i);
		if (GetFileAttributesW((dir + L"\\f001.png").c_str()) == INVALID_FILE_ATTRIBUTES) {
			continue;
		}
		FgSegment seg;
		for (int k = 1;; k++) {
			const std::wstring path = std::format(L"{}\\f{:03}.png", dir, k);
			if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
				break;
			}
			std::vector<float> rgba;
			if (!LoadPicture(factory, path.c_str(), W, H, rgba, error)) {
				return false;
			}
			seg.pics.push_back(ToBgra(rgba));
		}
		seg.cutAfter.assign(seg.pics.size(), false);
		for (size_t k = 0; k + 1 < seg.pics.size(); k++) {
			double d = 0;
			for (size_t p = 0; p < seg.pics[k].size(); p += 16) {
				d += std::abs((int)seg.pics[k][p + 1] - (int)seg.pics[k + 1][p + 1]);
			}
			seg.cutAfter[k] = d / (seg.pics[k].size() / 16) > 20.0;
		}
		out.push_back(std::move(seg));
	}
	if (out.empty()) {
		error = "no film: upscale_refs\\fg_truth\\seg1.. holds none";
		return false;
	}
	return true;
}

FgSource FgSourceByName(const std::wstring& name)
{
	static const std::pair<const wchar_t*, FgSource> names[] = {
		{ L"raw", SrcRaw }, { L"sr", SrcSR }, { L"nr", SrcNR }, { L"echo", SrcEcho }, { L"combined", SrcCombined },
		{ L"rawrf", SrcRawRF }, { L"srrf", SrcSRRF }, { L"echorf", SrcEchoRF }, { L"zero", SrcZero },
	};
	for (const auto& [n, s] : names) {
		if (name == n) {
			return s;
		}
	}
	return SrcSR;
}

} // namespace

static int RunFgGen(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::wstring& gens, int size, int step, const std::wstring& sourceName,
	unsigned vfgMode)
{
	const int W = size == 2160 ? 3840 : 1920, H = size == 2160 ? 2160 : 1080;
	const FgSource source = FgSourceByName(sourceName);
	Head(std::format("Frame generators against the film's truth, {}x{}, one picture in {}, vectors from {}", W, H, step, kFgSourceNames[source]).c_str());
	g_report = _wfopen(std::format(L"temporal_results_fggen_{}_{}.txt", size, step).c_str(), L"w");
	const HRESULT coInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	CComPtr<IWICImagingFactory> factory;
	CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
	std::string error;
	CStabilizerPasses sp;
	CFgPasses fp;
	std::vector<FgSegment> segments;
	CFgSources src;
	bool ok = factory && sp.Init(dev, error) && fp.Init(dev, error) && LoadFgSegments(factory, W, H, segments, error)
		&& src.Create(dev, ctx, sp, W, H, 0, error);
	Check(ok, ("the film, the sources and the passes" + (ok ? std::string() : ": " + error)).c_str());

	std::vector<std::unique_ptr<IFgGenerator>> generators;
	auto wants = [&](const wchar_t* g) { return gens.empty() || (L"," + gens + L",").find(std::wstring(L",") + g + L",") != std::wstring::npos; };
	generators.push_back(std::make_unique<CFgBlend>());
	if (wants(L"echo")) {
		generators.push_back(std::make_unique<CFgEcho>());
	}
	if (wants(L"vfg")) {
		generators.push_back(std::make_unique<CFgVfg>(vfgMode, true));
	}
	if (wants(L"vfgnocut")) {
		generators.push_back(std::make_unique<CFgVfg>(vfgMode, false));
	}

	struct Score {
		double whole[7] = {}, edge[7] = {}, inner[7] = {}, cut = 0, ms = 0;
		int n = 0, cuts = 0, made = 0;
		bool bFailed = false;
		std::string why;
	};
	std::vector<Score> scores(generators.size());
	const int truths = step - 1;
	const int band = 64 * W / 1920;
	Tex2D_t frames[2];
	ok = ok && SUCCEEDED(frames[0].Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader))
		&& SUCCEEDED(frames[1].Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader));
	int pairs = 0, cutPairs = 0;
	for (const FgSegment& seg : segments) {
		if (!ok) {
			break;
		}
		src.Reset();
		for (size_t i = 0, n = 0; i < seg.pics.size(); i += step, n++) {
			const int cur = n & 1;
			ctx->UpdateSubresource(frames[cur].pTexture, 0, nullptr, seg.pics[i].data(), 4 * W, 0);
			src.Measure(dev, ctx, fp, frames[cur].pShaderResource, n ? frames[1 - cur].pShaderResource.p : nullptr);
			if (!n) {
				continue;
			}
			const size_t a = i - step;
			bool bCut = false;
			for (size_t j = a; j < i; j++) {
				bCut = bCut || seg.cutAfter[j];
			}
			(bCut ? cutPairs : pairs)++;
			FgPair p;
			p.W = W;
			p.H = H;
			p.before = &seg.pics[a];
			p.now = &seg.pics[i];
			p.beforeView = frames[1 - cur].pShaderResource;
			p.nowView = frames[cur].pShaderResource;
			p.vectors = src.View(dev, src.Field(source));
			p.bReset = n == 1;
			for (size_t g = 0; g < generators.size(); g++) {
				Score& s = scores[g];
				if (s.bFailed) {
					continue;
				}
				for (int m = 1; m <= truths; m++) {
					std::vector<uint8_t> made;
					double ms = 0;
					if (!generators[g]->Make(dev, ctx, p, (float)m / step, m, truths, made, ms, s.why)) {
						s.bFailed = true;
						break;
					}
					const std::vector<uint8_t>& truth = seg.pics[a + m];
					s.ms += ms;
					s.made++;
					if (bCut) {
						s.cut += FgPsnr(made, truth, W, H, false, 0, band);
						s.cuts++;
					} else {
						s.whole[m - 1] += FgPsnr(made, truth, W, H, false, 0, band);
						s.edge[m - 1] += FgPsnr(made, truth, W, H, false, 2, band);
						s.inner[m - 1] += FgPsnr(made, truth, W, H, false, 1, band);
					}
				}
				if (!s.bFailed && !bCut) {
					s.n++;
				}
			}
		}
	}

	Out("\n  %zu stretches, %d pairs (and %d a cut lies between, apart); PSNR of the colour channels against the truth,\n"
		"  over the whole picture, along its edges (%d px) and inside them; then the GPU a picture made\n", segments.size(), pairs, cutPairs, band);
	Out("  %-24s", "");
	for (int m = 1; m <= truths; m++) {
		Out("   at %d/%d: whole    edges   inside", m, step);
	}
	Out("   across a cut   GPU ms\n");
	for (size_t g = 0; g < generators.size(); g++) {
		const Score& s = scores[g];
		Out("  %-24s", generators[g]->Name());
		if (s.bFailed && !s.n) {
			Out("   %s\n", s.why.c_str());
			continue;
		}
		for (int m = 0; m < truths; m++) {
			Out("        %8.2f %8.2f %8.2f", s.whole[m] / std::max(1, s.n), s.edge[m] / std::max(1, s.n), s.inner[m] / std::max(1, s.n));
		}
		Out("   %8.2f     %8.2f%s\n", s.cuts ? s.cut / s.cuts : 0, s.made ? s.ms / s.made : 0, s.bFailed ? ("   (stopped: " + s.why + ")").c_str() : "");
	}
	if (g_report) {
		fclose(g_report);
		g_report = nullptr;
	}
	generators.clear();
	factory.Release();   // before COM goes
	if (SUCCEEDED(coInit)) {
		CoUninitialize();
	}
	return ok ? 0 : 1;
}

} // namespace temporal
