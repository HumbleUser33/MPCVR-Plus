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

#pragma once

#include <atlbase.h>
#include <d3d11_4.h>
#include <d3d12.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include "DX11Helper.h"

struct OrtApi;
struct OrtDmlApi;
struct OrtEnv;
struct OrtSession;
struct OrtMemoryInfo;
struct OrtValue;
struct OrtIoBinding;
struct OrtStatus;
struct OrtSessionOptions;
struct OrtEpDevice;
struct OrtInteropApi;
struct OrtExternalResourceImporter;
struct OrtExternalMemoryHandle;

// CRifeGenerator: RIFE (Practical-RIFE, hzwer, MIT), a network that makes the picture at any
// instant between two, as the vs-mlrt project exports it to ONNX, run by ONNX Runtime on
// DirectML. On the bench it made pictures as good as NVIDIA VFG's, and the best of all on a
// walker (tools/dlssnr_probe/FG_BENCH.md), for a time far beyond EchoFG's and VFG's: it is for
// GPUs well above the RTX 4060 it was measured on.
//
// Nothing of it is in the filter's own zip. Its runtime and its models are a folder RIFE beside
// the filter (MPCVR_RIFE_DIR names another): onnxruntime.dll and DirectML.dll, loaded by their
// full paths -- DirectML first, which ONNX Runtime loads on its first use by name only and would
// otherwise take from System32, older -- and the models rife_convert.py makes. x64 only, as
// ONNX Runtime's DirectML build is. Only ONNX Runtime's C interface is used, through the table
// OrtGetApiBase gives: nothing is linked in, and the filter loads where the folder is not.
//
// DirectML runs on Direct3D 12: a device of its own on the renderer's GPU (as DLSS 5 NR's,
// CDlssNR), two shared fences, and shared textures -- three for the pictures it reads, one for
// each picture it makes. Two compute passes of its own turn the pictures into the network's
// input and its output into a picture (Shaders/d3d12/cs_rife_pack.hlsl, cs_rife_unpack.hlsl).
// The model gives the motion it found, not the picture (rife_convert.py --flow): the second pass
// makes the picture from it as the model's own end did, at the pictures' size and in 32-bit
// floats, so that the network can work at half that size where it is large (HalfSize).
//
// Where NVIDIA's TensorRT for RTX is in the folder too (FindTensorRT), the network runs on it
// instead: NVIDIA's plugin of ONNX Runtime's, which brings TensorRT-RTX with it, as its PyPI
// package onnxruntime-ep-nv-tensorrt-rtx holds it, put by the user in the folder RIFE -- its
// licence lets nobody else give it away with a free program. ONNX Runtime's interop shares the
// network's input and output buffers of the device here with it, so that the passes and the jobs
// stay as they are, the network on TensorRT's CUDA stream between them, the thread waiting for the
// input packed before the run and the queue for the run before the unpacking. Where it cannot
// run, DirectML does, and the status says why. MPCVR_RIFE_ENGINE=dml or trt forces one, for the
// measuring tools.
//
// The renderer asks for the pictures of an interval as soon as it has the pair (SetPair, Submit)
// and takes each, when its refresh comes, only if the GPU is done with it (Done): it never waits
// for it. A thread of its own makes the session, the first runs at the size, which take seconds,
// and then the jobs, a run of ONNX Runtime costing the CPU some 2 ms.

class CRifeGenerator
{
public:
	static constexpr int kSlots = 3;     // the pictures read: the pair, and one the GPU may still be reading
	static constexpr int kOutputs = 10;  // the pictures made, an interval's at most (CFrameMaker::kMaxMade)

	~CRifeGenerator() { Release(); }

	// The folder holding onnxruntime.dll, DirectML.dll and the models; empty when none.
	static std::wstring FindRuntime();
	// The folder of TensorRT for RTX's plugin, in the runtime's folder dir as its package names it
	// (MPCVR_RIFE_TRT_DIR names another); empty when none.
	static std::wstring FindTensorRT(const std::wstring& dir);
	// The model's file: RIFE 4.26 in half floats, its flow and mask out (rife_convert.py --fp16
	// --flow), the picture made from them by the filter's own pass.
	static const wchar_t* ModelFile();
	// The network at half the pictures' size, above 2560x1440: Practical-RIFE's scale 0.5 for 4K,
	// and what DirectML runs at 4K at all.
	static bool HalfSize(UINT w, UINT h) { return w > 2560 || h > 1440; }

	// Its thread started: the runtime loaded, Direct3D 12 on the GPU pDevice works on, the session
	// for pictures of w x h in format (B8G8R8A8, R8G8B8A8 or R10G10B10A2) made, and warmed up.
	// State() says when it is ready, or why it cannot be. modelDir: the models' folder where it is
	// not the runtime's (the bench's).
	bool Start(ID3D11Device* pDevice, UINT w, UINT h, DXGI_FORMAT format, const std::wstring& dir, const std::wstring& modelDir = {});
	// Waits for its thread, which may be making the session (seconds): the caller that cannot wait
	// asks it to Stop, and releases it once Finished.
	// Before Start: what it makes is not the picture but the motion it found, for OccFGv2 or OccFGv3 to weigh
	// (cs_rife_unpack.hlsl, MOTION), at half the pictures' size, a quarter above 2560x1440.
	void SetMotion(bool bMotion) { m_bMotion = bMotion; }
	void Release();
	void Stop();
	bool Finished() const { return m_bFinished.load(); }
	enum State : int { None, Loading, Ready, Failed };
	State GetState() const { return (State)m_state.load(); }
	std::wstring Status() const;
	// What a picture took as the model was warmed up, the least of two; -1 until then.
	double WarmMs() const { return m_warmMs.load(); }
	// The seconds from Start to ready, the session made and warmed up (TensorRT builds its engine
	// then); -1 until then.
	double ReadySeconds() const { return m_readySec.load(); }

	// The pair the next pictures are made from, numbered as the caller counts its pictures: each
	// copied where RIFE reads it if it is not there. False when it cannot be now: a place to put it
	// still read by a job the GPU has not done. Then nothing is submitted for the pair.
	bool SetPair(ID3D11DeviceContext* pContext, ID3D11Texture2D* pBefore, uint64_t before, ID3D11Texture2D* pAfter, uint64_t after);
	// The picture at t of the pair set, into output `out` (0 to kOutputs - 1): the job's number, 0
	// when none. The caller flushes its context for the copies to start.
	uint64_t Submit(float t, int out);
	bool Done(uint64_t job) const;
	// The job's picture, the caller's context made to wait for it: null where it failed.
	Tex2D_t* Output(ID3D11DeviceContext* pContext, uint64_t job, int out);

	// What a picture costs the GPU: the median of the last nine timed, -1 with none. ReadTimes takes
	// the times of the jobs done since.
	void ReadTimes();
	double MadeMs() const;
	double LastMs() const { return m_timesCount ? m_times[(m_timesNext + std::size(m_times) - 1) % std::size(m_times)] : -1.0; }
	int TimedCount() const { return m_timesCount; }
	uint64_t JobsDone() const { return m_jobsOk.load(); }
	const std::wstring& ModelName() const { return m_modelName; }
	// Why TensorRT is not what runs, where its folder is there; empty otherwise.
	std::wstring TensorRTWhy() const { std::lock_guard lock(m_mutex); return m_trtWhy; }
	bool OnTensorRT() const { return m_bTrt; }   // once ready

private:
	struct Job {
		uint64_t id = 0;
		int before = 0, after = 0;   // slots
		uint64_t up = 0;             // the D3D11 fence's value the copies of the pair signal
		float t = 0.5f;
		int out = 0;
		bool bDropped = false;       // of a pair before the one set since: its number signalled, nothing run
	};

	void Thread(CComPtr<ID3D11Device> pDevice, UINT w, UINT h, DXGI_FORMAT format, std::wstring dir, std::wstring modelDir);
	bool Init(ID3D11Device* pDevice, UINT w, UINT h, DXGI_FORMAT format, const std::wstring& dir, const std::wstring& modelDir);
	bool LoadRuntime(const std::wstring& dir);
	bool CreateD3D12(ID3D11Device* pDevice);
	bool CreatePasses();
	bool CreateSession(const std::wstring& modelPath, const std::wstring& trtDir);
	bool AddTensorRT(OrtSessionOptions* so, const std::wstring& trtDir);
	bool ShareWithTensorRT(ID3D12Resource* pBuffer, const int64_t* shape, int type, OrtExternalMemoryHandle*& mem, OrtValue*& value, const char* what);
	bool Shared(Tex2D_t& tex, DXGI_FORMAT format, UINT w, UINT h, Tex2DType type, CComPtr<ID3D12Resource>& out12, const wchar_t* what);
	bool EnsureOutput(int out);
	bool Run(const Job& job, bool bTimed);
	bool OrtOk(OrtStatus* status, const char* what);
	void Fail(const std::wstring& why);
	void ReleaseSession();
	void ReleaseD3D12();

	std::thread m_thread;
	std::atomic<int> m_state = None;
	std::atomic<bool> m_bStopAsked = false;
	std::atomic<bool> m_bFinished = false;
	std::atomic<double> m_warmMs = -1.0;
	std::atomic<double> m_readySec = -1.0;
	mutable std::mutex m_mutex;       // the jobs, the status, the outputs made
	std::condition_variable m_wake;
	std::deque<Job> m_jobs;
	bool m_bStop = false;
	std::wstring m_status;
	std::wstring m_modelName;

	// The renderer's side
	CComPtr<ID3D11Device5> m_pDev11;
	CComPtr<ID3D11Fence> m_pFenceUp11;     // signalled by D3D11 when the pair is copied
	CComPtr<ID3D11Fence> m_pFenceDown11;   // the jobs' fence, waited on by D3D11
	uint64_t m_up = 0;
	uint64_t m_nextJob = 0;
	Tex2D_t m_slot[kSlots];
	uint64_t m_slotPicture[kSlots] = {};   // the caller's number for the picture each holds, 0 none
	uint64_t m_slotJob[kSlots] = {};       // the last job reading it
	int m_pairBefore = -1, m_pairAfter = -1;
	uint64_t m_pairUp = 0;
	Tex2D_t m_out[kOutputs];
	CComPtr<ID3D12Resource> m_out12[kOutputs];
	uint64_t m_outJob[kOutputs] = {};      // the job that made what each holds, its last failed one 0

	// Direct3D 12
	CComPtr<ID3D12Device> m_pDev12;
	CComPtr<ID3D12CommandQueue> m_pQueue;
	CComPtr<ID3D12Fence> m_pFenceUp12;
	CComPtr<ID3D12Fence> m_pFenceDown12;
	HANDLE m_hEvent = nullptr;
	CComPtr<ID3D12RootSignature> m_pPackRoot, m_pUnpackRoot;
	CComPtr<ID3D12PipelineState> m_pPack, m_pUnpack;
	CComPtr<ID3D12DescriptorHeap> m_pHeap;   // the slots' views, then the outputs'
	UINT m_heapStep = 0;
	static constexpr int kRing = 16;         // the jobs the GPU may have at once, at most
	CComPtr<ID3D12CommandAllocator> m_pAllocPack[kRing], m_pAllocUnpack[kRing];
	CComPtr<ID3D12GraphicsCommandList> m_pListPack, m_pListUnpack;
	CComPtr<ID3D12QueryHeap> m_pTimestamps;
	CComPtr<ID3D12Resource> m_pTimesBack;    // read back, mapped
	const UINT64* m_pTimes = nullptr;
	UINT64 m_tsFrequency = 0;
	CComPtr<ID3D12Resource> m_slot12[kSlots];
	CComPtr<ID3D12Resource> m_pIn, m_pOut;   // the network's input and output
	int m_packedBefore = -1, m_packedAfter = -1;   // what the input holds
	uint64_t m_packedUp = 0;
	bool m_bGridPacked = false;

	// ONNX Runtime
	HMODULE m_hDml = nullptr, m_hOrt = nullptr;
	const OrtApi* m_api = nullptr;
	const OrtDmlApi* m_dmlApi = nullptr;
	CComPtr<IUnknown> m_pDml;       // DirectML's device (IDMLDevice)
	OrtEnv* m_env = nullptr;
	OrtSession* m_session = nullptr;
	OrtMemoryInfo* m_memory = nullptr;
	void* m_inAlloc = nullptr;
	void* m_outAlloc = nullptr;
	OrtValue* m_inValue = nullptr;
	OrtValue* m_outValue = nullptr;
	OrtIoBinding* m_binding = nullptr;
	bool m_bInHalf = false, m_bOutHalf = false;

	// TensorRT for RTX, through ONNX Runtime's plugin and interop
	HMODULE m_hTrt = nullptr;            // kept loaded, as the others are
	bool m_bTrt = false;                 // the session runs on it
	std::wstring m_trtWhy;
	const OrtInteropApi* m_interop = nullptr;
	const OrtEpDevice* m_epDevice = nullptr;
	OrtExternalResourceImporter* m_importer = nullptr;
	OrtExternalMemoryHandle* m_inMem = nullptr;
	OrtExternalMemoryHandle* m_outMem = nullptr;
	CComPtr<ID3D12Fence> m_pFenceNet12;    // signalled by the queue once a job's input is packed, waited for before the run
	CComPtr<ID3D12Fence> m_pFenceBack12;   // signalled once the run is done, waited on by the queue before the unpacking

	UINT m_w = 0, m_h = 0, m_Wn = 0, m_Hn = 0, m_Wp = 0, m_Hp = 0;   // the pictures, at the network, the network's
	bool m_bMotion = false;
	DXGI_FORMAT m_format = DXGI_FORMAT_UNKNOWN;
	std::atomic<uint64_t> m_jobsOk = 0;
	uint64_t m_timedUpTo = 0;           // the jobs whose times were read
	std::atomic<uint64_t> m_ringJob[kRing] = {};   // the job whose times each place of the ring holds
	float m_times[9] = {};
	int m_timesCount = 0, m_timesNext = 0;
};
