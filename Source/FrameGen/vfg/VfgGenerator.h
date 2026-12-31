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
#include <d3d11.h>
#include <map>
#include <string>

// CVfgGenerator: NVIDIA's Video Frame Generation (the Video Effects SDK's, nvidia-vfx), a
// picture at any instant between two, on the renderer's own pictures.
//
// It made the best pictures of every generator measured (tools/dlssnr_probe/FG_BENCH.md):
// 38.85 dB on a film at 1080p, half a decibel above the others, and 39.14 at 4K, for 4.4
// and 5.6 ms of GPU on the RTX 4060 with its medium model. It runs on CUDA. Its runtime is
// NVIDIA's and is never shipped with the filter: it is looked for in a folder nvidia-vfx
// beside the filter, then where NVIDIA's installer says it put it (NV_VIDEO_EFFECTS_PATH),
// loaded by its full path, x64 only.
//
// It is made for Ada and later. An older GPU is let try all the same where the runtime is there,
// once a process, on the thread that loads it: what the GPU says of itself is not what decides. 3.8.1
// and 3.9 went by that, and left out the RTX 30 whose owner has the runtime take it (issue 10).
// Refused, it says so in words and gives CUDA's context back: an RTX 3050 kept it for the film, and
// showed an error of no meaning (-1999).
//
// The pictures never leave the GPU. The renderer's textures are registered with CUDA once
// (its Direct3D 11 interop), and for each picture made mapped, copied into the effect's
// buffers and the result back on the GPU, and unmapped: the map makes CUDA wait for what
// Direct3D 11 was asked to do with them before, the unmap makes Direct3D 11 wait for CUDA.
//
// Its own test for a cut is off: the renderer decides, and makes nothing across one.
//
// It measures the motion itself, on a picture of 540 lines. Its runtime lets that be chosen, and
// its documentation says nothing of it: two variables of the environment, FGX_FLOW_RESOLUTION for
// the low model and FGX_LARGE_FLOW_RESOLUTION for the medium one, so many lines, the picture's own
// at most. The high model has one size. They are put for as long as VFG is held (harness
// --tfgport says they are taken, and that its own number comes back to the bit).

class CVfgGenerator
{
public:
	enum Mode : unsigned { Low = 0, Medium = 1, High = 2 };

	~CVfgGenerator() { Release(); }

	// Where its runtime is, the folder holding NVVideoEffects.dll and
	// nvVFXVideoFrameGeneration.dll; empty when nowhere.
	static std::wstring FindRuntime();
	// Whether nothing is to be had of it on this GPU: not NVIDIA's, one that refused it since the
	// player was opened, or an older one than it is made for and no runtime in runtime (FindRuntime),
	// where installing it would most likely change nothing.
	static bool RuledOut(IDXGIAdapter* pAdapter, const std::wstring& runtime);

	// What it makes of a GPU, by the compute capability CUDA gives it: its shaders are compiled for
	// 8.9 (Ada, RTX 40) and 12.0 (Blackwell, RTX 50) alone, and an older one is tried. Asked once a
	// GPU, 20 ms. MPCVR_VFG_TEST=86 in the environment has every GPU say 8.6, an RTX 30's.
	enum class Gpu { MadeFor, Older, Refused };
	typedef std::pair<LONG, DWORD> GpuId;   // its LUID

	// The runtime loaded and a CUDA context made on the GPU pDevice works on. False when it
	// cannot, and Status() says why: a GPU it does not take, no runtime, a 32-bit filter.
	bool Init(ID3D11Device* pDevice);
	void Release();
	bool IsReady() const { return m_ctx != nullptr; }
	// An older GPU did not load the model, or did not make its first pictures (WarmUp).
	bool Refused() const { return m_bRefused; }

	// The effect for pictures of w x h in format (B8G8R8A8, R8G8B8A8 or R10G10B10A2) and this
	// model, its motion measured on flowLines lines (0: its own 540), made and loaded when it is
	// not; false when it cannot be. Loading the model takes the time LoadMs() says, once.
	bool Ensure(UINT w, UINT h, DXGI_FORMAT format, unsigned mode, UINT flowLines = 0);
	double LoadMs() const { return m_loadMs; }
	// The model's first pictures, made on its own buffers and shown to nobody, on the thread that
	// loaded it: the first one takes the GPU two to three times a picture's time and the caller
	// 3 to 19 ms. The time of one after that, the least of two; -1 when none was made.
	double WarmUp();

	// The picture at t in (0, 1) between pBefore (0) and pNow (1), w x h in the format above,
	// into pOut, the same. bNewPair: the two are not the last call's. bShotChange: a cut lies
	// between them.
	// multiplier, index: the instant as the SDK's uniform multiplication has it, index/multiplier,
	// in place of t (the harness's --tfgport compares the two: it costs as much and makes the
	// same picture, nothing kept between the pictures of a pair either way). bFollows: pBefore
	// is the last pair's pNow, which the effect's buffers hold already, and only pNow is copied.
	bool Make(ID3D11DeviceContext* pContext, ID3D11Texture2D* pBefore, ID3D11Texture2D* pNow, bool bNewPair,
		bool bShotChange, float t, ID3D11Texture2D* pOut, unsigned multiplier = 0, unsigned index = 0, bool bFollows = false);

	// The GPU time of the last picture made, once CUDA has it; -1 until then, and after.
	double ReadMs();
	// And of all of it, the copies in and out included: what ReadMs read last, and this, for the
	// harness. -1 until both are there.
	double LastAllMs() const { return m_lastAllMs; }
	// Every texture Make was given, let go: before any of them is released.
	void Unregister();

	// Why it does not run, in the few words the statistics have room for, or what it runs on; and
	// what failed, by the name of the call, for the trace.
	const std::wstring& Status() const { return m_status; }
	const std::wstring& Detail() const { return m_detail; }
	// The number of the last error alone, "error -5" or "CUDA error 719": a picture that failed is not
	// a model that did not load, which is what Status() says of one.
	const std::wstring& Error() const { return m_error; }

private:
	typedef int CUresult;
	typedef int CUdevice;
	typedef struct CUctx_st* CUcontext;
	typedef struct CUstream_st* CUstream;
	typedef struct CUevent_st* CUevent;
	typedef struct CUgraphicsResource_st* CUgraphicsResource;
	typedef struct CUarray_st* CUarray;
	typedef unsigned long long CUdeviceptr;
	struct CUDA_MEMCPY2D {
		size_t srcXInBytes, srcY;
		int srcMemoryType;
		const void* srcHost;
		CUdeviceptr srcDevice;
		CUarray srcArray;
		size_t srcPitch;
		size_t dstXInBytes, dstY;
		int dstMemoryType;
		void* dstHost;
		CUdeviceptr dstDevice;
		CUarray dstArray;
		size_t dstPitch;
		size_t WidthInBytes, Height;
	};

	static Gpu AskGpu(IDXGIAdapter* pAdapter, GpuId& id);
	void Answered(bool bRuns);
	bool Loaded(const bool bLoaded) { if (!bLoaded) { Answered(false); } return bLoaded; }
	bool Load(const std::wstring& dir);
	bool Fail(const std::wstring& detail, int error = 0);
	bool Cu(CUresult r, const char* what);
	bool Cv(int r, const char* what);
	CUgraphicsResource Registered(ID3D11Texture2D* pTexture);
	void ReleaseEffect();
	template <class T> bool Bind(HMODULE m, const char* name, T& fn)
	{
		fn = reinterpret_cast<T>(GetProcAddress(m, name));
		return fn != nullptr;
	}

	HMODULE m_hCuda = nullptr;
	HMODULE m_hModules[5] = {};
	bool m_bLoaded = false;
	CUdevice m_device = 0;
	CUcontext m_ctx = nullptr;
	CUstream m_stream = nullptr;
	CUevent m_ev[4] = {};            // the run's start and end; the copies' start and end
	double m_lastAllMs = -1;
	bool m_bTimed = false;          // the events hold a picture's time not yet read
	CUdeviceptr m_buf[3] = {};      // two pictures, the one made: the effect's images
	int m_before = 0;               // which of the first two is the picture before now
	bool m_bHeld = false;           // and they hold the last pair
	void* m_image[3] = {};
	void* m_effect = nullptr;
	UINT m_w = 0, m_h = 0;
	DXGI_FORMAT m_format = DXGI_FORMAT_UNKNOWN;
	unsigned m_mode = Medium;
	UINT m_flowLines = 0;
	double m_loadMs = 0;
	std::map<ID3D11Texture2D*, CUgraphicsResource> m_registered;
	GpuId m_gpu;
	bool m_bOlder = false;     // than those it is made for, and not tried yet
	bool m_bRefused = false;
	std::wstring m_status;
	std::wstring m_detail;
	std::wstring m_error;

	CUresult (__stdcall* cuInit)(unsigned) = nullptr;
	CUresult (__stdcall* cuD3D11GetDevice)(CUdevice*, IDXGIAdapter*) = nullptr;
	CUresult (__stdcall* cuDevicePrimaryCtxRetain)(CUcontext*, CUdevice) = nullptr;
	CUresult (__stdcall* cuDevicePrimaryCtxRelease)(CUdevice) = nullptr;
	CUresult (__stdcall* cuCtxPushCurrent)(CUcontext) = nullptr;
	CUresult (__stdcall* cuCtxPopCurrent)(CUcontext*) = nullptr;
	CUresult (__stdcall* cuMemAlloc)(CUdeviceptr*, size_t) = nullptr;
	CUresult (__stdcall* cuMemFree)(CUdeviceptr) = nullptr;
	CUresult (__stdcall* cuMemcpy2DAsync)(const CUDA_MEMCPY2D*, CUstream) = nullptr;
	CUresult (__stdcall* cuStreamCreate)(CUstream*, unsigned) = nullptr;
	CUresult (__stdcall* cuStreamDestroy)(CUstream) = nullptr;
	CUresult (__stdcall* cuStreamSynchronize)(CUstream) = nullptr;
	CUresult (__stdcall* cuEventCreate)(CUevent*, unsigned) = nullptr;
	CUresult (__stdcall* cuEventRecord)(CUevent, CUstream) = nullptr;
	CUresult (__stdcall* cuEventQuery)(CUevent) = nullptr;
	CUresult (__stdcall* cuEventElapsedTime)(float*, CUevent, CUevent) = nullptr;
	CUresult (__stdcall* cuEventDestroy)(CUevent) = nullptr;
	CUresult (__stdcall* cuGraphicsD3D11RegisterResource)(CUgraphicsResource*, ID3D11Resource*, unsigned) = nullptr;
	CUresult (__stdcall* cuGraphicsUnregisterResource)(CUgraphicsResource) = nullptr;
	CUresult (__stdcall* cuGraphicsMapResources)(unsigned, CUgraphicsResource*, CUstream) = nullptr;
	CUresult (__stdcall* cuGraphicsUnmapResources)(unsigned, CUgraphicsResource*, CUstream) = nullptr;
	CUresult (__stdcall* cuGraphicsSubResourceGetMappedArray)(CUarray*, CUgraphicsResource, unsigned, unsigned) = nullptr;
	int (__cdecl* vfxGetVersion)(unsigned*) = nullptr;
	int (__cdecl* vfxCreate)(const char*, void**) = nullptr;
	void (__cdecl* vfxDestroy)(void*) = nullptr;
	int (__cdecl* vfxSetU32)(void*, const char*, unsigned) = nullptr;
	int (__cdecl* vfxSetF32)(void*, const char*, float) = nullptr;
	int (__cdecl* vfxSetImage)(void*, const char*, void*) = nullptr;
	int (__cdecl* vfxSetStream)(void*, const char*, CUstream) = nullptr;
	int (__cdecl* vfxLoad)(void*) = nullptr;
	int (__cdecl* vfxRun)(void*, int) = nullptr;
	int (__cdecl* imageCreate)(unsigned, unsigned, int, int, unsigned, unsigned, unsigned, void**) = nullptr;
	void (__cdecl* imageDestroy)(void*) = nullptr;
	int (__cdecl* imageInit)(void*, unsigned, unsigned, int, void*, int, int, unsigned, unsigned) = nullptr;
	int (__cdecl* imageFromD3D)(DXGI_FORMAT, int*, int*, unsigned char*) = nullptr;
	const char* (__cdecl* errorString)(int) = nullptr;
};
