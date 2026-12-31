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
#include <algorithm>
#include <format>
#include <dxgi1_4.h>
#include <DirectML.h>
#include "../../Helper.h"
#include "../../DLSS/NgxRuntime.h"
#include "../../resource.h"
#include "RifeGenerator.h"
#include "ort/dml_provider_factory.h"

// x64 only, as ONNX Runtime's DirectML build is: the 32-bit filter, which Windows 7 loads, imports
// nothing of Direct3D 12 (Init stops there before anything of it is asked for).
#ifdef _WIN64
#pragma comment(lib, "d3d12.lib")
#endif

namespace {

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

bool Exists(const std::wstring& path)
{
	return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// What the passes are given: the pictures' size, theirs at the network, the network's, and what
// to write.
struct PackConstants {
	UINT w, h, wn, hn, wp, hp;
	float t;
	UINT half, parts, pad[3];
};
struct UnpackConstants {
	UINT w, h, wn, hn, wp, hp;
	UINT half, pad;
};
constexpr UINT kPackPictures = 1, kPackT = 2, kPackGrid = 4;
constexpr int kWarmRuns = 3;   // the first builds the kernels; the least of the two after is its time
constexpr UINT kMultiple = 64;   // RIFE 4.26's first block looks at the picture reduced by 16, then by 4 again
constexpr UINT kOutPlanes = 5;   // the flow to each picture, x and y, and the mask

// TensorRT for RTX as NVIDIA's package onnxruntime-ep-nv-tensorrt-rtx holds it: a folder of that
// name, the plugin with TensorRT-RTX's own DLLs and the CUDA runtime beside it.
constexpr wchar_t kTrtFolder[] = L"onnxruntime_ep_nv_tensorrt_rtx";
constexpr wchar_t kTrtPlugin[] = L"onnxruntime_providers_nv_tensorrt_rtx.dll";
constexpr char kTrtEp[] = "NvTensorRTRTXExecutionProvider";

// ONNX Runtime has one environment a process, which it counts the holders of. The last one's
// ReleaseEnv only puts it out of sight under ONNX Runtime's lock and destroys it after, and a
// CreateEnv from another thread meanwhile is refused ("Only one instance of LoggingManager...").
// A generator let go of ends on its own thread while the next one starts on another, and with
// TensorRT, whose plugin leaves with the environment, that end is long enough to be met: one switch
// in ten from RIFE's pictures to its motion left RIFE out. So one is made or let go of at a time.
std::mutex g_envLock;

} // namespace

// MPCVR_RIFE_DIR, for the measuring tools, names a folder of its own; then the folder RIFE beside
// the filter.
std::wstring CRifeGenerator::FindRuntime()
{
	for (const std::wstring& dir : { Environment(L"MPCVR_RIFE_DIR"), NgxRuntime::ModuleDir() + L"\\RIFE" }) {
		if (!dir.empty() && Exists(dir + L"\\onnxruntime.dll") && Exists(dir + L"\\DirectML.dll")) {
			return dir;
		}
	}
	return {};
}

std::wstring CRifeGenerator::FindTensorRT(const std::wstring& dir)
{
	for (const std::wstring& d : { Environment(L"MPCVR_RIFE_TRT_DIR"), dir.empty() ? std::wstring() : dir + L"\\" + kTrtFolder }) {
		if (!d.empty() && Exists(d + L"\\" + kTrtPlugin)) {
			return d;
		}
	}
	return {};
}

// RIFE 4.26 in half floats, which the RTX cards' tensor cores take, its end cut off: the picture
// is made from the flow and the mask by the unpack pass in 32-bit floats, where a coordinate in a
// half float would be to half a pixel near the edges of a picture 1920 wide.
const wchar_t* CRifeGenerator::ModelFile()
{
	return L"rife_v4.26_fp16_flow.onnx";
}

bool CRifeGenerator::Start(ID3D11Device* pDevice, const UINT w, const UINT h, const DXGI_FORMAT format,
	const std::wstring& dir, const std::wstring& modelDir)
{
	if (m_thread.joinable() || !pDevice) {
		return false;
	}
	{
		std::lock_guard lock(m_mutex);
		m_bStop = false;
		m_jobs.clear();
		m_status = L"loading its model";
	}
	m_bStopAsked.store(false);
	m_bFinished.store(false);
	m_state.store(Loading);
	m_thread = std::thread(&CRifeGenerator::Thread, this, CComPtr<ID3D11Device>(pDevice), w, h, format, dir, modelDir);
	return true;
}

std::wstring CRifeGenerator::Status() const
{
	std::lock_guard lock(m_mutex);
	return m_status;
}

void CRifeGenerator::Fail(const std::wstring& why)
{
	DLog(L"CRifeGenerator : {}", why);
	std::lock_guard lock(m_mutex);
	m_status = why;
}

bool CRifeGenerator::OrtOk(OrtStatus* status, const char* what)
{
	if (!status) {
		return true;
	}
	Fail(std::format(L"ONNX Runtime {}: {}", (const wchar_t*)CA2W(what), (const wchar_t*)CA2W(m_api->GetErrorMessage(status))));
	m_api->ReleaseStatus(status);
	return false;
}

// The thread: everything made, the model warmed up, then the jobs as they come, until Release.
// ONNX Runtime is used on this thread alone.
void CRifeGenerator::Thread(CComPtr<ID3D11Device> pDevice, const UINT w, const UINT h, const DXGI_FORMAT format,
	std::wstring dir, std::wstring modelDir)
{
	if (!Init(pDevice, w, h, format, dir, modelDir.empty() ? dir : modelDir)) {
		ReleaseSession();
		ReleaseD3D12();
		m_state.store(Failed);
		m_bFinished.store(true);
		return;
	}
	m_state.store(Ready);
	for (;;) {
		Job job;
		{
			std::unique_lock lock(m_mutex);
			m_wake.wait(lock, [this] { return m_bStop || !m_jobs.empty(); });
			if (m_bStop) {
				break;
			}
			job = m_jobs.front();
			m_jobs.pop_front();
		}
		if (job.bDropped) {
			m_pQueue->Signal(m_pFenceDown12, job.id);   // in order: what reads the fence sees it done
			continue;
		}
		Run(job, false);
	}
	// Nothing left on the GPU before anything goes: a wait on the renderer's fence released
	// whatever the renderer signals or not, the queue's last work waited for.
	if (m_pFenceUp12) {
		m_pFenceUp12->Signal(UINT64_MAX >> 1);
	}
	if (m_pQueue && m_pFenceDown12 && m_hEvent) {
		const UINT64 last = m_pFenceDown12->GetCompletedValue() + kRing + 1;
		if (SUCCEEDED(m_pQueue->Signal(m_pFenceDown12, last)) && SUCCEEDED(m_pFenceDown12->SetEventOnCompletion(last, m_hEvent))) {
			WaitForSingleObject(m_hEvent, 2000);
		}
	}
	ReleaseSession();
	m_bFinished.store(true);
}

void CRifeGenerator::Stop()
{
	m_bStopAsked.store(true);
	{
		std::lock_guard lock(m_mutex);
		m_bStop = true;
	}
	m_wake.notify_all();
}

void CRifeGenerator::Release()
{
	if (m_thread.joinable()) {
		Stop();
		m_thread.join();
	}
	ReleaseSession();
	ReleaseD3D12();
	for (auto& t : m_slot) {
		t.Release();
	}
	for (auto& t : m_out) {
		t.Release();
	}
	std::fill(std::begin(m_slotPicture), std::end(m_slotPicture), 0);
	std::fill(std::begin(m_slotJob), std::end(m_slotJob), 0);
	std::fill(std::begin(m_outJob), std::end(m_outJob), 0);
	for (auto& job : m_ringJob) {
		job.store(0);
	}
	m_pFenceUp11.Release();
	m_pFenceDown11.Release();
	m_pDev11.Release();
	m_pairBefore = m_pairAfter = -1;
	m_up = m_pairUp = 0;
	m_nextJob = 0;
	m_timedUpTo = 0;
	m_timesCount = m_timesNext = 0;
	m_jobsOk.store(0);
	m_warmMs.store(-1.0);
	m_readySec.store(-1.0);
	m_state.store(None);
	std::lock_guard lock(m_mutex);
	m_jobs.clear();
	m_status.clear();
	m_trtWhy.clear();
}

bool CRifeGenerator::Init(ID3D11Device* pDevice, const UINT w, const UINT h, const DXGI_FORMAT format,
	const std::wstring& dir, const std::wstring& modelDir)
{
#ifndef _WIN64
	UNREFERENCED_PARAMETER(pDevice); UNREFERENCED_PARAMETER(w); UNREFERENCED_PARAMETER(h);
	UNREFERENCED_PARAMETER(format); UNREFERENCED_PARAMETER(dir); UNREFERENCED_PARAMETER(modelDir);
	Fail(L"64-bit only");
	return false;
#else
	if (format != DXGI_FORMAT_B8G8R8A8_UNORM && format != DXGI_FORMAT_R8G8B8A8_UNORM && format != DXGI_FORMAT_R10G10B10A2_UNORM) {
		Fail(std::format(L"no pictures in format {}", (int)format));
		return false;
	}
	if (dir.empty()) {
		Fail(L"no RIFE folder beside the filter");
		return false;
	}
	const std::wstring model = modelDir + L"\\" + ModelFile();
	if (!Exists(model)) {
		Fail(std::format(L"no {} in its folder", ModelFile()));
		return false;
	}
	const ULONGLONG started = GetTickCount64();
	m_w = w;
	m_h = h;
	const UINT by = (HalfSize(w, h) ? 2 : 1) * (m_bMotion ? 2 : 1);
	m_Wn = (w + by - 1) / by;
	m_Hn = (h + by - 1) / by;
	m_Wp = (m_Wn + kMultiple - 1) / kMultiple * kMultiple;
	m_Hp = (m_Hn + kMultiple - 1) / kMultiple * kMultiple;
	m_format = format;
	const auto stopped = [this] {
		if (m_bStopAsked.load()) {
			Fail(L"stopped");
			return true;
		}
		return false;
	};
	if (!LoadRuntime(dir) || !CreateD3D12(pDevice) || !CreatePasses() || stopped()) {
		return false;
	}
	for (int s = 0; s < kSlots; s++) {
		if (!Shared(m_slot[s], format, m_w, m_h, Tex2D_DefaultShaderRTargetShared, m_slot12[s], L"a picture's copy")) {
			return false;
		}
		D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
		srv.Format = format;
		srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		srv.Texture2D.MipLevels = 1;
		D3D12_CPU_DESCRIPTOR_HANDLE cpu = m_pHeap->GetCPUDescriptorHandleForHeapStart();
		cpu.ptr += (SIZE_T)s * m_heapStep;
		m_pDev12->CreateShaderResourceView(m_slot12[s], &srv, cpu);
	}
	// TensorRT where its folder is there; DirectML where it is not, or where TensorRT cannot run,
	// which the status says.
	const std::wstring engine = Environment(L"MPCVR_RIFE_ENGINE");
	const std::wstring trt = engine == L"dml" ? std::wstring() : FindTensorRT(dir);
	bool bSession = false;
	if (!trt.empty()) {
		bSession = CreateSession(model, trt);
		if (!bSession) {
			const std::wstring why = Status();
			ReleaseSession();
			std::lock_guard lock(m_mutex);
			m_trtWhy = why;
		}
	}
	if (engine == L"trt" && !bSession) {
		Fail(trt.empty() ? std::wstring(L"TensorRT asked for, its folder not found") : L"TensorRT asked for: " + TensorRTWhy());
		return false;
	}
	if ((!bSession && !CreateSession(model, {})) || stopped()) {
		return false;
	}

	// Warmed up on whatever the copies hold: the first run at a size builds DirectML's kernels.
	double best = -1.0;
	for (int i = 1; i <= kWarmRuns; i++) {
		Job job;
		job.id = i;
		job.before = 0;
		job.after = 1;
		job.out = 0;
		if (!Run(job, true) || stopped()) {
			return false;
		}
		const UINT64 t0 = m_pTimes[2 * (i % kRing)], t1 = m_pTimes[2 * (i % kRing) + 1];
		if (i > 1 && m_tsFrequency && t1 > t0) {
			const double ms = (double)(t1 - t0) * 1000.0 / (double)m_tsFrequency;
			best = best < 0 ? ms : std::min(best, ms);
		}
	}
	m_nextJob = kWarmRuns;
	m_timedUpTo = kWarmRuns;
	m_jobsOk.store(0);
	m_warmMs.store(best);
	m_readySec.store((GetTickCount64() - started) / 1000.0);
	{
		std::lock_guard lock(m_mutex);
		m_status = m_trtWhy.empty() ? m_modelName : m_modelName + L" (TensorRT: " + m_trtWhy + L")";
	}
	return true;
#endif
}

bool CRifeGenerator::LoadRuntime(const std::wstring& dir)
{
	// DirectML first: ONNX Runtime asks for it by name on its first use, and a module of that name
	// already loaded is taken, where System32's, older, would be otherwise. Their own folder first
	// for what each needs (the C++ runtime).
	constexpr DWORD flags = LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS;
	if (!m_hDml) {
		m_hDml = LoadLibraryExW((dir + L"\\DirectML.dll").c_str(), nullptr, flags);
		if (!m_hDml) {
			Fail(std::format(L"DirectML.dll not loaded from the RIFE folder (error {})", GetLastError()));
			return false;
		}
	}
	if (!m_hOrt) {
		m_hOrt = LoadLibraryExW((dir + L"\\onnxruntime.dll").c_str(), nullptr, flags);
		if (!m_hOrt) {
			Fail(std::format(L"onnxruntime.dll not loaded from the RIFE folder (error {})", GetLastError()));
			return false;
		}
	}
	const auto getApiBase = reinterpret_cast<decltype(&OrtGetApiBase)>(GetProcAddress(m_hOrt, "OrtGetApiBase"));
	const OrtApiBase* base = getApiBase ? getApiBase() : nullptr;
	m_api = base ? base->GetApi(ORT_API_VERSION) : nullptr;
	if (!m_api) {
		Fail(std::format(L"onnxruntime.dll {} is older than the 1.{} the filter is built for",
			base ? (const wchar_t*)CA2W(base->GetVersionString()) : L"?", ORT_API_VERSION));
		return false;
	}
	return OrtOk(m_api->GetExecutionProviderApi("DML", ORT_API_VERSION, reinterpret_cast<const void**>(&m_dmlApi)), "DirectML provider");
}

// A device of its own on the renderer's GPU, matched by LUID (a shared handle does not cross
// adapters), a compute queue, and the two fences: up, signalled by Direct3D 11 once a pair is
// copied for it; down, signalled here as each job is done.
bool CRifeGenerator::CreateD3D12(ID3D11Device* pDevice)
{
#ifndef _WIN64
	UNREFERENCED_PARAMETER(pDevice);
	return false;
#else
	if (FAILED(pDevice->QueryInterface(IID_PPV_ARGS(&m_pDev11)))) {
		Fail(L"no ID3D11Device5 (Windows 10 1703 and later)");
		return false;
	}
	CComPtr<IDXGIDevice> pDXGIDevice;
	CComPtr<IDXGIAdapter> pAdapter;
	CComPtr<IDXGIFactory4> pFactory;
	CComPtr<IDXGIAdapter1> pAdapter1;
	DXGI_ADAPTER_DESC desc = {};
	if (FAILED(pDevice->QueryInterface(IID_PPV_ARGS(&pDXGIDevice))) || FAILED(pDXGIDevice->GetAdapter(&pAdapter))
			|| FAILED(pAdapter->GetDesc(&desc)) || FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&pFactory)))
			|| FAILED(pFactory->EnumAdapterByLuid(desc.AdapterLuid, IID_PPV_ARGS(&pAdapter1)))) {
		Fail(L"the renderer's adapter not found for Direct3D 12");
		return false;
	}
	HRESULT hr = D3D12CreateDevice(pAdapter1, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_pDev12));
	if (FAILED(hr)) {
		Fail(std::format(L"D3D12CreateDevice failed ({})", HR2Str(hr)));
		return false;
	}
	D3D12_COMMAND_QUEUE_DESC qd = {};
	qd.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
	if (FAILED(m_pDev12->CreateCommandQueue(&qd, IID_PPV_ARGS(&m_pQueue)))) {
		Fail(L"no Direct3D 12 compute queue");
		return false;
	}
	for (int r = 0; r < kRing; r++) {
		if (FAILED(m_pDev12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COMPUTE, IID_PPV_ARGS(&m_pAllocPack[r])))
				|| FAILED(m_pDev12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COMPUTE, IID_PPV_ARGS(&m_pAllocUnpack[r])))) {
			Fail(L"no Direct3D 12 command allocators");
			return false;
		}
	}
	if (FAILED(m_pDev12->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COMPUTE, m_pAllocPack[0], nullptr, IID_PPV_ARGS(&m_pListPack)))
			|| FAILED(m_pDev12->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COMPUTE, m_pAllocUnpack[0], nullptr, IID_PPV_ARGS(&m_pListUnpack)))) {
		Fail(L"no Direct3D 12 command lists");
		return false;
	}
	m_pListPack->Close();
	m_pListUnpack->Close();

	// Each job's GPU time, from before the first pass to after the second.
	const D3D12_QUERY_HEAP_DESC qh = { D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2 * kRing, 0 };
	const D3D12_HEAP_PROPERTIES readback = { D3D12_HEAP_TYPE_READBACK };
	D3D12_RESOURCE_DESC rd = {};
	rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
	rd.Width = 2 * kRing * sizeof(UINT64);
	rd.Height = 1;
	rd.DepthOrArraySize = 1;
	rd.MipLevels = 1;
	rd.SampleDesc.Count = 1;
	rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
	void* pTimes = nullptr;
	if (FAILED(m_pQueue->GetTimestampFrequency(&m_tsFrequency)) || FAILED(m_pDev12->CreateQueryHeap(&qh, IID_PPV_ARGS(&m_pTimestamps)))
			|| FAILED(m_pDev12->CreateCommittedResource(&readback, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
				IID_PPV_ARGS(&m_pTimesBack)))
			|| FAILED(m_pTimesBack->Map(0, nullptr, &pTimes))) {
		Fail(L"no timestamps on the Direct3D 12 queue");
		return false;
	}
	m_pTimes = static_cast<const UINT64*>(pTimes);

	HANDLE hUp = nullptr, hDown = nullptr;
	if (FAILED(m_pDev11->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&m_pFenceUp11)))
			|| FAILED(m_pFenceUp11->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &hUp)) || !hUp) {
		Fail(L"the Direct3D 11 fence not shared");
		return false;
	}
	hr = m_pDev12->OpenSharedHandle(hUp, IID_PPV_ARGS(&m_pFenceUp12));
	CloseHandle(hUp);
	if (FAILED(hr) || FAILED(m_pDev12->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&m_pFenceDown12)))
			|| FAILED(m_pDev12->CreateSharedHandle(m_pFenceDown12, nullptr, GENERIC_ALL, nullptr, &hDown)) || !hDown) {
		Fail(L"the Direct3D 12 fences not shared");
		return false;
	}
	hr = m_pDev11->OpenSharedFence(hDown, IID_PPV_ARGS(&m_pFenceDown11));
	CloseHandle(hDown);
	if (FAILED(hr)) {
		Fail(std::format(L"OpenSharedFence failed ({})", HR2Str(hr)));
		return false;
	}
	m_hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

	// DirectML's device on it, for ONNX Runtime.
	using CreateFn = HRESULT(WINAPI*)(ID3D12Device*, DML_CREATE_DEVICE_FLAGS, REFIID, void**);
	const auto create = reinterpret_cast<CreateFn>(GetProcAddress(m_hDml, "DMLCreateDevice"));
	CComPtr<IDMLDevice> pDml;
	hr = create ? create(m_pDev12, DML_CREATE_DEVICE_FLAG_NONE, IID_PPV_ARGS(&pDml)) : E_NOINTERFACE;
	if (FAILED(hr)) {
		Fail(std::format(L"DirectML's device not made ({})", HR2Str(hr)));
		return false;
	}
	m_pDml = pDml.p;
	return m_hEvent != nullptr;
#endif
}

// The two passes: a root signature each, their constants, what they read and write.
bool CRifeGenerator::CreatePasses()
{
#ifndef _WIN64
	return false;
#else
	// Bilinear and clamped: the pictures halved for the network, and sampled where the flow points.
	D3D12_STATIC_SAMPLER_DESC linear = {};
	linear.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
	linear.AddressU = linear.AddressV = linear.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
	linear.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
	linear.MaxLOD = D3D12_FLOAT32_MAX;
	linear.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
	const auto make = [&](const D3D12_ROOT_PARAMETER* params, UINT count, UINT resid,
			CComPtr<ID3D12RootSignature>& root, CComPtr<ID3D12PipelineState>& pso) {
		D3D12_ROOT_SIGNATURE_DESC rs = {};
		rs.NumParameters = count;
		rs.pParameters = params;
		rs.NumStaticSamplers = 1;
		rs.pStaticSamplers = &linear;
		CComPtr<ID3DBlob> pBlob, pError;
		LPVOID data = nullptr;
		DWORD size = 0;
		if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &pBlob, &pError))
				|| FAILED(m_pDev12->CreateRootSignature(0, pBlob->GetBufferPointer(), pBlob->GetBufferSize(), IID_PPV_ARGS(&root)))
				|| FAILED(GetDataFromResource(data, size, resid))) {
			return false;
		}
		D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {};
		pd.pRootSignature = root;
		pd.CS = { data, size };
		return SUCCEEDED(m_pDev12->CreateComputePipelineState(&pd, IID_PPV_ARGS(&pso)));
	};

	const D3D12_DESCRIPTOR_RANGE t0 = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0 };
	const D3D12_DESCRIPTOR_RANGE t1 = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, 0 };
	const D3D12_DESCRIPTOR_RANGE u0 = { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0 };
	D3D12_ROOT_PARAMETER pack[4] = {};
	pack[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
	pack[0].Constants = { 0, 0, sizeof(PackConstants) / 4 };
	pack[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	pack[1].DescriptorTable = { 1, &t0 };
	pack[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	pack[2].DescriptorTable = { 1, &t1 };
	pack[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
	pack[3].Descriptor = { 0, 0 };
	D3D12_ROOT_PARAMETER unpack[5] = {};
	unpack[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
	unpack[0].Constants = { 0, 0, sizeof(UnpackConstants) / 4 };
	unpack[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
	unpack[1].Descriptor = { 1, 0 };
	unpack[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	unpack[2].DescriptorTable = { 1, &u0 };
	unpack[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	unpack[3].DescriptorTable = { 1, &t0 };
	unpack[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	unpack[4].DescriptorTable = { 1, &t1 };
	for (auto* p : { &pack[0], &pack[1], &pack[2], &pack[3], &unpack[0], &unpack[1], &unpack[2], &unpack[3], &unpack[4] }) {
		p->ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
	}
	if (!make(pack, (UINT)std::size(pack), IDF_CS_12_RIFE_PACK, m_pPackRoot, m_pPack)
			|| !make(unpack, (UINT)std::size(unpack), m_bMotion ? IDF_CS_12_RIFE_MOTION : IDF_CS_12_RIFE_UNPACK, m_pUnpackRoot, m_pUnpack)) {
		Fail(L"its Direct3D 12 passes not made");
		return false;
	}
	const D3D12_DESCRIPTOR_HEAP_DESC hd = { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kSlots + kOutputs, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
	if (FAILED(m_pDev12->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&m_pHeap)))) {
		Fail(L"no Direct3D 12 descriptor heap");
		return false;
	}
	m_heapStep = m_pDev12->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	return true;
#endif
}

// A texture of the renderer's, the pictures' size, opened on the device here.
bool CRifeGenerator::Shared(Tex2D_t& tex, const DXGI_FORMAT format, const UINT width, const UINT height, const Tex2DType type, CComPtr<ID3D12Resource>& out12, const wchar_t* what)
{
	CComPtr<IDXGIResource1> pRes;
	HANDLE h = nullptr;
	HRESULT hr = tex.Create(m_pDev11, format, width, height, type);
	if (SUCCEEDED(hr) && SUCCEEDED(hr = tex.pTexture->QueryInterface(IID_PPV_ARGS(&pRes)))
			&& SUCCEEDED(hr = pRes->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &h))) {
		hr = m_pDev12->OpenSharedHandle(h, IID_PPV_ARGS(&out12));
		CloseHandle(h);
	}
	if (FAILED(hr)) {
		Fail(std::format(L"{} not shared with Direct3D 12 ({})", what, HR2Str(hr)));
		return false;
	}
	return true;
}

// The pictures it makes, in the format of EchoFG's: made as a job first needs one.
bool CRifeGenerator::EnsureOutput(const int out)
{
	if (m_out12[out]) {
		return true;
	}
	const DXGI_FORMAT format = m_bMotion ? DXGI_FORMAT_R16G16B16A16_FLOAT
		: m_format == DXGI_FORMAT_R10G10B10A2_UNORM ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
	Tex2D_t tex;
	CComPtr<ID3D12Resource> p12;
	if (!Shared(tex, format, m_bMotion ? m_Wn : m_w, m_bMotion ? 2 * m_Hn : m_h, Tex2D_DefaultShaderRTargetUAVShared, p12, L"a picture made")) {
		return false;
	}
	D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
	uav.Format = format;
	uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
	D3D12_CPU_DESCRIPTOR_HANDLE cpu = m_pHeap->GetCPUDescriptorHandleForHeapStart();
	cpu.ptr += (SIZE_T)(kSlots + out) * m_heapStep;
	m_pDev12->CreateUnorderedAccessView(p12, nullptr, &uav, cpu);
	std::lock_guard lock(m_mutex);
	m_out[out].pTexture = tex.pTexture;
	m_out[out].pShaderResource = tex.pShaderResource;
	m_out[out].desc = tex.desc;
	m_out[out].type = tex.type;
	m_out12[out] = p12;
	return true;
}

// NVIDIA's plugin registered with ONNX Runtime, on the renderer's GPU, with the importer through
// which ONNX Runtime's interop shares the buffers of the device here with it.
bool CRifeGenerator::AddTensorRT(OrtSessionOptions* so, const std::wstring& trtDir)
{
	const std::wstring plugin = trtDir + L"\\" + kTrtPlugin;
	// Loaded here first, its own folder searched for what it needs (TensorRT-RTX, the CUDA
	// runtime): ONNX Runtime, loading it by the same path, takes this one.
	if (!m_hTrt) {
		m_hTrt = LoadLibraryExW(plugin.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
		if (!m_hTrt) {
			Fail(std::format(L"{} not loaded (error {})", kTrtPlugin, GetLastError()));
			return false;
		}
	}
	// Registered with the environment, which lives as long as the session: a second generator of
	// the process finds it registered. The plugin names its devices' provider as it is registered.
	if (OrtStatus* status = m_api->RegisterExecutionProviderLibrary(m_env, kTrtEp, plugin.c_str())) {
		if (!strstr(m_api->GetErrorMessage(status), "already")) {
			return OrtOk(status, "TensorRT's plugin");
		}
		m_api->ReleaseStatus(status);
	}
	const OrtEpDevice* const* devices = nullptr;
	size_t count = 0;
	if (!OrtOk(m_api->GetEpDevices(m_env, &devices, &count), "its devices")) {
		return false;
	}
	// The renderer's adapter, by the LUID ONNX Runtime gives each, where it gives it.
	const LUID luid = m_pDev12->GetAdapterLuid();
	const uint64_t want = ((uint64_t)(uint32_t)luid.HighPart << 32) | luid.LowPart;
	int theirs = 0;
	std::string seen;
	m_epDevice = nullptr;
	for (size_t i = 0; i < count; i++) {
		if (strcmp(m_api->EpDevice_EpName(devices[i]), kTrtEp)) {
			continue;
		}
		theirs++;
		const OrtKeyValuePairs* meta = m_api->HardwareDevice_Metadata(m_api->EpDevice_Device(devices[i]));
		const char* value = meta ? m_api->GetKeyValue(meta, "LUID") : nullptr;
		seen += std::format("{}{}", seen.empty() ? "" : ", ", value ? value : "no LUID");
		if (value ? _strtoui64(value, nullptr, 10) == want : !m_epDevice) {
			m_epDevice = devices[i];
		}
	}
	if (!m_epDevice) {
		Fail(theirs ? std::format(L"none of TensorRT's GPUs the renderer's ({}; LUID {})", (const wchar_t*)CA2W(seen.c_str()), want)
			: std::wstring(L"TensorRT for RTX found no GPU it runs on (RTX 30 and later)"));
		return false;
	}
	m_interop = m_api->GetInteropApi();
	bool bMemory = false;
	if (!m_interop || !OrtOk(m_interop->CreateExternalResourceImporterForDevice(m_epDevice, &m_importer), "its interop")
			|| !m_importer
			|| !OrtOk(m_interop->CanImportMemory(m_importer, ORT_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE, &bMemory), "its interop")
			|| !bMemory) {
		Fail(L"TensorRT's plugin shares no Direct3D 12 buffers");
		return false;
	}
	return OrtOk(m_api->SessionOptionsAppendExecutionProvider_V2(so, m_env, &m_epDevice, 1, nullptr, nullptr, 0), "TensorRT on the GPU");
}

// A buffer of the device here given to TensorRT as a tensor of the shape: the memory itself, no copy.
bool CRifeGenerator::ShareWithTensorRT(ID3D12Resource* pBuffer, const int64_t* shape, const int type,
	OrtExternalMemoryHandle*& mem, OrtValue*& value, const char* what)
{
	HANDLE h = nullptr;
	const HRESULT hr = m_pDev12->CreateSharedHandle(pBuffer, nullptr, GENERIC_ALL, nullptr, &h);
	if (FAILED(hr) || !h) {
		Fail(std::format(L"{} not shared with TensorRT ({})", (const wchar_t*)CA2W(what), HR2Str(hr)));
		return false;
	}
	// The size of the allocation, which CUDA takes, not of what is used in it.
	const D3D12_RESOURCE_DESC rd = pBuffer->GetDesc();
	OrtExternalMemoryDescriptor md = {};
	md.version = ORT_API_VERSION;
	md.handle_type = ORT_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE;
	md.native_handle = h;
	md.size_bytes = (size_t)m_pDev12->GetResourceAllocationInfo(0, 1, &rd).SizeInBytes;
	bool ok = OrtOk(m_interop->ImportMemory(m_importer, &md, &mem), what);
	CloseHandle(h);
	if (ok) {
		OrtExternalTensorDescriptor td = {};
		td.version = ORT_API_VERSION;
		td.element_type = (ONNXTensorElementDataType)type;
		td.shape = shape;
		td.rank = 4;
		ok = OrtOk(m_interop->CreateTensorFromMemory(m_importer, mem, &td, &value), what);
	}
	return ok;
}

// The session for this size, on TensorRT where trtDir names its folder, else on DirectML: both
// build the network for the size known as the session is made (rife_convert.py names it). Its
// input and output are buffers of the device here, which the passes write and read.
bool CRifeGenerator::CreateSession(const std::wstring& modelPath, const std::wstring& trtDir)
{
	m_bTrt = !trtDir.empty();
	{
		std::lock_guard lock(g_envLock);
		if (!OrtOk(m_api->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "mpcvr-rife", &m_env), "environment")) {
			return false;
		}
	}
	OrtSessionOptions* so = nullptr;
	if (!OrtOk(m_api->CreateSessionOptions(&so), "session options")) {
		return false;
	}
	// One stream, no thread of ONNX Runtime's own.
	bool ok = OrtOk(m_api->SetSessionExecutionMode(so, ORT_SEQUENTIAL), "options")
		&& OrtOk(m_api->SetIntraOpNumThreads(so, 1), "options")
		&& OrtOk(m_api->AddFreeDimensionOverrideByName(so, "height", m_Hp), "options")
		&& OrtOk(m_api->AddFreeDimensionOverrideByName(so, "width", m_Wp), "options");
	if (ok && m_bTrt) {
		ok = AddTensorRT(so, trtDir);
	} else if (ok) {
		// DirectML wants ONNX Runtime's memory pattern planner off.
		CComPtr<IDMLDevice> pDml;
		m_pDml.QueryInterface(&pDml);
		ok = OrtOk(m_api->DisableMemPattern(so), "options")
			&& OrtOk(m_dmlApi->SessionOptionsAppendExecutionProvider_DML1(so, pDml, m_pQueue), "DirectML on the device");
	}
	ok = ok && OrtOk(m_api->CreateSession(m_env, modelPath.c_str(), so, &m_session), "the model");
	m_api->ReleaseSessionOptions(so);
	if (!ok) {
		return false;
	}
	const auto elementType = [this](bool bInput, ONNXTensorElementDataType& type) {
		OrtTypeInfo* info = nullptr;
		const OrtTensorTypeAndShapeInfo* tensor = nullptr;
		const bool ok = OrtOk(bInput ? m_api->SessionGetInputTypeInfo(m_session, 0, &info) : m_api->SessionGetOutputTypeInfo(m_session, 0, &info), "its types")
			&& OrtOk(m_api->CastTypeInfoToTensorInfo(info, &tensor), "its types")
			&& OrtOk(m_api->GetTensorElementType(tensor, &type), "its types");
		if (info) {
			m_api->ReleaseTypeInfo(info);
		}
		return ok;
	};
	ONNXTensorElementDataType inType = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED, outType = inType;
	if (!elementType(true, inType) || !elementType(false, outType)) {
		return false;
	}
	const auto known = [](ONNXTensorElementDataType t) {
		return t == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT || t == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16;
	};
	if (!known(inType) || !known(outType)) {
		Fail(L"a model with neither floats nor half floats at its input and output");
		return false;
	}
	m_bInHalf = inType == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16;
	m_bOutHalf = outType == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16;
	// The flow and the mask out, not a picture: a model of vs-mlrt's as it comes would be read wrong.
	{
		OrtTypeInfo* info = nullptr;
		const OrtTensorTypeAndShapeInfo* tensor = nullptr;
		size_t dims = 0;
		int64_t shape[4] = {};
		ok = OrtOk(m_api->SessionGetOutputTypeInfo(m_session, 0, &info), "its output")
			&& OrtOk(m_api->CastTypeInfoToTensorInfo(info, &tensor), "its output")
			&& OrtOk(m_api->GetDimensionsCount(tensor, &dims), "its output")
			&& dims == 4 && OrtOk(m_api->GetDimensions(tensor, shape, 4), "its output");
		if (info) {
			m_api->ReleaseTypeInfo(info);
		}
		if (!ok || shape[1] != kOutPlanes) {
			Fail(std::format(L"a model whose output is not the flow and the mask ({} planes; rife_convert.py --flow)", ok ? shape[1] : 0));
			return false;
		}
	}

	const UINT64 plane = (UINT64)m_Wp * m_Hp;
	const UINT64 inBytes = (m_bInHalf ? 2 : 4) * 11 * plane, outBytes = (m_bOutHalf ? 2 : 4) * kOutPlanes * plane;
	const D3D12_HEAP_PROPERTIES heap = { D3D12_HEAP_TYPE_DEFAULT };
	D3D12_RESOURCE_DESC rd = {};
	rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
	rd.Height = 1;
	rd.DepthOrArraySize = 1;
	rd.MipLevels = 1;
	rd.SampleDesc.Count = 1;
	rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
	rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
	rd.Width = inBytes;
	// Shared where TensorRT is to read and write them.
	const D3D12_HEAP_FLAGS heapFlags = m_bTrt ? D3D12_HEAP_FLAG_SHARED : D3D12_HEAP_FLAG_NONE;
	m_pIn.Release();
	m_pOut.Release();
	HRESULT hr = m_pDev12->CreateCommittedResource(&heap, heapFlags, &rd, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&m_pIn));
	rd.Width = outBytes;
	if (SUCCEEDED(hr)) {
		hr = m_pDev12->CreateCommittedResource(&heap, heapFlags, &rd, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&m_pOut));
	}
	if (FAILED(hr)) {
		Fail(std::format(L"no memory for the network's {:.0f} MB of input and output ({})", (inBytes + outBytes) / 1048576.0, HR2Str(hr)));
		return false;
	}
	const int64_t inShape[4] = { 1, 11, m_Hp, m_Wp }, outShape[4] = { 1, kOutPlanes, m_Hp, m_Wp };
	if (m_bTrt) {
		ok = ShareWithTensorRT(m_pIn, inShape, inType, m_inMem, m_inValue, "its input")
			&& ShareWithTensorRT(m_pOut, outShape, outType, m_outMem, m_outValue, "its output");
		if (ok && (FAILED(m_pDev12->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_pFenceNet12)))
				|| FAILED(m_pDev12->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_pFenceBack12))))) {
			Fail(L"no fences for TensorRT");
			ok = false;
		}
	} else {
		ok = OrtOk(m_api->CreateMemoryInfo("DML", OrtDeviceAllocator, 0, OrtMemTypeDefault, &m_memory), "memory")
			&& OrtOk(m_dmlApi->CreateGPUAllocationFromD3DResource(m_pIn, &m_inAlloc), "its input")
			&& OrtOk(m_dmlApi->CreateGPUAllocationFromD3DResource(m_pOut, &m_outAlloc), "its output")
			&& OrtOk(m_api->CreateTensorWithDataAsOrtValue(m_memory, m_inAlloc, (size_t)inBytes, inShape, 4, inType, &m_inValue), "its input")
			&& OrtOk(m_api->CreateTensorWithDataAsOrtValue(m_memory, m_outAlloc, (size_t)outBytes, outShape, 4, outType, &m_outValue), "its output");
	}
	ok = ok && OrtOk(m_api->CreateIoBinding(m_session, &m_binding), "binding")
		&& OrtOk(m_api->BindInput(m_binding, "input", m_inValue), "binding")
		&& OrtOk(m_api->BindOutput(m_binding, "output", m_outValue), "binding");
	if (!ok) {
		return false;
	}
	m_modelName = std::format(L"RIFE 4.26, {}, {}x{}{}, {}", m_bInHalf ? L"half floats" : L"floats", m_Wp, m_Hp,
		m_Wn == m_w && m_Hn == m_h ? L"" : m_w > 3 * m_Wn ? L" (a quarter of the size)" : L" (half the size)", m_bTrt ? L"TensorRT" : L"DirectML");
	m_packedBefore = m_packedAfter = -1;
	m_packedUp = 0;
	m_bGridPacked = false;
	return true;
}

// One picture: the pair and t into the network's input, the network, its output into the picture
// made, and the fence signalled with the job's number whatever came of it, the caller's context
// waiting for nothing that never comes. bTimed: waited for here, its time in m_pTimes.
bool CRifeGenerator::Run(const Job& job, const bool bTimed)
{
	const int r = (int)(job.id % kRing);
	// The allocators of the job kRing before, free once the GPU is done with it.
	if (job.id > kRing && m_pFenceDown12->GetCompletedValue() < job.id - kRing) {
		m_pFenceDown12->SetEventOnCompletion(job.id - kRing, m_hEvent);
		WaitForSingleObject(m_hEvent, 5000);
	}
	bool ok = EnsureOutput(job.out);
	if (ok) {
		const UINT parts = kPackT | (!m_bGridPacked ? kPackGrid : 0)
			| (job.before != m_packedBefore || job.after != m_packedAfter || job.up != m_packedUp ? kPackPictures : 0);
		const PackConstants pc = { m_w, m_h, m_Wn, m_Hn, m_Wp, m_Hp, job.t, m_bInHalf ? 1u : 0u, parts, {} };
		ok = SUCCEEDED(m_pAllocPack[r]->Reset()) && SUCCEEDED(m_pListPack->Reset(m_pAllocPack[r], m_pPack));
		if (ok) {
			ID3D12DescriptorHeap* heaps[] = { m_pHeap };
			const D3D12_GPU_DESCRIPTOR_HANDLE gpu = m_pHeap->GetGPUDescriptorHandleForHeapStart();
			D3D12_RESOURCE_BARRIER uav = {};
			uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
			uav.UAV.pResource = m_pIn;
			m_pListPack->ResourceBarrier(1, &uav);
			m_pListPack->SetDescriptorHeaps(1, heaps);
			m_pListPack->SetComputeRootSignature(m_pPackRoot);
			m_pListPack->EndQuery(m_pTimestamps, D3D12_QUERY_TYPE_TIMESTAMP, 2 * r);
			m_pListPack->SetComputeRoot32BitConstants(0, sizeof(pc) / 4, &pc, 0);
			m_pListPack->SetComputeRootDescriptorTable(1, { gpu.ptr + (UINT64)job.before * m_heapStep });
			m_pListPack->SetComputeRootDescriptorTable(2, { gpu.ptr + (UINT64)job.after * m_heapStep });
			m_pListPack->SetComputeRootUnorderedAccessView(3, m_pIn->GetGPUVirtualAddress());
			m_pListPack->Dispatch((m_Wp / 2 + 7) / 8, (m_Hp + 7) / 8, 1);
			ok = SUCCEEDED(m_pListPack->Close());
		}
		if (ok) {
			if (job.up) {
				m_pQueue->Wait(m_pFenceUp12, job.up);
			}
			ID3D12CommandList* lists[] = { m_pListPack };
			m_pQueue->ExecuteCommandLists(1, lists);
			m_packedBefore = job.before;
			m_packedAfter = job.after;
			m_packedUp = job.up;
			m_bGridPacked = true;
			if (m_bTrt) {
				// The input packed before TensorRT reads it, waited for on this thread, and its
				// output written once the run returns, which waits for its stream: the queue here
				// unpacks it then (Wait below). A wait put on the GPU through ONNX Runtime's
				// interop did not hold the plugin's own stream: the network read its input half
				// packed, the first picture of each pair and at 4K every one.
				ok = SUCCEEDED(m_pQueue->Signal(m_pFenceNet12, job.id))
					&& SUCCEEDED(m_pFenceNet12->SetEventOnCompletion(job.id, m_hEvent))
					&& WaitForSingleObject(m_hEvent, 5000) == WAIT_OBJECT_0
					&& OrtOk(m_api->RunWithBinding(m_session, nullptr, m_binding), "run")
					&& SUCCEEDED(m_pFenceBack12->Signal(job.id));
			} else {
				ok = OrtOk(m_api->RunWithBinding(m_session, nullptr, m_binding), "run");
			}
		}
	}
	if (ok) {
		const UnpackConstants uc = { m_w, m_h, m_Wn, m_Hn, m_Wp, m_Hp, m_bOutHalf ? 1u : 0u, 0 };
		ok = SUCCEEDED(m_pAllocUnpack[r]->Reset()) && SUCCEEDED(m_pListUnpack->Reset(m_pAllocUnpack[r], m_pUnpack));
		if (ok) {
			ID3D12DescriptorHeap* heaps[] = { m_pHeap };
			const D3D12_GPU_DESCRIPTOR_HANDLE gpu = m_pHeap->GetGPUDescriptorHandleForHeapStart();
			ID3D12Resource* pOut = m_out12[job.out];
			D3D12_RESOURCE_BARRIER b = {};
			b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
			b.Transition.pResource = pOut;
			b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			b.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
			b.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
			D3D12_RESOURCE_BARRIER uav = {};
			uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
			uav.UAV.pResource = m_pOut;
			m_pListUnpack->SetDescriptorHeaps(1, heaps);
			m_pListUnpack->SetComputeRootSignature(m_pUnpackRoot);
			m_pListUnpack->ResourceBarrier(1, &uav);
			m_pListUnpack->ResourceBarrier(1, &b);
			m_pListUnpack->SetComputeRoot32BitConstants(0, sizeof(uc) / 4, &uc, 0);
			m_pListUnpack->SetComputeRootUnorderedAccessView(1, m_pOut->GetGPUVirtualAddress());
			m_pListUnpack->SetComputeRootDescriptorTable(2, { gpu.ptr + (UINT64)(kSlots + job.out) * m_heapStep });
			m_pListUnpack->SetComputeRootDescriptorTable(3, { gpu.ptr + (UINT64)job.before * m_heapStep });
			m_pListUnpack->SetComputeRootDescriptorTable(4, { gpu.ptr + (UINT64)job.after * m_heapStep });
			m_pListUnpack->Dispatch(((m_bMotion ? m_Wn : m_w) + 7) / 8, ((m_bMotion ? 2 * m_Hn : m_h) + 7) / 8, 1);
			std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
			m_pListUnpack->ResourceBarrier(1, &b);
			m_pListUnpack->EndQuery(m_pTimestamps, D3D12_QUERY_TYPE_TIMESTAMP, 2 * r + 1);
			m_pListUnpack->ResolveQueryData(m_pTimestamps, D3D12_QUERY_TYPE_TIMESTAMP, 2 * r, 2, m_pTimesBack, 2 * r * sizeof(UINT64));
			ok = SUCCEEDED(m_pListUnpack->Close());
		}
		if (ok) {
			if (m_bTrt) {
				m_pQueue->Wait(m_pFenceBack12, job.id);
			}
			ID3D12CommandList* lists[] = { m_pListUnpack };
			m_pQueue->ExecuteCommandLists(1, lists);
		}
	}
	{
		std::lock_guard lock(m_mutex);
		m_outJob[job.out] = ok ? job.id : 0;
	}
	m_ringJob[r].store(ok ? job.id : 0);
	m_pQueue->Signal(m_pFenceDown12, job.id);
	if (ok) {
		m_jobsOk++;
	}
	if (bTimed) {
		if (FAILED(m_pFenceDown12->SetEventOnCompletion(job.id, m_hEvent)) || WaitForSingleObject(m_hEvent, 10000) != WAIT_OBJECT_0) {
			Fail(L"a picture not made in 10 s");
			return false;
		}
	}
	if (FAILED(m_pDev12->GetDeviceRemovedReason())) {
		Fail(std::format(L"the Direct3D 12 device removed ({})", HR2Str(m_pDev12->GetDeviceRemovedReason())));
		return false;
	}
	return ok;
}

bool CRifeGenerator::SetPair(ID3D11DeviceContext* pContext, ID3D11Texture2D* pBefore, const uint64_t before,
	ID3D11Texture2D* pAfter, const uint64_t after)
{
	m_pairBefore = m_pairAfter = -1;
	CComQIPtr<ID3D11DeviceContext4> pContext4(pContext);
	if (GetState() != Ready || !pContext4 || !before || !after) {
		return false;
	}
	const auto find = [this](uint64_t picture) {
		for (int s = 0; s < kSlots; s++) {
			if (m_slotPicture[s] == picture) {
				return s;
			}
		}
		return -1;
	};
	// A picture not there yet: where the oldest one was, of those no job the GPU has not done reads.
	const auto place = [&](uint64_t picture, ID3D11Texture2D* pTexture, int keep) {
		int best = -1;
		for (int s = 0; s < kSlots; s++) {
			if (s != keep && (!m_slotJob[s] || Done(m_slotJob[s])) && (best < 0 || m_slotPicture[s] < m_slotPicture[best])) {
				best = s;
			}
		}
		if (best >= 0) {
			pContext->CopyResource(m_slot[best].pTexture, pTexture);
			m_slotPicture[best] = picture;
			m_slotJob[best] = 0;
		}
		return best;
	};
	// The jobs of the pairs before that the thread has not begun are of no use now: dropped, their
	// numbers signalled in their turn.
	{
		std::lock_guard lock(m_mutex);
		for (Job& job : m_jobs) {
			job.bDropped = true;
		}
	}
	int b = find(before), a = find(after);
	if (b < 0 && (b = place(before, pBefore, a)) < 0) {
		return false;
	}
	if (a < 0 && (a = place(after, pAfter, b)) < 0) {
		return false;
	}
	// Signalled whatever was copied: the jobs then also wait for what the renderer did with the
	// pictures made before (composed, from the textures the jobs write into).
	if (FAILED(pContext4->Signal(m_pFenceUp11, ++m_up))) {
		return false;
	}
	m_pairBefore = b;
	m_pairAfter = a;
	m_pairUp = m_up;
	return true;
}

uint64_t CRifeGenerator::Submit(const float t, const int out)
{
	if (m_pairBefore < 0 || out < 0 || out >= kOutputs || GetState() != Ready) {
		return 0;
	}
	Job job;
	job.id = ++m_nextJob;
	job.before = m_pairBefore;
	job.after = m_pairAfter;
	job.up = m_pairUp;
	job.t = t;
	job.out = out;
	m_slotJob[job.before] = m_slotJob[job.after] = job.id;
	{
		std::lock_guard lock(m_mutex);
		m_jobs.push_back(job);
	}
	m_wake.notify_one();
	return job.id;
}

bool CRifeGenerator::Done(const uint64_t job) const
{
	return job && m_pFenceDown12 && m_pFenceDown12->GetCompletedValue() >= job;
}

Tex2D_t* CRifeGenerator::Output(ID3D11DeviceContext* pContext, const uint64_t job, const int out)
{
	if (out < 0 || out >= kOutputs || !Done(job)) {
		return nullptr;
	}
	{
		std::lock_guard lock(m_mutex);
		if (m_outJob[out] != job) {
			return nullptr;   // it failed, or another job wrote there since
		}
	}
	CComQIPtr<ID3D11DeviceContext4> pContext4(pContext);
	if (!pContext4 || FAILED(pContext4->Wait(m_pFenceDown11, job))) {
		return nullptr;
	}
	return &m_out[out];
}

void CRifeGenerator::ReadTimes()
{
	if (!m_pFenceDown12 || !m_pTimes || !m_tsFrequency) {
		return;
	}
	const uint64_t done = m_pFenceDown12->GetCompletedValue();
	if (done > m_nextJob) {
		return;   // the value the thread signals as it ends
	}
	for (uint64_t id = std::max(m_timedUpTo + 1, done > kRing ? done - kRing + 1 : 1); id <= done; id++) {
		const int r = (int)(id % kRing);
		const UINT64 t0 = m_pTimes[2 * r], t1 = m_pTimes[2 * r + 1];
		if (m_ringJob[r].load() == id && t1 > t0) {
			m_times[m_timesNext] = (float)std::min((double)(t1 - t0) * 1000.0 / (double)m_tsFrequency, 1000.0);
			m_timesNext = (m_timesNext + 1) % (int)std::size(m_times);
			m_timesCount = std::min(m_timesCount + 1, (int)std::size(m_times));
		}
	}
	m_timedUpTo = std::max(m_timedUpTo, done);
}

double CRifeGenerator::MadeMs() const
{
	if (m_timesCount <= 0) {
		return m_warmMs.load();
	}
	float sorted[std::size(m_times)];
	std::copy(m_times, m_times + m_timesCount, sorted);
	std::sort(sorted, sorted + m_timesCount);
	return sorted[m_timesCount / 2];
}

void CRifeGenerator::ReleaseSession()
{
	if (m_api) {
		if (m_binding) {
			m_api->ReleaseIoBinding(m_binding);
		}
		if (m_inValue) {
			m_api->ReleaseValue(m_inValue);
		}
		if (m_outValue) {
			m_api->ReleaseValue(m_outValue);
		}
		if (m_dmlApi) {
			if (m_inAlloc) {
				m_dmlApi->FreeGPUAllocation(m_inAlloc);
			}
			if (m_outAlloc) {
				m_dmlApi->FreeGPUAllocation(m_outAlloc);
			}
		}
		if (m_memory) {
			m_api->ReleaseMemoryInfo(m_memory);
		}
		// TensorRT's: the tensors above first, then the memory they were made of.
		if (m_interop) {
			m_interop->ReleaseExternalMemoryHandle(m_inMem);
			m_interop->ReleaseExternalMemoryHandle(m_outMem);
			m_interop->ReleaseExternalResourceImporter(m_importer);
		}
		if (m_session) {
			m_api->ReleaseSession(m_session);
		}
		// TensorRT's plugin stays registered with the environment, which unregisters it as it goes.
		if (m_env) {
			std::lock_guard lock(g_envLock);
			m_api->ReleaseEnv(m_env);
		}
	}
	m_binding = nullptr;
	m_inValue = m_outValue = nullptr;
	m_inAlloc = m_outAlloc = nullptr;
	m_memory = nullptr;
	m_inMem = m_outMem = nullptr;
	m_importer = nullptr;
	m_epDevice = nullptr;
	m_pFenceNet12.Release();
	m_pFenceBack12.Release();
	m_bTrt = false;
	m_session = nullptr;
	m_env = nullptr;
	// The DLLs stay: ONNX Runtime's threads, DirectML's and CUDA's do not all end with a session.
}

void CRifeGenerator::ReleaseD3D12()
{
	m_pIn.Release();
	m_pOut.Release();
	for (auto& p : m_slot12) {
		p.Release();
	}
	for (auto& p : m_out12) {
		p.Release();
	}
	m_pTimes = nullptr;
	if (m_pTimesBack) {
		m_pTimesBack->Unmap(0, nullptr);
	}
	m_pTimesBack.Release();
	m_pTimestamps.Release();
	m_pListPack.Release();
	m_pListUnpack.Release();
	for (int r = 0; r < kRing; r++) {
		m_pAllocPack[r].Release();
		m_pAllocUnpack[r].Release();
	}
	m_pHeap.Release();
	m_pPack.Release();
	m_pUnpack.Release();
	m_pPackRoot.Release();
	m_pUnpackRoot.Release();
	m_pDml.Release();
	m_pFenceUp12.Release();
	m_pFenceDown12.Release();
	m_pQueue.Release();
	m_pDev12.Release();
	if (m_hEvent) {
		CloseHandle(m_hEvent);
		m_hEvent = nullptr;
	}
	m_tsFrequency = 0;
}
