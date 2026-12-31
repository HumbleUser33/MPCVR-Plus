/*
 * (C) 2026 see Authors.txt
 *
 * This file is part of MPC-BE.
 *
 * MPC-BE is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * MPC-BE is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "stdafx.h"
#include <format>
#include <map>
#include <mutex>
#include <dxgi.h>
#include "../../Helper.h"
#include "../../DLSS/NgxRuntime.h"
#include "VfgGenerator.h"

namespace {

constexpr int kMemDevice = 2, kMemArray = 3;   // CUmemorytype
constexpr int kNotReady = 600;                                 // CUDA_ERROR_NOT_READY
constexpr int kCapabilityMajor = 75, kCapabilityMinor = 76;    // CUdevice_attribute
constexpr int kAda = 89;                                       // compute capability 8.9

bool HasRuntime(const std::wstring& dir)
{
	return !dir.empty()
		&& GetFileAttributesW((dir + L"\\NVVideoEffects.dll").c_str()) != INVALID_FILE_ATTRIBUTES
		&& GetFileAttributesW((dir + L"\\nvVFXVideoFrameGeneration.dll").c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring Environment(const wchar_t* name)
{
	wchar_t value[MAX_PATH] = {};
	const DWORD n = GetEnvironmentVariableW(name, value, (DWORD)std::size(value));
	std::wstring s = (n && n < std::size(value)) ? std::wstring(value) : std::wstring();
	while (!s.empty() && (s.back() == L'\\' || s.back() == L'/')) {
		s.pop_back();
	}
	return s;
}

// MPCVR_VFG_TEST, for the measuring tools: a compute capability, 86 for an RTX 30's 8.6, which every
// GPU then has; or "fail", and the model is refused as it is loaded. "86,fail" is an RTX 30 it does
// not run on, 86 alone one it does. "miss8", and one picture in eight fails; "miss1", every one.
const std::wstring& Test()
{
	static const std::wstring s_test = Environment(L"MPCVR_VFG_TEST");
	return s_test;
}

bool MissForTest()
{
	static const size_t s_at = Test().find(L"miss");
	static const int s_every = s_at == std::wstring::npos ? 0 : _wtoi(Test().c_str() + s_at + 4);
	static int s_made = 0;
	return s_every > 0 && ++s_made % s_every == 0;
}

// What is known of each GPU, for the process: asked on the thread the model is loaded on, and by the
// settings page on its own.
std::mutex g_gpusMutex;
std::map<CVfgGenerator::GpuId, CVfgGenerator::Gpu> g_gpus;

// The lines VFG measures its motion on, in the environment (the class's note), 0 putting back what
// was there. It reads them with the C runtime's getenv, of the runtime in Windows: the filter's own,
// linked in, keeps another environment, and SetEnvironmentVariable reaches neither. It reads them
// as its model is loaded and again as each picture is made: taken back between the two, its low
// model made pictures of nothing like the film (harness --tfgport), so they stay until another
// number is asked for or VFG is let go.
void PutFlowLines(const UINT lines)
{
	static constexpr const char* kNames[2] = { "FGX_FLOW_RESOLUTION", "FGX_LARGE_FLOW_RESOLUTION" };
	static std::string s_before[2];
	static bool s_bPut = false;
	const HMODULE hCrt = lines || s_bPut ? GetModuleHandleW(L"ucrtbase.dll") : nullptr;
	if (!hCrt) {
		return;
	}
	const auto put = reinterpret_cast<int (__cdecl*)(const char*, const char*)>(GetProcAddress(hCrt, "_putenv_s"));
	const auto get = reinterpret_cast<char* (__cdecl*)(const char*)>(GetProcAddress(hCrt, "getenv"));
	if (!put || !get) {
		return;
	}
	for (int i = 0; i < 2; i++) {
		if (!s_bPut) {
			const char* before = get(kNames[i]);
			s_before[i] = before ? before : "";
		}
		put(kNames[i], lines ? std::to_string(lines).c_str() : s_before[i].c_str());   // "" takes it out
	}
	s_bPut = lines > 0;
}

} // namespace

// MPCVR_VFX_DIR, for the measuring tools, names a folder of its own; then the folder
// nvidia-vfx beside the filter; then where NVIDIA's installer put the runtime.
std::wstring CVfgGenerator::FindRuntime()
{
	for (const std::wstring& dir : { Environment(L"MPCVR_VFX_DIR"), NgxRuntime::ModuleDir() + L"\\nvidia-vfx",
			Environment(L"NV_VIDEO_EFFECTS_PATH") }) {
		if (HasRuntime(dir)) {
			return dir;
		}
	}
	return {};
}

CVfgGenerator::Gpu CVfgGenerator::AskGpu(IDXGIAdapter* pAdapter, GpuId& id)
{
	id = {};
#ifndef _WIN64
	UNREFERENCED_PARAMETER(pAdapter);
	return Gpu::Refused;
#else
	DXGI_ADAPTER_DESC desc = {};
	if (!pAdapter || FAILED(pAdapter->GetDesc(&desc)) || desc.VendorId != PCIV_NVIDIA) {
		return Gpu::Refused;
	}
	const std::lock_guard<std::mutex> lock(g_gpusMutex);
	id = { desc.AdapterLuid.HighPart, desc.AdapterLuid.LowPart };
	if (const auto it = g_gpus.find(id); it != g_gpus.end()) {
		return it->second;
	}
	int capability = _wtoi(Test().c_str());
	if (!capability) {
		// Left loaded: CUDA is asked again when a film plays, and the driver's own library is small.
		CUresult (__stdcall* init)(unsigned) = nullptr;
		CUresult (__stdcall* getDevice)(CUdevice*, IDXGIAdapter*) = nullptr;
		CUresult (__stdcall* getAttribute)(int*, int, CUdevice) = nullptr;
		const HMODULE hCuda = LoadLibraryExW(L"nvcuda.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		if (hCuda) {
			init = reinterpret_cast<decltype(init)>(GetProcAddress(hCuda, "cuInit"));
			getDevice = reinterpret_cast<decltype(getDevice)>(GetProcAddress(hCuda, "cuD3D11GetDevice"));
			getAttribute = reinterpret_cast<decltype(getAttribute)>(GetProcAddress(hCuda, "cuDeviceGetAttribute"));
		}
		CUdevice device = 0;
		int major = 0, minor = 0;
		if (init && getDevice && getAttribute && init(0) == 0 && getDevice(&device, pAdapter) == 0
				&& getAttribute(&major, kCapabilityMajor, device) == 0 && getAttribute(&minor, kCapabilityMinor, device) == 0) {
			capability = 10 * major + minor;
		}
	}
	DLog(L"CVfgGenerator::AskGpu() : {}, compute capability {}.{}", desc.Description, capability / 10, capability % 10);
	return g_gpus[id] = capability >= kAda ? Gpu::MadeFor : Gpu::Older;
#endif
}

bool CVfgGenerator::RuledOut(IDXGIAdapter* pAdapter, const std::wstring& runtime)
{
	GpuId id;
	const Gpu gpu = AskGpu(pAdapter, id);
	return gpu == Gpu::Refused || (gpu == Gpu::Older && runtime.empty());
}

// An older GPU has answered: it runs the model, and is one like another from there on; or it does
// not, which is said in those words rather than by the error's number -- -1999, "unknown error", on an
// RTX 3050 -- and stands until the player is closed.
void CVfgGenerator::Answered(const bool bRuns)
{
	if (!m_bOlder) {
		return;
	}
	m_bOlder = false;
	m_bRefused = !bRuns;
	if (!bRuns) {
		m_status = L"no VFG compatible GPU";
	}
	const std::lock_guard<std::mutex> lock(g_gpusMutex);
	g_gpus[m_gpu] = bRuns ? Gpu::MadeFor : Gpu::Refused;
}

// What failed, for the trace, and for the statistics that it did, with the error's number.
bool CVfgGenerator::Fail(const std::wstring& detail, const int error)
{
	m_detail = detail;
	m_status = error ? std::format(L"VFG failed to load, error {}", error) : std::wstring(L"VFG failed to load");
	DLog(L"CVfgGenerator : {}", detail);
	return false;
}

bool CVfgGenerator::Cu(CUresult r, const char* what)
{
	if (r == 0) {
		return true;
	}
	m_error = std::format(L"CUDA error {}", r);
	return Fail(std::format(L"CUDA {}: error {}", (const wchar_t*)CA2W(what), r), r);
}

bool CVfgGenerator::Cv(int r, const char* what)
{
	if (r == 0) {
		return true;
	}
	m_error = std::format(L"error {}", r);
	return Fail(std::format(L"VFX {}: error {} ({})", (const wchar_t*)CA2W(what), r,
		errorString ? (const wchar_t*)CA2W(errorString(r)) : L""), r);
}

bool CVfgGenerator::Load(const std::wstring& dir)
{
	if (m_bLoaded) {
		return true;
	}
	m_hCuda = LoadLibraryExW(L"nvcuda.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (!m_hCuda) {
		return Fail(L"no CUDA driver (nvcuda.dll)");
	}
	// By their full paths, the folder searched for what each needs (the CUDA runtime, NPP).
	const wchar_t* names[] = { L"cudart64_12.dll", L"NVCVImage.dll", L"nvngxruntime.dll", L"NVVideoEffects.dll", L"nvVFXVideoFrameGeneration.dll" };
	for (size_t i = 0; i < std::size(names); i++) {
		const std::wstring path = dir + L"\\" + names[i];
		m_hModules[i] = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
		if (!m_hModules[i]) {
			const DWORD error = GetLastError();
			return Fail(std::format(L"{} not loaded from the runtime's folder (error {})", names[i], error), (int)error);
		}
	}
	HMODULE image = m_hModules[1], core = m_hModules[3];
	const bool ok = Bind(m_hCuda, "cuInit", cuInit) && Bind(m_hCuda, "cuD3D11GetDevice", cuD3D11GetDevice)
		&& Bind(m_hCuda, "cuDevicePrimaryCtxRetain", cuDevicePrimaryCtxRetain) && Bind(m_hCuda, "cuDevicePrimaryCtxRelease_v2", cuDevicePrimaryCtxRelease)
		&& Bind(m_hCuda, "cuCtxPushCurrent_v2", cuCtxPushCurrent) && Bind(m_hCuda, "cuCtxPopCurrent_v2", cuCtxPopCurrent)
		&& Bind(m_hCuda, "cuMemAlloc_v2", cuMemAlloc) && Bind(m_hCuda, "cuMemFree_v2", cuMemFree)
		&& Bind(m_hCuda, "cuMemcpy2DAsync_v2", cuMemcpy2DAsync)
		&& Bind(m_hCuda, "cuStreamCreate", cuStreamCreate) && Bind(m_hCuda, "cuStreamDestroy_v2", cuStreamDestroy)
		&& Bind(m_hCuda, "cuStreamSynchronize", cuStreamSynchronize)
		&& Bind(m_hCuda, "cuEventCreate", cuEventCreate) && Bind(m_hCuda, "cuEventRecord", cuEventRecord)
		&& Bind(m_hCuda, "cuEventQuery", cuEventQuery) && Bind(m_hCuda, "cuEventElapsedTime", cuEventElapsedTime)
		&& Bind(m_hCuda, "cuEventDestroy_v2", cuEventDestroy)
		&& Bind(m_hCuda, "cuGraphicsD3D11RegisterResource", cuGraphicsD3D11RegisterResource)
		&& Bind(m_hCuda, "cuGraphicsUnregisterResource", cuGraphicsUnregisterResource)
		&& Bind(m_hCuda, "cuGraphicsMapResources", cuGraphicsMapResources)
		&& Bind(m_hCuda, "cuGraphicsUnmapResources", cuGraphicsUnmapResources)
		&& Bind(m_hCuda, "cuGraphicsSubResourceGetMappedArray", cuGraphicsSubResourceGetMappedArray)
		&& Bind(core, "NvVFX_GetVersion", vfxGetVersion) && Bind(core, "NvVFX_CreateEffect", vfxCreate)
		&& Bind(core, "NvVFX_DestroyEffect", vfxDestroy) && Bind(core, "NvVFX_SetU32", vfxSetU32)
		&& Bind(core, "NvVFX_SetF32", vfxSetF32) && Bind(core, "NvVFX_SetImage", vfxSetImage)
		&& Bind(core, "NvVFX_SetCudaStream", vfxSetStream) && Bind(core, "NvVFX_Load", vfxLoad) && Bind(core, "NvVFX_Run", vfxRun)
		&& Bind(image, "NvCVImage_Create", imageCreate) && Bind(image, "NvCVImage_Destroy", imageDestroy)
		&& Bind(image, "NvCVImage_Init", imageInit) && Bind(image, "NvCVImage_FromD3DFormat", imageFromD3D)
		&& Bind(image, "NvCV_GetErrorStringFromCode", errorString);
	if (!ok) {
		return Fail(L"an entry point is missing from the CUDA driver or the Video Effects runtime");
	}
	m_bLoaded = true;
	return true;
}

bool CVfgGenerator::Init(ID3D11Device* pDevice)
{
#ifndef _WIN64
	UNREFERENCED_PARAMETER(pDevice);
	m_status = L"VFG in the 64-bit filter only";
	return false;
#else
	if (m_ctx) {
		return true;
	}
	m_detail.clear();
	CComPtr<IDXGIDevice> pDxgi;
	CComPtr<IDXGIAdapter> pAdapter;
	if (!pDevice || FAILED(pDevice->QueryInterface(IID_PPV_ARGS(&pDxgi))) || FAILED(pDxgi->GetAdapter(&pAdapter))) {
		return Fail(L"no adapter of the Direct3D 11 device");
	}
	// The GPU before the runtime: on an older one, installing it would change nothing.
	const std::wstring dir = FindRuntime();
	if (RuledOut(pAdapter, dir)) {
		m_status = L"no VFG compatible GPU";
		return false;
	}
	m_bOlder = AskGpu(pAdapter, m_gpu) == Gpu::Older;
	m_bRefused = false;
	if (dir.empty()) {
		m_status = L"VFG runtime not detected";
		return false;
	}
	if (!Load(dir)) {
		Release();
		return false;
	}
	// CUDA on the GPU the renderer draws on, in its primary context.
	if (!Cu(cuInit(0), "cuInit") || !Cu(cuD3D11GetDevice(&m_device, pAdapter), "cuD3D11GetDevice")
			|| !Cu(cuDevicePrimaryCtxRetain(&m_ctx, m_device), "cuDevicePrimaryCtxRetain")) {
		m_ctx = nullptr;
		Release();
		return false;
	}
	bool ok = Cu(cuCtxPushCurrent(m_ctx), "cuCtxPushCurrent");
	if (ok) {
		ok = Cu(cuStreamCreate(&m_stream, 0), "cuStreamCreate");
		for (CUevent& e : m_ev) {
			ok = ok && Cu(cuEventCreate(&e, 0), "cuEventCreate");
		}
		CUcontext popped = nullptr;
		cuCtxPopCurrent(&popped);
	}
	unsigned version = 0;
	ok = ok && Cv(vfxGetVersion(&version), "NvVFX_GetVersion");
	if (!ok) {
		Release();
		return false;
	}
	m_status = std::format(L"Video Effects {}.{}.{}", version >> 24, (version >> 16) & 0xFF, (version >> 8) & 0xFF);
	return true;
#endif
}

void CVfgGenerator::ReleaseEffect()
{
	if (m_ctx) {
		cuCtxPushCurrent(m_ctx);
		if (m_effect && m_stream) {
			cuStreamSynchronize(m_stream);   // its last picture is still the GPU's
		}
	}
	if (m_effect) {
		vfxDestroy(m_effect);
		m_effect = nullptr;
	}
	for (void*& img : m_image) {
		if (img) {
			imageDestroy(img);
			img = nullptr;
		}
	}
	for (CUdeviceptr& d : m_buf) {
		if (d) {
			cuMemFree(d);
			d = 0;
		}
	}
	if (m_ctx) {
		CUcontext popped = nullptr;
		cuCtxPopCurrent(&popped);
	}
	m_w = m_h = 0;
	m_format = DXGI_FORMAT_UNKNOWN;
}

void CVfgGenerator::Unregister()
{
	if (m_ctx && !m_registered.empty()) {
		cuCtxPushCurrent(m_ctx);
		for (auto& [tex, res] : m_registered) {
			cuGraphicsUnregisterResource(res);
		}
		CUcontext popped = nullptr;
		cuCtxPopCurrent(&popped);
	}
	m_registered.clear();
}

void CVfgGenerator::Release()
{
	if (m_bLoaded) {
		Unregister();
		ReleaseEffect();
		if (m_ctx) {
			cuCtxPushCurrent(m_ctx);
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
			CUcontext popped = nullptr;
			cuCtxPopCurrent(&popped);
			cuDevicePrimaryCtxRelease(m_device);
			m_ctx = nullptr;
		}
		PutFlowLines(0);
	}
	m_registered.clear();
	m_bTimed = false;
	// The modules stay loaded: NVIDIA's runtime does not take being unloaded and loaded again
	// in one process well, and a second Init finds them where they are.
}

bool CVfgGenerator::Ensure(const UINT w, const UINT h, const DXGI_FORMAT format, const unsigned mode, const UINT flowLines)
{
	if (!m_ctx) {
		return false;
	}
	if (m_effect && w == m_w && h == m_h && format == m_format && mode == m_mode && flowLines == m_flowLines) {
		return true;
	}
	ReleaseEffect();
	PutFlowLines(flowLines);
	int pixelFormat = 0, componentType = 0;
	unsigned char layout = 0;
	if (format == DXGI_FORMAT_R10G10B10A2_UNORM) {
		// RGB10A2 in a 32-bit word, which the SDK's FromD3DFormat does not know: the codes
		// Veyra found the SDK takes (pixel format 13, component type 11, interleaved).
		pixelFormat = 13;
		componentType = 11;
	} else if (!Cv(imageFromD3D(format, &pixelFormat, &componentType, &layout), "NvCVImage_FromD3DFormat")) {
		return false;
	}
	if (!Cu(cuCtxPushCurrent(m_ctx), "cuCtxPushCurrent")) {
		return false;
	}
	const size_t bytes = 4 * (size_t)w * h;
	bool ok = true;
	for (int i = 0; i < 3 && ok; i++) {
		ok = Cu(cuMemAlloc(&m_buf[i], bytes), "cuMemAlloc")
			&& Cv(imageCreate(1, 1, pixelFormat, componentType, layout, 0, 1, &m_image[i]), "NvCVImage_Create")
			&& Cv(imageInit(m_image[i], w, h, 4 * w, (void*)m_buf[i], pixelFormat, componentType, layout, 1), "NvCVImage_Init");
	}
	LARGE_INTEGER start = {}, end = {}, frequency = {};
	QueryPerformanceCounter(&start);
	ok = ok && Cv(vfxCreate("VideoFrameGeneration", &m_effect), "NvVFX_CreateEffect")
		&& Cv(vfxSetStream(m_effect, "CudaStream", m_stream), "CudaStream")
		&& Cv(vfxSetU32(m_effect, "InputWidth", w), "InputWidth") && Cv(vfxSetU32(m_effect, "InputHeight", h), "InputHeight")
		&& Cv(vfxSetU32(m_effect, "Mode", mode), "Mode")
		&& Cv(vfxSetU32(m_effect, "AutomaticShotChangeDetectionEnabled", 0), "AutomaticShotChangeDetectionEnabled")
		&& Cv(vfxSetImage(m_effect, "SrcImage0", m_image[0]), "SrcImage0") && Cv(vfxSetImage(m_effect, "SrcImage1", m_image[1]), "SrcImage1")
		&& Loaded(Cv(Test().find(L"fail") != std::wstring::npos ? -1999 : vfxLoad(m_effect), "NvVFX_Load"))
		&& Cv(vfxSetImage(m_effect, "DstImage0", m_image[2]), "DstImage0");
	QueryPerformanceCounter(&end);
	QueryPerformanceFrequency(&frequency);
	m_loadMs = (double)(end.QuadPart - start.QuadPart) * 1000.0 / (double)frequency.QuadPart;
	CUcontext popped = nullptr;
	cuCtxPopCurrent(&popped);
	if (!ok) {
		ReleaseEffect();
		return false;
	}
	m_w = w;
	m_h = h;
	m_format = format;
	m_mode = mode;
	m_flowLines = flowLines;
	m_before = 0;          // SrcImage0 is m_image[0], as set above
	m_bHeld = false;
	m_error.clear();
	return true;
}

double CVfgGenerator::WarmUp()
{
	if (!m_effect || !Cu(cuCtxPushCurrent(m_ctx), "cuCtxPushCurrent")) {
		return -1;
	}
	double least = -1;
	for (int k = 0; k < 3; k++) {
		// What the buffers hold is no picture yet: the work is the same.
		if (!Cu(cuEventRecord(m_ev[0], m_stream), "cuEventRecord")
				|| !Cv(vfxSetU32(m_effect, "FrameMultiplier", 0), "FrameMultiplier") || !Cv(vfxSetF32(m_effect, "Timestep", 0.5f), "Timestep")
				|| !Cv(vfxSetU32(m_effect, "ShotChange", 0), "ShotChange") || !Cv(vfxRun(m_effect, 1), "NvVFX_Run")
				|| !Cu(cuEventRecord(m_ev[1], m_stream), "cuEventRecord")) {
			break;
		}
		CUresult r = kNotReady;
		for (int wait = 0; wait < 2000 && (r = cuEventQuery(m_ev[1])) == kNotReady; wait++) {
			Sleep(1);
		}
		float ms = 0;
		if (r != 0 || cuEventElapsedTime(&ms, m_ev[0], m_ev[1]) != 0) {
			break;
		}
		if (k > 0 && (least < 0 || ms < least)) {
			least = ms;
		}
	}
	CUcontext popped = nullptr;
	cuCtxPopCurrent(&popped);
	m_bHeld = false;   // the buffers hold no picture of the film
	Answered(least >= 0);
	return least;
}

CVfgGenerator::CUgraphicsResource CVfgGenerator::Registered(ID3D11Texture2D* pTexture)
{
	const auto it = m_registered.find(pTexture);
	if (it != m_registered.end()) {
		return it->second;
	}
	CUgraphicsResource res = nullptr;
	if (!Cu(cuGraphicsD3D11RegisterResource(&res, pTexture, 0), "cuGraphicsD3D11RegisterResource")) {
		return nullptr;
	}
	m_registered[pTexture] = res;
	return res;
}

bool CVfgGenerator::Make(ID3D11DeviceContext* pContext, ID3D11Texture2D* pBefore, ID3D11Texture2D* pNow, const bool bNewPair,
	const bool bShotChange, const float t, ID3D11Texture2D* pOut, const unsigned multiplier, const unsigned index, const bool bFollows)
{
	const bool bIndexed = multiplier >= 2 && index >= 1 && index < multiplier;
	if (!m_effect || !pBefore || !pNow || !pOut || !(bIndexed || (t > 0.0f && t < 1.0f))) {
		return false;
	}
	// What Direct3D 11 was asked to do with the textures goes to the GPU first: the map waits
	// for it there, and must find it submitted.
	pContext->Flush();
	if (!Cu(cuCtxPushCurrent(m_ctx), "cuCtxPushCurrent")) {
		return false;
	}
	CUgraphicsResource res[3] = { Registered(pBefore), Registered(pNow), Registered(pOut) };
	bool ok = res[0] && res[1] && res[2] && Cu(cuGraphicsMapResources(3, res, m_stream), "cuGraphicsMapResources");
	const bool bMapped = ok;
	CUarray arrays[3] = {};
	for (int i = 0; i < 3 && ok; i++) {
		ok = Cu(cuGraphicsSubResourceGetMappedArray(&arrays[i], res[i], 0, 0), "cuGraphicsSubResourceGetMappedArray");
	}
	const auto Copy = [&](CUarray from, CUdeviceptr fromBuf, CUarray to, CUdeviceptr toBuf, const char* what) {
		CUDA_MEMCPY2D c = {};
		c.srcMemoryType = from ? kMemArray : kMemDevice;
		c.srcArray = from;
		c.srcDevice = fromBuf;
		c.srcPitch = 4 * (size_t)m_w;
		c.dstMemoryType = to ? kMemArray : kMemDevice;
		c.dstArray = to;
		c.dstDevice = toBuf;
		c.dstPitch = 4 * (size_t)m_w;
		c.WidthInBytes = 4 * (size_t)m_w;
		c.Height = m_h;
		return Cu(cuMemcpy2DAsync(&c, m_stream), what);
	};
	ok = ok && Cu(cuEventRecord(m_ev[2], m_stream), "cuEventRecord");
	if (ok && bNewPair) {
		// A pair after the last one: its picture before is the last one's now, in the effect's
		// buffer already, which becomes the picture before, and only the picture now is copied,
		// into the other -- 0.14 ms of the 0.28 two copies took at 3840x1600 (--tfgport).
		if (bFollows && m_bHeld) {
			m_before = 1 - m_before;
			ok = Copy(arrays[1], 0, nullptr, m_buf[1 - m_before], "cuMemcpy2DAsync now");
		} else {
			ok = Copy(arrays[0], 0, nullptr, m_buf[m_before], "cuMemcpy2DAsync before")
				&& Copy(arrays[1], 0, nullptr, m_buf[1 - m_before], "cuMemcpy2DAsync now");
		}
		ok = ok && Cv(vfxSetImage(m_effect, "SrcImage0", m_image[m_before]), "SrcImage0")
			&& Cv(vfxSetImage(m_effect, "SrcImage1", m_image[1 - m_before]), "SrcImage1");
		m_bHeld = ok;
	}
	// The instant itself, with no multiplier: any t, not only a fraction of a few.
	ok = ok && Cu(cuEventRecord(m_ev[0], m_stream), "cuEventRecord")
		&& (bIndexed ? Cv(vfxSetU32(m_effect, "FrameMultiplier", multiplier), "FrameMultiplier") && Cv(vfxSetU32(m_effect, "FrameIndex", index), "FrameIndex")
			: Cv(vfxSetU32(m_effect, "FrameMultiplier", 0), "FrameMultiplier") && Cv(vfxSetF32(m_effect, "Timestep", t), "Timestep"))
		&& Cv(vfxSetU32(m_effect, "ShotChange", bShotChange ? 1u : 0u), "ShotChange")
		&& Cv(MissForTest() ? -1999 : vfxRun(m_effect, 1), "NvVFX_Run")
		&& Cu(cuEventRecord(m_ev[1], m_stream), "cuEventRecord")
		&& Copy(nullptr, m_buf[2], arrays[2], 0, "cuMemcpy2DAsync made")
		&& Cu(cuEventRecord(m_ev[3], m_stream), "cuEventRecord");
	if (bMapped) {
		// Given back whatever came before; and what failed first is what is told.
		const CUresult unmapped = cuGraphicsUnmapResources(3, res, m_stream);
		ok = ok && Cu(unmapped, "cuGraphicsUnmapResources");
	}
	CUcontext popped = nullptr;
	cuCtxPopCurrent(&popped);
	m_bTimed = ok;
	return ok;
}

double CVfgGenerator::ReadMs()
{
	if (!m_bTimed || !m_ctx) {
		return -1;
	}
	cuCtxPushCurrent(m_ctx);
	double ms = -1;
	const CUresult r = cuEventQuery(m_ev[3]);
	if (r != kNotReady) {
		float elapsed = 0, all = 0;
		if (r == 0 && cuEventElapsedTime(&elapsed, m_ev[0], m_ev[1]) == 0) {
			ms = elapsed;
		}
		m_lastAllMs = r == 0 && cuEventElapsedTime(&all, m_ev[2], m_ev[3]) == 0 ? all : -1.0;
		m_bTimed = false;
	}
	CUcontext popped = nullptr;
	cuCtxPopCurrent(&popped);
	return ms;
}
