# MPCVR-Plus

A fork of [Aleksoid1978/VideoRenderer](https://github.com/Aleksoid1978/VideoRenderer) with more
features. Every one of them is optional, and with all of them off the rendering is bit-identical to
upstream. A fresh installation has three of them on: EWA Lanczos Sharp for the chroma
(upstream's is Bilinear), render ahead, and the swap chain rebuilt against Windows' 23Hz
stutter. The rest waits until you turn it on.

| | |
|---|---|
| **Scaling** | seven upscalers chosen by measurement — ArtCNN C4F16 DS, Anime4K CNN x2 M AR, FSRCNNX 8/16, RAVU-zoom and the anti-ringing versions — and Spline36 among the downscalers, both lists ordered best first |
| **Chroma** | six more methods, libplacebo's EWA Lanczos Sharp the default, and a 4:4:4 pre-pass that hands the hardware video processor a full picture: its own chroma comes out 5 to 7 dB under the shaders' on 10-bit film |
| **Detail** | deblocking (on the codec's own grid, by a network of our own, PP7 or SPP) and debanding on the decoded planes, a fine grain where they repaired something, and sharpening after the resize (Adaptive-Sharpen, Unsharp + Clamp, AMD CAS), each with five calibrated levels; DLSS's DLAA as a picture cleaner; a dither whose pattern moves; a TV channel's logo found and hidden |
| **DLSS 5 NR** | NVIDIA neural reconstruction (NGX feature 18) with a temporal stabilizer made for video, on the picture reduced where the card cannot carry it whole |
| **DLSS SR** | DLSS Super Resolution 4.5 for enlarging, and DLAA at native size or after downscaling (experimental) |
| **HDR** | Veyra's curve on the light of every picture sent in HDR, with its presets and a tune to the film playing; the measured peak started over at a scene change; RTX Video HDR on films smaller than the driver takes |
| **Frame generation** | a picture for every refresh, or two, three or four times the film's on a screen left at its rate, made by NVIDIA VFG, OccFGv3, EchoFG, or RIFE from a zip of its own, alone or for OccFGv3 to weigh its motion, optionally on NVIDIA's TensorRT for RTX; the motion measured once by Optical Flow for every step that takes it |
| **Presentation** | render ahead, a refresh chosen for every picture, so none of it drifts off the audio clock; the cadence hiccup hidden at a scene change or under a made picture; two of Windows' faults worked around; a video delay |
| **Statistics** | each step and what it costs, and with rampageX's OSD Plus the codec, the audio path and the machine's load |
| **Settings** | one page, ten tabs, in the order the picture travels through them; ten presets on keys, three of them shipped; a registry key of their own |

It was called MPCVR-DLSS5 until 1.7, when DLSS 5 stopped being the whole of it. The branch is
still `dlss5`, so the filter reports itself as `0.11.1.xxxx.dlss5`.

## The two DLSS passes

The fork adds an optional NVIDIA **DLSS 5 Neural Rendering** pass (NGX feature 18) to the
Direct3D 11 video pipeline, with a temporal stabilizer made for video, and an experimental
option to enlarge the picture with **DLSS Super Resolution** (NGX feature 1) instead of the
resize shaders.

Neither pass is a denoiser. Feature 18 **reconstructs the picture**: it rebuilds detail and
edges, and what it takes out of the grain and the compression noise is a consequence of that,
not the job it was given. DLSS Super Resolution, in the 4.5 DLLs this was built against,
rebuilds the picture as it enlarges it and comes out **cleaner than the source**: it takes
about 70 % of the film grain out over time, and on compressed film it lands above Catmull-Rom
on moving pictures. Which of the two you want, and whether that cleaner look suits your films,
is your call: both are optional and off by default.

The renderer stays a Direct3D 11 filter. Nothing about its existing pipeline changes when
the feature is off, and the rendering is bit-identical to upstream in that state.

---

## What you need

| | |
|---|---|
| GPU | NVIDIA RTX. Developed and tested on an RTX 3050 (Ampere), driver r596 |
| OS | Windows 10 1703 or later (shared fences), x64 only |
| Player | MPC-BE, MPC-HC, or any DirectShow player that lets you force a renderer (*In MPC-BE and in MPC-HC*, below) |
| DLL | `nvngx_dlssnr.dll` — **not included, see below** |
| Optical Flow | `nvofapi64.dll`, installed with the NVIDIA driver (RTX 20 series and later). Optional: without it nothing is steadied, and the statistics say why |
| DLSS Super Resolution | Optional: `nvngx_dlss.dll` 310.5 or later (DLSS 4.5), from the public [NVIDIA/DLSS](https://github.com/NVIDIA/DLSS) repository (`lib/Windows_x86_64/rel`). Developed with 310.9.1 |

### The files each feature needs, and where to take them

The filter's zip holds everything that is ours, `dlss\nvngx.dll` among it. What each feature takes
besides, the files it cannot run without, and the place its owner gives them out. All of it is
64-bit, for `MpcVideoRenderer64.ax`; "beside the filter" is the folder that file is in, `MPCVR\` in
MPC-HC. A feature whose files are missing does not run, and its tab or the statistics say what
was not found.

| Feature | Files it needs | Where they go | Where to take them | Terms |
|---|---|---|---|---|
| RTX Video Super Resolution and HDR, Optical Flow (the stabilizer, the motion vectors), DLSS's runtime | Nothing to copy: `nvofapi64.dll`, `_nvngx.dll` and `nvcuda.dll` come with the driver | Installed by it | The NVIDIA driver: [nvidia.com/drivers](https://www.nvidia.com/drivers), or the NVIDIA App | NVIDIA's |
| DLSS Super Resolution, *DLAA after scaling*, the Picture cleaner | `nvngx_dlss.dll`, 310.5 or later (310.9.16 there in December 2026, 59 MB), under that name | `dlss\` beside the filter, beside the filter itself, or where the *DLL* field says | [NVIDIA/DLSS on GitHub](https://github.com/NVIDIA/DLSS/tree/main/lib/Windows_x86_64/rel), folder `lib/Windows_x86_64/rel` | NVIDIA's DLSS SDK licence |
| DLSS 5 NR | `nvngx_dlssnr.dll`, and `dlss\nvngx.dll` from the filter's zip | `dlss\` beside the filter, or where the *DLL* field says | NVIDIA publishes no download of it: it comes only inside the games that use DLSS 5, under their licence. Copies posted elsewhere on the web are not NVIDIA's | NVIDIA's, not redistributable |
| NVIDIA VFG (*Pictures made by*) | `NVVideoEffects.dll`, `nvVFXVideoFrameGeneration.dll`, `NVCVImage.dll`, `nvngxruntime.dll`, `cudart64_12.dll`: 5 of the 19 files of the package's `nvvfx\libs`, 211 MB. RTX 40 and later | A folder `nvidia-vfx` beside the filter | NVIDIA's package index, no account: [pypi.nvidia.com/nvidia-vfx](https://pypi.nvidia.com/nvidia-vfx/), `nvidia_vfx-0.2.0.0-cp312-abi3-win_amd64.whl` (436 MB). A `.whl` is a zip: its folder `nvvfx\libs` holds them | NVIDIA's licences, in the `.whl`'s `nvidia_vfx-0.2.0.0.dist-info\licenses` |
| The Visual C++ runtime, for NVIDIA VFG | `msvcp140.dll`, `vcruntime140.dll` | Installed in Windows; most PCs have it | Microsoft's Visual C++ Redistributable: [vc_redist.x64.exe](https://aka.ms/vs/17/release/vc_redist.x64.exe) | Microsoft's |
| RIFE, OccFGv3 + RIFE | The folder `RIFE`: `onnxruntime.dll`, `DirectML.dll`, `msvcp140.dll`, `vcruntime140.dll`, `vcruntime140_1.dll`, `rife_v4.26_fp16_flow.onnx` | Beside the filter | `MPCVR-Plus-RIFE-<version>.zip`, beside the filter's `MPCVR-Plus-<version>.zip` on this project's release page (`build_mpcvr.cmd` makes it as `MpcVideoRenderer-RIFE-<build>.zip`) | Their licences, in the folder |
| Both on TensorRT for RTX (optional) | `onnxruntime_providers_nv_tensorrt_rtx.dll`, `tensorrt_rtx_1_8.dll`, `tensorrt_onnxparser_rtx_1_8.dll`, `cudart64_12.dll`: 4 of the package's, 192 MB; its `tensorrt_plugins.dll` and its Python files are not needed, and the whole folder works as well. RTX 30 and later | A folder `onnxruntime_ep_nv_tensorrt_rtx` in `RIFE` | [pypi.org](https://pypi.org/project/onnxruntime-ep-nv-tensorrt-rtx-cu12/#files), no account: `onnxruntime_ep_nv_tensorrt_rtx_cu12-0.5.1-py3-none-win_amd64.whl` (105 MB), the version tested. Its folder `onnxruntime_ep_nv_tensorrt_rtx` is the one | NVIDIA's [TensorRT for RTX licence](https://docs.nvidia.com/deeplearning/tensorrt-rtx/latest/reference/sla.html); the plugin Apache 2.0 |

The Readme draws the whole folder, every feature in its place (`Readme.md`, *What the folder looks
like with every feature*). The two cut-down folders, VFG's five files and TensorRT's four, ran the
film in `playback_test --framegen 2` and `--framegen 5`, nothing else beside them. Every other
effect of the filter is its own shaders, inside it.

Where the RIFE zip's files come from, for whoever puts the folder together (`tools\rife_folder.py`
does it from these):

| File | Taken from | Terms |
|---|---|---|
| `onnxruntime.dll` | The NuGet package [Microsoft.ML.OnnxRuntime.DirectML 1.24.4](https://www.nuget.org/packages/Microsoft.ML.OnnxRuntime.DirectML/1.24.4), `runtimes\win-x64\native` | MIT |
| `DirectML.dll` | The NuGet package [Microsoft.AI.DirectML 1.15.4](https://www.nuget.org/packages/Microsoft.AI.DirectML/1.15.4), `bin\x64-win` | Microsoft's DirectML licence, which lets it be given out with a program |
| `msvcp140.dll`, `vcruntime140.dll`, `vcruntime140_1.dll` | Visual Studio's redistributable files (`VC\Redist\MSVC`), the same as the Redistributable installs | Microsoft's, redistributable |
| `rife_v4.26_fp16_flow.onnx` | `rife_v4.26.7z` of vs-mlrt's [external-models release](https://github.com/AmusementClub/vs-mlrt/releases/tag/external-models), made by `python tools\dlssnr_probe\rife_convert.py rife_v4.26.onnx rife_v4.26_fp16_flow.onnx --fp16 --flow` | MIT (Practical-RIFE, by hzwer) |

### The DLL is not in this repository

`nvngx_dlssnr.dll` is NVIDIA's property and is not redistributable, so it is not here and
will not be. At roughly 159 MB it also exceeds GitHub's per-file limit.

You supply it yourself. The filter looks for it, in order:

1. the path set in the property page, if any
2. next to `MpcVideoRenderer64.ax`
3. `<filter directory>\dlss\`
4. one and two directories above the filter

The **DLSS 5 NR** tab of the settings page has a **DLL** field and a browse button if you keep
it elsewhere.
`nvngx_dlss.dll`, for DLSS Super Resolution, is searched the same way and has its own field;
it must keep its name, because the driver's NGX runtime loads it by name from that folder.

### In MPC-BE and in MPC-HC

Both players know this renderer as **MPC Video Renderer**, by the identifier it shares with the
original, and have one place for it in their list: a renderer with an identifier of its own is
one neither of them could choose at all. So MPCVR-Plus takes the original's place, in each
player in its own way.

- **MPC-BE** uses the renderer registered in Windows. `Install_MPCVR_64.cmd`, run as
  administrator, registers this one. Installing or updating MPC-BE registers its own copy
  again, and the last one registered is the one used. Putting `MpcVideoRenderer64.ax` in
  place of the one in MPC-BE's `Filters` folder also works, with no registering: since 3.0
  the settings page answers to the identifier of the original's own page, which MPC-BE
  registered. Before, MPC-BE, which makes a filter's pages through Windows, found nothing
  under the page's identifier of its own and left the settings out, showing the other pages.
- **MPC-HC** uses the copy in its own folder first, `MPCVR\MpcVideoRenderer64.ax` beside
  `mpc-hc64.exe`, and a registered renderer only when that copy is not there: registering
  MPCVR-Plus changes nothing in MPC-HC. Put `MpcVideoRenderer64.ax` and the `dlss` folder in
  that `MPCVR` folder instead, keeping the original's file aside to put it back. An update of
  MPC-HC puts its own copy back.
- **Both renderers on one machine** -- MPC-BE with one and MPC-HC with the other, or two
  MPC-HC, one of them portable, each with its own copy in its `MPCVR` folder -- keep their own
  settings. MPCVR-Plus's are under `HKCU\Software\MPC-BE Filters\MPC Video Renderer Plus`, and
  the first time it runs it copies the original's key there, presets included, and leaves the
  original's as it was. Through 2.7 the two shared the original's key, and the original set the
  methods it does not have -- the upscalers, Spline36, the chroma methods added here -- back to
  its own defaults the first time its page was applied.

---

## Building

```
git clone --recursive https://github.com/<you>/<repo>.git
```

If you forgot `--recursive`: `git submodule update --init --recursive`.

Requirements: **Visual Studio 2022** with the **C++ MFC for v143 build tools (x86 & x64)**
component. Upstream declares `UseOfMfc`, and MSBuild enforces it even though no source
actually includes MFC.

**Visual Studio 2026** builds it as well, with its own v145 tools, and upstream provides for
that. But those tools no longer target Windows 7, and it shows: the Win32 filter they make
imports `GetSystemTimePreciseAsFileTime`, which Windows 7 does not have, so it will not load
there. The x64 one asks Windows for nothing it did not ask before. To build under 2026 what
2022 builds, add three individual components in its installer: *MSVC v143 - VS 2022 C++
x64/x86 build tools (v14.44-17.14)*, and *C++ v14.44 (17.14) MFC* and *ATL for v143 build
tools (x86 & x64)*, which the first does not bring. `Directory.Build.props` then takes the
14.44 compiler by itself and each project says `MSVC 14.44…` as it builds; the filter that
comes out imports exactly what the released 1.9.1 does, 268 entries on x64 and 253 on Win32.
Without the components the same line says 14.5x and the build is v145's.

```
build_mpcvr.cmd NoWait
```

Outputs `_bin\Filter_x64\MpcVideoRenderer64.ax` and, beside it,
`_bin\Filter_x64\dlss\nvngx.dll` — a small shim of ours, described below. Register the
filter with `distrib\Install_MPCVR_64.cmd`.

---

## How it works

Four things had to be solved. All of them were settled by measurement, not documentation —
there is none for this feature.

**The D3D11 backend of the snippet is inert.** It exports a complete D3D11 surface —
`Init_Ext`, `CreateFeature`, `EvaluateFeature`, an `NGXCubinD3D11` class, NVAPI cubin calls —
and every one of them returns `FAIL_FeatureNotSupported`. During nine init attempts with
different argument shapes the snippet issued *zero* NVAPI queries, so it is not a driver
gap: it refuses before asking the driver anything, and before initialising its own logging.
The D3D12 path, on the same device in the same process, works.

So `CDlssNR` builds a **private D3D12 device** on the same adapter (matched by LUID). The
renderer keeps allocating its textures on D3D11; they carry an NT share handle and are
opened a second time on the D3D12 side. The two devices wait for each other on the GPU,
through two shared fences, and the render thread waits for neither. It used to wait for
both on the CPU, 18 ms a picture at 1080p on the RTX 4060, which held DLSS 5 NR with DLSS SR
from 1080p to 4K at "ready in 26.2 ms" with 107 pictures of a 10-second run left out; with
the waits on the GPU, 19.6 ms and none. What keeps that from the device removal an earlier
GPU-side version caused, and from a hung queue freezing the picture, is in
`Source/DLSS/DlssNR.h`.

**The snippet refuses unknown callers.** It walks back to the calling module and rejects
anything whose path does not contain `nvngx.dll`, returning `0xBAD00002` and logging
"Not called from NGX runtime". `NgxShim/` builds a small `nvngx.dll` of forwarders that the
guarded entry points are called through. It must not be tail-call optimised, or the return
address is the caller's again and the check fails from inside the shim.

**The architecture check.** The snippet asks NVAPI for the GPU architecture in
`NGXCubinGeneric::SetGPUArch` and refuses anything below its own declared minimum
(`0x1B0`, Blackwell). `CDlssNR` hooks `NvAPI_GPU_GetArchInfo` with MinHook and reports the
minimum the snippet itself declares — nothing is invented. It has to be installed before
the snippet loads, because the value is read once during init and cached. The spoofed answer
goes only to calls made from `nvngx_dlssnr.dll` itself: every NGX snippet asks the same
question, and DLSS Super Resolution told it runs on Blackwell picks kernels an Ampere or Ada
card cannot run, writes nothing and removes the device.

**Video has no motion vectors and no depth.** The network runs colour-only at
`ScalingRatio 1.0`: `DLSSNR.Depth` is never set, and `DLSSNR.MVec` only while the stabilizer
runs, which gives the network its Optical Flow vectors. Left unset, the DLL's own log confirms
it runs that way (`EvaluateFeature Color=... MVec=0000000000000000 Depth=0000000000000000`).
What the vectors do, and what the stabilizer adds to them, is in the next section.

Other findings worth knowing: the SDK version must be **0x13** (the driver core rejects
anything newer with `FAIL_OutOfDate`), the driver's NGX core does not know feature 18 at all
so the snippet must be loaded directly, and the working set is about **500 MB of video
memory at 1080p**, growing with resolution.

**The runtime is the installed driver's.** `_nvngx.dll` lives in the driver store, and the
store keeps the packages of the drivers that were replaced. DLSS 5 NR used to take the first
one the store listed, which is the oldest: on a machine with three, it ran on the runtime of
a driver two versions back (32.0.15.9186) while DLSS Super Resolution, which asked the
registry, ran on the installed one (32.0.16.1656). Both ask the registry now, and only when it
names none take the newest the store holds (`Source/DLSS/NgxRuntime.h`).

### An evaluation that fails

The renderer switches DLSS 5 NR off rather than fail on every picture, and until now nothing
switched it on again but the toggle key: one evaluation the GPU did not answer within two
seconds, and the rest of the film went without. The session is now started again from
nothing two seconds later, twice at most, and again after a seek.

Made to fail on purpose in MPC-HC, every hundredth evaluation (`MPCVR_DLSSNR_FAIL_AT=100`
in the player's environment): 99 pictures with it, 50 without while the film plays on, back
for 99, the same once more, then off -- until the seek, which brings it back, as the toggle
key does. Starting the session again takes about 0.7 s, during which 16 pictures were not
shown. The statistics say what happened (`DLSS 5 NR : unavailable: ...`), and so does the
trace (see *Diagnostic tools*).

### What it was put through

In MPC-HC, a 1080p film at 25 fps on a television at 25Hz, with the trace saying for every
picture whether DLSS 5 NR ran on it: the toggle key while playing, while paused, and three
times within a second; seeks short and long, forwards and back, three in half a second;
subtitles next, off and on; another sound track; pause and play; out of fullscreen and back;
the next file and the previous one. DLSS 5 NR was back after each: 2 403 pictures of 2 581,
the rest being the stretches it was switched off for and the two to five pictures a restart
loses.

The same handling, shorter, in each way it can be set up:

| | pictures | DLSS 5 NR ran on |
|---|---|---|
| the shaders converting instead of the video processor | 1 131 | 1 015 |
| after upscaling, at 3840x2160 | 1 014 | 482 |
| without the stabilizer | 1 152 | 1 047 |
| the stabilizer on the shader detector, since removed | 1 151 | 1 047 |
| Optical Flow, vectors not given to the network | 1 151 | 1 047 |
| DLSS Super Resolution after it | 1 137 | 1 033, and DLSS SR on 1 106 |
| a 4K HDR film at 23.976 fps, the network at 3840x1600 | 1 010 | 480 |

No fault in any of them. The network takes 14 to 15 ms of GPU at 1920x1080 on an RTX 4060,
45 ms at 3840x1600 and 62 ms at 3840x2160, which is longer than a frame lasts: that is the
second row and the last, where about half the pictures are left out before they are drawn
and the film stays with its sound (see *A refresh chosen for every picture*).

And with *Use the video processor for resizing* ticked, the processor enlarging what the
network leaves (see *Who resizes while DLSS runs*). The same handling with the toggle key
out of fullscreen as well, where the processor reduces instead:

| | pictures | DLSS 5 NR ran on | of which the processor resized |
|---|---|---|---|
| RTX Video HDR, no Super Resolution (Y410) | 1 504 | 1 345 | 1 345 |
| RTX Video HDR, Super Resolution (P010) | 1 499 | 1 314 | 1 314 |
| the same with the chroma replacement (Y410) | 1 504 | 1 342 | 1 342 |
| SDR, no Super Resolution | 1 485 | 1 320 | 1 320 |
| SDR, Super Resolution | 1 493 | 1 226 | 1 226 |
| an interlaced clip, 1080i, no Super Resolution | 2 137 | 1 883 | 1 883 |
| the same, Super Resolution | 1 506 | 1 251 | 1 251 |
| an HDR10 film, 1920x800, Super Resolution | 1 430 | 1 284 | 1 284 |
| an HDR10 film, 3840x1600: resized in a window only | 1 372 | 816 | 96 |
| DLSS SR ticked as well: it enlarges, not the processor | 1 487 | 1 323 | 0 |
| a Dolby Vision film: the processor is not in the chain | 1 317 | 612 | 0 |

One fault came out of it, and it was an old one: with *Apply after upscaling*, coming back to
fullscreen left the network's textures at a size the picture and the window had in common on
the way (2122x1022 on the way to 3840x2160), every picture was then refused for not fitting
them, and DLSS 5 NR stayed off for the rest of the film with its lines still in the
statistics -- 0 pictures of 178 in the build before, 84 of 164 now, which is every picture
the network has the time for at that size.

### A working size below the picture's

The network costs in proportion to the pixels it is given, and a 4K film gives it more than an
RTX 4060 can carry in the time a picture lasts. *Working size*, on the DLSS 5 NR tab, runs it on
the picture reduced -- 50 to 100 per cent of its size each way, in steps of 5, or Auto, the default
since December 2026 (below) --
and carries what it changed back onto the picture at its own size. Game injectors such as
OptiScaler offer the same trade. The DLL has a parameter whose name promises it,
`DLSSNR.ScalingRatio`, and it does nothing: set to 0.5, `--tnrscale` measured the same pictures
to the hundredth of a decibel and the network in the same time, 60.8 ms at 3840x2160 against
60.7. So the reduction is the renderer's (`Source/DLSS/DlssCompose.cpp`,
`Shaders/d3d11/ps_dlss_compose.hlsl`):

1. the picture is reduced with Lanczos into the network's input;
2. the network and the stabilizer run at that size, as they do at any other;
3. the change between their input and their output is enlarged with Catmull-Rom and added to
   the picture.

The picture keeps its own fine detail and its own grain, and the network's change reaches it
down to the detail the working size holds. Nothing else in the chain moves: the pass still
takes and gives the picture at the source's size, or at the window's after upscaling, and
whatever resizes goes on resizing after it. At 100 nothing is reduced and the pass is what it
was. The statistics give the working size a line under the `DLSS 5 NR` step, `working`, with what
the reduction and the composition cost; the trace's note says it too.

Measured with `dlssnr_harness --tnrscale` on a 4K film frame (`4K1.png`, 3840x2160) with fresh
grain on every picture and the filter's default settings, against the network and the
stabilizer at the full size, frame for frame (PSNR, RGB, dB; still picture, 8 measured
pictures after 12):

| working size | network at | the picture as it is | the network's output enlarged | the change carried back |
|---|---|---|---|---|
| 80 % | 3072x1728 | 42.56 | 47.03 | 53.87 |
| 75 % | 2880x1620 | 42.56 | 46.55 | 53.73 |
| 70 % | 2688x1512 | 42.56 | 45.53 | 51.86 |
| 60 % | 2304x1296 | 42.56 | 44.01 | 49.77 |
| 50 % | 1920x1080 | 42.56 | 42.43 | 48.20 |

The output enlarged loses the grain: its picture-to-picture change falls from 0.0054 to 0.0033
at 80 % and 0.0021 at 50 %, where the network at the full size keeps the input's. The change
carried back keeps it (0.0054 at every size). On a pan of 2 by 1 pixels a picture the same
holds, 0.3 to 1 dB higher (54.84 dB at 80 %, 48.48 at 50 %). The smaller the working size,
the stronger the change: projected on the full-size one it is 100 % of it at 80 %, 105 % at
75 %, 108 % at 70 %, 114 % at 60 % and 115 % at 50 %. *Intensity* tempers it if it shows.

Two other ways of carrying the change back were measured and left in the bench. A joint
bilateral enlargement, guided by the picture's own colours, came within 0.13 dB of Catmull-Rom
either way at every size and setting tried, for the same cost. A guided filter, fitted between
the network's input and output and applied to the picture, took the grain away: with the
regularisation at 0.001 it landed further from the network at the full size than the picture
left alone (39.2 to 41.9 dB), and at 0.0001 it kept half the grain and stayed 3.8 to 7.5 dB
under Catmull-Rom.

What it costs on the RTX 4060, from the same suite: the network as the filter times it, and a
whole picture through the reduction, Optical Flow, the network, the stabilizer and the
composition, waited for:

| working size | 3840x2160: network | whole | 3840x1600: network | whole |
|---|---|---|---|---|
| 100 % | 60.7 ms | 65.0 ms | 43.8 ms | 47.4 ms |
| 90 % | 51.3 | 56.6 | 35.7 | 39.9 |
| 80 % | 37.0 | 41.2 | 28.0 | 32.2 |
| 75 % | 34.1 | 37.8 | 24.4 | 28.5 |
| 70 % | 29.4 | 33.0 | 21.6 | 25.4 |
| 60 % | 21.3 | 25.1 | 14.9 | 18.2 |
| 50 % | 15.4 | 18.9 | 11.7 | 14.0 |

The reduction takes 0.35 to 1.0 ms and the composition 0.4 to 1.1.

And in MPC-HC, 40 s of each film from 10 minutes in, the television at 24Hz, with the trace
(`pacing_report.py --dlss`). A picture is drawn in the time the network takes and 11 to 16 ms
more -- the decoded 4K HDR picture converted, Optical Flow, the stabilizer, the composition --
and one that does not fit the 41.7 ms a picture lasts is left out undrawn:

| film | working size | drawing (median) | pictures drawn |
|---|---|---|---|
| a 3840x2160 HDR film | 100 % | 71.6 ms | 440 of 873 |
| | 75 % | 51.4 ms | 462 of 908 |
| | 60 % | 36.6 ms | 876 of 911 |
| | 55 % | 32.5 ms | 910 of 912 |
| | 50 % | 29.0 ms | 907 of 909 |
| a 3840x1600 HDR film | 100 % | 56.6 ms | 432 of 856 |
| | 75 % | 36.1 ms | 881 of 885 |
| | 70 % | 32.7 ms | 884 of 886 |
| | 60 % | 25.7 ms | 890 of 892 |

Where every picture but a few was drawn, those few are the first, while the session starts,
and one more in the 3840x1600 film at 75 %, 9.4 s in. On this card a 3840x2160 film wants 55 %
and a 3840x1600 one 75 %; a faster card wants less taken off, and the statistics' *Total* line, against
the frame it names, says how much room is left. A new working size is taken on Apply, and the network starts
again at it: seven pictures went undrawn in the bench while it did
(`playback_test --nrscale 100 --nrscaleto 70`).

**Auto** finds that size (`CNRWorkingSize`, `Source/DLSS/DlssTiming.h`). It goes by what is lost, and not by
what might be: a card that keeps up is left by its driver at the clock that takes, and its times then say it
is nearly too slow. So a film that loses no picture is left whole. One that does -- more than one in 32, over
twelve pictures drawn first and 48 after -- has its card at the full clock, and is timed: the network on its own
queue, the whole picture on the renderer's, from its first command to its last. The difference is what the
rest of the chain takes, and the size chosen is the largest that, with that and the pictures the frame
generation makes, stays under 85 % of a frame, one step of 5 % smaller at least. The network starts over at it,
and the film is watched again. After some ten seconds, or four changes, nothing moves until the film, the
picture or a setting does, so that the size cannot swing. Played on the times of the two tables
(`dlssnr_harness --tcadence`), it settles at 55 % for the 3840x2160 film in two changes and at 70 for the 3840x1600
one in one, some 30 to 40 pictures lost on the way, and leaves a 1080p film whole. In MPC-HC, on another
3840x2160 film whose chain takes less, it took 75 % in 1.4 s at 60 Hz and at 24 (70 % on an HDR one at 23.976): 12 to 15
pictures went without the network on the way and none in the twenty seconds after, where 100 % held by hand
lost 92 of 379.
With the frame generation on, a film far behind loses none of its own pictures: it loses the made ones. So
since 3.9.3 a picture that came short of a made frame counts as well, more than one in eight of them, and the
size is then the one the times give. DLSS 5 NR with Neural Deblock and FSRCNNX 16 AR, the frames VFG's, a 24 fps
film at 60Hz on a 4K screen: with the clock of the RTX 4060 held to 1700 MHz, 39 frames a second and none in
time at 100 %, 60 at 60 % since; held to 1100, an RTX 3050's pace, 22 a second and no frame made at all, 60 at
50 %, the frames EchoFG's. What the card takes for a pixel
is kept while the player is open, and the size with the film's own: the next film of that size starts at it.
Without render ahead Auto is 100 %. The statistics say `55 % (2112x1188), Auto`, and the pacing trace notes each
change.

Optical Flow measures the film's picture once for every step (*Optical Flow, once*), before
DLSS 5 NR, and the stabilizer and the network take its motion brought to the working picture.
*Motion vectors resolution* (*Optical Flow resolution* until December 2026), on the Frame
generation tab since then, is a fraction of the film's picture: at 1/2 a 3840x2160 film is measured at 1920x1080 whatever the working size. At Auto, the
default, the measurement is as fine as the finest step that runs asks for, DLSS 5 NR its working
picture divided by 1, 2 or 4 by its height as the stabilizer always did, and never finer than the
film's picture nor coarser than a quarter of it.

The rest of this section was measured when the divider was DLSS 5 NR's own, on its working
picture. `--tnrscale --nrflow N` forces the divider at every working size below the full one. From 270
lines of flow to the working picture itself, 2112x1188 to 3072x1728, on the still picture, the
pan and a 1152x768 object moving over the picture, the result moved by half a decibel at most,
on the pan, where the finest flow came lowest; what the stabilizer drags across the moving
object (`obj dev`, its mean distance from the network without it) went down by 0.0001 at most
with a finer flow, a fortieth of an 8-bit level, where going from 80 to 55 % adds 0.0004.
Optical Flow took 0.6 ms at 480x270, 2.1 ms at 1728x972 and 6.8 ms at 3456x1944, Full at 90 %.
So the divider is left to the viewer, and Auto keeps every film where it always was.

2/3 came later, between 1/2 and Full, and was measured the same way (21 November 2026, 1/2,
2/3 and Full in turn). On the moving object it keeps nearly all Full gives: `obj dev` 0.00076
at 60 % where 1/2 leaves 0.00080 and Full 0.00075, 0.00093 at 55 % with Full, 0.00096 at 1/2.
The still picture does not move, to 0.02 dB, and the pan falls between the two, 54.55 dB at
80 % where 1/2 gives 54.86 and Full 54.46. It costs about a quarter of what Full adds over
1/2 (the cost table under *Temporal stabilizer*).

---

## Temporal stabilizer

The network blends each frame with its own previous output (`CC_Control_History_Blend`,
`dlssnr_prev_output`). A game keeps that history aligned with motion vectors; video has
none, and the result is a luminance shimmer: on real pictures, plain DLSS shows 1.14 to 1.33
times the low-frequency flicker of its own input, and a moving object up to twice its own. The temporal suites of the harness (below)
measured what this DLL does with its inputs:

- **Motion vectors steady the network, and it reads their direction.** Their convention could
  be found (pixels, current to previous, scale 1). Given as `DLSSNR.MVec`, they make it keep
  more of its effect and shimmer less than its own input; on a still picture, where the motion
  is zero, any zero vectors will do, but where something moves the same vectors inverted leave
  a moving object shimmering 1.7 to 2.6 times its input's, against 0.7 to 0.8 the right way
  round (`--tstab`, below).
  An earlier note here said correct, inverted and absent vectors measured the same: they do
  not. Depth changes nothing.
- **Left alone, the history does nothing measurable**: it measures the same as no history.
- **`DLSSNR.ControlMask` steadies, but it strips the effect.** It weighs the history per
  pixel, and with any mask bound only 10 % (mask at 1) to 36 % (mask at 0, a frozen picture)
  of the network's change to the picture is left (`--teffect`, on a photo). The first version
  of this stabilizer drove that mask from a motion detector; in the player it looked exactly
  like DLSS turned off. DLSS5-Reshade-AIO leaves the parameter unused as well.

So the stabilizer works **after** the network and never touches its inputs
(`Source/DLSS/DlssStabilizer.cpp`, `Shaders/d3d11/ps_dlss_stabilize.hlsl`):

1. **Only the effect is steadied.** The network's change to the picture, E = output − input,
   is filtered over time and added back to the current input. The video itself is never
   delayed, so a cut or fast motion cannot leave a ghost of the picture — at most of the
   enhancement.
2. **The history is clamped** to the range of E in the current 3×3 neighbourhood, ± 0.02, so a
   wrong motion estimate cannot drag old values far.
3. **Motion** comes from **NVIDIA Optical Flow**: forward and backward flow from the driver's
   `nvofapi64.dll` (4×4 grid, medium quality), measured once a picture for every step
   (*Optical Flow, once*), on the film's picture at *Motion vectors resolution*, which the Frame
   generation tab's *Motion vectors* hold -- 1/4, 1/3, 1/2, 2/3, Full, or Auto, the default, as
   fine as the finest step that runs asks for: for the stabilizer its working picture divided by
   1, 2 or 4 by its height, 960x540 for a 1080p film. At 2/3 a flow pixel covers one and a half
   picture pixels each way, and each counts in it for the part it covers. The stabilizer always
   takes the raw vectors, which it was measured with. The history is moved along the vectors, so moving areas are steadied too. A
   vector is trusted according to its forward/backward consistency, its matching cost, and
   how well the previous input's luma, kept in the history's alpha and moved along it, matches
   the current one; where trust falls,
   the network's output for that picture is used as it is.

   If Optical Flow cannot start (a GPU older than RTX 20, an old driver), nothing is
   steadied: every picture goes through as the network left it, and the statistics and the
   page's status line say why. Until 2026-10-15 a shader detector stood in, and could be
   chosen instead: four passes at a quarter of the resolution, with a noise floor measured
   on the video, a dilation and an 8-picture hold. Without vectors it steadied only what
   stood still (its row below), and it was removed with its setting.
4. **The vectors also go to the network** as `DLSSNR.MVec`, from the same Optical Flow and the
   same picture, whatever the stabilizer's strength, cleaned with the camera model as DLSS Super
   Resolution's are unless *For DLSS 5 NR*, in the Motion vectors group, says *Raw*
   (`CDlssStabilizer::ForDlssNR`, and *DLSS Super Resolution* below): each block drawn to the
   picture's global motion, refined on the flow frames, unless it moves on its own, and then
   searched again on the frames. The
   stabilizer itself still warps its history with the raw vectors it was measured with. Until
   2.0 this was a box on the page, off by default, and it sent the raw vectors; until the motion
   vectors had a group of their own, a stabilizer at 0 sent none.

Only a new picture moves the history on. A redraw — paused video, the OSD, a change that
brings no new picture — is steadied again against the same history as its picture, so it
shows what changed without taking a second step.

Measured on a photo with grain and 8×8 block noise, 1920×1080 windows moving with known
motion (`--tstab`, default network settings, RTX 4060). Flicker is the frame-to-frame change
of blurred luma, compensated by the true motion, as a ratio to the input's; on a moving object
it is taken inside the object, compensated by the object's own motion. *Effect* is how much of
plain DLSS's change to the picture is left, over the picture and on the object:

| | Still | Slow pan | Pan | Around an object | The object | A fast object | Cut | Effect |
|---|---|---|---|---|---|---|---|---|
| Plain DLSS | 1.16× | 1.19× | 1.19× | 1.33× | 1.83× | 2.18× | 1.14× | 100 % |
| Stabilizer, no vectors to the network (until 2.0) | 1.01× | 1.02× | 1.02× | 1.05× | 1.07× | 1.13× | 1.01× | 98–100 % |
| Stabilizer, true motion, no vectors to the network | 1.01× | 1.01× | 1.01× | 1.02× | 1.06× | 1.10× | 1.01× | 98–100 % |
| Raw vectors to the network + stabilizer (the box, until 2.0) | 0.97× | 0.98× | 0.98× | 0.99× | 0.93× | 0.97× | 0.97× | 114–129 % |
| **Cleaned vectors + stabilizer (now)** | **0.93×** | **0.94×** | **0.93×** | **0.93×** | **0.92×** | **0.97×** | **0.93×** | **114–127 %** |
| The same, stabilizer at 50 | 0.86× | 0.89× | 0.87× | 0.87× | 0.81× | 0.89× | 0.87× | 115–128 % |
| Cleaned vectors, no stabilizer | 0.81× | 0.88× | 0.82× | 0.83× | 0.75× | 0.87× | 0.83× | 116–129 % |
| True motion to the network, no stabilizer | 0.81× | 0.88× | 0.82× | 0.82× | 0.71× | 0.81× | 0.83× | 115–132 % |
| The same, inverted | 0.81× | 0.99× | 1.21× | 0.84× | 1.68× | 2.59× | 0.83× | 99–120 % |

The object moves 4 pixels a frame over the still picture, the fast one 12 over the slow pan.
Without vectors the stabilizer removes nearly all the flicker DLSS adds, moving content
included, and stays within 0.0005 of plain DLSS on average. With the vectors the network
steadies itself: alone, it shimmers less than its own input, a moving object included, and
keeps 14 to 27 % more of its effect. That is what the box used to warn of as rendering
differently around moving objects — more of the effect, nothing broken: behind the object,
where it was in the last eight frames and no longer is, the picture differs from the same run
with no object at all by 3.4 to 3.9 thousandths of luma against 2.9 to 4.0 without vectors
(×1000, at a quarter of the resolution), and exact vectors leave the same, 3.5 to 4.0: the
larger effect building up again on what the object uncovers. The raw vectors the box sent
steadied less, and least on a film that weaves: on the wall of *film A* (below), DLSS 5 NR and the
stabilizer shimmered 1.21 times the source without vectors, 1.12 with the raw ones, 1.04 with
the cleaned ones (`--tsrclipnr`).

The stabilizer, which steadies the effect and leaves the video's own flicker alone, gives
back part of what the network, given vectors, takes out of the input: 0.93× at 100 against
0.81× without it, 0.86× at 50. That is the slider's to decide, by eye. At 0 the stabilizer
does not run and the network keeps its vectors, the *Cleaned vectors, no stabilizer* row; until
the motion vectors had a group of their own, 0 took them away too, and left plain DLSS's 1.16×
to 2.18×. A variant filtering the whole output, TAA-style, was
measured too and dropped: it steadies more by also smoothing the video itself, its grain and
its edges.

Checked in the harness (`--tstabport`): the filter's own class, with its shaders embedded as
in the filter, measures exactly what the reference passes measure — every sequence, alone and
giving the network its cleaned vectors — and each of its redraws shows, bit for bit, what its
picture showed. The same check puts the flow frame itself against the box computed on the CPU,
at a whole factor and at 2/3: within one step of 8 bits on every flow pixel, which is rounding.

Cost on the RTX 4060 at each *Motion vectors resolution* (`--tstabbench`, GPU time per
picture, a moving picture, the flow's size after it): Optical Flow with its passes and the
stabilizer together, and in brackets the same without the network's cleaned vectors. Measured
on 21 November 2026, when 2/3 was added:

| Working size | 1/4 | 1/3 | 1/2 | 2/3 | Full |
|---|---|---|---|---|---|
| 1920×1080 | 1.30 ms (0.94), 480x270 | 1.42 ms (1.03), 640x360 | 1.85 ms (1.25), 960x540 | 2.42 ms (1.62), 1280x720 | 3.97 ms (2.58), 1920x1080 |
| 3840×2160 | 3.46 ms (2.68), 960x540 | 4.06 ms (3.05), 1280x720 | 5.66 ms (3.93), 1920x1080 | 7.73 ms (5.28), 2560x1440 | 13.53 ms (9.06), 3840x2160 |

2/3 sits between 1/2 and Full: at 2160p it costs 2.1 ms more than 1/2 and 5.8 ms less than
Full. The cleaned vectors cost 0.4 to 0.8 ms at 1080p and 0.8 to 2.4 ms at 2160p below Full:
the global motion, its refinement and the block passes, the same DLSS SR runs on its own picture.

The CPU side stays under half a millisecond: nothing waits for the GPU. Memory: about 62 MB
at 1080p — the history and the result at the working size, and the vectors — and 242 MB at
2160p, plus the Optical Flow engine's own buffers. With the stabilizer at 0, its history is
not allocated and it does not run; Optical Flow still measures, for the network's vectors.

The detector was validated against a perfect motion map on synthetic sequences (`--tdetect`,
removed with it): no lag on fades and slow pans, no added smear around moving objects, and
repeated pictures (variable frame rates, 25p stored as 50p) handled like the perfect map. It
was still the weaker of the two everywhere anything moved, and the page offered it beside
Optical Flow, which every card DLSS 5 NR runs on has.

---

**A sharper history, tried and left out** (December 2026). The history is read with a bilinear, which softens
a picture a little each time it falls off a whole pixel, and it is read again on every picture. Read by
Catmull-Rom (`dlssnr_harness --tstabsharp`), on the network's own output at 1080p, the finest part of what the
network adds keeps 79 % of itself instead of 73 on one film scene and 72 instead of 67 on a tracking shot, and
0.1 to 3 points more on pictures panned at known speeds. But the two pictures are 0.03 to 0.04 of an 8-bit
code apart on average, and under one code but for a pixel in a thousand: nothing to see, side by side or
twenty times amplified. The shimmer is the same, the flicker of the finest detail the same to 6 % more, the trail
behind an object 2 % longer, the pass 0.73 ms instead of 0.59 at 2160p. What the bilinear loses is mostly
what the clamp to the neighbourhood and the average take anyway. The bilinear stays;
`MPCVR_STAB_HISTORY=1` in the player's environment reads the other, to be looked at.

## DLSS Super Resolution (experimental)

**Use DLSS Super Resolution for upscaling**, in the **NVIDIA DLSS Super Resolution (experimental)**
box on the **Scaling** tab beside the other
enlargers, enlarges the picture with DLSS Super Resolution instead of the **Upscaling** method,
which is then greyed. It is independent of DLSS 5 NR: another DLL, another session, and it works with NR on
or off. When NR runs before upscaling, SR takes its output.

**Also run when no enlarging is needed (DLAA).** DLSS only enlarges, so a film already at the
screen's size -- 4K on a 4K screen -- never reached it at all. With this ticked it runs there
too, at the picture's own size, rebuilding it without changing its scale; `QualityModeFor`
asks NGX for `NGX_PERFQUALITY_DLAA` at a ratio of one, which is the mode games call DLAA. The
statistics' Scaling step says so: `3840x2160 -> 3840x2160 DLSS SR DLAA/M`. Off, the same film
reads `DLSS SR : initialised` under it and no pass runs.

It costs a whole DLSS pass at the screen's size, which is the most expensive place to put one.
Measured here on an RTX 3050, with `playback_test --dlaa --size WxH --window WxH`, per frame:

| picture | DLSS SR | optical flow | fits 41.7 ms (24 fps)? |
|---|---|---|---|
| 1280x720 | 12.6 ms | 3.3 ms | yes, sync -7.0 ms, 0 skipped |
| 1920x1080 | 14.0 ms | 2.7 ms | yes, sync -6.3 ms, 0 skipped |
| 3840x2160 | 70.0 ms | 4.5 ms | **no**, sync ran out to +4.3 s |

So on this card it is for 1080p and below, and 4K DLAA is out of reach; a faster card moves
that line. Render ahead cannot rescue it -- it hides latency, not a pass that takes longer
than a frame. The honest check is the statistics box: *skipped* staying at 0 and the sync
offset staying put.

**After the downscalers.** A picture larger than the screen -- a 4K film on a 1440p screen, or in
a window -- never reached DLSS either: it only shrinks. With the same box ticked, the
*Downscaling* method now brings it to the screen's size first, as it did, and DLSS runs on that
at a ratio of one. It resizes nothing: the downscaler does, and DLSS only cleans what it leaves.
The downscaled picture goes straight into DLSS's input, turned and flipped by nothing, and the
pass after DLSS turns, flips and places it at a ratio of one. Its Optical Flow measures the
downscaled picture. The Scaling step names both: `3840x2160 -> 2560x1440 Spline36, DLSS SR
DLAA/M`, its time the downscaler's and DLSS's together. A picture that grows one way and shrinks
the other is left as it was.

Measured on the RTX 4060 on 21 November 2026, with `playback_test --dlaa --only 2` (DLSS SR,
render ahead on), against the same run without `--dlaa`:

| picture, shown at | Scaling step | without DLAA | optical flow | ready in | sync offset, skipped |
|---|---|---|---|---|---|
| 1920x1080 at 1280x720 (`--size`) | 2.2 ms | -- | 1.1 ms | 6.2 ms (3.4) | -0.6 ms, 0 |
| 3840x2160 at 2560x1440 (`--file`, an HEVC clip) | 7.7 ms | 0.6 ms | 1.4 ms | 18.3 ms (9.5) | +2.0 ms, 0 |

The 4K row is a real clip because the bench's own 3840x2160 film cannot be made at 24 fps on
this machine, with or without DLAA: the sync offset ran out to over five seconds both ways. On
that clip, a paused picture with DLAA lies 0.40 of a level from the one the downscaler alone
leaves, none of its values more than 24 apart: in its place, the right way up.

**How it runs.** Unlike the NR snippet, this feature runs on Direct3D 11 through the display
driver's NGX runtime (`_nvngx.dll`), which loads `nvngx_dlss.dll` itself: no second device,
no shared textures, no waits (`Source/DLSS/DlssSR.cpp`). Every call into NGX runs in a
separate device context state, so NGX's compute bindings never reach the renderer's passes;
the harness checks that the renderer's own resize gives the same picture, bit for bit, before
and after an evaluation. Several things were settled by measurement: the runtime's
`NVSDK_NGX_D3D11_Init_Ext` works (its plain `Init` answers `OutOfDate` once a current snippet
is on the path, and `Init_ProjectID` with the documented argument order crashes), and its
`Shutdown1(device)` crashes where `Shutdown()` ends the session cleanly, leaves an NR session
in the same runtime working, and allows a new one.

**Inputs.** Video has no jitter and no depth: the input is the picture at its own size, the
depth a constant plane, and the motion vectors come from NVIDIA Optical Flow at about 540
lines, measured once on the film's picture for every step that wants it (*Optical Flow,
once*) and cleaned up as described below. A redraw gets no vectors. The quality mode follows the
scale (Quality below ×1.6, Balanced below ×1.85, Performance below ×2.5, Ultra Performance
above) and DLSS picks the model for it unless a preset is set: with 310.9.1, **M** at ×2, **L**
at ×3, **K** below.
Past ×4 DLSS stops there and the resize shaders do the rest; where the picture does not grow
on both axes, or no feature can be made for a size, the Upscaling method runs as before.

**Still backgrounds and the edges.** DLSS resamples its history along the vectors it is given,
and Optical Flow's raw vectors are wrong on a still, grained picture: most blocks by a fraction
of a pixel in every direction, some by several pixels, and worst along the frame's edges, where
a block has no neighbours on one side. A still background shimmered like heat haze, and the
grain stayed in a band along the edges, where vectors leaving the picture made DLSS drop its
history. The vectors now go through these passes before DLSS
(`Shaders/d3d11/cs_dlss_global_motion.hlsl` and `cs_dlss_global_refine.hlsl`, then PASS 4 and
PASS 3 of `ps_dlss_stabilize.hlsl`, `CDlssStabilizer::ForDlssSR`):

- **the picture's global motion**: the median of the blocks that can be trusted — forward and
  backward flow agree, the match is good, the vector stays in the picture — exact to the
  engine's 1/32 of a pixel, measured on the GPU with nothing waiting for it. The median of all
  blocks is not enough: on heavy grain the flat areas, where only the grain changes, give a
  coherent wrong motion that moved it 0.6 to 4 pixels on four film frames out of six. The
  median is then refined on the two flow frames themselves, as a translation, and taken as it
  is however small (*A film that weaves*, below). The camera model, *Camera* in the Motion
  vectors group and the Auto of *For DLSS SR*, refines it on the two frames blurred first, 2.5
  flow pixels, which takes the grain out of what it matches, and as a camera moves -- a
  translation, a zoom and a rotation, a similarity. A zoom, which a translation cannot follow,
  left the DLAA on grained film 12 to 14 dB from exact motion (`--tdlaa`), and *For DLAA* takes
  it strict by default (*The DLAA Picture cleaner*, below);
- **each block** keeps a motion of its own only if it lies more than 0.75 to 1.5 pixels from the
  global motion and the trusted blocks around it share it (see *Moving subjects* below);
  otherwise it takes the global motion. A block pointing out of the picture where the global
  motion does not is noise as well.

A still background thus gets the motion of the whole picture — none, or the film's weave —, a
pan the pan, and what moves on its own keeps its vector. `--tsrstill` measures it on six 4K film frames, each halved and grained
anew on every frame, then enlarged twice: 40 still frames, an object crossing them, a slow pan
(0.7 pixel a frame) and a pan (3.8 pixels a frame). *Shimmer* is how much the structures of a
still picture move from one frame to the next, *grain flicker* how much the grain left does,
both ×1000 on luma; PSNR in dB.

Measured on the RTX 4060, averages over seven film frames:

| | Light grain | | | | Old film grain | | | |
|---|---|---|---|---|---|---|---|---|
| Vectors | Shimmer | Grain flicker | Slow pan | Pan | Shimmer | Grain flicker | Slow pan | Pan |
| Raw (up to 1.2) | 0.69 | 1.12 | 48.2 | 48.3 | 1.88 | 2.92 | 42.9 | 42.9 |
| Snapping alone (first version) | 0.76 | 0.95 | 48.3 | 48.6 | 1.68 | 1.97 | 43.2 | 43.5 |
| The median global motion (until 2.0) | 0.76 | 0.91 | 48.6 | 48.7 | 1.62 | 1.96 | 43.6 | 43.8 |
| **Cleaned (now)** | **0.73** | **0.89** | **50.9** | **50.7** | **1.62** | **1.97** | **44.8** | **45.2** |
| Camera | 0.68 | 0.85 | 51.6 | 51.5 | 1.66 | 2.05 | 45.3 | 45.8 |
| Exact (not available in playback) | 0.84 | 0.87 | 52.1 | 52.2 | 1.84 | 1.80 | 45.2 | 46.5 |

The shimmer falls to the level of exact vectors, or under it, and the refined global motion
gains the pans 1.2 to 2.3 dB over the median. The camera model gains them a further 0.5 to 0.8
dB, and under light grain takes a little off the shimmer of a still picture as well; under old
film grain a still picture pays a little for it: 2 % more shimmer, 4 % more grain flicker and 1
% more grain left, for a PSNR 0.06 dB higher. It was a choice while *Cleaned*, the global motion
as a translation alone, was the default; since December 2026 the camera model is *For DLSS SR*'s
Auto and *Cleaned* is offered no more, the pans gaining more than that still picture loses. The
raw vectors' shimmer was low only where they held still in the middle of the
picture: along the edges they were off by 8.6 pixels on light grain and 18 pixels on old film
grain in the outermost 4 pixels, shimmered there 1.7 to 2.2 times as much and left 23 to 27 %
more grain than exact ones; now 0.5 pixel, and 5 % more grain (4 % on light grain and 11 % on
old film grain with the camera model). With exact vectors DLSS keeps a slight edge effect of its
own: on one film frame, a 32-pixel guard band — the picture mirrored on every side — took a
further 7 to 10 % off the grain flicker in the outermost band and left the grain as it was; not
worth 9 % more DLSS time, so there is none. The filter's passes match the same computed on the
CPU, on still, panned and zoomed pictures: the global motion exactly, the vectors to their
texture's precision, 0.016 pixel (`--tsrport`).

**Moving subjects.** What moves on its own kept Optical Flow's vector, and its error with it:
on a subject crossing a still background, the vectors DLSS got were off by 1.4 pixels (RMS) on
light grain and 2.2 on old film grain, and under heavy grain the engine also underestimates the
motion itself, by 0.4 to 0.8 pixel of 2.9, the same way on every block. The subject shimmered
as a still background did with the raw vectors. PASS 4 now cleans what keeps its own motion,
one block at a time:

- Optical Flow reads a flow frame boxed a little wider — 4×4 source pixels per flow pixel at
  1080p instead of 2×2 — which takes grain out of what it matches;
- each block climbs from its own vector to the motion the trusted blocks around it share: a
  mean shift over the 7×7 blocks around it, weighted by trust and by closeness to within a
  pixel, so that the background, a pixel or more away, never joins in. It keeps that motion if
  at least four blocks' worth of trust, and a tenth to a third of the window's, share it;
- where the picture has texture, the kept vector is searched again on the two flow frames, in
  steps of a half, a quarter and an eighth of a flow pixel, which undoes the engine's bias;
- then it is blended with the vector found one picture earlier where the content came from,
  when the two agree (0.3 for the new one).

| | Light grain | | | Old film grain | | |
|---|---|---|---|---|---|---|
| Vectors | Subject shimmer | Subject PSNR | Pan shimmer | Subject shimmer | Subject PSNR | Pan shimmer |
| Raw (up to 1.2) | 1.20 | 44.2 | 1.07 | 2.36 | 41.2 | 2.40 |
| Snapping alone (first version) | 1.20 | 43.7 | 0.91 | 2.52 | 41.2 | 1.59 |
| The median global motion (until 2.0) | 0.84 | 44.3 | 0.83 | 1.95 | 41.6 | 1.45 |
| **Cleaned (now)** | **0.84** | **44.3** | **0.31** | **1.94** | **41.6** | **0.86** |
| Camera | 0.84 | 44.3 | 0.26 | 1.95 | 41.6 | 0.81 |
| Exact (not available in playback) | 0.31 | 43.8 | 0.19 | 0.85 | 41.1 | 0.45 |

*Shimmer* is the same measure taken on what moves, against the frame before at the place it
came from: the subject inside its outline, the pan away from the edge it enters by. The subject
shimmers 30 % less on light grain and 23 % less on old film grain than with the first version,
its PSNR passes that of exact vectors, and its vectors are off by 0.6 and 1.2 pixels; pans,
whose global motion is refined, shimmer 63 % and 41 % less than with the median, and 68 % and
44 % with the camera model. Still pictures
lose nothing to any of it: against the snapping alone the grain left and the PSNR are the same
or better. A few false motions still survive on flat areas of a still picture, where any
offset matches. What was tried to take them out — weighing each block's say by its texture,
checking each kept vector against the frames, requiring the same motion two pictures running,
asking a larger share of the window — took moving subjects' motion away as well, or cost the
slow pan under heavy grain, and was left out. Subjects still shimmer more than with exact
motion, chiefly under heavy grain, where a block of low contrast cannot tell its own motion from
the grain's: hence *Experimental* on the option.

**A film that weaves.** On film a background that holds still is not still: the frame moves in
the gate, and a scanned picture moves by a fraction of a pixel from one frame to the next. On
*film A*, the wall behind the actors at 00:32:24, which shimmered under DLSS SR, moves
0.48 source pixel a frame on average, and 62 % of the frames more than 0.4. The median of
Optical Flow's blocks came out short of that motion, and under the 0.4-pixel dead zone PASS 4
then had on 77 % of the frames: DLSS was told the wall had not moved, resampled its history to
the wrong place, and the wall shimmered more than the source itself. Finer flow, at the
source's size and with the median, brought it only to 0.77 of the source's shimmer, for 3 ms
more.

So the global motion is now refined on the two flow frames (`cs_dlss_global_refine.hlsl`): two
Gauss-Newton steps on the brightness difference, from the median, leaving out the 16×16 groups
whose difference passes 2.5 times the median group's. Those are what moves on its own: actors
walking a pixel or two a frame lie within Optical Flow's noise of the weave, and taken in they
left the estimate 0.34 pixel off; left out, 0.02. And the dead zone is gone: a small motion
taken to zero measured worse, on films that hardly move, than the same motion followed.

`--tsrclip` measures DLSS SR on a film's own frames, against the film's own motion, written by
`clip_motion.py`, which registers each frame on the one before at the source's size, with what
moves on its own left out. The figure is the shimmer of what holds still once that motion is
taken out, against the source's own:

| | *Film A*, the wall | *Film B* (1932) | *Film C* (1950) |
|---|---|---|---|
| The film's weave, pixel a frame | 0.48 | 0.03 | 0.01 |
| The median global motion (until 2.0) | 1.14× | 0.47× | 0.79× |
| **Refined (now)** | **0.38×** | **0.38×** | **0.66×** |
| The film's own motion given everywhere | 0.36× | 0.40× | 0.74× |
| Vectors at zero | 1.24× | 0.48× | 0.77× |
| Preset K, refined | 0.21× | 0.26× | 0.48× |

The refinement costs 0.1 to 0.3 ms a frame at 1080p, timed in turns with the median on the same
frames. Preset K is steadier still, and softer: 8 % less detail on the wall of *film A*. With
DLSS 5 NR before DLSS SR, as the filter chains them, the wall went from 1.51 to 0.43 times the
source's shimmer (`--tsrclipnr`); and DLSS SR's vectors computed on the picture before the
network serve as well as those computed after it, 0.43 either way, which is what one Optical
Flow shared by the two would see, and since 3.3 sees (*Optical Flow, once*).

The camera model changes nothing measurable there. On four passages of *film A* enlarged twice
-- a still shot, the wall, a pan and a zoom, 48 frames each -- DLSS SR kept 0.26, 0.67, 0.40 and
0.41 of the source's shimmer with it, 0.27, 0.67, 0.39 and 0.40 with the translation, for 0.11
ms more a frame at 720p (`--tsrclip`).

**A cut.** DLSS resamples its history along the vectors it is given, and nothing told it that
the picture before a cut belonged to another shot: where a bright shot followed a darker one,
it blended the dark one in, and the bright parts of the new shot came out darker for two or
three pictures — seen in playback, not when stepping picture by picture. A seek resets DLSS; a
cut did not. `--tsrcut` measures it on the cuts seen in playback, *film D* at 16:17 and
*film A* at 36:59, and one two seconds before the first: what the enlarged picture, brought
back to the source's size, lacks on the pixels that brightened across the cut, against the
level the new shot settles at, ×1000 on luma, on the first three pictures of the new shot:

| | *Film D*, 16:15 | *Film D*, 16:17 | *Film A*, 36:59 |
|---|---|---|---|
| 2.1 | 62.9, 7.6, 3.6 | 85.3, 24.8, 9.8 | 114.6, 35.3, 12.3 |
| **Now** | **0.1, 0.3, -0.1** | **0.6, 0.4, -0.3** | **0.5, 0.2, 0.5** |
| DLSS reset on the cut | -0.1, 0.1, -0.4 | 0.2, -0.3, -0.7 | 0.0, -1.1, -0.3 |

DLSS has a reset, but the CPU sets it before the GPU has seen the picture, several pictures
ahead with render ahead, and waiting for the GPU is what render ahead exists not to do. A
vector that leaves the picture makes DLSS drop that pixel's history, though, and the vectors are
made on the GPU: on a cut every one of them now points out of the picture, which leaves DLSS as
clean as the reset. The cut is told on the GPU too (`cs_dlss_scene_cut.hlsl`), from the two
flow frames, the last moved by the global motion: the distance of their luma histograms, the
median 16×16 group's difference, that difference against the eight pictures before, and the
median group's normalized correlation, which a cut takes to nothing and a change of light leaves
alone. A cut is a difference and a histogram that move, and either the light at once — the
histogram past 0.25 and the difference thirty times the pictures before — or the picture's
structure — the correlation under 0.25 and the difference three times.

The light alone missed the cuts out of a shot that already changed a lot on every picture, a
chase or a car under trees; the correlation alone missed the flashes, which DLSS dims with the
pictures before them as it darkens a bright shot after a dark one: a flash of *film G* came
out 41.9 thousandths of luma too dark over three quarters of the picture, and is
right now (0.0). `--tcutscan` runs the detection alone over minutes of a film, beside ffmpeg's
own scene score of each picture. Over 48 minutes of six films — *film D*, *film A*, the
bench's film, *film E* in HDR, *film F* (1946) and a hunt in *film G* — it called 571
pictures, every one of the 296 where
ffmpeg's score passes 0.3 among them. Of the other 275, 169 have a correlation of 0.1 at most,
cuts ffmpeg scores lower; 45 are flashes and flickering lights; the rest are the splices of the
1946 print and the dust of the hunt. What came closest without being called is dust and blur
in a chase. A picture called a cut that is
not one costs that picture its history: a little softer and grainier, once; in a battle full
of flashes that is many pictures in a second. The detection costs 0.06 ms a picture at 1080p,
timed frame by frame against 2.1's motion on the same frames, and the filter's passes match the
same computed on the CPU (`--tsrport`).

DLSS 5 NR, which has had the vectors since 2.1, leaves no such trail: within 2.5 thousandths of
luma at the same cuts and at the flash, with the filter's own tuning, after the stabilizer and
at the network's own output, with or without the detection (`--tsrcut --tsrcutnr`). Its vectors
go without it.

**Cost** on an RTX 3050 6 GB (`--tsr`, GPU time per frame):

| Source → output | Mode, preset | Time |
|---|---|---|
| 1920×1080 → 3840×2160 | Performance, M (default) | 23.3 ms |
| same | preset J / K / L | 10.1 / 11.2 / 31.6 ms |
| 1280×720 → 3840×2160 | Ultra Performance, L (default) | 17.2 ms |
| 1920×800 → 3840×1600 | Performance, M | 16.3 ms |
| 1920×1080 → 2560×1440 | Quality, K | 4.2 ms |

Add the vectors, 3.0 ms at 1080p in playback, and up to about 3.6 ms on a zoom, where every
block moves its own way and is searched again: Optical Flow both ways with the matching cost,
then the passes described above. The snapping alone took 2.2 ms; up to 1.2 the raw vectors took
1.3 ms, and nothing when DLSS 5 NR lent its own; since 3.3 one measurement serves every step
(*Optical Flow, once*). On the RTX 4060 the vectors take 1.7 ms on a still picture or a pan and
2.4 ms on a zoom (`--tsrport`, a 1912x1072 source, 3 December 2026), the snapping alone 1.5 ms;
with the camera model 1.9, 2.1 and 2.5 ms.

**Quality — read this before turning it on.** `--tsrq` pans windows of six 4K film frames by
half a source pixel per frame, reduces them to the source, grains or compresses them per
frame, and measures every method against the reference it never saw. Averages over the six
frames (PSNR in dB; *grain* is the fine detail left in flat areas, the source keeps about 2.4):

Measured on the RTX 4060, averages over seven film frames, the grain row grained anew on every
frame:

| | Clean, still | Clean, moving | Grained, still | Grained, moving | Grain left | Compressed, still | Compressed, moving |
|---|---|---|---|---|---|---|---|
| Catmull-Rom | **54.3** | **54.3** | 45.1 | 45.1 | 2.28 | **45.9** | 45.8 |
| Lanczos3 | 53.1 | 53.1 | 44.5 | 44.5 | 2.43 | 45.5 | 45.4 |
| **DLSS SR, the filter's vectors** | 50.5 | 52.8 | **48.7** | **50.7** | **0.61** | 45.5 | **47.7** |
| DLSS SR, the camera model | 50.5 | 53.2 | 48.8 | 51.6 | 0.62 | 45.5 | 48.1 |
| DLSS SR, the median global motion (until 2.0) | 50.5 | 51.5 | 48.7 | 48.7 | 0.61 | 45.5 | 46.7 |
| DLSS SR, raw vectors (up to 1.2) | 50.1 | 51.4 | 48.1 | 48.3 | 1.08 | 45.3 | 46.3 |
| DLSS SR, no vectors | 50.5 | 48.0 | 48.9 | 44.1 | 0.41 | 45.5 | 44.5 |
| DLSS SR, exact motion (not available in playback) | 50.5 | 53.6 | 48.9 | 52.2 | 0.41 | 45.5 | 48.6 |

With the vectors a player can compute, DLSS SR stays **less faithful than Catmull-Rom on clean
film**: 3.8 dB below on still pictures, 1.5 dB below on moving ones, where the refined global
motion took 1.3 dB back and the camera model (*For DLSS SR*'s Auto) takes 0.4 more. On compressed
film it is level with it on still pictures, 0.4 dB below, and **1.9 dB above on moving ones**;
on grained film it is **3.6 dB above on still pictures and 5.7 dB above on moving ones**: where
the source carries noise, the reconstruction is worth more than the fidelity it costs. It also
**takes about 73 % of the film grain out** over time, and the grain it leaves flickers 6.3 times
less (0.87 against 5.45 between two still frames, ×1000). That degraining and denoising is what
DLSS 4.5 gives a film beyond the enlargement, and on a grainy source it is what you will notice
first. The cleaned vectors gain 0.2 to 0.6 dB on still pictures and 1.3 to 2.4 dB on moving ones
over the raw vectors of 1.2, and leave 44 % less grain. Without jitter a still picture gives
DLSS nothing new, and Optical Flow is not precise enough for it to accumulate as much detail on
a pan as exact motion does: finer flow — the source size, a vector per pixel, the slowest search
— measured no better. The option is therefore off by default and marked experimental; your eyes
decide whether its cleaner look is worth it on your films.

### The DLAA Picture cleaner, before or after the scaling

**Apply DLAA Picture cleaner**, in the *Picture cleaner (experimental)* group of the **Detail**
tab, runs DLSS in its DLAA mode on the picture to clean it: film grain, compression noise, jagged
edges; a heavily grained film keeps some of its grain. It resizes nothing. **After scaling** it
runs on the picture once it has been resized, whoever resized it -- the *Upscaling* or
*Downscaling* method, an mpv prescaler, or the video processor with or without RTX Video Super
Resolution -- at the size it is shown at, where DLSS 5 NR's
*Apply after upscaling* also runs. **Before scaling** it runs on the film at its own size, before
anything resizes it, and what resizes then works on a picture already clean; where the video
processor resizes, it takes a second turn after the cleaner, as it does after DLSS 5 NR (*Who
resizes while DLSS runs*). Until December 2026 it was *Apply DLAA after scaling*, in DLSS Super
Resolution's box on the Scaling tab, and ran after the scaling only; that setting is kept, and a
registry or a preset that had it ticked has the cleaner on, after the scaling.

It uses DLSS Super Resolution's session and its DLL, with a preset of its own, *Auto* by
default, which DLSS 310.9.1 takes as K in its DLAA mode; until December 2026 it took DLSS SR's.
It and *Use DLSS Super Resolution* are one or the other -- DLSS SR cleans as it enlarges, and
two passes of DLSS in a row would cost for nothing --: each greys the other's box. Found ticked
together (a registry, a preset), DLSS Super Resolution runs and its box stays live, to be
unticked. The cleaner leaves every list of the Scaling tab as it found it -- `playback_test
--greying` checks that it moves none.

With DLSS 5 NR on the same side of the resizing -- after the upscaling for the cleaner after
the scaling, before it for the cleaner before -- the cleaner comes first and the network after
it; **Run it after DLSS 5 NR** turns the order round, and is grey where the network runs on the
other side. The statistics give the cleaner a step of its own, `DLAA : preset K,
1920x1080` with its time, before or after the *Scaling* step as it runs; its vectors are on the
*Motion* step. A picture it cannot run on -- a snapshot, a size NGX refused, a session that
switched itself off -- goes through the step untouched.

**Before or after.** `--tdlaa` lays grain made as a film's is -- correlated over one to three
pixels, stronger in the shadows, part of it in the colour, at two strengths -- anew on every
picture of a camera over a 4K film frame: the film 1600x900, the screen 3200x1800, the motion of
every pixel known. PSNR in dB against the clean picture at the screen's size, over a still
picture, a pan and an object crossing a pan, each with its own vectors; and what each costs on
the RTX 4060 for a 1080p film on a 4K screen:

| | Film grain | Heavy film grain | GPU a picture |
|---|---|---|---|
| Catmull-Rom alone | 41.57 | 38.55 | 0.22 ms |
| The cleaner before the scaling, then Catmull-Rom | 44.78 | **44.23** | 1.25 + 0.22 ms |
| Catmull-Rom, then the cleaner after the scaling | **46.31** | 44.15 | 0.22 + 4.21 ms |
| DLSS Super Resolution, Cleaned / Camera | 44.62 / 45.75 | 42.58 / 44.18 | 5.80 ms |
| The cleaner with exact motion, before / after | 44.83 / 46.37 | 44.41 / 44.44 | |

After the scaling it cleans film grain best, 1.5 dB above before it, and keeps more of the
detail; on heavy grain the two are level. Before costs what the film's size costs: a quarter of
the pixels for a 1080p film on a 4K screen, 1.25 ms against 4.21 here. DLSS Super Resolution,
which cleans as it enlarges, comes 0.6 dB under the cleaner after the scaling on film grain with
the camera model and level with both on heavy grain, 1.6 to 1.7 dB lower with the vectors it is
given by default. Whether the cleaner adds anything after RTX Video Super Resolution or a neural
upscaler, which reconstruct the picture themselves, is for the eye to judge: no measure here
says so.

In playback (`playback_test --dlaabefore` and `--dlaaafter`, the statistics' *DLAA* step, RTX
4060, 3 December 2026), with its Auto preset, K:

| picture, shown at | resized by | before the scaling | after the scaling |
|---|---|---|---|
| the bench's 800x450 film at 1280x720 | the shaders | 0.6 ms | 0.8 ms |
| a 1920x800 film at 2880x1200 | the shaders / the processor / with Super Resolution | 1.1 / 1.1 / 1.1 ms | 2.6 / 2.4 / 2.4 ms |
| a 1920x1080 HEVC clip at 3840x2160 | the shaders / the processor | 1.3 / 1.3 ms | 4.5 / 4.4 ms |

Until December it took DLSS SR's preset, M on this machine, and cost 16.6 ms a picture at 4K
(21 November). Before the scaling the processor converts the film at its own size and resizes on
its second turn after the cleaner, Super Resolution included (`SuperResolution*` on the *Scaling*
step): the turn took 0.5 to 0.8 ms at 2880x1200 in 4:4:4, and 12.0 to 12.4 ms in 4:2:0 with
Super Resolution. With DLSS 5 NR on the same side, before or after the resizing, the cleaner came
one step before the network, and one after it with *Run it after DLSS 5 NR*, on every run
(`--afternr`, with `--nrafter` and `--dlaaafternr`). Some of those runs compared stills of
different moments of the film, the build before December's as well, which said nothing of the
picture: the bench seeked again 500 ms after pausing, whatever the graph had done. It now waits
for the graph to say it is paused, before the seek and after it, which a renderer flushed while
paused says only once the picture after the seek has reached it, and takes no still where the
graph is not at `--seek` (a `seek` line says what it did). Since then eleven runs of the four
series put their stills within 0.73 levels of each other on the mean of the blocks, but for one
passage of one run, 8.56 levels apart with the graph at `--seek`, which six more runs of that
series did not repeat.

**Its vectors.** The DLAA has nothing to enlarge, so all it does it does with the history its
vectors bring back, and on grain the vectors DLSS SR is given by default held it back: over
every scene of `--tdlaa`'s first part -- still, a film's weave, a slow pan, a pan, a 0.25 % zoom,
an object on a still picture and on a pan, the cleaner alone at the film's size -- 44.8 dB on
film grain where exact motion gives 49.8, and 43.0 on heavy grain against 48.6: the pans 4.6 to
9.0 dB short, the zoom 12 to 14. The camera model (*Still backgrounds and the edges*, above),
which DLSS SR and DLSS 5 NR are given too, brought it to 49.4 and 47.1. The DLAA's are strict
by default: a block keeps a motion of its own only where it matches the two flow frames
at least twice as well as the global motion does (`FlowSettings::vectorProof`), *camera,
strict* on the statistics' Motion line; on grain most of the blocks that kept one were
following the grain, 8.7 % of a still picture under heavy grain, 0.9 % strict. That takes it
to 49.6 and 48.1, 0.2 and 0.4 dB from exact motion, and on heavy grain compressed 44.5 against
44.7. So they are the Auto of *For DLAA*, which serves the cleaner and DLSS SR where it enlarges
nothing; *Camera* and *Raw* are there to choose. Until December 2026 the steps that took cleaned
vectors while the cleaner ran took the strict ones too, the motion being measured once; now
the stage draws its blocks a second time, proved, for the DLAA alone
(`CMotionStage::Work::strictProof`), and each step keeps its own. `--tmotionshare` sets that
second drawing against a stage that proves every vector: 48 pictures the same to the bit. DLSS
SR is not offered strict as it enlarges: enlarging twice, it left still pictures on old film
grain with a quarter more shimmer (`--tsrstill`), though its vectors were three times closer to
the truth.

---

## Upscaling: FSRCNNX, RAVU-zoom, ArtCNN and Anime4K

The **Upscaling** and **Chroma upsampling** lists are ordered by what they measured,
best first, on 1080p film brought to 4K. Seven of the entries enlarge one plane with a small
network instead of a filter kernel, the way mpv's prescalers do:

| Entry | What it is | 1080p→4K luma, RTX 3050 |
|---|---|---|
| **ArtCNN C4F16 DS** | ArtCNN C4F16 DS: four convolution layers in compute passes, doubles. Cleans grain and compression as it enlarges | 14.5 ms, 63 MB |
| **Anime4K CNN x2 M AR** | Anime4K_Upscale_CNN_x2_M, v3.2: seven small convolution layers, doubles, with anti-ringing. Made for animation; on film it measures second on grain and compression and below RAVU-zoom and FSRCNNX on a clean picture (*Three more of mpv's networks* below) | see below |
| **RAVU-zoom** | RAVU-Zoom-AR r3: trained edge-directed weights, to any size at once, anti-ringing inside the kernel | 3.9 ms, no extra texture |
| **FSRCNNX 16 AR** | FSRCNNX_x2_16-0-4-1, 16 feature maps, doubles, with anti-ringing | 18.0 ms, 190 MB |
| **FSRCNNX 8 AR** | FSRCNNX_x2_8-0-4-1, the same with 8, with anti-ringing | 5.9 ms, 95 MB |
| **FSRCNNX 16**, **FSRCNNX 8** | the same two without anti-ringing | the same |

The colour comes from Catmull-Rom, which enlarges the picture as usual; the network's luma
then replaces its own, by adding the difference to R, G and B alike, so chroma is untouched.
Where the picture grows by more than the doubling (720p on a 4K screen) the resize shaders
finish the job, and where it grows by less they reduce what the network doubled, as mpv does.
They need Direct3D 11 at feature level 11.0 (the passes are shader model 5, ArtCNN's in
compute); on Direct3D 9, on older hardware, and while DLSS Super Resolution is enlarging the
picture, Catmull-Rom stands in.

**They run at any enlargement, however small.** Each of these shaders carries mpv's `//!WHEN`
clause, which asks whether it is worth starting at the size the window happens to want:
FSRCNNX and ArtCNN want 1.3× before they will, RAVU-zoom wants the picture to be growing at
all. That is mpv's economy and it is not this renderer's. A film at 1920x1038 shown at
2496x1349 is enlarged by exactly 1.3, and every one of them stood aside there while the list
went on naming the network and Catmull-Rom took the whole picture. The question is now put at
the network's own scale -- twice the plane, which is what they produce -- so the method named
in the list is the method that runs (`CMpvShader::MakePlan`). Nothing structural is bypassed:
both conditions these shaders carry are "is it worth it", never "can it".

It costs the same at every ratio, because the work is the same: the network doubles the source
whatever the target is. At 1920x1038 to 2496x1349 on an RTX 3050, per frame — FSRCNNX 8 10.0
ms, ArtCNN 19.5 ms, FSRCNNX 16 22.1 ms, RAVU-zoom 6.6 ms.

**FSRCNNX runs its layers in a pass each.** mpv cuts each layer of FSRCNNX 16 into four passes, a
quarter of its sixteen channels each, and each of the four reads the same 36 texels of the four
textures before it to multiply them by its own weights: 26 passes for the network, and texture
reads its arithmetic waits on. The renderer puts the four together (`Shaders/mpv/mpv_shaders.py`,
`fuse`), one pass writing four targets with the same arithmetic for each, and FSRCNNX 16 runs in 8
passes, FSRCNNX 8 in 8 of its 14. `--tmpvport` sets the passes against the harness's own
translation of mpv's, unfused: the same picture to the last half float. On the RTX 4060, the luma
of a film's picture doubled (December 2026):

| Luma | FSRCNNX 16, mpv's passes | fused | FSRCNNX 8, mpv's | fused |
|---|---|---|---|---|
| 1920x801 to 3840x1602 | 7.32 ms | **4.03 ms** | 2.42 ms | **1.65 ms** |
| 1920x1080 to 3840x2160 | 9.92 ms | **5.47 ms** | 3.23 ms | **2.25 ms** |

**They run only where there is something to enlarge**: no axis shrinking and at least one
growing. A PAL film is 720x576 shown at 768x576, enlarged in width alone, and that is enough.
A picture shown at its own size gets no enlarger at all, and one that grows on one axis and
shrinks on the other goes to the resize shaders, one kernel an axis.

**Use a lighter filter for small enlargements** is for the case that rule makes expensive. A
4K film cropped to 3838 across on a 3840 screen is an enlargement, by a twentieth of one per
cent, and a network doubles its source whatever the target is: on an RTX 3050, at 3836x2160
to 3840x2160, FSRCNNX 16 AR worked at 7672x4320 for 1024 ms a frame and skipped half of them.
Ticked, the list under it is used instead whenever the picture grows by less than 5 % on both
axes -- RAVU-zoom took 21.4 ms there and skipped nothing, Jinc2m nothing worth measuring -- and
the method chosen above is used everywhere else. The statistics name the one really in use.
It goes by the ratio and not by the size, so a 1080p film at 2000x1125 takes the lighter one
too, and at exactly 5 % (2016x1134) the method above is back. Off by default.

**They do not run while the picture is being reduced.** A 2x network asked to reduce has to
double the source first and the picture is then brought down from that, which on a 4K film in
a 1080p window had FSRCNNX 16 working at 7680x4320 for 93.4 ms a frame -- the sync offset ran
out to +5 s with 18 frames late. The option that used to ask for it, *Use the "Upscaling"
method to reduce the frame to 50%*, is gone with it: **the Downscaling method now reduces at
every ratio**, which is the one thing it can be relied on to say.

Three more of mpv's networks were measured (`dlssnr_harness --tupscale --mpvextra <dir>`: luma
PSNR, mean of eleven film frames reduced by two, degraded, enlarged back; GPU times are the
harness's at the reference size on an RTX 4060). One of them, **Anime4K**, is in the list since
3.0; the other two are not:

| | clean | grain | compressed | time |
|---|---|---|---|---|
| FSRCNNX 16 AR | **50.49** | 42.35 | 42.45 | 6.0 ms |
| RAVU-zoom | 49.91 | 42.28 | 42.49 | 1.6 ms |
| ArtCNN C4F16 DS, with anti-ringing | 47.89 | **45.09** | **42.96** | 4.9 ms |
| AiUpscale Fast 2x Photo, with anti-ringing | 50.16 | 40.79 | 41.98 | 4.1 ms |
| Anime4K CNN x2 M, with anti-ringing | 48.64 | 43.07 | 42.58 | 1.1 ms |

**Anime4K**, made for animation and run on the luma given as grey (it reads RGB), is below
FSRCNNX and RAVU-zoom on a clean picture and between them and ArtCNN on grain and compression,
for a fifth of FSRCNNX's time; reduced by three it keeps the same order (44.99 clean, 41.19
grain, 40.00 compressed, against FSRCNNX 16 AR's 46.14, 40.70 and 39.85). Film has grain or
compression more often than not, which is how ArtCNN came first, and Anime4K comes second on
the same grounds: *Anime4K CNN x2 M AR* sits between ArtCNN and RAVU-zoom. The filter gives
every prescaler its luma as grey now, which changes nothing for the others (they read red), and
runs Anime4K as the harness does, to the last half float (`--tmpvport`): 1.8 ms from 1080p to
4K on an RTX 4060, where ArtCNN takes 6.4 ms, in eight textures, 127 MB. It comes with
anti-ringing only, which at twice the size measured 0.4 dB better on a clean picture and 0.1 on
a compressed one, and 0.03 worse on grain. Its last pass saves its result under the name of the
plane it hooks, as mpv allows; the filter's runner took that for a texture of its own, and would
never have counted the shader as run.

**AiUpscale** comes close to FSRCNNX on a clean picture and falls behind wherever there is
grain or compression, and is not offered. **CuNNy 2x12 DS** could not be measured: the
harness's runner gives a flat picture for it, and why has not been found.

### Spline36, and what a downscaler is for

The **Downscaling** list reduces whenever the shaders do the resizing, at every ratio. It
gained **Spline36**, the piecewise cubic of Avisynth's `Spline36Resize`, which mpv carries as
its `spline36` kernel: six taps like Lanczos, in the same convolution downscaler as the rest
(`Shaders/resize/convolution_filters.hlsl`, `FILTER=5`). It is appended at the end of the list
rather than placed by quality, because that list saves the position it is sitting on and
anything else would move every saved setting one along.

A downscaler has two jobs that pull against each other. It must keep the detail that still
fits in the smaller picture, and it must throw away the detail that no longer does -- because
whatever it fails to throw away does not disappear, it folds back into the picture as moire,
and it crawls when the picture moves. Nothing else about it matters much.

`dlssnr_harness --tdownscale` measures both on the shaders that ship, with no reference kernel
anywhere: the test pictures are sinusoids whose correct reduction is known in closed form. One
below the output's Nyquist should come back as itself, so what comes out says how much of it
survived; one above it cannot exist at the smaller size at all, so the correct answer is flat
and anything left is aliasing. A step edge gives the overshoot. 4K reduced by two, the
frequencies in cycles per output pixel:

| | 0.125 | 0.250 | 0.375 | 0.60 | 0.75 | 0.90 | halo | error |
|---|---|---|---|---|---|---|---|---|
| | *kept* | *kept* | *kept* | *folded* | *folded* | *folded* | | |
| **Lanczos** | 1.003 | 1.011 | 0.881 | 0.181 | 0.010 | 0.001 | 0.012 | **0.089** |
| **Spline36** *(default)* | 0.999 | 0.995 | 0.846 | 0.184 | 0.009 | 0.005 | 0.014 | **0.098** |
| **Bicubic sharp** | 1.070 | 1.130 | 0.934 | 0.122 | 0.156 | 0.114 | 0.028 | **0.114** |
| Bicubic | 0.995 | 0.936 | 0.758 | 0.273 | 0.067 | 0.000 | 0.009 | 0.154 |
| Bilinear | 0.943 | 0.788 | 0.574 | 0.204 | 0.056 | 0.000 | 0.000 | 0.214 |
| Hamming | 0.969 | 0.882 | 0.752 | 0.471 | 0.283 | 0.106 | 0.000 | 0.255 |
| Box | 0.981 | 0.924 | 0.831 | 0.588 | 0.382 | 0.153 | 0.000 | 0.303 |

`error` is the root mean square of all six, which weighs nothing by hand: a kernel that hands
back more contrast than it was given is as wrong as one that loses some, and says so here
instead of being rewarded for looking sharper. The list is in that order.

The figures are of December 2026, after a fault of all of them was put right: on Direct3D 11 they
were centred half a pixel of the source beside the place they were making, up and to the left (Box
too, but where the picture is reduced by two exactly, as here). The picture moved by as much, the
taps fell unevenly about it, and the edges rang two to four times harder than they do here (Lanczos
0.045, Bicubic sharp 0.075). Set against an exact reduction at 1.6 and 2.7 to 1, no method moves the
picture by 0.02 pixel now, where 3.5 moved it by 0.15 to 0.49 (`playback_test --parity`).

**Lanczos and Spline36 are within ten per cent of each other and differ in taste rather than in
worth.** Spline36 is the flattest in band -- 0.999 and 0.995, neither softening nor inventing --
and Lanczos keeps a little more of the finest detail. Bicubic sharp folds least near the limit and
buys that with 1.130 at a quarter of Nyquist, which is contrast the source did not have, with more
folded further out and the worst halo of all seven. Any of the three is a good answer; the four
below are not close.

**Hamming, upstream's default, is sixth of seven.** It lets through 0.471 of a signal at 0.60 and
0.283 at 0.75 -- more than twice and close to thirty times what Lanczos does -- and that is the aliasing
that crawls. It was the default here too until December 2026; Spline36 is since, on a new
installation and with the page's Default, a setting already saved keeping what it holds.

Nothing in the table is free of the shaders themselves, and that the shipped shaders really
are the kernels they are written from is a separate question. `dlssnr_harness --tdownport` is
the one that asks it: it loads the compiled objects the filter embeds -- not the source
rebuilt for the occasion -- runs them on the GPU through the renderer's own constant block and
point sampler, and compares against the same convolution worked out on the CPU in double, with
the same clamping at the edges and the same rounding to half between the two passes. All seven
agree to about one step of half over 50,000 to 100,000 values at each of three ratios.

Two things it has to be careful about, and both are stated in its output. A tap landing exactly
on a branch point of its kernel is a tie: the shader decides it in float from an interpolated
coordinate and the reference decides it in double from an arithmetic one, and for Box, whose
interval is half-open at 0.5, that moves a whole texel. Those pixels are set aside and counted
rather than judged, and at a ratio of exactly two every tap of every kernel is one, which is
why the ratios tested are beside it and not on it. And what a weighted sum is known to depends
on how much it cancels, so the tolerance scales with sum|w| over |sum w| -- Lanczos and the two
bicubics give their taps both signs.

It found one thing that took until December 2026 to explain: at 1.11x, 262 of 112,896 of Lanczos's
values sat further out than rounding accounts for, by up to 1.3 % of scale. The GPU's sine is good
to about a thousandth, and not to a thousandth of itself: next to the centre tap the quotient
`sin(x) / x` was not 1. The kernels now answer 1 there without asking, and not one value of the
seven is out.

Two of mpv's downscalers were measured the same way and are **not** offered: igv's
**SSimDownscaler**, which works on what a downscaler made with the source beside it, and
**DPID**, a detail-preserving downscaler (`--tdownscale --mpvextra <dir>` runs mpv shaders
translated by `mpv_shaders.py` beside the shipped ones). Both keep what is in band -- 0.976 and
0.999 at 0.375 cycles, where Lanczos keeps 0.881 -- by letting through almost everything that
is not: 0.955 to 0.963 of a signal at 0.60 for SSimDownscaler (on Bicubic and on Hamming) and
0.908 for DPID, against 0.181 for Lanczos and 0.471 for Hamming. SSimDownscaler
also rings, 0.10 to 0.16 past the edge. By the root mean square of the six errors they come last,
0.455 to 0.568 against Lanczos's 0.089: sharpness bought with exactly the crawling the table is
there to catch.

### Anti-ringing

A network asked to double a picture invents an edge steeper than the one it was given, and
overshoots past it — the bright fringe along a dark line. **AR** takes that back the way
libplacebo does inside its own kernels: the value is pulled towards the range the four source
samples around that point really cover, four fifths of the way. RAVU-zoom carries this in its
own kernel already, which is what the AR of its upstream name means; FSRCNNX and ArtCNN do not,
so the list offers the two FSRCNNX entries both ways and you can hear the difference in the
`halo` column below. It costs nothing measurable in time, about a seventh of a decibel of
detail on clean film, and two hundredths of the sharpness.

### What each one is worth: luma

Ten 4K film frames reduced by 2 or by 3, degraded the way a source is, then enlarged again
(`dlssnr_harness --tupscale`), plus the doom9 line-art test. PSNR on the most detailed quarter
of the picture, against Catmull-Rom; `halo` is how far the output overshoots the range the
reference really covers along its edges, so lower is better and 0 is a kernel that cannot ring.

| Method | 1080p→4K | grain | compressed | 720p→4K | line art | halo | time |
|---|---|---|---|---|---|---|---|
| **ArtCNN C4F16 DS** | −1.36 dB | **+1.37 dB** | **+0.38 dB** | +0.20 dB | **+2.92 dB** | 0.00028 | 14.5 ms |
| **RAVU-zoom** | +1.56 dB | +0.58 dB | +0.20 dB | +1.58 dB | +0.65 dB | **0.00002** | 3.9 ms |
| **FSRCNNX 16 AR** | +2.02 dB | +0.31 dB | −0.02 dB | +2.27 dB | +2.43 dB | 0.00005 | 18.0 ms |
| **FSRCNNX 16** | **+2.18 dB** | +0.23 dB | −0.12 dB | **+2.65 dB** | +1.76 dB | 0.00023 | 18.0 ms |
| **FSRCNNX 8 AR** | +1.58 dB | +0.15 dB | −0.11 dB | +1.96 dB | +1.98 dB | 0.00005 | 5.9 ms |
| **FSRCNNX 8** | +1.72 dB | +0.03 dB | −0.22 dB | +2.28 dB | +1.01 dB | 0.00020 | 5.9 ms |
| Lanczos3 | +1.34 dB | +0.04 dB | +0.02 dB | +1.07 dB | +0.01 dB | 0.00000 | 1.2 ms |
| Catmull-Rom | 0 | 0 | 0 | 0 | 0 | 0.00000 | 0.9 ms |
| Lanczos2 | +0.04 dB | −0.02 dB | −0.01 dB | +0.05 dB | +0.01 dB | 0.00000 | 0.9 ms |
| Mitchell-Netravali | −1.98 dB | −0.16 dB | −0.15 dB | −1.50 dB | −0.40 dB | 0.00000 | 0.8 ms |
| Jinc2m | −3.48 dB | −2.65 dB | −1.75 dB | −1.02 dB | +1.61 dB | 0.00039 | 2.6 ms |

How to read it. **A clean 1080p master** is where FSRCNNX 16 wins and ArtCNN DS loses, because
ArtCNN is a denoiser as much as an upscaler and a clean reference has nothing to clean: it
takes real detail with the noise. **A real film** — grain, and compression on top — is the
other way round: ArtCNN DS gains a decibel on everyone else, because it is the only one that
does not amplify what the encoder left behind (it keeps grain at 0.43 of the reference's, the
others push it to 2.2). **Line art** wants a network, any network, and Catmull-Rom is the floor.
**Lanczos3** is the best of the classic kernels since December 2026: upstream's shader read the first
of its six samples twice and never the second, and gave the six the window of Lanczos2, and it
was then behind Catmull-Rom everywhere, by 1.23 dB on a clean 1080p master.
**Jinc2m**, the filter's old default, is last on film everywhere and rings four times harder
than anything else; it earns its place only on drawn lines.

So: **ArtCNN C4F16 DS** if your films are grainy or heavily compressed and you have the 14 ms,
**RAVU-zoom** if you want most of the gain for a quarter of the time and no ringing at all,
**FSRCNNX 8 AR** if you want the sharpest edges per millisecond, **FSRCNNX 16 AR** if the time
does not matter. If you would rather keep the grain than have it cleaned, stay away from
ArtCNN DS and take FSRCNNX or RAVU-zoom.

### What each one is worth: chroma

**Chroma upsampling** has three entries beyond the kernels. **Jinc (EWA)** is the polar kernel
madVR and mpv call Jinc: jinc(d) windowed by a jinc, cut at 3.2383 — the third zero, mpv's
`ewa_lanczos`. It is not separable, so it reads a disc of about 32 texels around each point
rather than a row and a column; chroma sits at a fixed place among the luma pixels, so the
weights of the four possible positions are worked out when the conversion shader is generated
and the shader only adds texels up. **RAVU-zoom** and **FSRCNNX 8 AR** instead put Cb and Cr
through an mpv prescaler, each plane on its own and placed where the video's chroma siting puts
it (MPEG-2, co-sited or centred). All three want Direct3D 11 and 4:2:0 in planes; elsewhere —
4:2:2, the hardware video processor without the box below, Direct3D 9 — Catmull-Rom does it.

Measured through the filter itself, on six 4K film frames played as 4:2:0 with the chroma sited
where video puts it and compared with the same frame in 4:4:4 (`playback_test --chroma`, the middle
800x450 of each), plus the doom9 line-art test at its own 640x480. PSNR of Cb and Cr over the
picture, then along the luma's edges, where bleeding shows and where the eye looks, against
Catmull-Rom:

| Method | Cb/Cr | at luma edges | whole picture | line art, at edges | what it costs |
|---|---|---|---|---|---|
| **EWA Lanczos Sharp** *(default)* | −0.02 dB | **+0.24 dB** | −0.07 dB | +0.47 dB | 29 texels a pixel, in the conversion shader |
| **EWA Ginseng** | −0.03 dB | **+0.22 dB** | −0.08 dB | +0.40 dB | the same |
| **Jinc (EWA)** | −0.02 dB | **+0.21 dB** | −0.07 dB | +0.35 dB | the same |
| **EWA Lanczos4 Sharpest** | **+0.09 dB** | −0.01 dB | **+0.09 dB** | +0.92 dB | four lobes, in the conversion shader |
| Catmull-Rom | 0 | 0 | 0 | 0 | 16 texels a pixel |
| **RAVU-zoom** | −0.41 dB | +0.01 dB | −0.42 dB | **+1.71 dB** | a pass of its own, 2.4 ms at 1080p |
| **FSRCNNX 8 AR** | −0.55 dB | −0.53 dB | −0.56 dB | +0.33 dB | a pass of its own, 4.0 ms at 1080p |
| Bilinear | −0.12 dB | −0.65 dB | −0.04 dB | −1.28 dB | one bilinear fetch |
| Nearest-neighbor | −1.63 dB | −3.02 dB | −1.21 dB | −2.20 dB | one fetch |

Film and drawn lines want opposite things here, and the list is ordered for film, as asked: by the
colour along the edges, and by the whole picture's where that is a hundredth of a decibel apart, as it
is for EWA Lanczos4 Sharpest, Catmull-Rom and RAVU-zoom since Catmull-Rom was put right (below).
**EWA Lanczos Sharp** is the one to take: it and its two neighbours are the only methods clearly
above Catmull-Rom on the colour along edges, they shift nothing, and they stay inside the conversion
shader. **RAVU-zoom** gives up four tenths of a decibel of overall colour on film, leaves the
one-tenth-of-a-level offset every luma-trained network leaves on a chroma plane, and is the best of
them all on drawn lines, which is why it is in the list: it is the entry for animation. **FSRCNNX 8
AR** is below Catmull-Rom on film -- a network trained on luma has no business guessing colour from
a photograph.

These are the figures of December 2026. Before then Catmull-Rom drew every other line of ordinary
(left-sited) chroma with the wrong segment of its curve, past the curve's end: put right, it gained
0.3 to 0.8 dB, and every method's lead over it in the tables that follow, measured before, is that
much too long.

Two methods the study measured and the filter does **not** offer: **KrigBilateral** collapses
on line art (−6.7 dB) and is under Catmull-Rom on film; **CfL Prediction** wins only the
synthetic case where chroma is a linear function of luma, which no real film is. **NGU**, the
one that beats everything on the doom9 test, is closed.

**libplacebo's other polar kernels**, which FrankyRenderer offers for chroma, were measured
the same way, through the filter: the Jinc (EWA) entry takes any of them when
`MPCVR_CHROMA_EWA` names it in the player's environment (a test hook, read as the conversion
shader is written; unset, the entry is the Jinc it always was), each as libplacebo's
`filters.c` defines it at the commit FrankyRenderer takes, with its polar anti-ringing for the
one that has it (`playback_test --chroma <png> --ewa`). Six film frames at 1920x800 and the
doom9 line-art test at its own 640x480, against Catmull-Rom:

| Kernel | Cb/Cr | at luma edges | whole picture | line art, at edges |
|---|---|---|---|---|
| Jinc (EWA), the entry as it ships (`ewa_lanczos`) | −0.07 dB | +0.43 dB | −0.16 dB | +0.49 dB |
| `ewa_lanczossharp`: the same, blurred by 0.981 | −0.08 dB | **+0.46 dB** | −0.17 dB | +0.60 dB |
| `ewa_lanczos4sharpest`: four lobes, blurred by 0.885, anti-ringing 0.8 | **+0.11 dB** | +0.12 dB | **+0.10 dB** | **+1.04 dB** |
| `ewa_ginseng`: jinc windowed by a sinc | −0.09 dB | +0.44 dB | −0.18 dB | +0.53 dB |
| `ewa_hann`: jinc windowed by a Hann | −0.04 dB | +0.40 dB | −0.12 dB | +0.34 dB |
| `ewa_robidouxsharp`: a polar cubic | −0.03 dB | +0.30 dB | −0.06 dB | +0.46 dB |
| `ewa_robidoux`: the same, softer | +0.04 dB | −0.04 dB | +0.02 dB | −0.20 dB |
| `ewa_jinc`: jinc with no window | −0.86 dB | −1.89 dB | −0.80 dB | −0.67 dB |

Nothing is clearly better on film along the edges, where bleeding shows and what the list is
ordered by. **EWA Lanczos Sharp** is the Jinc a little sharper and 0.03 dB above it there
(between −0.01 and +0.07 from frame to frame), hundredths of an 8-bit level. **EWA Lanczos4
Sharpest** keeps more colour over the whole picture and on drawn lines, and gives up 0.31 dB
along the edges; on drawn lines RAVU-zoom, in the list already, is above it, +1.78 dB in the
same run (FSRCNNX 8 AR +0.54, so the September table's line-art column, from another setup,
does not carry over). The others are below the Jinc, and the unwindowed jinc below
everything. An 800x450 crop of the same frames ranks them in the same order.

Since 3.0 three of them are in the **Chroma upsampling** list beside the Jinc, measured the same
through the list as through the hook: **EWA Lanczos Sharp**, the default for a fresh
installation, **EWA Ginseng** and **EWA Lanczos4 Sharpest**, in that order with the Jinc before the
last of them. Like the Jinc they need Direct3D 11
and 4:2:0 in planes, Catmull-Rom standing in elsewhere. What they cost in the conversion shader,
a 1920x1080 picture on the RTX 4060: Catmull-Rom 0.2 ms, the Jinc, EWA Lanczos Sharp and EWA
Ginseng 0.4 ms, EWA Lanczos4 Sharpest 0.5 ms, against RAVU-zoom's 1.2 ms and FSRCNNX 8 AR's 1.4
ms in passes of their own.

**Enlarged from 1080p to 4K**, as a 1080p film is on a 4K screen, the order holds
(`playback_test --chroma <png> --size 1920x800 --upscale --ewa`). Each frame is reduced from its
4K original to 1920x800 and played as 4:2:0, its chroma rebuilt by each method, the picture
enlarged by Catmull-Rom to 3840x1600 (the networks of the Upscaling list take their colour from
Catmull-Rom too) with the sharpening off; it is scored against the 4:4:4 picture through the
same enlargement, which leaves the chroma method alone to differ, and against the 4K original,
which is what the eye should have seen. The line art, 640x480 to 1280x960, has no original of
its own. Against Catmull-Rom, the mean of the six film frames:

| Method | at luma edges, against 4:4:4 | Cb/Cr, against the 4K original | at luma edges, against the 4K original | line art, at edges |
|---|---|---|---|---|
| Jinc (EWA), as it ships | +0.52 dB | +0.06 dB | +0.53 dB | +0.55 dB |
| `ewa_lanczossharp` | **+0.59 dB** | +0.04 dB | **+0.59 dB** | +0.68 dB |
| `ewa_ginseng` | +0.55 dB | +0.05 dB | +0.55 dB | +0.61 dB |
| `ewa_hann` | +0.47 dB | +0.08 dB | +0.48 dB | +0.36 dB |
| `ewa_robidouxsharp` | +0.40 dB | −0.02 dB | +0.42 dB | +0.50 dB |
| RAVU-zoom | +0.43 dB | −0.11 dB | +0.43 dB | **+1.99 dB** |
| `ewa_lanczos4sharpest` | +0.20 dB | **+0.17 dB** | +0.19 dB | +1.14 dB |
| `ewa_robidoux` | −0.10 dB | +0.08 dB | −0.09 dB | −0.24 dB |
| FSRCNNX 8 AR | −0.48 dB | −0.05 dB | −0.41 dB | +0.48 dB |
| `ewa_jinc` | −2.14 dB | −0.48 dB | −1.99 dB | −0.54 dB |

The 4:4:4 picture itself, enlarged the same way, is 54.33 dB at the edges against the 4K original
where Catmull-Rom's 4:2:0 one is 49.05: what the subsampling costs, of which the best kernels win
back half a decibel. EWA Lanczos Sharp is ahead of the Jinc by 0.07 dB at the edges, on five
frames of six (+0.05 to +0.12, and −0.01), more than at 1:1 and still a hundredth of what the
subsampling costs. RAVU-zoom is below the Jinc at the edges on film and far above everything on
drawn lines, as at 1:1; against the 4K original it loses less on the whole colour (−0.11) than
against the 4:4:4 picture (−0.53), its constant shift of a tenth of a level counting for less
there. Lanczos4 Sharpest keeps the most colour overall and loses at the edges, as at 1:1.

The **defaults**: Upscaling is Jinc2m for a fresh installation, and Chroma upsampling EWA
Lanczos Sharp since 3.0 (Catmull-Rom before), and settings already saved in the registry are left alone — each entry
carries its own number, so reordering the lists moved nobody's setting.

The statistics show what they cost on the step they serve, a luma prescaler on *Scaling* with
the resize that finishes its work, a chroma one on *Convert* or *Chroma* (an 800x450 picture
in a 1280x720 window, `playback_test`):

    1 Scaling     : 800x450 -> 1280x720 FSRCNNX 16 AR                           15.4

Only what runs is listed. When the hardware video processor handles the source format it
converts the picture itself, chroma included, so the **Chroma upsampling** list has nothing to
do and no chroma step appears; the processor's step says so, and that it resizes too (a 1080p
film in a 1280x720 window; `chroma aligned` in place of `converts chroma` where the driver puts it
beside its place, *Where the processor puts the chroma* below):

    1 Processor   : D3D11 VP to R10G10B10A2_UNORM, converts chroma, resizes      0.5

The settings page greys a list that is out of service for that reason: **Chroma upsampling**
while the video processor converts, **Upscaling** and **Downscaling** while it also resizes
(*Use the video processor for resizing*, with or without DLSS 5 NR, which leaves the resizing to whoever had it),
and **Upscaling** while DLSS SR enlarges, which takes the resizing for itself.

Every option carries a tooltip, and a greyed one carries it too -- that is the one worth
reading, since it says what the option needs.

It reads those from the settings and from nothing else, with one exception given below. The
renderer can also say what it is doing with the picture at hand, and the page used to listen;
that read well and worked badly. A 4K film on a 4K screen leaves the processor nothing to
resize, so the page moved under you as the film changed -- and it put *Video Super
Resolution* out of reach, because it greyed whatever the pre-pass box said, and that box is
the one it is supposed to answer. These are settings for every film there will ever be, so the
film playing now does not get a vote.

### The exception: Dolby Vision

Dolby Vision is not a matter of degree. The picture carries Dolby Vision's own colour and its
own reshaping, which a fixed-function video processor cannot convert, so the renderer hands
the whole chain to the shaders and the processor is not in it at all
(`DX11VideoProcessor.cpp`, `disableD3D11VP`). While that is what is playing, the page says so:
*Use the video processor for resizing* greys, with a line under it explaining why, and
**Video Super Resolution** greys with it -- that extension lives inside the processor.
**Chroma upsampling**, **Upscaling** and **Downscaling** stay live, because on such a picture
the shaders really are doing all three.

There is no way round it from here. The driver exposes Super Resolution as an extension of the
Direct3D 11 video processor and nowhere else, and a Dolby Vision picture cannot go through
that processor. What there is, for a source that carries an HDR10 base layer under the Dolby
Vision one -- profile 8.1 and the AV1 profile 10.1, which most releases use -- is a choice:
leave **Prefer Dolby Vision over PQ and HLG** off and the renderer ignores the Dolby Vision
layer, plays the HDR10 base layer, keeps the video processor, and Super Resolution works. Turn
it on and you get Dolby Vision's dynamic metadata and lose the processor with everything in
it. Profile 5 carries no base layer, so there the Dolby Vision path is the only one and the
choice does not arise.

*Use the video processor for resizing* decides the resizing and nothing else -- the chroma is the business of the
format boxes and of the chroma replacement. What it also decides is whether
**Video Super Resolution** can do anything at all: that extension lives inside the video
processor and is part of its resizing, so it greys without the box, greys while DLSS SR
enlarges in the processor's place, and greys while the chroma pre-pass is on, because the
processor is then handed a 4:4:4 picture the driver will not touch. The driver is still asked
for it exactly as upstream asks -- nothing is taken away from it here -- but a control that
cannot change the picture should say so rather than look available, and the statistics read
`D3D11 (no Super Resolution: chroma by shaders)`.

### Who resizes while DLSS runs

One thing resizes the picture, and the boxes say which:

| Ticked | The picture is resized by |
|---|---|
| *Use DLSS Super Resolution for upscaling* | DLSS Super Resolution, whatever else is ticked. The shaders finish what it does not cover, and reduce |
| *Use the video processor for resizing* | the video processor, with the driver's Super Resolution when it is requested. **Upscaling**, **Downscaling** and *Use a lighter filter for small enlargements* grey |
| neither | the shaders: the **Upscaling** and **Downscaling** lists. *Video Super Resolution* greys |

DLSS 5 NR is not in that table. It is a step of its own, at the source's size, and it leaves
the resizing to whoever had it:

    video processor    converts to R'G'B', RTX Video HDR     at the source's size
    DLSS 5 NR          the network, then its stabilizer      at the source's size
    resizing           one of the three above                to the size shown

It did not use to. The processor comes before the network and was held at the source's size
for it, and nothing handed it the picture afterwards: the shaders enlarged whatever the box
said, the page brought the lists back to say so, and the driver's Super Resolution, still
asked for, ran before the network on a picture it had nothing to enlarge -- **2.29** levels of
change on a 960x540 picture, against 4.02 when it doubles it (`vp444_probe`), and **16 ms** a
picture at 1080p on an RTX 4060. With FSRCNNX 16 after the network that was enough to take a
25 fps film from 25 pictures a second to 18.

So the processor is given a second turn (`CDX11VideoProcessor::VPScalePass`). A shader writes
the network's R'G'B' back as the Y'CbCr a video processor takes, in the space the first turn
left it in -- PQ BT.2020 when RTX Video HDR or an HDR10 film made it so, BT.709 otherwise --
and a second processor enlarges it. Nothing is converted on the way but the matrix, there and
back. In which format is decided by what Super Resolution needs, since the driver acts on
4:2:0 and on nothing else (it changes a picture written this way by 3.911 in P010 and by
0.000 in Y410):

| The second turn takes | When | What the trip costs a film frame | GPU, 1080p to 4K, RTX 4060 |
|---|---|---|---|
| Y410, 4:4:4 | no Super Resolution, or the chroma replacement on | under 0.5 dB, and levels within 0.16 of 255 in SDR, 0.29 in PQ | 0.9 ms |
| P010, 4:2:0 | Super Resolution requested, and the driver takes it on a picture that size | 0.6 to 2.1 dB, and 0.3 to 1.5 dB of chroma where the luma has an edge | 13.7 ms, Super Resolution included |

The tooltip of *Video Super Resolution* says so, since that is where the choice is made.

The P010 row is 4:2:0 met twice: the film's own, and the one Super Resolution asks for. It is
measured on film frames halved from 4K, against the same frame through the processor once
(`vp444_probe --after`); it was 2.2 to 3.1 dB while the chroma was written where it is said to be and not
where this driver shows it (*Where the processor puts the chroma*). That is the price of the driver's
sharpening after the network, and
it is on the control's side of the choice: with it set to *Disable* the picture goes round in
4:4:4 and keeps what it had.

The DLAA Picture cleaner before the scaling is a step of the same kind, at the source's size
beside DLSS 5 NR, and the processor takes its second turn after it in the same way (*The DLAA
Picture cleaner, before or after the scaling*).

**Super Resolution with nothing to enlarge, as a DLAA.** That it ran on a picture held at its
own size raised the question the other way round: could it clean a film the screen shows at its
own size, as DLSS does in its DLAA mode? `vp444_probe --native` asks the driver itself, with the
renderer's own stream extension and without upstream's size check, on a film frame at five sizes
converted at the same size, clean and with its planes coded as MPEG-2 intra blocks (RTX 4060,
the NVIDIA app at its quality level 4, 23 November 2026):

| picture | what it changes | detail (Laplacian), without -> with | coded against clean, without -> with | GPU a picture |
|---|---|---|---|---|
| 1920x1080 | 1.23 levels | 4.24 -> 5.76 | 38.62 -> 37.88 dB | 13 ms |
| 2560x1440 | 1.19 levels | 3.03 -> 4.47 | 39.88 -> 39.16 dB | 22 ms |
| 3200x1800, 3840x1600, 3840x2160 | nothing | the same | the same | nothing |

The driver takes the request at every size and acts only up to 2560x1440, the size upstream's
last level stops at: on a 4K film, scope or full frame, it does nothing at all. Below that it
sharpens -- a third to a half more detail -- and takes nothing out of what a codec left: the
coded picture ends further from the clean one with it than without. So there is no Super
Resolution for a 4K film at its own size to be had from the driver, and none is offered;
the Picture cleaner (*Apply DLAA Picture cleaner*, Detail tab) is the way to clean one (4.4 ms a
picture at 4K).

Nor does it act when the processor shrinks the picture: 2560x1440 to 1920x1080 or to 1280x720,
1920x1080 to 1280x720, nothing changed and nothing spent (`--native`'s second table). What the
renderer asks for, though, is upstream's rule: Super Resolution on the turn that resizes, the
level checked against the source alone, whichever way the picture goes and at the same size
too. So a 1080p film shown at 1920x1080 by the processor, with a level of *Up to 1080p* or more,
has it, and the driver runs it there: `playback_test --vpturns` with a 1080p H.264 clip, the
processor's step at 13.2 ms against 0.4 without it, and the still's detail 0.0209 against 0.0191.
The *Scaling* line used to say *SuperResolution\** only when the picture grew both ways, and so
said nothing of it there; it now says so at the same size too, `1920x1080 -> 1920x1080 D3D11
SuperResolution*`, its time in the processor's step. Shrunk to 1280x720, the same film's
processor takes 0.4 ms either way, and the line says nothing, as the driver does nothing.

In MPC-HC, a 1080p film at 25 fps on a television at 25Hz, RTX Video HDR on: with DLSS 5 NR
and the processor enlarging, a picture is ready 26 ms after it arrives, and 36 to 39 ms with
Super Resolution as well (the *Render ahead* line) -- of the 40 ms a frame lasts. That is the
edge, on an RTX 4060: over stretches of a hundred pictures one run left none out and another
up to 7. The statistics give the second turn its figure on the Scaling step, which is what it is -- in
the bench, a 1920x800 film in a 2880x1200 window, DLSS 5 NR at 55 %:

    3 Scaling     : 1920x800 -> 2880x1200 D3D11 SuperResolution*                10.7

Four cases stand apart:

- **Apply after upscaling.** The order is the other way round and the processor has one turn
  only: it converts and enlarges, Super Resolution with it, and the network works on the
  picture at the size shown.
- **Nothing to resize.** A picture already the size it is shown at is not sent round, and
  with DLSS on Super Resolution is then not asked for at all. Without DLSS the question is
  upstream's, and upstream asks at that size too.
- **The network fails** (see *An evaluation that fails*). The second turn goes on resizing
  the pictures the network is not there for, so the picture does not change hands twice in
  two seconds: made to fail every hundredth evaluation, 50 pictures went without the network
  between two stretches of 99, and the processor enlarged every one of them.
- **The second turn cannot be made**, or the processor refuses a picture. It is given up
  until a setting changes, the shaders enlarge with the method the **Upscaling** list holds,
  and the *Scaling* line names that method.

The battery holds it to that. `playback_test --afternr` plays a real film through DLSS 5 NR,
pauses it at the same place under each way of enlarging, and reads the still off the desktop:
against the shaders, the processor's picture has to be the same colours, block by block.
On a 10-bit film, 1920x800 into 2880x1200, as an SDR picture and as a PQ one:

| Enlarged by | Each channel's shift, 8-bit levels | 16x16 blocks, mean difference |
|---|---|---|
| the processor, Y410 | 0.14 at most, 0.17 in PQ | 0.12, and 0.11 in PQ |
| the processor, P010 and Super Resolution | 0.38 at most, 0.67 in PQ | 0.61, and 0.68 in PQ |

The second row is the driver's sharpening, which is the point of it. A matrix or a range
read wrongly would be several levels in both columns.

**Use this method instead of the video processor's chroma upsampling**, under the list, the
chroma replacement, moves that one job to the shaders without
taking the picture away from the processor. A compute shader reads the planes of a progressive
4:2:0 or 4:2:2 frame, rebuilds Cb and Cr with the method above, and writes the result back in
4:4:4 — AYUV on an 8-bit source, Y410 on a 10-bit one — which the processor then converts and
resizes as it always did. It is the shader video processor's own conversion code, generated as
a compute shader instead of a pixel shader, so both paths stay the same picture.

Measured on a 4K film frame halved, played as 4:2:0 and as 4:4:4 through the same conversion
(`playback_test --chroma` and `--chroma10`): PSNR of Cb and Cr over the picture, then next to
the luma's edges where bleeding shows, and the constant shift of Cb and Cr in 8-bit levels.

| Source | Chroma | Cb/Cr | At luma edges | Colour shift |
|---|---|---|---|---|
| 8-bit (NV12) | the video processor | 52.25 | 48.69 | 0.07 level |
| | **Catmull-Rom before it** | **52.86** | **49.60** | **0.07 level** |
| | **RAVU-zoom before it** | **53.30** | **50.18** | **0.10 level** |
| | **Jinc before it** | **53.66** | **50.72** | **0.07 level** |
| | Catmull-Rom, shaders alone | 53.38 | 50.05 | 0.02 level |
| 10-bit (P010) | the video processor | 49.60 | 47.76 | 0.68 level |
| | **Catmull-Rom before it** | **55.24** | **51.68** | **0.05 level** |
| | **RAVU-zoom before it** | **55.96** | **52.75** | **0.08 level** |
| | **Jinc before it** | **56.61** | **53.51** | **0.06 level** |
| | Catmull-Rom, shaders alone | 55.71 | 51.85 | 0.01 level |

The rows of Catmull-Rom are from before its curve was put right (*What each one is worth:
chroma*): 0.4 to 0.6 dB more since over the picture, 0.5 to 0.8 along the edges.

The processor's own chroma comes out between Nearest and Bilinear: 5.6 to 7.0 dB under the
shaders on a 10-bit film, 3.9 to 5.8 dB along its edges. On a 10-bit source it also
shifts the colour by about seven tenths of a level: its driver reads the studio range as
16/255 to 235/255 whatever the depth, while a 10-bit signal runs from 64/1023 to 940/1023. The
shaders read it at its own scale and write the 4:4:4 picture back on the scale the driver
expects, so that shift goes away as well — worth more here than the chroma itself. What is
left between the pre-pass and the shaders alone is the 8- or 10-bit picture handed over.

**Where the processor puts the chroma.** That table is an RTX 3050's. An RTX 4060's processor (driver
621.40) comes out at 46.8 dB on the same 8-bit frame, and the reason is not how it enlarges the chroma but
where it puts it: half a pixel of the film too far right and a whole one too high for a film whose chroma
is sited left, which nearly all are, half a pixel right and half a pixel down for an HDR one sited
top-left. The colour space it is given says where the chroma is; it goes by something else. The light stays
in place, so the fault shows where colour alone draws a shape: a red neon sign moved by two pixels of a 4K
screen between a preset where the processor converts and one where the shaders do. RTX Video Super
Resolution, which only takes 4:2:0, enlarges it with its fault.

So the filter hands the processor a chroma moved by as much the other way, still in 4:2:0, and Super
Resolution goes on working. Nothing about the card is written down: as a film is set up, a small grey
picture with a few coloured samples goes through a processor made like the film's, and where the colour
comes out says what to undo. It takes some 3 ms, once for each kind of picture. A processor that is right
is left alone. The filter that moves the chroma is made for what the processor does next, which is to
soften it, and never gives a colour the neighbouring samples do not have, so it adds no halo
(`playback_test --chroma` and `--chroma10`, the RTX 4060):

| Source | The processor's chroma | Cb/Cr | At luma edges |
|---|---|---|---|
| 8-bit (NV12) | as its driver puts it | 46.84 | 43.29 |
| | **put back in its place** | **52.37** | **49.18** |
| 10-bit (P010) | as its driver puts it | 45.96 | 43.04 |
| | **put back in its place** | **50.12** | **48.52** |

The statistics then read `chroma aligned` on the Processor step in place of `converts chroma`. This is
done on progressive 4:2:0 video, by the video processor of an NVIDIA card, whether it resizes or not, and
on the second turn it takes after DLSS 5 NR, whose 4:2:0 picture is written with each chroma sample where the
processor will show it. The picture is copied for it, where the processor otherwise reads the decoder's
own: 0.3 ms more a picture on a 4K film, nothing the statistics show on a 1080p one.
`MPCVR_VP_CHROMA_PLACE=0` in the player's environment leaves the driver to it, and `vp444_probe --place`
shows where a driver puts the chroma and whether it is brought back.

**A picture the player turns.** A film a telephone took upright is a picture on its side with an angle beside
it, which the player gives the renderer. Until 3.9.3 the processor turned it, and NVIDIA's does it badly. A
picture in AYUV, which is what the chroma replacement hands it of an 8-bit film, comes out broken up into
stripes: found by rampageX on an RTX 4080 (pull request 13), and the same on an RTX 4060. And it puts the
chroma of a 4:2:0 one elsewhere than unturned, so that the chroma moved for it went the wrong way. So on an
NVIDIA card the processor is now given the picture unturned, and what it writes is turned by a copy, as
rampageX's fix has it for AYUV: RTX Video HDR and the rest see an upright picture, and the turn costs nothing
of the sharpness.

Two other losses went with it, on any card. A picture on its side that the shaders resize after the processor
was squeezed into a texture lying as the source does, then enlarged from there; and the shaders turning and
resizing at once did it one way only, the other left to the nearest pixel. `playback_test --rotate` shows the
same still picture at 0, 90, 180 and 270 degrees through each path, and compares it with the picture unturned
on that path and turned after (8 bits, the RTX 4060, at 90 degrees, in dB; 99.99 is the same to the bit):

| Path | Shown at | Until 3.9.3 | Since |
|---|---|---|---|
| the processor, which resizes | its own size | 46.7 | 99.99 |
| | 1.5 times it | 46.7 | 99.99 |
| the processor, the shaders resizing | its own size | 41.3 | 99.99 |
| | 1.5 times it | 42.0 | 66.9 |
| | 0.6 times it | 44.0 | 66.4 |
| the processor, the chroma replaced | its own size | 7.4 | 99.99 |
| the shaders alone | 1.5 times it | 44.3 | 66.8 |
| | 0.6 times it | 40.1 | 66.5 |

Cb and Cr of the processor's own conversion, against the film's: 45.0 to 49.1 dB turned, and now the 54.9 of a
picture that is not. Direct3D 9 is as upstream has it.

The processor keeps the picture, so what only it can do keeps applying, with one change each
way (`tools/dlssnr_probe` `vp444_probe`, which measures how much enabling an extension changes
the picture, in 8-bit levels):

- **RTX Video HDR** goes on working, exactly as it does without the pre-pass. The driver tone
  maps whatever the processor is given -- 37.1 on an 8-bit picture, 36.7 on a 10-bit 4:2:0 one,
  37.7 on a 4:4:4 one. An earlier version of this manual said the driver left a 10-bit 4:2:0
  frame alone; that was measured with the processor already told its input and output were PQ
  BT.2020, the one arrangement in which the extension does nothing (0.000), and the depth was
  never the reason. The renderer does not use that arrangement on a 10-bit source, and must
  not: see *Following upstream* for what happens when it does;
- **Super Resolution** does nothing to a 4:4:4 picture (0.000, against 4.0 on 4:2:0, with or
  without RTX Video HDR), so this box costs it. The driver is still asked for it exactly as
  upstream asks -- nothing is taken away from it here -- but *Video Super Resolution* greys
  while this pre-pass is in service, and the scaling line reads `D3D11 (no Super
  Resolution: chroma by shaders)` instead of starring work nobody did;
- **deinterlacing** works on NV12 only on this driver, so interlaced pictures keep the
  processor's own chroma. A stream only *said* to be interlaced keeps the pre-pass: decoders
  mark many streams as ones that may be interlaced and then flag each picture, LAV an XviD
  film whose every picture is progressive among them, and the processor takes its chroma back
  at the first picture that really is interlaced, for the rest of the film. 4:4:4 and RGB
  sources have no chroma to rebuild and are left alone;
- **HDR passthrough** is unaffected: the processor answers that it converts a PQ picture in
  AYUV, Y410 or Y416 to PQ RGB just as it does one in NV12 or P010 (`vp444_probe --hdrconv`).

The statistics say which is happening: the chroma pass is a step of its own, before the
processor, with what it costs (a 1920x800 film in a 2880x1200 window, Jinc):

    1 Chroma      : 4:2:0 -> 4:4:4 Jinc (EWA), for the processor                 2.8
    2 Processor   : D3D11 VP to R10G10B10A2_UNORM, resizes                       0.6

and a film whose pictures come interlaced, which keeps the processor's chroma, reads
`converts chroma (interlaced pictures)` on the Processor step; a format the pre-pass does not
take reads `converts chroma (not replaced in this format)`.

The box needs Direct3D 11 and costs the chroma pass, which the Chroma step times: a few tenths
of a millisecond at 1080p for Catmull-Rom and the simpler kernels, more for Jinc (2.8 ms on the
1920x800 film above), about 3 ms for RAVU-zoom, which enlarges Cb and Cr through its own
shader first.

Render ahead (below) covers them as well: with FSRCNNX 16 or ArtCNN a 4K picture takes more than the 8 ms
the renderer allows itself, and without it the picture would reach the screen late.

The shaders come from mpv's user-shader collections and are translated to HLSL once, offline:
`Shaders/mpv/mpv_shaders.py` runs each pass through glslang and SPIRV-Cross — the route
libplacebo itself takes on Direct3D 11 — and writes `Shaders/mpv/<shader>/passNN.hlsl`, the
lookup tables as half floats, the table `Source/Upscale/MpvShaderTables.h` and the generated
blocks of `compile_shaders.cmd` and `MpcVideoRenderer.rc2`. `Source/Upscale/MpvShader.cpp` runs
them the way libplacebo does: each pass renders — or, for ArtCNN, dispatches — into a texture
of the size its WIDTH and HEIGHT give, reading the plane, what earlier passes saved and the
tables. A compute pass writes through unordered access slot 0, the one slot feature level 11.0
always gives a compute shader. `--tmpvport` checks that this gives the harness's pictures
exactly, to the last half float, and that the chroma siting is applied.

### RTX Video HDR on a small picture

The driver accepts RTX Video HDR for any picture, and then applies it only when what the
video processor writes has **640x360 pixels or more**. Measured with `playback_test --vpturns`
on a 640x270 XviD film, through the processor resized to one size after another and read off
the desktop: 672x342 (229 824 pixels) and 768x288 are left as they are, 640x360 and 960x270
are tone mapped. It is the area that counts, not either side, and the rectangle written, not
the texture: the picture at its own size in the corner of a 640x360 texture is left out all
the same. A 1920x800 film gets it at its own size.

So a small film the shaders enlarge used to go without it -- the processor converts it at its
own size -- while the same film the processor enlarges got it, and two presets showed two
different pictures: on that XviD film, highlights up to 790 nits with the processor enlarging,
under 340 with the shaders. Where the shaders resize and RTX Video HDR is on, the processor now
enlarges such a picture first, keeping its shape, just past 640x360 (640x270 to 740x312), and
the shaders enlarge the rest; the Processor step says `to 740x312 for RTX Video HDR`, and the
Scaling step starts from there (`740x312 -> 3840x1620 FSRCNNX 16 AR`). It costs
some of the shaders' enlargement, measured on a film reduced to 640x266 and enlarged back
to 1920x800, against the original:

| Enlarged by | Luma PSNR | Detail kept |
|---|---|---|
| FSRCNNX 16 AR alone | 37.32 dB | 0.629 |
| the processor to 745x310, then FSRCNNX 16 AR | 35.70 dB | 0.534 |
| the processor alone | 35.40 dB | 0.573 |
| the processor with Super Resolution | 35.38 dB | 0.600 |

Wherever the processor still writes less than 640x360 -- DLSS 5 NR or DLSS SR taking the
picture at its own size, or a window that small -- the HDR line of the statistics adds `left
out by the driver under 640x360`.

The driver's Super Resolution has a fault of its own on an HDR desktop without RTX Video HDR:
given an 8-bit picture to write in ten bits, it writes HDR10 -- PQ, BT.2020 -- whatever colour
space it was asked for, and the SDR swap chain showed a dim, grey picture, everything under
115 nits. The processor is then given eight bits to write, and writes what it was asked. A
10-bit source was never affected.

It does the same on an SDR desktop under Windows' automatic colour management (*Automatically
manage color for apps*, Windows 11 24H2 and later), and there upstream refuses Super
Resolution whenever an 8-bit source would be written in more than eight bits -- which DLSS 5
NR, keeping the chain in half floats, always makes it, and so does a 10-bit or 16-bit
**Texture format**. Measured under it on an 8-bit H.264 film, the processor enlarging with
Super Resolution: written in half floats, mean 0.026 against 0.039 without Super Resolution
and a third of the colour; given eight bits, mean, peak and colour within 0.0005 of the
processor's without it, and the detail Super Resolution adds kept (0.0024 against 0.0014).
So the processor is given eight bits there too. The processor's second turn after DLSS 5 NR
takes ten bits, which the driver writes right under it (within 0.26 of a level of the
shaders' enlargement, `playback_test --afternr`). Up to 3.0.1 it was asked as if it took the
source's eight bits, and from 2.4 on an 8-bit film under automatic colour management lost
Super Resolution as soon as DLSS 5 NR was on. The Color line of the statistics says
`ACM: On` on any display that has it, and the Scaling line says why if Super Resolution is
still refused.

### What the driver is set to, and what it writes

RTX Video is the driver's, and Direct3D accepts the request whatever the driver then does
with it: Super Resolution and RTX Video HDR apply only when the NVIDIA app has them on, and
RTX Video HDR makes the picture as bright as the app says. The app keeps these as driver
values of the display adapter (`_User_Global_VAL_SuperResolution`, `_User_Global_VAL_TrueHDR`
and RTX HDR's sliders beside it, `_P`, `_M`, `_C` and `_S`: peak, middle grey, contrast,
saturation), which no public interface exposes; the renderer reads them, as FrankyRenderer
does, and decides nothing on them. With the statistics shown and an NVIDIA card, of what the driver is
asked for on the picture -- a prescaler resizing it and no RTX Video HDR, neither line is there:

- **NVIDIA app** says what the app has the driver do: `Super Resolution 4, RTX Video HDR on`.
- **RTX HDR set**, while the driver runs RTX Video HDR, gives the sliders:
  `peak 750 nits, mid grey 42, contrast 120, saturation 85`.
- **RTX HDR out**, while the driver runs it, is what it really wrote, measured on the
  processor's output before anything of the renderer's touches it, with the GPU histogram the
  tone mapping uses: the last picture's peak, the peak over the window, the mean, and the peak
  the display reports to Windows -- `peak 239, over 3 s 426, mean 11 nits; display 8300 nits`
  on the film the battery plays, paused on a dark scene. Its two dispatches run only while the
  statistics are shown, and are in none of the steps' times.

The last two numbers need not agree: Windows reports what the display's EDID or its HDR
calibration says, 8300 nits for the television these were measured on, and the driver goes
by the app's peak. A renderer that maps the driver's output into the display's peak changes
the picture wherever the driver writes past it; this one passes it through untouched, and
neither *Measured peak* nor a tone map method applies to it. Neither did, except after a
snapshot: with a tone map method chosen, the player's *Save image* (`GetCurrentImage`) left the
HDR10 tone mapping behind on RTX Video HDR's output with none of its parameters, and the
picture went black until the film was opened again -- upstream's code, which rebuilds that
shader after a snapshot for any HDR output. It is rebuilt now for an HDR source only, and
`playback_test --aftergrab` reads the screen on the same paused picture before and after one.

---

## Deblocking and debanding

A codec short of bits leaves two kinds of damage a renderer can still take out. Block codecs
without a loop filter -- MPEG-2 (DVDs, standard-definition TV), MPEG-4 part 2 (XviD, DivX) --
show their 8 x 8 blocks and ring along contours. The codecs that smooth their own blocks --
H.264, HEVC, AV1 -- flatten slow gradients into steps instead: bands across a sky, a wall, a
fade. madVR has an *artifact removal* for both, with an algorithm of its own that is not
public. Here there are four deblockings and a debanding: two of FFmpeg's and libplacebo's,
written again for Direct3D and measured against the originals, and since December 2026 two of
our own that keep the picture sharp.

**Both work on the decoded planes, before anything converts or resizes the picture.** That
is where the codec made the damage: luma in 8 x 8 blocks at its own size, chroma in 8 x 8
blocks at its own, the steps in the code values it coded. Whatever converts the picture then
reads the cleaned planes in place of the decoder's -- the conversion shader, the 4:4:4
pre-pass, or the hardware video processor, whose own input they are written back into, in
its own format. So nothing changes who resizes, RTX Video HDR in the processor gets the
cleaned picture, and the chroma is upsampled after the cleaning by whoever upsamples it. That
order was measured, not assumed: the chroma deblocked at its own size and then upsampled
keeps 0.2 dB more of the picture's own full-size chroma than the other way round, with
bilinear and with Catmull-Rom alike, on every case (MPEG-2 q8 with Catmull-Rom: 50.54 dB
against 50.35, 49.52 untouched; `dlssnr_harness --tclean --study`) -- an upsampler that
sharpens sharpens the block edges first.

Progressive video in planes (NV12, P010, P016, YV12 and the other planar formats), Direct3D
11. RGB sources have no codec planes, packed formats (YUY2, v210, AYUV...) hold luma and
chroma in one texture, and an interlaced picture is two fields woven, so those three pass
untouched, and the statistics say why. **With RTX Video Super Resolution chosen, both step
aside**: it cleans the picture itself, in its own network, and it is not cleaned twice.

### Deblocking: on the codec's grid, or by a network

PP7 and SPP, below, take whatever lies under a threshold for damage, everywhere in the picture.
Film grain and fine texture lie there too: at their weakest level they still take a tenth of the
finest detail from a picture nothing had damaged, and that is what was seen as blur. The two
methods at the head of the list work the other way round.

- **Grid Deblock (DVD, XviD, DivX)** measures the picture before it touches it. A block codec's steps
  are taller on the lines of an 8 x 8 grid than beside them; a compute pass compares the eight
  places such a grid can lie at, both ways, on every picture, and says whether there is one, where,
  and by how much its steps stand out. No grid -- a Blu-ray, a film H.264 or HEVC has already
  smoothed -- and **every sample is written as it was read, to the bit**. Where there is one, HEVC's
  own deblocking filter runs on its lines and nowhere else, two pixels each side, moving none by
  more than the excess measured, and not at all where the steps beside the line are as tall. The
  measure stays on the GPU, so the strength is each picture's own and nothing is waited for.
- **Neural Deblock** is a network of our own: 60 832 weights, trained on films put through the codecs
  that damage them, at rates from transparent to ruined, once or one after the other as television does
  (HEVC most of all, H.264, AV1, VP9, MPEG-2, MPEG-4, DivX 3, WMV; `tools/dlssnr_probe/deblock_net` holds
  the trainer and what makes its clips). HEVC and the codecs after it smooth their own blocks, so that what
  they leave short of bits is no grid: a door, a wall or a cheek made of flat patches of 16 to 64 pixels, a
  code or two apart. To tell one from the picture a pixel has to see far, so the network works on two
  floors, cells of 2 x 2 pixels with their Cb and Cr, luma and chroma repairing each other, and cells of
  4 x 4 below them where most of its layers are: 40 pixels and more on every side. It is shown differences
  and not levels, in which a patch one code off is not lost. The grid filter runs first, for the blocks of
  8 x 8 that MPEG-2 and MPEG-4 leave, and touches nothing on the others. 4:2:0 films; the grid filter alone
  takes the rest.

On a television film at 1080p, HEVC at 2.8 Mb/s, a red car door and its bonnet under trees: the bends its
patches make in what is flat (the smoothed picture's, over 8 pixels) go from 1.56 codes to 1.09, 0.97 and
0.91 at levels 1, 3 and 5, where RTX Video Super Resolution at the picture's own size leaves 1.39 and PP7
at level 3 1.31; the finest detail of the leaves and the faces keeps 1.00, 1.00 and 0.99 of its energy, PP7 0.96. RTX
VSR brings that to 1.08: it sharpens, which *Sharpening* on the Detail tab does here.

**The lines it gives back.** Under that car's headlight the bumper has a fold, a shadow two codes deep and six
pixels high, and the network left half of it: beside a codec's patches it is one more edge between two of them,
and nothing within 40 pixels says otherwise. Two passes after the network tell them apart by what no patch has.
A patch ends after 16 to 64 pixels and is higher on one side of its edge; a crease is lower than both its sides,
or higher, and is so all along. They look for such lines in eight directions, 24 pixels each way (48 above 2560 x
1440), in the luma and in both colours, and where the picture had one that the network has made fainter by more
than 0.3 code, the difference goes back. The fold is then at 84 % of itself at level 3, as red as it is shown,
where the network alone left 57 and RTX VSR leaves 90; what comes back elsewhere on that picture is the wheel
arches, the door's joint and its trims, none of the patches, and the bends in what is flat go from 0.94 code to 0.97. On the
fifteen encodings below it moves the luma by 0.002 dB. It takes 0.5 ms at 1080p and 0.6 at 2160p, counted in the table.

Measured on clips of films none of which is within 45 seconds of what the network learnt on, four
of them from films it never saw, through FFmpeg's encoders with their P and B pictures: MPEG-2 and
MPEG-4 at quantizers 3, 6 and 12, x264, x265 and SVT-AV1 from good to starved, fifteen encodings
(`clips.py judge`, then `dlssnr_harness --tclean --files`). *kept* is the share of an undamaged
picture's finest detail that is still there, *fine* the energy of the finest detail over the true
picture's -- an encoder has already taken some -- and *block* the steps on the grid over the others,
against the true picture's 1.00. The time is one picture's three planes on an RTX 4060:

| | undamaged | | MPEG-2 q6 | | | | all fifteen | | | | 1080p | 2160p |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| level | psnr | kept | Y | Cb, Cr | fine | block | Y | Cb, Cr | fine | block | ms | ms |
| untouched | — | 1.00 | 40.58 | 46.00 | 1.02 | 1.46 | 39.40 | 45.64 | 0.76 | 1.23 | — | — |
| **Grid Deblock**, 3 | to the bit | 1.00 | 40.89 | 46.28 | 0.89 | 1.12 | 39.51 | 45.75 | 0.71 | 1.07 | **0.32** | **0.95** |
| **Neural Deblock**, 1 | 91.9 | 0.99 | 41.02 | 46.42 | 0.90 | 1.19 | 39.63 | 45.91 | 0.70 | 1.09 | 3.0 | 9.6 |
| **Neural Deblock**, 3 | 82.3 | 0.98 | 41.22 | 46.58 | 0.81 | 1.09 | 39.70 | 46.00 | 0.65 | 1.05 | 3.0 | 9.6 |
| Neural Deblock, 5 | 67.1 | 0.96 | 41.12 | 46.57 | 0.72 | 1.01 | 39.61 | 45.98 | 0.61 | 1.02 | 3.0 | 9.6 |
| PP7, 1 | 52.8 | 0.91 | 40.92 | 46.48 | 0.90 | 1.23 | 39.57 | 45.94 | 0.69 | 1.11 | 0.29 | 1.1 |
| PP7, 3 | 46.9 | 0.82 | 41.07 | 46.33 | 0.76 | 1.09 | 39.31 | 45.59 | 0.61 | 1.05 | 0.29 | 1.1 |
| SPP, 1 | 51.2 | 0.86 | 41.28 | 46.68 | 0.79 | 1.14 | 39.72 | 45.99 | 0.62 | 1.07 | 0.90 | 3.5 |
| SPP, 3 | 47.2 | 0.78 | 41.47 | 46.52 | 0.66 | 1.03 | 39.54 | 45.70 | 0.53 | 1.02 | 0.90 | 3.5 |

The network at its default comes nearer the true picture than PP7 does, and as near as SPP at its weakest,
taking 2 % of an undamaged picture's finest detail where SPP takes 14; such a picture stays at 82 dB, a
change nobody sees, where PP7 at its weakest leaves it at 53. It is the dearest: 3.0 ms at
1080p, a fourteenth of the time a picture lasts at 24 per second, and at 2160p under a quarter, which is what the
grid filter is for where the film has a grid.

It took 5.7 and 18.3 ms until 3.8. The network is the same, and so are its pictures: 0.016 of a code of 8 bits apart
at most, for sums made in another order. What it waited for was its own weights. A middle layer has 9 216, read as
constants, and a card keeps few of those at hand: it fetched them again for every group of cells. They are now written
in the shaders, a shader a layer (`deblock_net_weights.hlsli`); and the groups of cells read less round them, so that
more of them run at once. In the filter, a 2160p HEVC film with the grain on: 10.3 ms for 19.3, and a picture ready in
19.5 ms for 29.3. `--tclean` wants the shaders' weights and the file's to give the same bits.

The network's levels say how damaged it is to take the film for, from hardly at 1 to ruined at 5: it was
taught with that word beside the picture, off by up to a quarter, so that it also goes by what it sees. The
grid filter's are how far past the measured excess a pixel may move.

### The grain

*Grain*, 0 to 5 on the Detail tab, off by default. A codec short of bits wipes the fine texture off a wall or a
cheek and leaves flat patches in its place. The deblocking takes the patches down, and what remains is
smoother than any film: the little that is left of a step shows better on it, not worse.

RTX Video Super Resolution goes the other way, and that is most of what one likes in it on such a film. On the
flat places of the car scene above, at the picture's own size (*patches*: the bends left in what is flat;
*texture*: what a pixel has more than its mean of 3 x 3, rms, both in codes of 8 bits):

| | patches | texture |
|---|---|---|
| the film | 1.55 | 0.25 |
| RTX Video Super Resolution | 1.40 | **0.54** |
| Neural Deblock, 3 | **0.98** | 0.10 |
| Neural Deblock, 3, and Grain, 3 | **1.06** | **0.54** |

It takes a tenth of the patches out and draws a fine texture over them, twice the film's own; at 4K it leaves
0.60, where the processor alone leaves 0.16. It is no grain laid everywhere: on a plain grey it draws nothing, and
on patches of 16 pixels one code apart, with no noise at all in them, it draws 0.53.

The grain here follows the same rule, without a network. As the planes are cleaned, each tile of 8 x 8 pixels is asked
how much the cleaning moved its luma, smoothed, and how fine a texture it has left. Where something was
repaired, the grain brings that texture up to the level's, 0.30, 0.45, 0.60, 0.80 or 1.00, what the film has of its
own counted in it. Where the cleaning changed nothing there is none, to the bit; nor do leaves or an edge, which have more already.

It is laid as the last step, at the size the picture is shown at, so that nothing enlarges or sharpens it: white, a
pixel of the screen each, 0.65 of its power common to the three channels as Super Resolution's is, and new with
every picture of the film; a picture drawn again keeps its own. On a picture that leaves in PQ it is laid on what
the codes of an SDR one would be, with white at 203 nits. The dither goes on in the same pass. The pictures the
player saves have none.

It works behind any of the deblockings and behind the debanding, and measures 0.22 ms on a 1080p film (0.86 on a 2160p
one) and 0.50 ms to lay on a 4K screen, dither included, on an RTX 4060 (`dlssnr_harness --tgrain`).

### Deblocking: PP7 or SPP

Two more methods are offered, both of FFmpeg's, from MPlayer. They take more of the blocks out,
and more of the picture with them:

- **PP7** (`pp7`), the light one: for each pixel, the 7 x 7 window around it is transformed,
  the coefficients under the quantizer the codec is assumed to have used are dropped, and only
  the centre is rebuilt.
- **SPP** (`spp`), for a powerful GPU: the same idea over 8 x 8 blocks, on eight grids shifted
  against one another (FFmpeg's own offsets), each block rebuilt whole and the eight results
  averaged.

Neither needs the codec's quantizers nor its grid, so a cropped or rescaled source is no
different from another: on blocks moved four pixels off the grid they give the same figures
to the hundredth.

They were measured on 16 pictures made from nine film frames, their planes coded as MPEG-2
intra blocks, with SPP's other grid counts beside them. Each method at the strength that
suits each case best, psnr of luma and chroma together, and `block` the luma's steps across
the codec's grid over its steps elsewhere (the truth reads 1.00):

| | MPEG-2 q4 | | MPEG-2 q8 | | JPEG 0.72 | | 1080p | 2160p |
|---|---|---|---|---|---|---|---|---|
| | psnr | block | psnr | block | psnr | block | ms | ms |
| untouched | 47.32 | 2.04 | 44.45 | 2.89 | 46.89 | 1.81 | — | — |
| **PP7** | 48.26 | 1.22 | 45.56 | 1.28 | 47.72 | 1.16 | **0.28** | **1.09** |
| SPP, 4 grids | 48.67 | 1.19 | 45.84 | 1.30 | 47.99 | 1.17 | 0.46 | 1.83 |
| **SPP, 8 grids** | 48.85 | 1.02 | 46.02 | 1.09 | 48.14 | 1.01 | **0.88** | **3.46** |
| SPP, 64 grids | 48.91 | 1.03 | 46.06 | 1.02 | 48.18 | 1.02 | 6.53 | 25.80 |

The time is one picture's three planes in 4:2:0 on an RTX 4060. The cleaning had a budget:
half a millisecond for deblocking and debanding together at 1080p on this card, so that it
stays light on a small one. PP7 is the only one that fits it, and keeps about two thirds of
the gain of SPP over 8 grids for a third of its cost. SPP over 8 grids is the choice for a
card with time to spare: of the steps the codec added across its grid, it leaves 1 to 5 %
where PP7 leaves 15 to 21 %. Four grids leave as many as PP7 for 1.6 times its time, and 64
come within 0.04 to 0.06 dB of 8 for seven times the cost, so neither is offered.

Through the real encoders the same pictures went through (`clean_refs.py`, FFmpeg 9.0),
against FFmpeg's own filters at each one's best setting:

| Encode | untouched | **PP7 here** | **SPP here**, 8 grids | FFmpeg `pp7` | FFmpeg `spp`, 64 grids | FFmpeg `deblock` |
|---|---|---|---|---|---|---|
| MPEG-2 q4 | 47.23 | 47.90 | **48.21** | 47.37 | 47.66 | 47.22 |
| MPEG-2 q8 | 44.65 | 45.46 | **45.73** | 45.11 | 45.38 | 45.06 |
| MPEG-2 q12 | 43.23 | 44.09 | **44.33** | 43.86 | 44.04 | 43.79 |
| XviD q12 | 41.85 | 42.88 | **43.12** | 42.67 | 42.88 | 42.57 |
| x264 CRF 38 | 38.39 | 38.57 | 38.64 | — | — | — |
| x265 CRF 40 | 38.73 | 38.88 | 38.96 | — | — | — |

The methods are FFmpeg's; what differs here is that they compute in floating point and keep
16 bits until the conversion reads them, where FFmpeg works in integers and writes 8. So SPP
over 8 grids here is ahead of FFmpeg's over 64 by 0.24 to 0.55 dB. On the codecs
with a loop filter there is little left to take out: 0.15 to 0.25 dB.

### The five levels of PP7 and SPP

Each level is the strength that does best on one rung of a ladder of damage: MPEG-2 intra
blocks at quantiser_scale_code 2, 4, 8, 12 and 16 (`--tclean --ladder`), for each method on
its own, so that a level means the same damage whichever is chosen. The thresholds are
FFmpeg's *medium* ones, its default for pp7. For PP7, *soft* ones reach one to two tenths of a
decibel more at their best and leave more of the blocks there, and at equal blocking the two
are within 0.1 dB; for SPP, medium is the best of the three on every rung.

| Level | made for | untouched | PP7 | | SPP | |
|---|---|---|---|---|---|---|
| | | psnr / block | quantizer | psnr / block | quantizer | psnr / block |
| 1 | MPEG-2 q2 | 49.88 / 1.57 | 1.5 | 50.99 / 1.10 | 1.5 | 51.58 / 0.99 |
| 2 | MPEG-2 q4 | 47.32 / 2.04 | 2.5 | 48.28 / 1.17 | 2 | 48.85 / 1.02 |
| **3** (default) | MPEG-2 q8 | 44.45 / 2.89 | 4 | 45.56 / 1.28 | 3 | 46.02 / 1.09 |
| 4 | MPEG-2 q12 | 42.90 / 3.78 | 6 | 44.04 / 1.35 | 5 | 44.45 / 1.06 |
| 5 | MPEG-2 q16 | 41.81 / 4.60 | 8 | 43.00 / 1.40 | 6 | 43.37 / 1.10 |

On a clean picture every level costs detail -- level 1 takes it from 59.06 to 55.89 dB with
PP7 and to 54.83 with SPP, level 3 to 50.75 and 50.93 -- so it is for the sources that need it,
and off for a Blu-ray.

### Debanding: libplacebo's

The shipped debanding is **libplacebo's**, the one mpv runs and FFmpeg's `libplacebo` filter
too, translated function for function: for each iteration, four samples a quarter turn apart
round the pixel, at a random distance up to the radius times the iteration, averaged; the pixel
takes the average when it is within the threshold of it, divided by the iteration. A step one
or two code levels high is under the threshold and is smoothed away; an edge is not. Its random
numbers are libplacebo's own pcg3d, seeded by the picture's time, so that a picture paused or
drawn again stays as it was. The shader is checked against a double-precision reference written
from libplacebo's code, to within 0.6 of an R16 step (`dlssnr_harness --tclean`).

Measured with **CAMBI**, Netflix's banding score in libvmaf (0: no banding to see), on 88
pictures that went through x264, x265 and SVT-AV1 at the strengths a starved stream has
(`clean_refs.py --cambi`). The untouched pictures, read at the 10 bits the cleaning writes,
score 10.0 (x264 CRF 38) and 11.5 (SVT-AV1 CRF 60). psnr and detail are the change against the
untouched picture, averaged over the eight encodes:

| Level | iterations / threshold / radius | CAMBI | psnr | detail |
|---|---|---|---|---|
| 1 | 1 / 2 / 16 | 0.56 | +0.01 | 0.00 |
| 2 | 1 / 4 / 16 | 0.33 | +0.02 | -0.01 |
| **3** (default) | 2 / 4 / 16 | 0.10 | +0.01 | -0.01 |
| 4 | 2 / 6 / 20 | 0.05 | -0.04 | -0.03 |
| 5 | 3 / 8 / 24 | 0.02 | -0.15 | -0.06 |

Up to level 3 it takes nothing measurable from the picture. The threshold is in thousandths
of the plane's range, as libplacebo's, so a level means the same on 8 and on 10 bits.
FFmpeg's own `deband` and `gradfun`, on the same encodes written at 8 bits (6.47 untouched
there), leave 0.87 and 1.76.

**No grain.** libplacebo adds a fine grain after the smoothing, to hide what is left, and with
it every level reads 0 on CAMBI. It was measured and left out: at libplacebo's default amount it
costs 1.5 dB on a clean picture, and it makes the smooth parts of a still picture move from one
picture to the next by half as much again (1.38 to 2.02 thousandths of the range; `--tclean
--study`, section 5), where the smoothing alone already takes out 93 to 99.8 % of the banding.

### What they cost

One picture's three planes in 4:2:0 on the RTX 4060 (`dlssnr_harness --tclean`): the
deblocking 0.28 ms at 1080p and 1.10 ms at 2160p with PP7, 0.88 and 3.44 with SPP, whatever
the level (the two sharp ones are in the table above); the debanding 0.10, 0.13, 0.18, 0.19 and
0.31 ms over its five levels at 1080p
(0.39 to 1.33 at 2160p). PP7 and the debanding at their default levels, 0.46 and 1.80 ms; both
at level 5, 0.59 and 2.43. SPP and the debanding, 1.06 and 4.15 ms; at level 5, 1.20 and 4.79.
The statistics give the figure for the film playing, on the *Artifacts* step, and what the measure
of the codec's grid found: how far its steps stand out, or that there is none.

An 8-bit film that is cleaned is worked on in ten bits from there on, where the *Texture format* is
automatic, and dithered once at the end: until December 2026 it was rounded to eight again as it
left the planes, and the steps the debanding had smoothed came back a level high.

### With DLSS 5 NR and with RTX Video Super Resolution

DLSS 5 NR does not take the blocks out by itself: on the MPEG-2 pictures at q8 it leaves the
blocking at 3.45 times the steps elsewhere, where it was 3.76, and the deblocking (PP7) before
it brings that to 1.32, 1.4 dB closer to the clean picture (`--tclean --withnr`; every row through
RGB, as the network works). Against banding, the debanding before the network measured nothing
more. The two are meant to be used together on a damaged source.

RTX Video Super Resolution does its own cleaning, at 1:1 as well: on the same picture through
the filter it took the blocking from 1.67 to 1.18 by itself (`playback_test --clean`), which is
why the deblocking and the debanding step aside for it -- on the films it takes, those within the
size chosen for it as the filter asks the driver for it (`SuperResCleans`), and on no other. Until
December 2026 the two greyed as soon as Super Resolution was chosen, and a 4K film, which it does
not take, was then cleaned by nobody; the boxes now stay live, and the line under them says so.
`playback_test --greying` checks the rule on a 1080p and a 4K film and each size's bounds.

## Hiding a channel's logo

A recording of a TV channel carries its logo in a corner from the first picture to the last.
**Hide the channel logo**, in the Detail tab, takes it out of the picture as discreetly as can
be done in real time, before anything else touches the picture. No published real-time shader
does this; the method is that of the offline tools made for it, measured here and written again
for Direct3D.

**A broadcaster lays its logo the same way on every picture**, with an opacity and a colour of
its own for every pixel:

    seen = (1 - alpha) x picture + alpha x colour

That is the model of AviUtl's *delogo* filter and of *logoscan*, its analyser (MakKi). Where
alpha and the colour are known the picture under a translucent logo is not guessed but worked
back out, exactly: picture = (seen - alpha x colour) / (1 - alpha). Where the logo is opaque
there is nothing under it to find, and the picture is filled in from round it; in between the
two are mixed, by how far each can be trusted. So the hiding has two halves.

**Finding the logo.** *Find the logo* starts an analysis on the film playing; nothing has to be
drawn round the logo. One picture every 0.4 s of the film is read back from the GPU without
the render thread ever waiting for it, and worked on by a thread of its own:

1. *Where it is*: the share of pictures that have an edge at each pixel, as *LogoScan* (a
   rewrite of logoscan) finds it -- a logo keeps its edges while the film changes under it.
   The frame's border, the edges of black bars (not the bars themselves: a channel often lays
   its logo across a bar's edge) and groups longer than half the picture are left out,
   letters close together make one logo, and a logo is taken when two looks in a row, ten
   pictures apart, find it in the same place.
2. *What it is*: for every pixel of the logo's box and every plane, the line that takes the
   picture under it (carried in from round the box, then from the pixels found free of the
   logo as well) to what is seen there, over the pictures that follow. Its slope gives alpha,
   so the exact shape comes out with it, the holes in the letters included. Pictures the logo
   was not on -- advertising, a fade -- are found and left out after a first fit, as LogoScan
   leaves them out.

**Taking it out**, on every picture, on the GPU, on the decoded planes at their own size, before
the deblocking: the picture worked back out where the logo lets it through, a fill from round
it where it does not (a push-pull, Gortler et al.), with the fine detail of the picture next
to the logo mirrored into the fill so that an opaque logo does not leave a smooth patch of its
shape on a textured background. How far a pixel's inversion is trusted was measured for that
pixel when the logo was fitted: it holds inside a translucent logo, and badly on the edge of an
opaque one, which the codec smears into the picture differently on every picture. And the logo
is not always there: each picture, the shader measures how strongly it is on screen and takes
out that much of it, so advertising and the logo's own fades leave no inverted ghost.

**Across a black bar.** A channel shows a wide film between black bars and leaves its logo
where it always is, so the logo often sits half over the bar and half over the picture,
as on two of the recordings tried. The two halves are kept apart:

- *Fitting it*: over the bar the picture under the logo never changes, and the line cannot
  tell alpha from colour there. But the logo's colour can be read where it is over the
  picture, and most logos have one, white as a rule: alpha over the bar is what takes the
  bar to what is seen. A logo of several colours is taken as opaque over the bar instead. On
  the film it was found on, either gives the bar back; on another, where that part of the
  logo is over the picture, the first is worked out from under it where the second can only
  be filled. Each row of the bar is its own level: the last before the picture is often a
  little lighter.
- *The rows the encoder blended*: the picture's first rows next to the bar are often a blend
  of the two, the picture darkened by as much all along the edge, which the line reads as a
  black logo laid across the whole box. A row is taken as blended when the picture round the
  logo on it follows less than 0.97 of the changes of the row three in: 0.19, 0.61 and 0.95
  on the three after the bar of one recording, 0.37 on the one of the other, 0.994
  to 1.04 where there is no blend. The logo's alpha does not depend on what is under it: the
  rows blended take it from the first row clear of the blend.
- *Taking it out*: on every picture the shader tells which rows (and columns) at the box's
  edges are a bar's -- near black, under 20 levels, and flat round the logo, from the box's
  edge inwards. Bars measure 15 to 18 levels. Under 25, with a bar's rows filled rather than
  inverted, dark scenes of the bench's film passed for one, and its outlined logo came back
  at 45.6 dB instead of 51.1; under 20, with the inversion trusted, it is 51.1 as without the
  bars told. On a bar's row the fill is that row's own level and the inversion is trusted as
  anywhere: over a real bar it gives the bar back. (Taking an inversion within a few levels of the bar as the bar was measured too:
  nothing gained on the bench's logo across the bar, a little less of the channel's outline
  left on the two recordings, 0.028 and 0.033 against 0.033 and 0.040, and 0.3 dB lost on the outlined
  logo, where a dark scene passes for a bar.) The picture's side is filled from the picture
  alone: a fill across the edge smears the bar into the picture and the picture into the bar.

**Each logo found is kept** (`%LOCALAPPDATA%\MPC-BE Filters\MPC Video Renderer\logos\`, 32 at
most) and recognised on the next films of the same size: the first pictures of a film are
tried against every logo kept for its size, each a couple of pixels either way, and the one on
screen is hidden from then on. The *Logo* list names each logo kept for pictures of the film's
size by its size and where it sits ("298 x 72 px top right"), the last used first:
*Auto* leaves the choice to the recognition, and a logo chosen in it is hidden at once on
the film playing, for when it was not recognised. *Forget the logos* empties the folder.

**Margin**: the pixels round the logo worked with it, for an edge the encoder smeared further
than the analysis saw. Each pixel is worked only as far as the fit doubts it, so a wider margin
leaves a clean edge as it is; but the patch filled in grows with it, and on a detailed
background its shape can show. 1 is the default and what measured best; 0 to 3.

Progressive two-plane video (NV12, P010, P016), Direct3D 11. An interlaced picture, an RGB or
a packed source and three-plane formats pass untouched, and the statistics say why. **RTX Video
Super Resolution leaves it on**, as it does not hide logos: on a film Super Resolution takes the
deblocking and the debanding step aside and the logo is still taken out, in the processor's own
input. A logo that moves or changes, such as an animated one, is not what this is for.

### What it is worth

`dlssnr_harness --tlogo` lays six logos of known alpha and colour over pictures of a film
taken 0.4 s apart and made 1920 x 1080 with black bars, as a channel shows a wide film:
white letters at 55 % with holes in them, opaque letters on a dark rim, a badge from 25 to 75 %
with its text cut out, a thin "HD" 18 pixels high, a channel's name in white with a red
dot and two coloured letters, and white letters at 40 % read upwards, half over the bar above
the picture and half over the picture. The analysis runs on them as on a film -- it looks for
the logo, fits it on the pictures after, and the pictures after those are the test, with
stretches without the logo and fades among both.

**Found**: every one of the six by the 20th picture looked at, the box round it holding all of
it. Fitted on 120 pictures, the pixels taken for the logo's overlap its own by 0.79 to 1.00
(IoU), and alpha is out by 0.001 to 0.008 on average over the box.

**Taken out**, the luma where the logo was (its pixels and two round them) against the picture
without it, in dB:

| Logo | left on screen | taken out, as laid | through x264 at 3 Mbit/s |
|---|---|---|---|
| translucent | 12.6 | 51.6 | 41.5 |
| outlined | 8.0 | 51.1 | 43.6 |
| gradient | 12.0 | 45.6 | |
| small "HD" | 11.3 | 51.9 | 44.8 |
| channel's name | 8.8 | 47.7 | 39.6 |
| across the bar | 14.9 | 53.6 | 40.2 |

(as laid: fitted on 120 pictures; through x264: the whole film with the logo encoded at a
channel's rate and decoded, fitted on 240 pictures as the renderer fits, `--tlogo --study`.)
Through the codec the logo's edge is smeared differently on every picture, and the inversion
there is less sure than the fill: each pixel's doubt is weighed 30 times, chosen on the first
four, where it gains 1.0 to 1.7 dB over 3 (the channel's name 38.6 dB against 39.6, the outlined
letters 42.0 against 43.6) and leaves less of the outline. On a logo laid exactly and never
encoded it costs the translucent one 5 dB, from 52.8 to 47.4, which no broadcast is.

**The detail mirrored in** gives the opaque parts back 34 to 61 % of the fine detail of the
picture they hide, where the fill alone gave them 21 to 33 %, for 0.09 to 0.17 dB: a texture
that is not the hidden one is further from it than a smooth one, and looks more like the
picture round it.

**The margin**, through x264: 0 pixels costs 0.8 to 2.4 dB against 1 on all five; 2 is within
0.5 dB of 1, better on three logos and worse on two; 3 is below 1 on three. 1 is the default.

**On and off screen**: the strength measured on the test pictures reads at most 0.011 where the
logo is not there, and at least 0.965 where it is, so a picture without it is left as it is.

**Across the bar**, the sixth logo: a locator that leaves the bars out stops the box at the
bar's edge, round half the logo. This one's box holds all of it, and through x264 alpha is out
by 0.0011 on average over the box and its colour by 2.2 levels, against 0.047 and 58.5 with the
bar's part taken as opaque (`--study`); taken out, the place comes back at 40.2 dB, and at 28.0
with the bar's rows taken for picture. The logo's colour where it is over the picture, from its
10th to its 90th percentile over the pixels at least 20 % opaque, each counted by its alpha
squared as its colour is known to its alpha's error over its alpha, spreads 1.7 to 22.2 levels
on the logos of one colour (through x264 too, and the channel's on the two recordings) and 99
to 221 on those of several: one colour is taken under 51 levels.

**On a real recording**, a TV film (1080p25 H.264 at 3.2 Mbit/s, the channel's name in opaque
white with a coloured dot, in a corner over a wide film between bars):
the logo is found 15 seconds into the film and hidden from 27 s, and the analysis is done at
113 s (`playback_test --logo`). Fitted on 120 pictures and on 240, alpha differs by 0.002.

**Across a bar, on real recordings**: a channel's logo, translucent white letters in the top
left corner, half over the bar of a wide film. On one recording (1080p25 HEVC)
a locator that leaves the bars out boxes 58 x 88 pixels from row 136 there, half the logo;
this one holds all of it, 64 x 188 from row 36, fitted at 0.32 opaque on average over the bar
as over the picture. On another (720p25 H.264) the same, 52 x 132. What is left of the
outline it found once it is taken out (0: gone, 1: untouched, `--tlogo --real`): 0.033 and
0.040. In the filter (`playback_test --logo`), *Find the logo* pressed ten minutes into
the first: the same channel's logo, kept from another of its films, hides it from the first
half second, the logo is found whole 11 seconds in and the analysis done at 100 s, whether the
processor or the shaders enlarge; 0.1 ms a picture.

**What it costs**, a picture, on the RTX 4060 (`--tlogo`): 0.067 to 0.125 ms at 1080p and 0.25
to 0.46 ms at 2160p, depending on the logo's size, of which copying the two planes takes 0.03
and 0.19 ms, and telling the bars on every picture 0.012 to 0.022 ms at 1080p. The analysis
copies one picture back every 0.4 s and works on it on its own thread. The statistics give the
figure for the film playing, on the *Logo* step: 0.1 ms on the TV film above.

## Sharpening

A sharpener restores nothing: it exaggerates. The whole question is *where it is allowed to*,
and the three offered here answer it differently. The pass runs after the resize and before the
dither, so it works whatever enlarged the picture -- the hardware processor, a prescaler, or
nothing at all on a film already at the screen's size, which is the case nothing else in this
filter can reach. Subtitles are drawn after it and are never sharpened.

**Adaptive-Sharpen** is bacondither's mpv shader (version 2021-10-17, BSD 2-clause), ported to
HLSL. It weighs each of 25 neighbours by how active its own area is, sharpens the blurred edges
most and the flat ones least, and limits the result with a tanh against the nearer local
extreme.

**Unsharp + Clamp** is a plain unsharp mask pulled back into the range its own 3x3 neighbourhood
really covers -- the principle of AviSynth's LimitedSharpenFaster, and the same clamp the
prescalers already use against the networks. At an edge that range spans the whole step, so the
step still gets steeper; what it cannot do any more is shoot past it, which is the halo.

**AMD CAS** is the contrast adaptive sharpening of AMD's FidelityFX (MIT), written again for
this pass: a cross of four neighbours drawn from the pixel by a weight that falls where the 3x3
around it already spans a wide range, so that it cannot overshoot what that 3x3 holds. AMD moves
the kernel's peak between -1/8 and -1/5 with its own sharpness knob; the middle is taken here,
and the level does the rest. It came after the other two, asked for by name.

### What each one is worth

Ten 4K film frames halved, degraded the way a source is, enlarged again, then sharpened and
scored against the reference none of them saw (`dlssnr_harness --tsharpen`). Every method is
read **at the strength that brings it to the same edge gradient**, because comparing each at
its own best compares six different amounts of sharpening and says nothing about the
sharpeners. `halo` is the mean overshoot past the range the reference really covers along its
edges, x1000; `grain` is the fine detail left in flat areas, output over reference.

| Method | psnr-d | halo | grain | grain source | compressed source | time, 4K |
|---|---|---|---|---|---|---|
| *no sharpening* | 43.93 | 0.048 | 3.698 | 39.53 | 37.97 | — |
| **Adaptive-Sharpen** | 44.93 | 0.076 | **3.597** | **39.37** | **37.92** | 3.05 ms |
| **Unsharp + Clamp** | 44.91 | **0.051** | 3.926 | 39.15 | 37.81 | 0.57 ms |
| unsharp, no clamp | 44.94 | 0.098 | 4.705 | 39.10 | 37.79 | 0.57 ms |
| CAS | 44.86 | 0.055 | 3.842 | 38.64 | 37.62 | 0.64 ms |
| CAS + the same clamp | 44.75 | 0.052 | 3.824 | 38.77 | 37.64 | 0.83 ms |
| RCAS (FSR 1) | 44.73 | 0.055 | 3.901 | 38.63 | 37.62 | 0.51 ms |

Adaptive-Sharpen and Unsharp + Clamp are the two ends of one trade, and AMD CAS sits
between them, a little behind both on the grainy and the compressed source, nearly as light as
the unsharp mask. **Adaptive-Sharpen is the only one that does
not amplify the grain** -- on a clean master it leaves *less* fine detail in flat areas than
doing nothing at all -- and on the two sources that matter, grain and compression, it is the
only one that costs almost nothing: 0.16 dB and 0.05 dB, where the next best costs 0.38 and
0.16. It is also five times the cost and rings half again as much on a clean picture.
**Unsharp + Clamp** has the lowest ringing of all, at the level of the unsharpened picture
itself, and is second everywhere for a fifth of the time.

Sharpening the colour as well as the luma was measured and dropped: it moves the result by less
than 0.3 dB and the sign turns with the source -- it helps a little on a clean master and hurts
on a compressed one. Both passes move the luma only, by adding one number to R, G and B alike,
which leaves B - Y and R - Y exactly as they were.

### The five levels

A level means the same amount of sharpening whichever method is chosen. The methods are not on
the same scale -- and neither is on the scale the comparison above was made on, since a picture
halved and enlarged again is far softer than anything this renderer produces, and
Adaptive-Sharpen holds back where the edges are already steep. So the levels are calibrated
through the filter itself, on a 1080p film enlarged to 3200x1334, as the gain in mean gradient
each one really buys. Adaptive-Sharpen's are the anchor, set in 1.6 at +4, +8, +13, +20 and
+28 %; the other two give, on the same chain, the gain Adaptive-Sharpen's level gives:

| Level | gain in detail (1.6) | Adaptive-Sharpen | Unsharp + Clamp | AMD CAS |
|---|---|---|---|---|
| 1 | +4 % | 0.22 | 0.64 | 0.30 |
| 2 | +8 % | 0.33 | 0.90 | 0.43 |
| **3** (default) | **+13 %** | **0.46** | **1.18** | **0.57** |
| 4 | +20 % | 0.68 | 1.60 | 0.78 |
| 5 | +28 % | 0.99 | 2.13 | 1.05 |

Level 3 is the +13 the quality measurements settle on; 4 and 5 are past it, for a taste rather
than for fidelity.

`playback_test --sharpencal` reads them: it plays the film, pauses it on the same picture under
every setting, and reads the displayed picture's mean luma gradient with each method at a run
of strengths, set through `MPCVR_SHARPEN_STRENGTH`, then at its levels as they ship. Each level
of Unsharp + Clamp and of AMD CAS is the strength that gives Adaptive-Sharpen's gain, read on
three chains -- the shaders enlarging with Catmull-Rom, Jinc2 and FSRCNNX 16 AR, 1920x800 to
3200x1334 -- and averaged. AMD CAS follows Adaptive-Sharpen closely: the three chains agree to
0.05 of a strength. Unsharp + Clamp answers the enlarger's own sharpness more, to 0.23. Read
back as they ship, under Jinc2, levels 1 to 5 give +7.5, +10.7, +14.2, +19.7 and +26.9 % for
Adaptive-Sharpen, +6.6, +9.5, +12.8, +18.0 and +24.9 % for Unsharp + Clamp and +6.9, +10.1,
+13.6, +19.0 and +26.1 % for AMD CAS. Until 2.8 Unsharp + Clamp's levels were 0.45 to 1.49,
which on the same picture gave +4.6, +6.4, +8.7, +12.7 and +16.6 %: about two thirds of
Adaptive-Sharpen's gain, the two having been made equal on a picture and a chain the 1.6
calibration did not record.

It adds to RTX Video Super Resolution and to DLSS, which sharpen in their own way; nothing here
prevents that.

---

## Dithering

*Use dithering* adds, before output, a threshold from a fixed 32x32 matrix of 1 024 values -- a
blue noise, its energy in the high frequencies -- and keeps the step below: `floor(value * Q +
threshold) / Q`, Q 255 for an 8-bit swap chain and 1023 for a 10-bit one. It runs only where
the picture holds more than the swap chain: an 8-bit swap chain behind deeper textures, or a
10-bit one behind 16-bit float textures. Behind 10-bit integer textures every step writes ten
bits and rounds, and nothing dithers. Where the last step before it is the sharpening, the HDR curve
or Jinc2m enlarging the picture, that step puts the dither on as it draws and there is no pass for
it: 1.4 ms of GPU a picture became 0.95 for a 1080p film enlarged to 4K by Jinc2m, and 3.8 became
3.45 for the same film through RTX Video HDR and the curve, with 64 MB of textures less (RTX 4060). The
swap chain is 10-bit for HDR output, and for SDR when
the display reports ten bits or more and the textures are deeper than eight; it is never more
than ten, whatever the link to the display carries (twelve bits to a television is the
driver's affair).

`dlssnr_harness --tdither` runs the compiled final passes the filter embeds, with its own matrix
and samplers, on 1920x1080 ramps that climb twelve output steps across the width -- the worst
case, bands 160 pixels wide -- and checks them against the same sum on the CPU: not one pixel
differs, at 8 or at 10 bits. Errors are in output steps; banding is the error of 16x16 block
means, where a dither's noise averages out and a step does not:

| Ramp | Rounded | Dithered | A pass in 10-bit textures, no dither | A pass in half floats, dithered |
|---|---|---|---|---|
| SDR, 8 bits, from 0.30 | 0.267 | 0.008 | | |
| PQ, 10 bits, from 0.25 (shadows, about 5 nits) | 0.278 | 0.043 | 0.410 | 0.080 |
| PQ, 10 bits, from 0.70 (highlights) | 0.250 | 0.104 | 0.390 | 0.182 |

"Rounded" is the half-float picture rounded to the swap chain, which is what a 10-bit target
does without the dither. The two chains go through one pass that moves every value a little, as
a resize or a tone curve does (`v * 0.9375 + 0.03`): ten-bit textures round at every write,
half floats keep more and the final pass dithers. The worst block is 0.91 and 0.86 of a step
through ten-bit textures, 0.18 and 0.40 through half floats. The dither adds no offset (under
0.001 of a step); its price is noise, 0.40 to 0.45 of a step per pixel against 0.29 for
rounding. In the highlights a half float carries one bit more than ten and no more, which is
why the dither does less there.

Netflix's CAMBI agrees on 8 bits -- 12.1 rounded, 0.16 dithered (`--tdither --study`, then
`clean_refs.py --cambi --listing dither_out\cambi.txt`) -- and sees next to nothing in any 10-bit
ramp (0.17 at most): it judges code values with an SDR model of the eye, which says nothing of
PQ.

The matrix is the same in every picture, unless **A new pattern each picture** is ticked (Detail
tab, off by default, Direct3D 11): the pattern then starts 11 cells further across and 19 further
down at each new picture of the film, so that every pixel meets another threshold; a picture
drawn again (paused, or rendered for a snapshot) keeps its own pattern. The eye, which averages a
still picture over several, sees less of the noise: averaged over eight pictures, pixel by pixel,
0.40 of a step with the pattern held still against 0.16 with it moving (the shadows' ramp; 0.41
against 0.15 on 8 bits, 0.45 against 0.21 in the highlights). `--tdither` runs the final pass
that ships with the filter's first eight positions and checks each picture against the same sum
on the CPU: not one pixel differs. Whether the moving pattern shows as a shimmer at 24 pictures
a second is not measured, which is for the eye to judge and why it is off by default.

**Since 3.0, *Bit depth: Auto* takes half floats for HDR output** -- HDR video sent in HDR, and
RTX Video HDR -- so that an HDR picture goes the way of the table's last column rather than the
one before it. What it costs, measured by the same bench on a film frame (`upscale_refs\4K1.png`
reduced to 1080p) enlarged to 4K by Catmull-Rom on an RTX 4060: 0.24 ms a picture straight into
the 10-bit back buffer, 0.47 ms through half floats and the dither, 0.23 ms more. The video
processor's own write, in half floats rather than ten bits, is not in that figure. SDR keeps
10-bit textures for a source above 8 bits and 8-bit otherwise.

---

## Following the peak

A tone mapping by the measured peak (*Measured peak* on HDR output, the *Measured* method of
the conversion to SDR) is only as good as the peak it is given: too low and the highlights above
it are cut flat, too high and they are pressed down for nothing. The measurement keeps the
brightest pixels but one in 10 000 of each picture, and the curve is given the mean of those
peaks over the last three seconds (`SdrPeakWindowMs`), never under 640 nits (`SdrPeakFloorNits`);
by default the window does not start over at a cut, which is upstream's choice (`SdrPeakSceneCuts`,
off, "what matches madVR"; on the HDR tab since 3.0, *Reset at scene changes*).
libplacebo -- what FrankyRenderer and mpv use -- follows a low-pass of 20 pictures that a
change in the mean brightness opens at once.

`dlssnr_harness --ttonemap` puts the two side by side: four scenes cut together, three reference
pictures made HDR with known peaks (1000, 4000, 300 and again 1000 nits, the brightest pixels but
one in 10 000 at that peak) and a grain that changes every picture, 24 a second. The filter's
measurement runs as its own shaders, `cs_hdr_hist.hlsl` and `cs_hdr_resolve.hlsl` with the
filter's constants; libplacebo's is written again from `update_peak_buf`. Each is judged against
the picture's own peak, through BT.2390 to a display of 750 nits, on the highlights (above 200
nits):

| After the cut | | to 4000 nits | to 1000 nits, from 300 |
|---|---|---|---|
| The filter as it ships | settles in | 62 pictures (2.6 s) | not in the scene's 48 |
| | peak used, off by | 36 % | 34 % |
| | highlights cut flat | 10.0 % | 0.2 % |
| | highlights off by | 14.0 nits | 6.0 nits |
| The filter, *Reset at scene changes* | settles in | 0: its first picture | 0 |
| | highlights off by | 0.1 nits | 0.0 nits |
| libplacebo, its default | settles in | 0 | 0 |
| | highlights off by | 0.6 nits | 0.1 nits |

So the measurement is right and the window is slow: within a scene the filter's peak is within
0.4 % of the picture's, and a cut takes the window's three seconds to come through, where the
setting that was already there, `SdrPeakSceneCuts` -- now the HDR tab's *Start over at a scene
cut* -- brings it to the scene's first picture, as libplacebo does with its hysteresis. The
300-nit scene is left out of the comparison: the floor holds the filter's peak at 640 there, and
below the display's 750 the curve does nothing whatever the peak.

**In the filter itself.** The same four scenes, made into an HDR10 film by
`make_hdr_scenes.py upscale_refs <out.mkv>` (HEVC 10-bit, PQ and BT.2020 in the stream, 23.976 pictures a second, the four repeated eight times: 80 s, 24 real
cuts), played by `playback_test --file <it> --hdrtm 4 --measurepeak 1 --peakcuts 0|1 --cadence
0|1` on a 60Hz screen, with `MPCVR_PACING_TRACE` writing every picture's own peak, the peak the
curve was given and the window's count (`pacing_report.py <trace> --peak`). The cuts are the
ones the cadence slips' detector found, which is a detector apart from the measurement's:

| | cuts the peak followed at once | the others | window restarts on no cut |
|---|---|---|---|
| *Reset at scene changes* off | 0 of 24: 60 to 64 pictures each | | 0 |
| on | 16 of 24, from the scene's first picture | 8, 64 pictures each | 0 |

The eight it misses are the cuts from the 4000-nit scene to the 300-nit one. The window starts
over on a jump of the picture's **mean** brightness (more than 0.10 in PQ), so that a bright
object entering a shot does not restart it; there the shots differ in their highlights and
hardly in their mean, and the floor of 640 nits then takes the window's three seconds to come
down to. A cut that only changes the highlights is not seen as one.

The jump is followed once the next picture agrees, so that a one-frame flash cannot empty the
window. Upstream drew the jumping picture with the window's peak meanwhile: a new scene's first
picture got the scene before's, and its second its own, a step one picture after the cut. The
cadence slips' detector, run beside it, called that step a second cut 16 times in 16 (40 cuts
where there are 24). That picture is now drawn with its own peak, the window left as it was
until the next one says whether it was a cut: 24 cuts again, and the peak the curve was given
changed on those 16 pictures and no other. A one-frame flash is drawn with its own peak too and
leaves the window alone; a slow fade has no jump to take. Direct3D 9's own peak (`hdr_peak_state.hlsl`)
does the same.

The two options leave each other alone otherwise. With *Start over* on, the peak the curve was
given is the same on all 1 918 pictures with *Hide the cadence hiccup* on and off, and the
hiccups are the same with *Start over* on and off: 10 on scene changes, none forced, on the same
pictures. They find cuts apart on purpose: the measurement's test costs nothing (the mean of the
histogram it makes anyway, compared on the GPU in the same picture), and the cadence detector
looks at the finished picture, after the tone mapping, and answers once the GPU is done with it,
too late for the curve of the picture it is asked about.

The rest of what libplacebo adds to its tone mapping was looked at and not taken: a black
cutoff for the mean brightness (the filter's curves read the peak, never the mean), a knee that
follows the mean, contrast recovery and a lower exposure on scenes brighter than the display
(its "dynamic target"). None has a right answer to be measured against, which is what this
filter asks before it changes a picture.

---

## The HDR curve

A dark scene in HDR is often too dark for a lit room, and the usual fix, a brighter picture,
blows out the bright scene after it: a single exposure scales the shadows and the highlights
alike. The HDR curve, on its own tab, is **Veyra**'s answer, taken with its presets: a curve on
the light of each pixel, in nits, that raises the shadows without touching the highlights,
moves the mid grey with the peak held where it is, and softens and caps the highlights. It
works on every picture that leaves in HDR -- HDR10, HDR10+ (played as HDR10), HLG once
converted, Dolby Vision once reshaped, and SDR video that RTX Video HDR turns into HDR --
and changes nothing to one that leaves in SDR.

On a pixel's light Y, in nits, in this order (`Source/HdrCurve.h`):

- **Shadow lift**: Y is multiplied by 1 + w² (2^EV − 1), w = 1 − Y / range, held to 0..1:
  the whole lift at black, none at the range and above.
- **Mid grey**: Y = peak · (Y / peak)^g, with g such that 203 nits, the HDR reference white,
  goes to the mid grey chosen; the peak is the cap, or 1000 nits, and does not move.
- **Roll-off**: above its start s, Y = s + d / (1 + d / k), d = Y − s, k the room left under
  the peak times the roll-off's per cent: at 100 % the brightest highlights approach the peak
  and never pass it.
- **Cap**: Y no higher than the cap; then, after the gain, no BT.2020 channel above it.

The three channels get the same gain, Y's new value over its old one, so a colour keeps its
hue. The step comes after the tone mapping and before sharpening and the dither, at the size the
picture is shown at; subtitles and the OSD are drawn after it and are not touched. A snapshot
(a player's *Save image*) is an SDR copy and is made without it. Its time is in Finish, and the
statistics add a line, `HDR curve`, with the preset, the strength and the values they come to.

The presets are Veyra's, written for a 1000-nit display; the roll-off's start and the cap
follow the display's peak, multiplied by it over 1000 (×0.6 on a 600-nit display, ×2 at 2000),
and the shadows and the mid grey do not, since they describe the film and the room. The peak
is upstream's *Nits*, *Display peak* here, on the HDR tab for the tone mapping and on the curve's tab as well, the
same value, since passthrough greys it on the first. The display's own report says little: it
is what its EDID claims (8300 nits for one OLED here), not what the panel shows. A reviewer's
measurement of a small window is the number to give it:

| Preset | Shadow lift | Shadows up to | Mid grey | Roll-off from | Roll-off | Cap |
|---|---|---|---|---|---|---|
| Dark lift | +0.50 EV | 35 nits | 225 | -- | -- | -- |
| Highlight guard | -- | -- | 203 | 450 | 120 % | 1000 |
| Dark and bright | +0.50 EV | 35 nits | 220 | 450 | 120 % | 1000 |
| Bright room | +0.30 EV | 30 nits | 250 | -- | -- | -- |
| Dark room | +0.40 EV | 35 nits | 185 | 600 | 130 % | 800 |
| Punch | -- | -- | 175 | 450 | 110 % | 1200 |

*Strength* takes every value towards no change, 0 % doing nothing and 200 % twice as much;
the roll-off's start moves the other way, a lower start being the stronger effect, and the
cap, a protection, does not follow it. With a cap, the HDR10 metadata sent to the display in
passthrough says no peak above it (MaxCLL, the mastering display's peak, MaxFALL), so that a
display which tone maps from the metadata does not compress the highlights a second time.
RTX Video HDR sends no metadata.

`dlssnr_harness --thdrcurve` puts the shader that ships (`ps_hdr_curve.cso`) against the sum
in double, on PQ ramps and random colours: within 1.03 steps of the half float it writes, in
twelve cases from every preset to the ends of each range. With nothing to do, it gives the
picture back to its last half float. The lift leaves everything at or above its range alone
(1 step at most) and darkens nothing; no channel passes the cap; no pixel's colour moves by
more than 0.12 % of its share. And the sum is Veyra's: the six presets at nine strengths on six
display peaks resolve to the same 324 sets of values as Veyra's `resolveHdrTuning`, written out
again in the suite, and the curve gives its light to 9×10⁻⁷.

On the screen, read off an HDR desktop on the same paused picture with the curve and without it
(`playback_test --hdrcurve`, *Display peak* 2000):

| | Shadows (under 10 nits) | Mid tones (10 to 200) | Brightest |
|---|---|---|---|
| The bench's film under RTX Video HDR, *Dark and bright* | 1.59 → 2.58 nits | 40.7 → 47.2 | 661 → 710 |
| An HDR10 film peaking at 4000 nits, passthrough, *Highlight guard* | 1.60 → 1.59 | 27.8 → 27.8 | 6049 → 1909 |

and the metadata of the second said 2000 nits, the cap on that display. It costs 0.3 to 0.4 ms a
picture at 3840x2160 on an RTX 4060 (3.4 ms a picture in all, enlarged by Jinc2m, against 3.0 without it).

### Tuning it to the film

A preset is the same for every film, and so is RTX Video HDR's guess at an HDR picture: one
film comes out with its shadows sunk, the next dim all through. *Auto tune*, on the HDR curve
tab, binds a key that tunes the curve to the film playing. On the key the film pauses, the
picture goes to sixteen places spread from 4 to 92 % of the film (the opening logos and the
credits left out), the light the curve receives is measured at each, and the film comes back to
the picture it was on and plays again if it was playing. The values found are kept as the
curve's *Custom* ones at 100 %, as a preset's key keeps its preset; the key pressed again during
it stops it and changes nothing, and so do the player's Stop and closing the film. A notice says
how far it is, then what it found.

What is measured is two histograms of the picture over PQ, its light and its brightest channel,
taken where the curve's step reads it (`cs_hdr_tune_hist.hlsl`): after the hardware video
processor and RTX Video HDR, after DLSS and the tone mapping, before the curve. So a second
press with the curve on finds the same values. While the film is moved, the step is drawn for
the measurement alone if the curve changes nothing; outside it, nothing of this runs.

The values bring the film towards real HDR masters, measured with the same tool, and only by
what the film's content does not decide on its own:

- **the shadows**: how far a picture's shadows sit under its key, its log-average light, as
  ln(key / 10th percentile). A dark scene graded well has its shadows as far under its own key
  as a bright one. Where the film's are deeper than the masters' by more than their spread, the
  shadows are lifted three quarters of the way back, one EV at most, the lift fading out at twice
  the film's key so that the mid tones hardly move;
- **the mid grey**: the film's key over its sixteen pictures, which its content does move, so
  only where it is far from the masters' (beyond their spread), three quarters of the way, as a
  power of 0.9 to 1.1 and half an EV at most at the key;
- **the highlights**: no master needed. Where the film's peak (the second brightest place's, all
  but 0.05 % of its pixels) does not fit the display's, the cap is the display's peak and the
  roll-off starts at BT.2390's knee for the two, its peak landing at 95 to 99 % of the cap: 4000
  nits on an 800-nit display start at about 360. What fits is not limited;
- **a guard**: the pictures' contrast, ln(p90 / p10), keeps 85 % of the film's at least -- light
  given to a colour also raises its colourfulness, and a flatter picture reads as washed out --
  the lift taken back first, then the mid grey.

The targets come from six HDR10 and Dolby Vision masters of 30 to 40 s each, sixteen pictures
each in passthrough (`playback_test --hdrtunescan`, read by `hdr_tune_targets.py`): a depth of
2.36 and a key of 2.35 nits, all 96 pictures as one film, with bands of 0.46 and 0.71 (ln), half
the interquartile range of the six taken one at a time. Thirty seconds of a film are a scene or
three, further apart than whole films would be, so the bands are wide: the darkest of the six
(depth 3.62, key 0.89 nits) and the brightest (key 6.84) are themselves moved, the four others
not, but for the roll-off of what an 800-nit display cannot show.

| On an RTX 4060, *Display peak* 2000 | Places | Time | Depth | Key | Found |
|---|---|---|---|---|---|
| The bench's film under RTX Video HDR | 16 of 16 | 3.2 s | 2.95 → 2.66 | 1.31 → 1.70 nits | lift +1.00 EV to 3 nits, the rest left alone |

Sixteen paused seeks took 3.3 s on that film and 4.9 to 14.9 s on the masters (`playback_test
--seektime 16`), the 4K AV1 the slowest; the moves stop at 22 s so that the tune is over within
30. The film came back to its picture to the millisecond each time. In a real MPC-HC, the key
pressed as a user presses it, the curve was kept and the player's own record of where the film
was when it closed agreed with the film having come back and played on.

---

## Render ahead

The renderer wakes up 8 ms before a picture's time and only then processes it, so whatever
the DLSS passes take beyond those 8 ms used to reach the screen late. The renderer's own *Sync
offset* on an RTX 4060: −7 ms without DLSS, +11 to +17 ms with DLSS 5 NR, +11 to +19 ms with
DLSS 5 NR and DLSS SR — and DLSS SR's GPU time comes on top, since the GPU runs it after
Present has returned. The delay also varied by several ms from picture to picture, enough to
move some pictures to the next refresh of a 60Hz screen.

**Render ahead: a refresh chosen for each picture** (Presentation tab, on by default; *Render
ahead to keep audio sync* before 2.5) measures each picture from
the start of its processing to the GPU being done with it, and starts the next pictures earlier
by the slowest of the last 32 plus 3 ms. Each picture then waits, while the GPU finishes it,
for the moment the renderer presents at without DLSS: half a refresh before its time, on the
reference clock. Presentation stays on the audio clock. It never waits for the GPU itself: a
picture not finished at its present time is presented anyway, reaches the screen once the GPU is
done, as it would have without render ahead, and moves the start earlier. A picture cannot start
before the previous one has been presented, so no more than a frame of drawing is ever to be
had.

That was all it did, and only while DLSS or a luma prescaler ran. It now also chooses the
refresh each picture is shown on, for every film: see *A refresh chosen for every picture*
below, which is where the numbers that matter on a television are.

Until 2.5 the box could not really be unticked: the renderer made for each film never read it,
only an Apply while a film played did, and the next file had render ahead on again whatever the
settings said.

Measured in a DirectShow graph with the filter itself (`playback_test.exe`): an 800×450 film in
a 1280×720 window on an RTX 3050 and a 60Hz screen, with DLSS 5 NR and DLSS SR (NR 23 ms,
stabilizer 1.6 ms, SR 3.2 ms), 20 s per run. Sync offset, mean (5th…95th percentile), and
skipped pictures:

| Film | Render ahead off | Render ahead on |
|---|---|---|
| 23.976 fps | +15.1 ms (+14…+16), 0 skipped | **−6.4 ms (−7…−6)**, 0 skipped |
| 29.97 fps | +17.1 ms (+16…+19), 0 skipped | **−6.5 ms (−7…−6)**, 0 skipped |
| 59.94 fps, more than this GPU can do | +20.2 ms, 707 skipped | +19.9 ms, 707 skipped |

Without DLSS the same film measures −7.2 ms (−8…−6). A first version waited for the GPU before
presenting; at 29.97 fps that took the time from the next picture and skipped 25 of them in
20 s. At 29.97 fps the GPU finishes DLSS SR a moment after the present time on most pictures,
because the source cannot hand over a picture earlier than a frame minus its own time. Render ahead does not make the chain faster than the video: at 50 or 60 fps
with DLSS 5 NR pictures are still skipped, as they were.

The statistics show where the time goes and what render ahead does (see *Reading the
statistics* for the rest):

    3 DLSS 5 NR   : cinematic, preset 0, intensity 1.50                         16.5
        stabilizer: 100                                                          2.0
    4 Scaling     : 1920x1080 -> 3840x2160 DLSS SR Perf/M                        6.1
    Render ahead  :  42 ms early, ready in  30.6 (max  31.3)

*ms early* is how much earlier than usual a sample is asked for. It is measured, not set: the
slowest of the last 32 pictures and 3 ms to spare (never more than a frame), plus how long
before its time a picture is presented, less the 8 ms the DirectShow renderer gives already. It
rises at once when a picture is slow and falls by a quarter of a millisecond a picture. While a
hiccup that may get an interpolated frame is waiting, the sample is asked for a refresh and
EchoFG's time earlier still, which this figure leaves out.

*ready in* is the whole picture, from the start of processing to the GPU being done: the mean
and the slowest of the last 32. Present is called ahead of the refresh the picture is for, and a
picture the GPU finishes a little after the call is still shown on it: how many did was on this line
until 3.8, and was taken for pictures late on the screen. Those are the *late* of the *On screen*
line. For a picture finished after the call, *ready in* stops at the call, so the *max* can be that
limit rather than the picture's own time: about 33 ms, two refreshes at 60Hz, for the film below.

A *late* that keeps growing means the chain barely fits, and asking for the samples earlier
does not help: a picture is only started once the one before it has left. A 23.976 fps film
on a 60Hz screen shows its pictures for two refreshes and three by turns, so every other one
has 33.3 ms to be drawn, whatever render ahead asks. A lighter chain gives it room, and so does
the screen in its 23.976Hz mode, where each picture has 41.7 ms. DLSS 5 NR is timed where the
renderer waits for it, the other steps with GPU timestamps while the statistics are shown.

### A film at the screen's own rate

The **Sync offset** is taken when `Present` returns, which is when the picture has been
queued and not when it is shown. The statistics now say the other thing too:

    Sync offset   :  -7 ms
    On screen     :  +6 ms, queue 1

`On screen` is the same offset carried forward to the refresh the picture is due on, from what
DXGI reports (`GetFrameStatistics`), and `queue` is how many pictures have been presented and
are still waiting for one.

It matters on a screen that refreshes exactly as often as the film has pictures: 24 fps at 24
Hz, 25 at 25. DXGI lets three pictures wait unless told otherwise and `Present` returns at once
while there is room. At 60Hz there are two and a half refreshes for every picture and the
room is never used. With one refresh a picture, the first pictures of a film arrive in a burst
and fill it, and nothing ever empties it again -- a pause and play does, which is why that
cured it. Measured with a 30 fps film on a screen at 30Hz (`playback_test --hz 30 --fps 30
--jolt`): the queue sat at 3 and the picture reached the screen **72 to 92 ms** after its
time, with the Sync offset reading -7 throughout.

The renderer now asks DXGI for one picture waiting and no more
(`IDXGIDevice1::SetMaximumFrameLatency(1)`; two since December 2026 for the pictures the next may
replace, which cannot queue). Same test: queue 1, on screen +43 ms. At 60Hz
nothing moves -- sync offset -7.0 to -7.1 ms across the battery, on screen within 6 ms of the
picture's time, nothing skipped.

That bounds the queue and does not bring the film back. With one picture waiting, a picture
is presented once the one before it has been shown and is shown a refresh later, so a film
that starts late stays late by exactly as much for as long as it plays. Measured in a window
on a screen at the film's own rate (`playback_test --hz 24 --fps 24 --jolt`, and 25 at 25,
two runs each): queue 1 and nothing skipped, but the picture on screen **48 to 61 ms** after
its time, the same after 20 s as at the start, with the Sync offset reading +8 to +19.

For a while the renderer then left one picture out when that had lasted -- eight pictures
running waiting more than a refresh -- and counted it in the statistics as *caught up*. It is
gone since 2.5. It only ever saw pictures render ahead did not schedule, and there it did harm:
measured in MPC-HC on a film at 23.976Hz with render ahead off, it left a picture out every
half second, 245 in 135 s, each a jump followed by a picture shown twice; upstream's own filter
showed 1 to 4 pictures twice in the same two minutes. Without it the same run shows one. A film
that starts late with render ahead off now stays late, as it does upstream; render ahead keeps
the step itself (below).

What is left is geometry: a picture can only appear on a refresh, the audio clock and the
screen's scan are not in step, and where a film lands between two refreshes is drawn afresh
every time playback starts. `On screen` is DXGI's account and stops at the swap chain: in a
window the compositor adds its own refresh, which nothing here measures.

Render ahead also no longer holds pictures back for a prescaler that is loaded and has nothing
to do, as on a film shown at its own size.

### A refresh chosen for every picture

Everything above times the call to `Present` and leaves the rest to the queue. Measured where
it matters -- MPC-HC itself, fullscreen on a television at 25Hz, a 25 fps film through the
video processor with RTX Video HDR, with a line written for every picture (see *Diagnostic
tools*, the pacing trace) -- that was not enough, three times over.

**The picture was on the screen 80 ms after its time.** With *Wait for VBlank before Present*
the call is made on a vertical blank, and the picture appears two refreshes later: **+80.3 to
+81.3 ms**, every picture, while the Sync offset read +1.

**Where the offset sat was drawn afresh at every start.** The reference clock and the screen
are not in step, so the blank the renderer waits for falls anywhere in a frame. Nine starts in
a row, by a change of sound track, of subtitles or a seek: Sync offset −3, +24, 0, −3, +25, −1,
+33, +5, +18 ms, and the picture on the screen **+76 to +112 ms**.

**And in four of those nine a picture was shown twice every twelve**, 20 to 22 times in 10.5 s.
Called on the blank itself, a `Present` is at the one moment where DXGI's account of what is
waiting changes, and the catching up described above read it as a film a refresh late, left a
picture out, read the same again, and went on. That is the stutter after a change of track.

What decides is where in a refresh `Present` is called, which the same trace measured by
calling it a chosen time after a blank:

| `Present` called after a blank | 25Hz: on the screen after | |
|---|---|---|
| 0 ms | 80.1 ms | the second blank from there |
| 6, 12, 18, 24, 30 ms | 73.9, 67.9, 61.8, 55.8, 49.9 ms | the same one |
| 35 ms | 44.8 ms, and 23 pictures of 283 a refresh later | |
| 38 ms | 81.8 ms | every picture a refresh later |

Anywhere from a blank until some milliseconds before the next, the picture is shown on the
blank after that one; in the last few it slips, and not every time. At 60Hz the same: 13 ms
after a blank is in time, 15 ms is a refresh late. And the start of a refresh is no safer than
its end: in the bench's window a `Present` called 3 ms after a blank was in time or not from
one picture to the next, and every second or third then waited a whole refresh.

So with **Render ahead** on, the renderer now gives every picture a refresh in advance:

- DXGI gives the time of the refreshes, to a few microseconds from one to the next, and the
  renderer measures the screen's period from them rather than believing the display mode.
- The reference clock gives the moment the picture is due. The refresh nearest to it is the
  picture's.
- `Present` is called a third of a refresh after a blank, clear of both edges, as many
  refreshes before the picture's own as the queue is deep. How deep is measured: DXGI says
  on which refresh each `Present` ended up.
- The sample is asked for early enough for all that: 80 to 100 ms before its time at 25Hz,
  depending on where the refreshes fall, which is what *Render ahead* in the statistics now
  reads for every film (less the 8 ms every sample is already given).
- A film with a whole number of refreshes per frame keeps that step from picture to picture,
  and is only moved -- a picture given a refresh more, or left out -- when the two clocks have
  drifted three quarters of a refresh apart. The nearest refresh alone would flicker between
  two whenever a picture's time fell half way.
- A film without one -- 23.976 fps at 60Hz, 2.5025 refreshes a picture -- takes the nearest
  refresh, which makes the 3:2 cadence, and the time it goes by is not the picture's stamp but
  the stamp smoothed: Matroska keeps stamps to the millisecond, 41, 42, 42, 41... ms, and each
  time the cadence had to change step, every 8.3 s at 60.000Hz, the rounding made the nearest
  refresh flip five or six times in half a second. See *What the screen shows* below.
- A redraw the player asks for while the film plays -- its message over the picture after a
  change of track -- is no longer a `Present` of its own: it landed in the same refresh as a
  picture's, which then waited a refresh, and so did every picture after it.

Same player, same film, same settings, six starts in a row by the same changes and a pause:

| | before | now |
|---|---|---|
| On the screen, against the picture's time | +76 to +112 ms | **−8 to +13 ms** |
| Pictures shown twice while playing | 20 to 22 in 10.5 s, four starts in nine | none in 168 s |
| Pictures lost at a start | none, the film ran late instead | 2 to 5, in its first 0.1 s |

The statistics say it in the two lines that used to disagree:

    Frame sync    : a refresh chosen for each picture
    Sync offset   :  -7 ms
    On screen     :  -8 ms, repeated 0, dropped 0, late 0

*Sync offset* is then the refresh chosen against the picture's time, known before it happens,
and *On screen* what DXGI reported of a picture already shown, which is the proof of it.
*repeated*, *dropped* and *late* count what happened while the film played, a start's first
pictures left aside: a picture given a refresh more or left out to keep the step, and one that
reached the screen later than chosen.

What it cannot do:

- **A film loses two to five pictures when it starts**, after a seek and after a pause: they
  are due before they can be on the screen, and showing them late is what made the film late.
- **The two clocks drift.** When they do, a picture is repeated or left out once per refresh
  of drift, and nothing a renderer does can spare it: the sound would have to be resampled.
  How much depends on the display mode. On the machine this was written on, a 25 fps film at
  25Hz hardly moved: seven minutes with the offset at +11.5 ms, to a tenth. A 23.976 fps
  film in 4K HDR at 23.976Hz, thirty minutes: 43 086 pictures in a row each on its own
  refresh, none repeated and none left out, and the offset going from −14 to +4 ms, 0.65 ms
  a minute. That is one picture left out every 64 minutes, the first when the offset has
  reached three quarters of a refresh.
- **The compositor can miss a refresh**, which shows as one picture shown twice. Seen twice
  in seven minutes with the video processor doing Super Resolution and RTX Video HDR at 4K,
  20 ms of GPU a picture out of 40. The schedule then calls the following pictures a refresh
  later, or leaves one out when that would put them too far from their time, and is back in
  step within two pictures. It used to stay a refresh late for good. The trace now says when
  the GPU was done with each picture and how DXGI put it on the screen: on a film at
  23.976Hz, three such pictures in 305 s, two with the statistics hidden, every one finished
  by the GPU 3.5 to 7.6 ms before its `Present` and every picture of the film composed by the
  desktop. Upstream's filter shows it as often (see *What the screen shows*). The compositor
  only carries it: with RTX Video Super Resolution or DLSS SR on an NVIDIA card, Windows'
  hardware-accelerated GPU scheduling turned off, a service of NVIDIA's holds the GPU's work up
  now and then and the compositor's flip with it. Turned on, none in thirteen minutes (see
  *Known limitations*).
- **A picture that costs most of a frame to draw** cannot be left out to any purpose: it has
  been drawn by then, and the next one is no sooner for it. With DLSS 5 NR on a 25 fps film
  that turned the rule against itself, twice. At 52 ms a picture, every one came behind its
  time and every one was left out: 744 of 767, a screen that moved once in two seconds. At
  33 ms, on a 25Hz screen, one picture a refresh late was followed by one left out, whose
  own drawing made the next a refresh late again, and the film ran at 12.5 pictures a second
  for as long as it played, 463 left out of 944. So the schedule asks first whether the next
  picture, drawn after this one, would still be in time for its refresh. When it would not,
  this one is shown where it still can be and it is the next *sample* that goes, before
  anything is spent on it. Same film, same settings: 761 pictures in a row each on its own
  refresh, 3 left out as the film started. And a chain that cannot keep up at all -- 47.5 ms
  a picture -- shows what it can, 18.3 pictures a second with 228 of 843 left out undrawn,
  and stays with the sound: on the screen 12 ms after its time, where it had been 288 ms.
  *dropped* in the statistics counts both kinds.
- **A picture already given up is not drawn** where the GPU is still at the one before
  (`LeaveUndrawn`, since 3.9.3). Drawn all the same, for what keeps a history of the film, it is
  what kept the GPU behind. A 60 fps film whose pictures took 24 ms, on the RTX 4060 held to
  600 MHz, showed 15 of them a second, one for up to 217 ms, and the GPU drew the others for nothing;
  it shows 40 since, none for more than 33 ms. At 75 ms a picture, 7 a second and up to 233 ms
  became 12 and 83.
- **It needs the flip model.** The *Discard* swap effect keeps no account of the refreshes,
  and the statistics then say `not scheduled (Swap effect: Discard)`; pictures are presented
  as before. An HDR picture is presented with the flip model whatever the setting says.
- **After a change of display mode the compositor takes a moment to settle**: a second or
  two in a window, during which it takes fewer than a picture a refresh whatever is done.

**A third buffer for an SDR picture.** Upstream gives the flip model two buffers when the
output is SDR and six when it is HDR. Two are the one on the screen and the one presented, so
the next picture is drawn into the buffer still on the screen, and the GPU holds that draw --
with everything queued behind it on the device -- until the flip. A renderer that waits for
nothing never sees it. One that waits for the GPU does, and waits for the next refresh with
it. In MPC-HC, a 1080p film at 25 fps with DLSS 5 NR and no RTX Video HDR, on an RTX 4060:

| | two buffers | three |
|---|---|---|
| fullscreen at 25Hz: DLSS 5 NR waits for its input / a picture is drawn in | 21.9 ms / 39.2 ms | 1.6 ms / 18.7 ms |
| exclusive fullscreen at 25Hz | 22.5 ms / 39.2 ms | 1.6 ms / 18.7 ms |
| in a window, the screen at 60Hz | 11.9 ms / 28.6 ms | 1.6 ms / 20.2 ms |
| with Super Resolution after the network, 25Hz: pictures left out, repeated | 47 and 44 of 517 | 2 and 0 of 521 |
| no DLSS, FSRCNNX 16 AR by the shaders: a picture is ready in, counted late | 39.2 ms, 305 times | 17.7 ms, 4 times |

Six buffers measure as three do, and with nothing heavy in the chain two and three play the
same: 457 pictures presented of a film's first 18 seconds either way, 4 left out as it
starts. So an SDR picture gets three. An HDR one keeps upstream's six. Three played the same in
December 2026, picture for picture, at 23.976Hz and at 60Hz, with the processor's chain alone (18 ms
a picture) and with DLSS 5 NR and DLSS SR (23.7), and with the GPU held up on purpose; the other
three are 100 MB at 2160p, kept as a margin. The frame generation takes seven, some of which wait.
`MPCVR_SWAPCHAIN_BUFFERS=n` in the player's environment forces the count, to measure it again.

**A refresh the system misses.** Now and then a picture ready in time is not put on its refresh: the
driver polls the card, a program wakes, and the refresh goes by. A picture was presented with a sync
interval of 1, which kept it its place in the queue and had the next one wait behind it. At a
film's own rate that is two hitches: the picture before held a refresh longer, every picture after
it a refresh late, and two seconds later one left out to catch up. Since December 2026 a scheduled
picture is presented with an interval of 0: the next one takes the place of the one that missed, is
on its own refresh, and nothing after it is late. It does not tear, which takes a flag the swap chain
is not made with, and it changes nothing where no refresh is missed, each picture having one of its
own and one call.

`MPCVR_GPU_STALL=240,100` in the environment holds the GPU up on every 240th picture, a hundred
copies of a 4K texture, so that a miss is had when it is asked for. The film at 23.976 fps, the screen
at 23.976Hz, a minute, six of them:

| | shown too long | left out | off their time, at most |
|---|---|---|---|
| interval 1 (`MPCVR_PRESENT_INTERVAL=1`) | 6 | 5, about 2 s after each | 66 ms |
| interval 0 | — | 6, the ones that missed | 21 ms, as on every other picture |

At 60Hz the two play the same but for the 3:2's own accidents. No made picture hides a missed refresh, as one
hides a cadence slip: a slip is known before it comes, a miss once it has gone by. At 60Hz the picture that
missed is on the next refresh, where it belongs by then. At the film's own rate a picture made half way would
bring the jump after the miss from two pictures to one and a half, and leave the stop before it, for 2 to 5 ms
of GPU at the moment the GPU is late. The statistics count the picture that
missed as *late*. Exclusive fullscreen and the frame generation's pictures keep an interval of
1 or more.

**A swap chain that starts skipping flips.** A 4K HDR10 film at 23.976 fps (film H), MPC-HC
fullscreen on the television at 23.976Hz, the video processor's chain with HDR output, the
picture on a plane of its own, an RTX 4060 left at its low clocks by the driver (29 ms of GPU a
picture). After **30 to 45 minutes** of playing -- 37, 30, 38, 35, 39 and 45, in each of the
six sessions that went on that long -- one picture every **1.024 s** reached the screen a
refresh after the one it was presented for, and the schedule left the next out to catch up: two
hitches a second, a spike a second on the graph, for as long as the film went on, 1110 of each
in the 19 minutes measured. A 1920x800 SDR film in AV1 at 23.976 fps, its sound decoded rather
than passed through, did the same after 55 minutes; a 25 fps film watched for close to two
hours never did. The renderer had done its part: the GPU done with that picture 33 ms and
`Present` called 27 ms before its refresh, the refreshes themselves on time to within a
millisecond. The television, the film's position and the two clocks had nothing to do with it
either: the same passage played from a fresh start was clean.

What it did and did not answer to, every time while it went on:

| | pictures shown a refresh late |
|---|---|
| as it was, 177 s | 172 |
| a refresh more of queue: `Present` 69 ms before the refresh instead of 27 | 290 in 297 s |
| a pause and play, then a seek | 86 in 88 s, then 86 in 88 s |
| out of fullscreen and back | 0 in 96 s |
| the swap chain resized to its own size (`ResizeBuffers`) | **0 in 88 s**, 6 pictures lost doing it |
| a fresh start of the player | none |

The period says what it is. It is the beat of the screen's 23.976Hz with **23Hz** exactly,
1 / (f - 23) = 1.02450 s for the rate the refreshes measure, and the period fitted through each
stretch came out between 1.02437 and 1.02454 s in four sessions: the flips were let through 23
times a second, as if something on the way went by the mode's whole number of hertz instead of
the rate itself. A 25 fps film puts the screen on a whole number, which has nothing to lose that
way. `Present` itself returned in 0.07 ms throughout, and no thread on the machine woke 23 times
a second: rather than something running, it is a time counted wrong further down, in Windows'
graphics kernel, as its own events show (below). With the GPU's hardware-accelerated
scheduling (HAGS) turned off, the same film played 90 minutes in one session without it, against
every session that lasted long enough with HAGS on; it cost more of the other kind of hitch, a
stall that puts three pictures in a row a refresh late, 6.0 an hour against 3.3 to 4.1.

So the renderer now watches for that beat. It takes the pictures that reached the screen late
although the GPU had finished them before their `Present`, counts the late ones on refreshes up
to three apart as one group -- a stall puts several in a row late, the held-back flips one and
the picture after it -- and four groups in a row, each starting the beat's spacing after the one
before (24.56 refreshes at 23.976Hz, within 10 %), have it resize the swap chain to its own size
once, about three seconds in. Should it come back within a minute, that is not what it needed,
and it is not tried again on that swap chain. Under the statistics' *Swap chain* line,
`repaired N times (23Hz stutter)` says so, and the pacing trace has a note at each. The first
version of the rule, five ready pictures late in eight seconds, renewed the swap chain once for
nothing in the 90 minutes without HAGS, on two stalls 0.3 s apart. This one, replayed on the 7.9
hours of traces taken, acts at the start of each of the seven times it happened and nowhere
else, and would at three groups in a row as at five. Played with the first version: the film above
renewed at 45 minutes, 5 pictures left out doing it and none in the 9 minutes after; the AV1
film at 55 minutes, then none in the 10 minutes after. With this one, in MPC-HC itself: held back
after 36 minutes, renewed 3 s later at the fourth group, 7 pictures left out in that minute and
none in the 38 minutes that followed. A mode of a whole number of hertz has no beat, and the
rule is off there; 29.97 or 59.94Hz would beat with their own, which is not measured.
*Windows 23Hz stutter: rebuild the swap chain* (Presentation tab, *Frame pacing workarounds*, on by
default) turns the renewal off when unticked: the stutter then stays as Windows leaves it, and
the trace notes each time the swap chain would have been rebuilt.

**What holds them back, from the graphics kernel's own events.** An event trace of
Microsoft-Windows-DxgKrnl, recorded with WPR while the film played in MPC-HC and the swap chain
left as it was (`MPCVR_SWAPCHAIN_RENEW=0`), shows where the 23Hz comes from. The kernel smooths
the time between VSyncs over every one since the film went fullscreen (`VSyncSmoothenedPeriod`:
417,092 ticks of the 10 MHz counter, 41.709 ms, 41,573 samples after 29 minutes), and keeps
beside it the display mode's own period, which it holds as 434,782 ticks: 1/23 s, the mode's
whole number of hertz, where the mode is 23.976Hz (41.7084 ms by Windows' display
configuration). With hardware-accelerated scheduling each flip of the video's plane is given an
earliest ideal time, the one before's plus the smoothed period (`MMIOFlipMultiPlaneOverlay3`,
`ThisFlipEarliestIdealTimeQpc`, its target half a period earlier), and every one of the 2,488
flips of the 110 s examined around the start reached the screen on the first VSync after that
time, before the stuck flips as during them: the display driver does exactly as it is told.

What changes is the smoothing. The compositor asks, every frame, for the smoothed time of one
frame of the film's first seconds (the same `DpcFrameNumber`, 7 s after the renderer's first
`Present`), which the kernel works out back over tens of thousands of frames, so that a wobble of
a few tenths of a microsecond in the period moves it by milliseconds: 1.3 ms off after 26 minutes,
then 10, 16 and 21.6 ms in the last two seconds before the flips were held back. Past half a
period the kernel resets its smoothing (`VSyncSmoothenedReset`), which leaves it with the mode's
period of 1/23 s; against that one the old frame is off by far more, so it resets again, twice a
frame, 47 times a second for as long as the film went on, never gathering more than one sample.
From the first reset on, the flips' earliest ideal times stepped 43.478 ms apart instead of
41.709: one refresh lost every 24.56, the beat measured from the outside.

That accounts for all of it: half an hour or more before it begins, depending on how the period
wobbles and how old that first frame is; a mode of a whole number of hertz safe from it, 25Hz
falling back on 1/25 s, which is right; nothing without HAGS, whose hardware flip queue is what
goes by those times; and a renewed swap chain, or a fullscreen left and taken again, putting an
end to it -- presumably as the compositor stops asking for that frame, which the trace cannot
show, the swap chain having been left alone. The fault is Windows', not the renderer's nor the
display driver's; the renderer renews the swap chain because nothing else it can do ends it.

With *Render ahead* off nothing of this is used and the renderer times its `Present` as
upstream does, by *Wait for VBlank before Present* and *Adjust the frame presentation time*,
which the page greys while render ahead is on. Render ahead never waits for a vertical blank --
it puts the call on the one moment a refresh is worst placed -- and holds the pictures it does
not schedule, a film's first ones and those of the *Discard* swap effect, to their time.

### What the screen shows

The renderer's own figures stop at the swap chain, so the screen itself was read:
`cadence_watch` (see *Diagnostic tools*) takes every image Windows put on it through the desktop
duplication, with the time it went there, and `cadence_report.py` says on how many refreshes
each picture of the film stayed. A film, 4K HDR output on the Panasonic television, the
video processor resizing with Super Resolution and RTX Video HDR, in MPC-HC, two minutes of film
for each line, on an RTX 4060:

| 60.000Hz, 23.976 fps | breaks in the 3:2 cadence | a picture shown 4 refreshes, the next 1 | on the screen against its time |
|---|---|---|---|
| render ahead, before 2.5 | 78 to 90, five or six in half a second every 8.3 s | 0 to 2 | −8 to +8 ms |
| **render ahead, 2.5** | **18**, one every 8.3 s | 1 | −8 to +8 ms |
| render ahead off, VBlank and Adjust in any of their four combinations | 108 to 140 | 2 to 4 | **+24 to +44 ms** |
| upstream 0.10.10, VBlank off | 109 to 115 | 0 to 1 | not measured |
| upstream 0.10.10, VBlank on | 105 to 126 | 3 to 11 | not measured |

| 23.976Hz, 23.976 fps | pictures shown twice | on the screen against its time |
|---|---|---|
| **render ahead** | 2 or 3 (each followed by one left out to keep the step) | **+6 to +12 ms** |
| render ahead off, before 2.5 (the catch-up) | 32 to 241 | +51 to +96 ms |
| render ahead off, 2.5, Adjust on | 1 | +92 to +94 ms |
| upstream 0.10.10, any combination | 1 to 4 | not measured |

A screen at 60.000Hz needs one break in the 3:2 cadence every 8.3 s for a 23.976 fps film, and
no renderer can do with fewer; at 59.94Hz it needs none, and at the film's own rate the cadence
is one refresh a picture. A player that switches the screen to the film's rate (MPC-HC's *Auto change fullscreen monitor
mode*, 23.976 fps on 23Hz) gets that.

The duplication itself costs the compositor work: the same film at 23.976Hz showed a picture
twice 2 or 3 times in two minutes watched, 3 times in five minutes unwatched. Those were measured
with Windows' hardware-accelerated GPU scheduling off; they come from the GPU being held up by a
service of NVIDIA's, and with the scheduling on there were none in thirteen minutes (see *Known
limitations*).

### Cadence slips: on a scene cut, or a picture made between two

A 23.976 fps film on a screen at 60.000Hz owes the screen a refresh it cannot share out: 2.5025
refreshes a picture where the 3:2 cadence gives 2.5. Every 200 pictures, 8.34 s, the 3 and the 2
change places, and two pictures in a row are held three refreshes, a 3,3. A film at 29.97 or 59.94
owes one every 16.7 s, a picture held a refresh more; a film at the screen's own rate owes one in a
long while, the two clocks drifting some parts in a million apart (one picture in 64 minutes,
measured above). No renderer can do with fewer -- they are the arithmetic of the two rates -- but
where one goes is free within a little of the pictures' times, and where the picture changes
anyway, on a scene cut, a picture held a refresh longer is not seen.

Measured first as it was, in MPC-HC (a copy of it, the screen held at 60.000Hz), a 23.976 fps film,
4K HDR output through the video processor with RTX Video HDR, the pacing trace and `cadence_watch`
reading the screen: **17 slips in 143 s, one every 8.4 s**, each a 3,3, and nothing else repeated or
left out; the screen showed 14 in the 123 s it was watched.

Two boxes of the Presentation tab's *Frame pacing workarounds* say where they go:

- Neither, the default: where the nearest refresh puts them, as before (*where they fall* below).
- **Hide the cadence hiccup at a scene change** (*on a scene cut*; *Hide the 60Hz hiccup on scene
  changes* until December 2026, though it was never 60Hz's alone): the cadence is kept past the
  point where the nearest refresh would break it, and broken on the first cut found from a
  quarter of a refresh before that point to a quarter after (a 3:2 cadence), or from half a
  refresh to where the step was given up before -- three
  quarters of a refresh, or 17 ms if that is more (a whole step) -- the last picture of the old shot
  holding the screen a refresh longer. In a 3:2 cadence only a 2 is made a 3, never a 3 a 4: a cut
  that opens on a 3 gives the slip to the picture after it, the new shot's first holding a refresh
  longer. No cut by the end of that window, and the slip is taken where it is. A picture is then
  within 12.5 ms of its time in a 3:2 cadence, against 8.3 ms where they fall, and within 17 ms at
  29.97 and 59.94; at a film's own rate the step was already kept to three quarters of a refresh,
  and the repeat or the picture left out that the drift owes waits for a cut within it.
- and **Otherwise, an interpolated frame (VFG, else OccFGv3)** (*on a cut, else made*): the same, and
  a slip that no cut came in time for shows a picture made between the two, on the refresh it adds:
  NVIDIA VFG's where it runs and has the time, OccFGv3's otherwise, and EchoFG's where the GPU has
  no time for that either (below). A picture left out at a film's own rate stays one. Until December
  2026 it was *Otherwise, show an interpolated frame (EchoFG)*, and EchoFG's alone.

**Ticked, they run only where slips come often enough to be seen.** Watching for a cut means
copying every picture out and measuring it, 0.2 ms a picture at 1280x720 on the RTX 4060, for a
slip that may be hours away. Since 3.0 the schedule watches a cadence only where it owes a slip
at least every 2 500 pictures (`kSlipsOften`): 23.976, 29.97 and 59.94 fps on a 60Hz screen, the
same on 120 or 144Hz (23.976 fps is 5.005 refreshes a picture at 120Hz, a slip every 8.3 s), a
23.976 fps film on a 24Hz mode and 24 fps on 23.976Hz (one every 42 s -- a player that sets the
screen to 24Hz for a 23.976 film does this). 24 fps on 60Hz (3:2 exactly), 23.976 on 59.94Hz, 25
on 50Hz, 24 on 120Hz and any film at the screen's own rate are not watched: nothing is copied or
measured, the statistics' *Hiccups* line says `none at this frame rate`, and the slip that the drift of
the two clocks owes once an hour or so goes where it falls. `dlssnr_harness --tcadence` puts
thirteen of these through the schedule; `playback_test --file` at 60Hz showed the Cadence step at
23.976, 29.97 and 59.94 fps and not at 24 or 25.

What a 24 or a 25 fps film does on a 60Hz screen is another matter, which no frame made now and then
would change. At 24 fps each picture is held 2 refreshes and 3 by turns; on a screen of 59.997Hz two
of 2 come together every 2 min 47 s, one picture shown a little less and none held. At 25 fps five
pictures share twelve refreshes, 2, 2, 3, 2 and 3, five times a second. The frame generation makes
both even, and so does a screen of 50Hz for 25 fps.

**And only once the film's rate is sure** (since 3.8.1). How long a picture lasts is measured on
stamps that a Matroska file rounds to the millisecond, and is off by a thousandth on the first ones:
a 24 fps film looked like a 23.976 one on a picture here and there in its first second and a half, and
the renderer made all that an interpolated frame takes, held to the end of a film that never wanted
one, NVIDIA VFG's model with it. Twenty-four pictures in a row have to agree now (`kSlipsSure`), where the
bench's rounded stamps never had more than two wrong running (`--tcadence`, *measured*). What was
made for hiccups that are over, the screen having taken the film's own rate for one, is let go of
after some twenty seconds.

The same two and a half minutes of film, each line a start of the player, the slips counted in
the pacing trace (`pacing_report.py` counts the 3,3s and says how each was taken) and the screen
read by `cadence_watch` for two of those minutes:

| Cadence slips | slips taken on a cut | forced | covered by a made picture | the screen: 3,3s seen, and on a cut | a picture against its time |
|---|---|---|---|---|---|
| where they fall | -- | -- | -- | 14, none placed | −9.3 to +9.6 ms |
| on a scene cut | 18 | 2 | -- | 14, all 14 | −13.1 to +12.5 ms |
| on a cut, else made | 17 | 2 | 2 | 14, 13 on a cut; the 14th forced, its made picture on a nearly still stretch, where it looks the same as the one before | −12.5 to +13.5 ms |
| else made, every cut ignored (`MPCVR_CADENCE_NOCUT=1`) | 0 | 20 | 19 | 1: 14 of the 15 made pictures watched showed as a picture of their own between the two, the 15th on a still stretch | −13.1 to +5.6 ms |

A first version waited for a cut until a picture was 17 ms early, as long as in a whole step, and
was worse for it: a slip forced there had taken only half of the refresh it was owed, so the next
cut took another at once, and three came in four seconds where one every 8.3 is due. A slip
waiting in a 3:2 cadence also had no use for a cut on a 3, which is every other cut.

24, 25 and 30 fps on 60Hz are left as they are, and so is any rate the screen is not a little
faster than. It needs render ahead, which schedules every picture. The statistics' *Hiccups* line
counts how the slips ended: on a cut, covered by an interpolated frame, or visible.

**The cuts** are found by the detector DLSS Super Resolution drops its history on
(`cs_dlss_scene_cut.hlsl`, *DLSS SR at a cut*), with the thresholds it was chosen with, run here on
any card: on a frame of its own made from the picture as drawn, before anything goes over it
(`cs_scene_cut_luma.hlsl`, the same box and size as the flow frames it was tuned on, an HDR picture
seen in its SDR view), and without NVIDIA Optical Flow's global motion, which its ratio to the
pictures before and its histogram make up for. Its answer is the GPU's, read when the picture's turn
to be presented comes: not done by then is no cut. A false cut only moves a slip. Over the same two
and a half minutes of film beside ffmpeg's scene score (`dlssnr_harness --tcadencecut`): 60 cuts
called, every picture ffmpeg scores past 0.3 among them, and 12 called where ffmpeg scores under
0.1, all in eight seconds of flashes where the picture changes as much as at a cut.

**The made picture** is EchoFG's, EchoStorm's frame synthesis: the picture between the last one and
this one at the moment of the refresh the slip adds, with the subtitles, the statistics and the
player's own bitmap drawn over it as over any picture. Its Direct3D 11 host
(`Source/FrameGen/echo/EchoSynth11.cpp`) makes the very picture EchoStorm's own Direct3D 12 code
makes, to the byte, at 1080p and at 4K (`dlssnr_harness --tcadencemade`, beside EchoStorm's code):
on a pan of a 4K film frame, 52.7 dB from the picture truly there at 1080p and 51.9 at 4K, where a
plain blend of the two is 34.2 and 32.9. EchoStorm's marks, which keep a channel's logo from being
dragged along by learning it over many pairs, are left out: a slip makes one picture every few
seconds. The shaders bind fourteen views, which takes Direct3D feature level 11_1; without it, or
when the picture is not ready for its refresh, the slip is a plain one.

It has to be ready a refresh before the drawn picture's own, and the drawn picture cannot come
before the one ahead of it has been presented: at 23.976 fps on 60Hz that leaves about 38 ms for
the GPU to draw the picture and EchoFG to make the one before it. So the renderer waits for the GPU
to be done with the drawn picture, and starts EchoFG only if its time -- the median of the last nine
times it ran, timed on the GPU, the first of them once alone as playback starts -- still fits
before the refresh, by the schedule's guard. A made picture the GPU has not finished by then is not
shown: the drawn one goes back into the back buffer and the slip is a plain one.

The first version did neither, and on a 4K HDR film drawn by the shaders (3840x1600, HEVC with Dolby
Vision) it made things worse: its made pictures were not finished in time, reached the screen a
refresh late, and the screen read 3,3,1,1 where a plain slip is 3,3, thirteen times in two minutes.
There EchoFG took 8 ms timed alone as the film started and 20 ms while it played, beside 17.5 ms for
each drawn picture; a 1080p film enlarged by RTX Video Super Resolution to the same 3840x1600, the
GPU busier and quicker for it, had EchoFG at 7.4 to 11.7 ms while it played. Measured again in MPC-HC,
every cut ignored:

| film | slips forced | covered by a made picture | the screen |
|---|---|---|---|
| 1080p AV1, RTX Video Super Resolution to 4K | 18 | 18, each done before its `Present` | 15 made pictures watched, each a picture of its own; no 3,3 |
| 4K HEVC HDR, the shaders | 18 | 0: no room for EchoFG | 15 plain 3,3s, no 3,3,1,1 |

and the 4K film with its cuts: 14 slips on a cut and 4 forced, plain. Render ahead asks for every
sample a refresh and EchoFG's time earlier while a slip waits (80 ms ahead of its time instead of 29
on the 1080p film). `MPCVR_CADENCE_DUMP=<folder>` writes the first six made pictures there, each with
the two it was made between, to look at.

**Why EchoFG took 8 ms timed alone and 20 to 52 ms in the player** is the GPU's clock, not the
port. A card playing a film is left by its driver in its video states: through the 4K film drawn by
the shaders, nvidia-smi read every half second had the RTX 4060 at P3 and P5, 450 to 570 MHz of its
2865, 34 to 38 % busy; the 1080p film enlarged by RTX Video Super Resolution keeps it at P0, 1.6 to
2.8 GHz. Every GPU time is five or six times what it is at full clock then, and the clock is the
driver's to choose from one start of the player to the next. At full clock the Direct3D 11 port takes
1.2 to 1.4 times as long as EchoStorm's own Direct3D 12 code run in turn with it on the same pair
(`dlssnr_harness --techoperf`: 7.96 ms against 6.07 at 3840x2160 HDR, 6.05 against 4.44 at
3840x1600, 6.24 against 5.28 at 3840x2160 SDR), every pass alike: the two put the same barrier after
every pass, and fxc's /O3 changes nothing. Four changes followed:

- A picture more than 2560 wide is synthesised in cells of 4 pixels, which EchoStorm offers (its
  motion is analysed at half size already). It was kept for the picture, not for the time: on
  fourteen sets of three pictures in a row at 3840x1600, eight from the 4K film and six from the
  1080p film enlarged, the middle one made from the other two and held against the one truly
  there (`--techoperf --techotriplet`, the GPU at its full clock):

  | at 3840x1600 | mean PSNR | against cells of 2 | EchoFG |
  |---|---|---|---|
  | cells of 2, EchoStorm's default | 37.06 dB | -- | 4.8 ms |
  | cells of 1, EchoStorm's quality reference | 37.02 dB | 5 better, 6 worse, down to −0.34 | 11.2 ms |
  | **cells of 4** | **37.20 dB** | 12 better, 1 worse (−0.13) | 4.0 ms |
  | the motion at the full size, cells of 2 | 37.11 dB | 8 better, 4 worse | 7.0 ms |
  | the motion at the full size, cells of 4 | 37.19 dB | 11 better, 1 worse (−0.02) | 5.6 ms |

  At 1920x800 cells of 4 came out the same as cells of 2 (+0.04 dB on the mean, 2 of 14 worse),
  and smaller pictures keep EchoStorm's cells of 2. The motion at a quarter of the size lost
  0.3 dB on the tracking shot and 7 dB on a pan: not taken. (Three pictures in a row by ffmpeg
  need `-fps_mode passthrough`: without it the millisecond stamps of a Matroska film had ffmpeg
  repeat one picture in eight of fourteen sets, a middle "picture" the same as the first.)
- The picture before needs only its pyramid (`CEchoFlow::Prime`): its vectors from nothing were
  zeros at the full size that nothing read. 0.2 ms, the same vectors to the byte.
- EchoFG's time is brought to the GPU's clock of the moment: the copy and the detector every
  picture has are timed while made pictures may be wanted, and EchoFG's times are kept as a
  multiple of them. Timed once at one clock and trusted at another, EchoFG was started where it
  could not be ready, came out late and held up the picture after it on the GPU.
- In a 3:2 cadence a made picture that a 2 leaves too little time for goes on a 3 instead, a
  picture sooner: from the Present of the 3 to the refresh it is for there are four refreshes,
  56 ms at 60Hz, where a 2 leaves three, 39 ms. A 3 made a 4 takes a whole refresh where a 3,3
  takes half, so these slips come every 16.7 s at 23.976 fps, and the pictures between are within
  12.5 ms of their time either way. A plain slip there would be a 4, so it is done only where the
  made picture fits on a 3 and not on a 2; where it fits on neither, the slip is a 2 made a 3.

- What a made picture takes is more than the GPU time of making it: its commands have to be written and
  the GPU to come to them, then the drawn picture kept and the overlays drawn again. A millisecond was
  allowed for all that until 3.8.1. Now the time from the asking to the GPU being done is learnt at each
  hiccup, the longest of the last four counting (`CadenceMarginMs`), and a picture that does not fit on a
  2 with it goes on a 3. MPC-HC, a 1080p film at 23.976 fps enlarged to 3840x1600 by FSRCNNX 16 AR on a
  60Hz screen, every cut ignored, 48 s, OccFGv2 (OccFGv3 since 3.9), the clock of the RTX 4060 held down (`nvidia-smi -lgc`):

  | GPU clock | the picture drawn | hiccups once it was ready, 3.8 | 3.8.1 |
  |---|---|---|---|
  | its own, 2505 MHz | 5.1 ms | 6 of 6 interpolated | 5 of 5 |
  | 1100 MHz, FSRCNNX as long as on an RTX 3050 6 GB | 9.2 ms | 5 of 5 | 5 of 5 |
  | 550 MHz | 17.6 ms | **3 of 5** | **9 of 10**, three runs |
  | 350 MHz | 27.1 ms | 2 of 3 | 10 of 11, three runs, EchoFG |

- The motion between the two pictures, and what is analysed of them once, are asked for as soon as the
  hiccup is known, right behind the drawn picture, as the frame generation does (since 3.8.1). Asked for
  once the GPU was done with that picture, they found it gone to rest, and it took longer to come back
  than to measure the motion. MPC-HC at 60Hz, every cut ignored, the RTX 4060 at 2505 MHz, 19 hiccups
  before and 19 after:

  | film | motion, before | after | frame done after the drawn picture, before | after |
  |---|---|---|---|---|
  | 3840x1600 HEVC HDR | 1.2 to 3.0 ms | 0.8 to 0.9 | 5.6 ms | 4.2 |
  | 1080p AV1 HDR enlarged to 3840x2160 | 1.0 to 2.1 ms | 0.9 to 1.1 | 7.4 ms | 6.7 |

- What a frame takes is timed again when the picture's size changes (since 3.8.1). The times of the size
  before were kept, brought to the new one by what the copy and the cut test take at each, which does
  not follow what a frame takes: a player opened in a window and then given the whole screen judged its
  hiccups by a wrong time, another at each opening, and showed it. The same film, the same place, the
  whole screen asked for after 0.5, 1.5 and 3 seconds: *OccFGv2*, OccFGv3's place then, read 4.8, 4.3 and 8.6 ms, and *Motion*
  0.9, 0.9 and 3.1. The first two frames made at a size, up to three times slower, no longer count, and
  where the GPU has the time six more are timed in the seconds after, so that the number is of more than
  one scene. After 0.5 and 2 seconds in a window, then six of film, that film reads 4.79 and 4.77 ms, and
  another 2.59 and 2.56; *Motion* 0.95 and 0.94, 0.80 and 0.79.
- Those frames, made to be timed and not shown, no longer hold up the pictures they are made on: they are
  asked for behind them where they are done by the Present, and otherwise after it. On the same film, three
  pictures in a row were done 11 to 14 ms after they were drawn, for 7 before and after them. Now the
  picture after the first of those frames is, 13 to 17 ms, now and then the one after the second, 9 to 12,
  and none after that.

In a window the desktop composes the picture a refresh before the screen shows it, and the made
picture has to be done by then; it was allowed a refresh more, as full screen is. Measured in
MPC-HC after these changes, the film at 60Hz:

| film | GPU | slips forced | covered by a made picture | the screen |
|---|---|---|---|---|
| 4K HEVC HDR, the shaders, every cut ignored, 2 min watched | P3, 495 MHz | 10 | 7 | 7 made pictures, each a picture of its own; 1 plain 3,3 |
| the same, its cuts heeded, a minute of fade and tracking shot | P3, 510 MHz | 3 | 3 | 3 made pictures, 2 slips on a cut, no 3,3 |
| 1080p AV1 enlarged by RTX Video Super Resolution, in a 3400x1900 window, every cut ignored | P0, 1.9 GHz | 17 | 17 | 15 made pictures watched, no 3,3 |

NVIDIA's *Prefer maximum performance* (Manage 3D settings, Power management mode) keeps the card at
P0 while a film plays, where every step of the chain takes a fifth of the time; that is a setting of
the computer, left to its owner. Set for MPC-HC alone, under Program Settings, it changed nothing on
the machine measured; set in Global Settings, it held the card at 2505 MHz through every film. Then,
on the same films at 60Hz:

| film | slips forced | covered by a made picture | the screen |
|---|---|---|---|
| 4K HEVC HDR, the shaders, a minute of fade and tracking shot, its cuts heeded | 4 | 4, each on a 2 | 4 made pictures, 3 slips on a cut, no 3,3 |
| the same film, every cut ignored, 2 min | 16 | 16 | made pictures every 8.3 s; once, a second of 3,3s and 2,2s where DXGI's refresh count lost five refreshes (below, since mended) |
| 1080p AV1 enlarged by RTX Video Super Resolution, every cut ignored | 18 | 18 | 14 made pictures seen as pictures of their own, the 15th on a nearly still stretch |
| the same in a 3400x1900 window, its cuts heeded | 1 | 1 | 17 slips on a cut, the made picture seen |

EchoFG took 5.7 ms there on the 4K film, 5.3 on the 1080p film enlarged to 3840x1600 and 2.2 in the
window; no slip went on a 3.

**NVIDIA VFG's, since December 2026.** The box asks for VFG where it runs -- the 64-bit filter, its
runtime installed and a GPU it takes (*Frame generation*) -- with the Frame generation tab's *VFG
model*, which is live for it; without VFG, and while its model loads, the frame is OccFGv3's, or
EchoFG's where the GPU has no time for OccFGv3 (since 3.9; OccFGv2's from 3.6, EchoFG's until then). Whether
the model has the time is decided by measurement before the first hiccup, never on one: what it took
as it was loaded (`CVfgGenerator::WarmUp`), where that is past a refresh and a half -- the film
playing stretches it --, then two frames made on the pair at hand and not shown. The model is kept
if its time, a low one of its last nine, and 1 ms more fit in a refresh: the frame takes a repeat's
place. Otherwise the model below is loaded, high to medium to low, and OccFGv3 only after low
(`CadenceJudgeVfg`). At each hiccup the renderer waits for the GPU up to the last moment the quicker
of VFG and OccFGv3 allows, then has VFG make the frame if its time still fits before its refresh,
else OccFGv3 on its own time, else the slip is a plain one. Two hiccups of the last four VFG has no time
for step its model down too, and two of the last four OccFGv3 has none for leave them to EchoFG, until the
picture's size, the setting or the film changes: two in a row until 3.8.1, which a GPU that missed
every other one never came to. And where drawing a picture and making the one before it plainly take
longer than a hiccup leaves -- 56 ms at 23.976 fps on 60Hz, two seconds of pictures in a row -- EchoFG,
in half the time, comes without waiting for one to be lost (`CadenceJudgeOwn`). Where EchoFG has no time
either for eight of them in a row, none is asked for any more (since 3.9.3), as with the box unticked, until
the setting, the film or the picture's size changes, or the GPU has more time again (*A generator that cannot
keep up*). OccFGv3, or EchoFG in its
place, is timed three times on frames not shown, its median the time, then up to nine over the seconds after
(`CadenceTimeUnseen`), and once more after a hiccup refused on it: the first frame either makes is made cold, and
EchoFG's first, alone, once took 71.1 ms of GPU at 1280x720 where the films after it in the same
process took 0.8 to 2.2 -- every hiccup of that film was refused, and no frame was made again to
learn better. The *Cadence* step of the
statistics says `VFG` and the model, with the one asked for where that was too slow (`medium (high
too slow)`), or `OccFGv3` or `EchoFG` and why, and the pacing trace notes each step down and
each hiccup made in VFG's place. On the RTX 4060 the low and medium models fit a 60Hz refresh at 1080p and at 4K, the high one
at neither, 31.6 ms a frame at 1080p (*VFG model*, below).

Measured with `playback_test --file --cadence 2 --framegen 0` before 3.6, every slip forced
(`MPCVR_CADENCE_NOCUT=1`), the film at 800x450 in a 1280x720 window at 60Hz, on the RTX 4060,
90 seconds each (`pacing_report.py` on the trace):

| VFG model asked for | before the first hiccup | frames timed, ms of GPU | hiccups | made | visible |
|---|---|---|---|---|---|
| Medium | kept | VFG 4.0, 4.1; EchoFG 4.5, 1.4, 1.4 | 14 | 14, VFG's | 0 |
| High | 36.5 ms as it was loaded: medium | EchoFG 4.8, 1.7, 18.1; VFG medium 4.0, 4.0 | 13 | 13, VFG's | 0 |

The Cadence step said `medium` and that high was too slow under High. Before EchoFG was timed three
times, VFG's runtime not found beside the filter, the first film of the process timed EchoFG once,
at 71.1 ms, and its 13 hiccups were all plain and visible; the two films after it in the same
process, with DLSS SR and with DLSS 5 NR and DLSS SR, timed it at 2.2 and 0.8 ms and made all 13.

**DXGI's refresh count going astray.** The second of 3,3s and 2,2s came 6.6 s after a made picture and
not on one. The frame statistics DXGI gives with each `Present` pair a refresh count with that
refresh's time; there, five times in one second, the count went on by two where three refreshes had
gone by (49.9 to 50.0 ms between its times), and kept those five refreshes short until the end of the
run, its times exact all along: the screen had gone on refreshing every 16.667 ms, and the count had
missed five. The schedule took a count that disagrees with its time for another count altogether,
a new swap chain or another display mode, and started again: five times in that second it forgot
its cadence, the depth of the queue it had learnt and the pictures it was waiting to hear of, and
the screen showed it.

**And its times going astray, in a window.** A first answer believed the time over the count, and
the statistics' graph stayed irregular in a window on the user's screen, full screen being right.
The pacing trace from that screen said why: in a window the desktop composes, a third of the times DXGI gave were
1 to 16 ms after the refresh their count named, in runs of up to forty readings -- the moment the
desktop composed, not the refresh -- and the count was right. Taken as the grid, each moved the
refreshes the schedule aimed at by as much; one more than half a refresh late was taken for a
count that had lost one (105 notes in 50 s), and pictures went on the wrong refresh: 23.843
pictures a second drawn for 23.975. The graph, which plots where DXGI says each picture went, showed
it. The same window size and settings here gave none of those times, nor did any other run of those
days.

So now each reading is held against the grid of refreshes found so far, and the one of the two that
agrees with it is believed: a time off the grid (by more than 5 % of a refresh, 0.83 ms at 60Hz)
is left out, the count followed and the grid kept; a count off a time on the grid by the same
refreshes twice in a row is the count astray, and the times are followed; once, the reading waits.
Eight times in a row off the grid by the same amount are the refreshes truly moved, and the grid
moves with them; a count that goes back, or a time neither on the grid nor where its count puts
it give or take a refresh, starts the schedule again. A reading in doubt teaches nothing of the
queue's depth nor of a picture shown late. The pacing trace notes each refresh the count lost or
gained, and the times off the grid, the first and then one in a hundred.

Every pacing trace of those three days, read again: the count went astray in five runs of
forty-three, four times by refreshes it lost and kept lost (full screen), once by two it lost and
took back on one refresh, its time not moving (in a window); once the times went half a refresh
off for a third of a second. `dlssnr_harness --tcadence` has the count lose five refreshes in a
second, and two and take them back; a third of the times 1 to 16 ms late, in runs; and the
refreshes themselves moved by 5 ms. The first three show the same pictures on the same refreshes
as a DXGI that keeps time, and the last neither a picture repeated nor one dropped. With the
schedule of the morning, the late times gave 126 pictures held one refresh and 163 held four,
pictures shown from 35.6 ms early to 21.4 ms late: the window as the user saw it.

**Why the times went astray: a desktop with nothing else moving.** The graph stayed irregular in a
window with that check in place, and the user saw why: it was regular for as long as another program
animated on the desktop, and irregular again as soon as it stopped. The runs here had always had one
animating beside the player, the program they were driven from. With nothing else moving, DWM composes
only when a picture arrives, and then it does not keep time. Two minutes of the 23.976 film in a
3030x1653 window at 60Hz, the desktop left alone, with the filter as it was: 31.6 % of DXGI's times off
the grid by 1 to 16 ms, its count behind its times 3.2 times a second, and on the screen 492 film
pictures held one refresh and 461 held four. The same with a 4-pixel window elsewhere on the screen
changing on every composition: no time off the grid, no refresh lost, and 3 pictures held one refresh,
1462 two and 1473 three, the film's still shots apart.

So in a window the filter now gives DWM something to compose on every refresh: a thread draws one pixel
of the video window again after every vertical blank, under the swap chain's picture, in two colours a
step apart (`Source/DLSS/DwmKeepAlive.cpp`). The same two minutes with it: no time off the grid, no
refresh lost, 2 pictures held one refresh, 1464 two and 1471 three, the screen's times within 1.33 ms of its
refreshes (7.28 without it). A window over the whole of its monitor, the player's fullscreen, is left
alone: there the pictures go to the screen without DWM. A film started in a window and put fullscreen
40 s later went to an overlay of its own as it does without the pixel (1348 pictures presented
there against 1346).
The trace's first note says whether DWM is being kept composing; `MPCVR_DWM_KEEPALIVE=0` in the
player's environment leaves it to itself, to measure without. The check on the grid stays for what
the pixel cannot reach: a window on a monitor of another graphics card, or the variable left at 0.

### A video delay, for a sound that arrives late

All of the above puts the picture where the reference clock says, and the clock is the sound
card's: it says when the sound leaves the computer, not when it is heard. An amplifier that
decodes Dolby Atmos behind the television takes its time over it, and nothing in a player sees
that. The picture is all a renderer can move, so **Video delay** (Presentation tab, *Audio sync*
box) shows every picture that many milliseconds after its time: later for a sound
that arrives after the picture, from −200 to +500 ms. A negative value shows the picture
earlier, for a television that takes longer over the picture than the sound does to arrive.

It is applied where a picture is given its time, so everything else works from there: the
sample is asked for that much later, the refresh nearest the delayed time is the picture's, and
*Sync offset* and *On screen* in the statistics go on reading against the time the picture is
due. A line of its own says the rest while a delay is set:

    Video delay   : +40 ms asked for, the picture +37 ms from its own time

Measured in MPC-HC, a 24 fps film in 4K HDR with its Atmos track bitstreamed, fullscreen at
24Hz, four starts at each value, the pacing trace reading each picture's refresh against the
time stamped on it:

| Video delay | the picture on the screen, after its own time | pictures lost while playing |
|---|---|---|
| 0 | +1.4, −13.2, −7.8, −11.4 ms | none |
| +40 ms | +21.3, +37.1, +43.1, +35.0 ms | none |
| +80 ms | +57.9, +91.5, +84.6, +75.5 ms | none |

And in the bench's window, the screen at 60Hz: +40.2 ms for +40, +100.0 for +100, +250.5 for
+250 and −99.9 for −100, medians over ten seconds.

**A picture only moves by whole refreshes.** At 24Hz that is 41.7 ms, so the value asked for
is met to the nearest refresh, and which one is drawn afresh at every start and every seek:
the spread of the table, about twenty milliseconds either way. The line in the statistics says where
the picture really is. A screen at 120Hz for a 24 fps film has a refresh every 8.3 ms, and
would hold the value five times closer.

The slider applies as it is dragged, since it is set by ear with a film playing, and the
schedule takes the new time at the next picture rather than keeping its step. The value is
kept out of the presets, like the DLL paths: it belongs to the room.

## Frame generation

A film at 24 fps on a screen at 60Hz cannot give every refresh a picture of its own time: the 3:2
cadence holds one picture three refreshes and the next two, and the motion judders by half a
refresh either way. The frame generation shows every refresh the film as it is at that refresh's
own moment, a constant delay before it, with a picture made between the two drawn around it: the
motion is even, and no refresh repeats the one before. A drawn picture that falls on a refresh is
shown as it is; the others, four refreshes of five at 24 fps on 60Hz, are made.

It is a step of the schedule (*A refresh chosen for every picture*), and needs render ahead and the
flip model. The film first settles as it always did; the delay is then the one it settled on, the
last picture's refresh against its time, which the film then stays near (*A film that does not fit
the screen's rate*, below): the cadence slips of the Presentation tab have nothing left to place.

**Who makes them.** The bench measured every frame generator there is on a film at 1080p and 4K,
its pictures one in two against the ones truly between (`tools/dlssnr_probe/FG_BENCH.md`, RTX
4060): NVIDIA's Video Frame Generation (VFG) made the best, 38.85 dB at 1080p and 39.14 at 4K, half
a decibel above DLSS FG (38.44), and EchoFG, the frame generation branch's port of EchoStorm, the
cheapest, 38.33 for 0.9 ms of GPU at 1080p. OccFGv3, the filter's own, makes pictures as good as VFG's on any
card since December 2026 (below). VFG runs on CUDA, and the filter hands it its own textures on the GPU: `--tfgport` has it
make the bench's picture to the bit, its model load in 216 ms and a picture take 4.29 ms of GPU at
1080p and 5.46 at 4K. Its model loads on a thread of its own, OccFGv3 making the pictures meanwhile.

**VFG's model** is the tab's *VFG model*, one of the three its SDK has: on the film at 1080p the low
one made 38.44 dB for 1.1 ms of GPU a picture, the medium 38.85 for 4.4 ms, the high 38.93 for
31.6 ms, longer than a refresh lasts at 60Hz. Medium is the default. What each takes on its own, on
a 10-bit picture as an HDR screen is given it (`--tfgport`, RTX 4060; the first picture after the
model is loaded, then each of those after it):

| Model | Motion on | 3840x2160 | 3840x1600 | First picture, 3840x1600 |
|---|---|---|---|---|
| low | 540 lines, its own | 2.2 ms | 2.0 ms | 6 ms |
| low | 800 lines | 3.1 ms | 3.3 ms | 9 ms |
| medium | 540 lines, its own | 5.7 ms | 6.5 ms | 12 ms |
| medium | 800 lines | 9.8 ms | 11.7 ms | 18 ms |
| high | (it has one size) | 34.7 ms | 44.9 ms | 81 ms |

A wide film costs more than a full screen: the same lines are longer. The pictures after a pair's
first cost as much as it, VFG keeping nothing between them. A 24 fps film at 60Hz wants two of them
every 41.7 ms: the high model cannot, on this card, at any size a film is shown at here. On the same
film at a quarter of its rate, the pictures at 1/4, 2/4 and 3/4 between two, it makes 35.61, 34.36 and
35.84 dB against the medium's 35.50, 34.29 and 35.80: 0.04 to 0.11 dB for seven times the cost.

**OccFGv3** (December 2026) finds motions of its own. A film moves in ways a pan does not show: a hand too quick for the
motion estimate, people passing before a room, a camera drawing back, a channel's logo that stays while the picture
moves. There EchoFG, which blends the two frames along whatever vector agrees best, leaves a ghost of the hand, a trail
behind the people, a torn edge and a smeared logo. And before a façade of windows all alike, in a flight over a city,
Optical Flow takes the wrong storey, over patches of a hundred pixels and more, both ways round, as sure of itself as
elsewhere; nothing after it can tell, and the patches' edges tear the façades. So every block of
32 pixels tries, with its own, the motions found up to 128 pixels away, each put right to the pixel first, a façade seen from
the side not moving as one; and the blocks settle with their neighbours, a round after the other, on motions that go
together: a storey off agrees with nothing round it. Blocks of 16 pixels then do the same. A small network (136 thousand
weights) weighs 26 motions for each cell of 8 pixels, and at one point in four those of the cells round it: how well the
two frames agree under each, which of the two shows the point, whether the point moves that way itself, whether it stands
still, as a channel's logo does over what moves. The points beside have their say in the picture drawn, or a contour
judged point by point is ragged. It was trained on 10,500 moments of 175 films, the frame truly between at hand, and on scenes
made up of façades, railings and titles that each move by a known amount (`tools/dlssnr_probe/occ_flow`).

It has taken the place of OccFGv2, in the list from 3.6 to 3.8.1: EchoFG with passes of the filter's own round its
synthesis, which put the vectors it was given right wherever a neighbour's fitted better, and had none to take before a
façade. A setting saved with *OccFGv2* is read as *OccFGv3*, and one saved with *OccFGv2 + RIFE* as *OccFGv3 + RIFE*.

One picture in two hidden, PSNR of the whole picture and of what covers and uncovers, RTX 4060 (`FG_BENCH.md`, *OccFGv3*):

| | the façades, 1080p | the tracking shot, 1080p | the bench's film, 1080p | the façades, 4K | GPU a picture, 1080p, 4K |
|---|---|---|---|---|---|
| EchoFG | 28.91, 23.35 | 36.55, 30.86 | 38.37, 31.96 | 33.49, 28.87 | 0.5, 2.3 ms |
| OccFGv2, until 3.8.1 | 30.26, 24.96 | 37.78, 32.70 | 38.64, 32.33 | 34.89, 30.95 | 2.8, 5.3 ms |
| **OccFGv3** | **38.49, 35.87** | **37.89, 32.86** | **38.63, 32.31** | **40.88, 40.87** | 3.5, 4.1 ms |
| NVIDIA VFG, medium | 38.34, 35.91 | 37.70, 32.83 | 38.85, 32.64 | 40.42, 40.38 | 4.5, 6.2 ms |

Its network works on the frames at half of 1080p whatever their size, and only the drawing is done at theirs: 4K costs it
little more. *Auto* has it wherever VFG does not run, and it takes over from VFG where the GPU has no time for VFG's low model,
for the hiccups' pictures as well; EchoFG takes over from it the same way. It is made for Optical Flow's raw vectors, *Auto*'s
in *For EchoFG, OccFG*, and takes the others that list has. The motions are looked for once a pair, half way between the two frames,
and carried to the moment of each picture made: with three to make between two at 1080p the first took 3.9 ms and each after it 2.2.
The pictures RIFE has not made in time stay EchoFG's: they are made in what little is left before their refresh. OccFG, in the list
of builds that never went out, decided by fixed rules what this has a network decide, and lost 0.2 to 0.9 dB to EchoFG on the bench.

**What EchoFG costs.** Part of its work is the pair's and not a picture's: the match errors, the
vectors carried onto the picture before, and the floor its grain matching measures. It is done once,
for the first picture made between two drawn ones, and kept for the others: the frame generation
makes two pictures a pair at 24 fps on 60Hz, and four or five at 120Hz. In December 2026 its passes
were gone over one by one. On the RTX 4060, the GPU's time for the first picture of a pair and for
each after it (`--tfggen`, the film at 1080p, three pictures a pair):

| | before | since |
|---|---|---|
| 1080p, SDR | 0.84 and 0.53 ms | 0.33 and 0.24 ms |
| 1080p, HDR | 1.55 and 1.15 ms | 0.46 and 0.28 ms |

At 2160p the pair's passes and a picture's take 2.9 ms where they took 4.5, and a picture after the
first 1.8 where it took 2.0 (`--tcadencemade`). The pictures are the same, or 0.03 to 0.05 dB nearer
the film's own: an HDR picture is turned to the SDR view its matching works on once, and not at each
of ten samples a pixel; the grain's floor is measured on points its cells share; what looked for
marks that were never there is gone; its vectors come one a cell, which is all it made of them, 31 MB
less at 2160p; and Optical Flow's, one for 8 x 8 pixels at 1080p, are worked on in cells of 4 at every
size (EchoStorm's, one a pixel, keep cells of 2 up to 2560 pixels wide).

The pair's work is asked for as soon as the picture is drawn, before the frame held from the
interval before is even presented; RIFE is asked for its pictures at the same moment. The first
picture made used to carry all of it, after the CPU had waited for both. Each picture is planned at
its own cost, and the statistics' *Total* says the pair's.

A picture made from what was kept is the picture made from nothing, to the byte: `--tfggen` makes
every one both ways, and `--tcadencemade` makes four pictures of one pair through the frame maker.

The first picture is made as the model is loaded, on the thread that loads it, and shown to nobody:
made by the render thread for the film, it left that thread and the GPU late for the pictures after
it, and for want of a time of its own VFG's was guessed at 26 to 35 ms. What the statistics give is
a low one of the last nine: the GPU shares its time between VFG and the drawing, and a picture's time
comes with that of what was drawn meanwhile, 12 to 16 ms for the 11.7 of the table, 78 for the 44.9.

**VFG's own motion** is measured on 540 lines. Its runtime has a setting for that which its
documentation says nothing of, two variables of the environment it reads as it loads its model and
as it makes each picture (`FGX_FLOW_RESOLUTION` for the low model, `FGX_LARGE_FLOW_RESOLUTION` for
the medium one), and *Motion vectors resolution* sets them for as long as VFG is held: the film's
picture at that fraction, 540 lines at Auto. The high model has one size. On the film of the bench,
one picture in two (`dlssnr_harness --tfggen`, the variables set; `--tfgport` checks that the
filter's own code changes it in one process and that its own comes back to the bit):

| Lines | Low, 1080p | GPU | Medium, 1080p | GPU | Low, 4K | GPU | Medium, 4K | GPU |
|---|---|---|---|---|---|---|---|---|
| 270 | 37.93 | 0.8 ms | 38.33 | 1.9 ms | 38.21 | 2.3 ms | 38.62 | 3.4 ms |
| 360 | 38.11 | 0.9 ms | 38.63 | 2.4 ms | 38.38 | 2.6 ms | 38.93 | 4.0 ms |
| 540, its own | 38.44 | 1.2 ms | 38.85 | 4.5 ms | 38.71 | 2.7 ms | 39.14 | 6.0 ms |
| 720 | 38.54 | 1.8 ms | 38.90 | 7.1 ms | 38.81 | 3.2 ms | 39.19 | 8.6 ms |
| 1080 | 38.59 | 3.5 ms | 38.92 | 14.4 ms | 38.87 | 4.8 ms | 39.18 | 16.0 ms |

The medium model on 360 lines is the one between the low and the medium as they come, in what it
makes and in what it costs. A quarter of a small film's lines is taken too, and makes what it can:
on 120 lines of the 1080p film 36.12 dB with the low model and 36.31 with the medium, on 60 34.46
and 34.84.

**Its runtime is NVIDIA's** and never comes with the filter. It is NVIDIA's Video Effects SDK, as
NVIDIA publishes it for Python: the `nvidia-vfx` package of `pypi.nvidia.com`, a zip whose
`nvvfx\libs` folder holds it. Copy that folder's files into a folder `nvidia-vfx` beside the
filter (the renderer also looks where NVIDIA's installer says it put the SDK, `NV_VIDEO_EFFECTS_PATH`).
It is 64-bit only. The tab's *Installed libraries* line says whether it is found.

**NVIDIA makes it for the RTX 40 and later**: its shaders are compiled for those two generations alone.
On an older card the filter still tries it where the runtime is there, once until the player is closed,
on a thread of its own while OccFGv3 makes the pictures: the runtime has the last word, not what the card
says of itself, which is what 3.8.1 and 3.9 went by. Refused, the try has taken 0.34 s of that thread and
leaves 145 MB of the player's memory taken until it is closed, none of the card's (`--tfgport` with
`MPCVR_VFG_TEST=86,fail`: an RTX 30 imitated on the RTX 4060).

What the statistics say where it does not run: `no VFG compatible GPU` on an older card, which has
refused it or has no runtime; `VFG runtime not detected` where only that is missing; `VFG failed to load`
and the error's number otherwise, the pacing trace having the call that failed. The settings page's
*Installed libraries* say `GPU not compatible` in the first case. OccFGv3 makes the pictures then, or
nothing under *NVIDIA VFG*, whose *Frame gen* line reads `off` and why.

**A frame VFG fails on** once it runs is made by OccFGv3 on the spot, or by EchoFG, and nothing is
missing on the screen. Until 3.9.3 nothing was said of it either: the statistics went on naming VFG, were
every frame OccFGv3's. They now count them under *Frame gen*, with the last error's number: `VFG : 12
failed (error -5), made by OccFGv3`; for the hiccups, on the Cadence step's *VFG* line. Where VFG fails on 240
frames in a row (4 s of them for a 60 fps film at 120Hz), or on four hiccups' in a row, it is left for OccFGv3
until the film or the setting changes, and the reason in brackets is `VFG error -5`. The pacing trace has
the call that failed, for the first forty.

**RIFE** is a network that makes the picture at any instant between two:
Practical-RIFE's version 4.26 (by hzwer, MIT), as the vs-mlrt project exports it, run by ONNX
Runtime on DirectML. It made the best pictures of the bench at 4K, 39.21 dB against VFG's 39.14 and
EchoFG's 38.60, and VFG's at 1080p, 38.84 against 38.85 (`FG_BENCH.md`, *RIFE in half floats, and
as the filter runs it*); but a picture costs it 46.7 ms of GPU at 1080p on the RTX 4060 and 48.3 at
4K, eight times VFG's. A 24 fps film at 60Hz wants two pictures made every 41.7 ms: the entry is
for GPUs well above the 4060.

- **Nothing waits for it.** The renderer asks it for an interval's pictures as soon as the picture
  drawn is done, on a Direct3D 12 queue of its own, and only for those it can make, one after the
  other at what one costs it now, before EchoFG would have to start in its place. A picture it has
  not made by then is EchoFG's, made as it always is: the film's delay is EchoFG's, and RIFE adds
  none. The frame held back for the next picture is EchoFG's at once, and RIFE's in its place if it
  is done when the next picture is drawn. In a 1280x720 window on the 4060 (`playback_test
  --framegen 5`, the film at 23.976 fps on 60Hz), its network at 1280x768 took 22.3 ms a picture and
  made 1349 of 2620 in time; 5 pictures had no time, and no frame was skipped or shown late. Behind
  DLSS SR it made 1353 of 2621, with 7 pictures that had no time, 4 frames skipped and 2 shown late,
  where EchoFG alone had none.
- **Where it cannot keep up it is left for EchoFG**: fewer than one picture in eight
  made in time, or more than one in 24 with no time even for EchoFG or skipped, over four stretches of 60
  pictures and a second at least, and in three of the four; and at once where one of its pictures takes
  more than a film's picture and a half. Its queue takes the
  GPU from the renderer's own work, which its own time does not show, and a picture asked of it and
  not done by its refresh still holds the GPU while EchoFG makes it in its place. EchoFG then makes
  them all until the pictures' size changes, the statistics saying why. Kept to the end on the 4060,
  in a 2880x1620 window at 48.8 ms a picture, it made 43 of 2596 in time, and 5 frames were shown
  late and 2 skipped in 40 s, where EchoFG alone had none; behind DLSS 5 NR and DLSS SR at 1280x720,
  202 pictures had no time, 618 frames were skipped and 415 shown late, where EchoFG alone had 1, 1
  and 4. Left after its first 240, it gave 4, 0 and 0 in the first, and 11, 1 and 1 in the second.
  What came short before it was ready is not held against it (since 3.9): chosen while a film plays,
  it is made and warmed up on the GPU the film is drawn by, some ten pictures suffer for it in that
  second, and it was left for good 3 times of 5. Nor is one thing that held the GPU up once (since 3.9.3).
  Counted over 240 pictures on end, one wait of a tenth of a second at 120Hz was enough, and RIFE was left
  for the whole film though 224 of the 240 were in time: with the DLAA cleaner on, the end of its own
  loading holds a `Present` for 40 to 130 ms. Two runs of two lost it so on the RTX 4060, and none since,
  nor with the GPU held up for a tenth of a second every ten.
- **Its model** is in half floats, which the tensor cores take, with its end cut off: the network
  gives the motion it found to each picture and the mask that blends them, and the filter warps and
  blends the two pictures itself, in 32-bit floats, at the pictures' size. That gives back what half
  floats took, 38.84 dB against 38.86 at 1080p, and lets the network work at half the size above
  2560x1440, Practical-RIFE's own advice for 4K: its models as they are did not run at 4K on
  DirectML, the picture at 19 dB.
- **Its session** is made on a thread of its own as the film starts, EchoFG making the pictures
  meanwhile. Across a cut nothing is made, as with the others. The hiccups' interpolated frame stays
  VFG's or EchoFG's.
- **EchoFG keeps its own motion** under it, as *Motion vectors: For EchoFG, OccFG* sets it, for the
  pictures it makes in RIFE's place, and the cut test its global motion: without them it found 24 to
  26 cuts in 40 s of the film, where EchoFG alone finds 12.
- **The statistics** say *RIFE, else EchoFG* on the *Frame gen* line, and on a line *RIFE* under it
  what it runs on, DirectML or TensorRT, and of the pictures to make, how many it made in time: the
  others are EchoFG's.

**RIFE's runtime is a zip of its own**, beside the filter's: a folder `RIFE` to put beside the
64-bit filter, `MpcVideoRenderer64.ax`, which holds ONNX Runtime (Microsoft, MIT), DirectML
(Microsoft, its own redistributable terms), the Visual C++ runtime ONNX Runtime needs, the model, and
their licences. It is 64-bit only and needs Windows 10 1703 or later. The tab's *Installed libraries*
line says whether the folder is found, and TensorRT for RTX in it. `tools\rife_folder.py` assembles it in `_bin\RIFE`, and `build_mpcvr.cmd` zips it when it
is there.

**OccFGv3 + RIFE** (since 3.9) has RIFE's network find the motion and OccFGv3 make the picture. OccFGv3 finds the right motion
almost everywhere; what it has left to lose is in the choice between two, where a fast hand or a passer-by covers what is
behind, and nothing there can be matched. RIFE has learned what such things do. What it costs is the size it works at, and
half that size takes a quarter of the time but loses the picture's edges: so it is asked for its motion alone, at half the
pictures' size (a quarter above 2560x1440), the very size OccFGv3 weighs its
points at: one motion more for a cell as each frame sees it, and three for a point, those two and RIFE's own, a motion a side. Two small
rules trained again (`occ_flow/train.py --rife rules`) weigh them with the others, told how far each is from RIFE's and which frame RIFE
would take; the rest of the network is OccFGv3's, and so is a picture RIFE has not answered for in time, to the bit. One picture in two
hidden, RTX 4060, RIFE by DirectML (`FG_BENCH.md`, *OccFGv3 with RIFE's motion*):

| | the façades, 1080p | the tracking shot, 1080p | the bench's film, 1080p | the tracking shot, 4K | GPU a picture, 1080p, 4K |
|---|---|---|---|---|---|
| OccFGv3 | 38.49, 35.87 | 37.89, 32.86 | 38.63, 32.31 | 38.56, 36.47 | 3.5, 4.1 ms |
| NVIDIA VFG, medium | 38.34, 35.91 | 37.70, 32.83 | 38.85, 32.64 | 38.30, 36.22 | 4.5, 6.2 ms |
| RIFE, on its own | 37.60, 32.19 | 37.81, 33.88 | 38.84, 32.81 | | 46.7, 48.3 ms |
| OccFGv2 + RIFE, 3.7 to 3.8.1 | 32.72, 28.62 | 38.12, 33.75 | 38.98, 32.62 | 38.41, 36.46 | 14.5, 18.0 ms |
| **OccFGv3 + RIFE** | **38.81, 36.59** | **38.25, 33.81** | **38.94, 32.61** | **38.86, 36.96** | 14.4, 15.4 ms |

It needs RIFE's zip, as RIFE does, and is asked the same way: nothing waits for the network, which is 10.7 ms of the time, on a queue
of its own while the film's picture is drawn. Where it cannot keep up at all it is left, by the rule above, OccFGv3 goes on, and
EchoFG after it. The statistics say *OccFGv3 + RIFE*, and on the *RIFE* line how many pictures had its motion in time.

**On TensorRT for RTX**, where it is in that folder, the network runs on NVIDIA's TensorRT for RTX
instead of DirectML, the rest unchanged. It is NVIDIA's and never comes with the filter: its licence
lets it be given away only inside an application whose licence leaves it NVIDIA's, which the
filter's, the GPL, does not. NVIDIA publishes it for Python, with no account to make, as the package
`onnxruntime-ep-nv-tensorrt-rtx-cu12` of `pypi.org`: its `.whl` is a zip, and its folder
`onnxruntime_ep_nv_tensorrt_rtx` goes into the folder `RIFE` as it is. It takes the RTX 30 and
later, and a driver with CUDA 12. ONNX Runtime's interop gives it the network's input and output on
the Direct3D 12 device the passes use, and no picture is copied. RIFE's thread waits for the input
packed before it runs the network, and the passes' queue for the run before it makes the picture: a
wait put on the GPU through ONNX Runtime did not hold the plugin's own CUDA stream, and the network
read its input half written, the first picture of each pair and at 4K every one. Its pictures are
DirectML's on the bench, to a hundredth of a dB, at 1080p and at 4K. It builds its engine as the session is made, a few seconds more than
DirectML, EchoFG making the pictures meanwhile. Where it cannot run, DirectML does, and the tab and
the statistics say why; the statistics' *RIFE* line names the one that runs. NVIDIA's licence does
not let what it costs be published: the statistics give it on the PC. The tools run it where
`MPCVR_RIFE_TRT_DIR` names its folder; `MPCVR_RIFE_ENGINE=dml` or `trt` forces one.

**Its motion.** VFG measures its own. EchoFG is given the raw Optical Flow the renderer measures
once a picture for everything that wants it (*Optical Flow, once*), at the film's size and scaled
to the screen: the bench found the motion measured before the enlargement as good as measured
after, and the cleaning DLSS SR is given cost a picture made 0.9 dB. Where Optical Flow does not
run, EchoFG measures the pair itself with EchoStorm's estimate. *For EchoFG, OccFG*, in the same tab's
*Motion vectors*, can ask for the camera model's vectors with the raw ones given back (*Camera +
raw, Edge Aegis*) or for EchoStorm's instead; nothing measured better than Auto over the whole
picture (the table under *Optical Flow, once*).

**Across a cut nothing is made**: the scene cut test says where one lies, and each refresh then shows
the drawn picture nearer its moment, which the bench found better than any generator (28 dB where the
best made 16). It is the shared motion's test where something has that measured, and one of its own
on the picture as it is shown where nothing does, with VFG or EchoStorm's vectors and no DLSS: Optical
Flow was measured for it alone there, 2.3 ms a picture on the whole of one at 1080p. A picture with
no time left to be made before its refresh shows the drawn picture nearer it too.

**A generator that cannot keep up** is left for the next one down, VFG's model below the one asked
for, to the low one, then OccFGv3, then EchoFG: when an interval's pictures take longer than
nine tenths of it -- the high model above, known as soon as it is loaded -- or when one picture in
eight had no time. One whose refresh had gone by before it could be asked for counts too (since 3.6): a GPU
kept busy enough loses them all there, none was ever made short, and nothing was left for a cheaper one.

The count (`CShortFrames`) is taken over four stretches of 60 pictures and a second at least, and the limit
has to be passed in three of the four as well as in all, since 3.9.3: a GPU too slow for what is asked comes
short in every one, and another program that held it up for a moment in one or two. Where more than half of them
are short three stretches on end, EchoFG comes at once, without the steps between.

**Where EchoFG has no time either, no picture is made any more** (since 3.9.3): the film goes on at its own
cadence, its hiccups hidden where there is time for that, and the statistics say `off (EchoFG too slow)`. Until
then the filter went on asking, for as long as the film lasted, for pictures that came late. On the RTX 4060
held to 300 MHz, a 24 fps film at 60Hz so shows 11 pictures a second from the tenth second on, all but a few
for 83 or 100 ms, where each stayed for anything from 17 to 117. They are asked for again with a setting applied,
another film, another size on the screen, or a seek.

**What was left comes back with the GPU's time** (`FgAskAgain`, since 3.9.3): VFG, its model, OccFGv3 and RIFE, and
the made pictures themselves where there were none any more, once a picture of the film has been drawn in less than
six tenths of the time it took, for ten seconds on end. The GPU had something else to do, and no longer has. Its clock
held to 600 MHz for 16 s and let go, VFG was asked for again 10 s after. Seeks and this, three times a film at most.

**A film that falls behind is brought back into step** (`CCatchUp`, since 3.9.3). A picture of the film holds the
renderer for as long as it lasts, so that one late is followed by others, and nothing gave the time back: the
frames waiting in the swap chain were each shown a refresh or two late, every interval lost its first, and a GPU
with the time for all of them never made them. Where three intervals in a row come short, as many frames are left
out as they are late by; or, those on time, one picture of the film, before anything is spent on it, the frames
made across the gap in its place. Three times at most one after the other. And no frame is planned for before the
GPU is done with the picture it waits for.

A 1920x800 film at 24 fps, *Auto* and *Screen's own* at 60Hz on a 4K screen, sharpened by AMD CAS, the clock of the
RTX 4060 held down; the pictures shown a second from the fifteenth second on (60 is all of them), and the longest any
of them stays:

| The RTX 4060 | What draws the film | 3.9 | 3.9.3 |
|---|---|---|---|
| at 1700 MHz | FSRCNNX 16 AR | 60, 17 ms | 60, 17 ms |
| | the same with Neural Deblock and DLSS 5 NR at *Auto* | 39, 67 ms | 60, 17 ms |
| at 1100 MHz, its memory slowed, an RTX 3050's pace | FSRCNNX 16 AR | 60, 17 ms | 60, 17 ms |
| | the same with Neural Deblock and DLSS 5 NR at *Auto* | 22, 50 ms, none made | 60, 33 ms |
| at 600 MHz, its memory slowed | FSRCNNX 16 AR, twice | 43 and 56, 50 ms | 60 and 60, 33 ms |
| | the same, RIFE asked for | 19, 67 ms | 60, 17 ms |

OccFGv3 is left for EchoFG by the count alone: where one picture in eight has no time, until the
picture's size or the setting changes. One in twenty was enough for VFG until 3.6, and the first
picture of an interval had too little of it at 60Hz (below): VFG's medium model with its motion on
800 lines, under FSRCNNX 16 AR and RTX Video HDR full screen at 4K, was given up after 8 s for the
low one, 63 pictures of 241 short by 0.1 to 0.5 ms, and the high one took 15 s to go through the
medium to the low with hardly a picture made meanwhile. Since, the medium makes every one it is
asked for, 1506 refreshes of 1506 with a frame of their own, and the high one is the medium after
0.9 s. Each picture is asked for a frame, some two refreshes, the frames waiting in the swap chain
and a picture's making earlier, so that it is there before the first refresh after the one before
it.

**A change of the screen's mode is not the GPU's fault.** The target changed while a film plays,
the player's own mode or HDR switched on hold the presentation for a moment, and the schedule then
learns the refreshes and the queue's depth again: in the MPC-HC copy, full screen, VFG's low model
with the target changed from 60 to 120 had two seconds with a fifth of the frames and two fifths of
the pictures made missing, on a GPU that kept up with it at 120 before and after. Nothing is counted
for five seconds after a mode change made through the renderer's hook -- the player's or its own --
or after the refresh is seen to change, and the pacing trace says so. A model's own time still says
at once when it is far too slow. The same changes made from the options while the film played,
with VFG asked for:

| Model | Target | Then |
|---|---|---|
| high | 60, then 120 | the medium after 0.9 s, the low at the change (45.7 ms an interval of 41.7): 96 pictures made a second at 120Hz two seconds later |
| low | 60, then 120 | the low throughout, 96 pictures made a second at 120Hz two seconds after the change |
| high | 60, then 100 | the medium after 0.9 s, the low at the change (38.5 ms of 41.7 with the drawing besides), on time at 100Hz 4 s later, where it took 6 |
| medium | 120, then 60 | the low after 0.5 s (four pictures an interval at 120Hz), the low throughout at 60 |

**Measured**, the test film at 23.976 fps on 60Hz under DLSS 5 NR and DLSS SR, the pacing trace:
1652 pictures in 27.5 s with EchoFG, one for every refresh, none repeated or dropped, on the screen
from −5.0 to +1.2 ms of their moment where the 3:2 cadence gave +11.7 to +32.9; with VFG, 1280 in
21.3 s; capped at 30, 703 in 23.4 s.

**The target** is how many pictures are shown, and the screen's rate with them where it is one.
*Target* at 60 fps, for example, puts the screen at 60Hz as the film starts, and every refresh has
its picture; 120 fps puts it at 120Hz. The renderer makes the change itself, whatever the player
does about display modes, before the film runs; it puts the screen back as it was three seconds
after the film is closed, so that the next film of a playlist finds it where it wants it, and at
once when the frame generation or the target is turned off during a film. A player that switches the
display mode for each film -- MPC-HC, from its fullscreen options, asks for 24Hz for a 24 fps film
once the film is open -- is given the target's rate instead, so that the screen is switched once;
with the frame generation turned off during the film the screen goes to the mode the player had
asked for. Where the screen has no such mode it is put in its slowest multiple, each picture held as
many refreshes (30 on a monitor of 60Hz, every second one), and where it has none of those either it
is left as it is and every refresh has its picture: the tab says which beside the list. A film
faster than the target leaves the screen alone. *Screen's own*, the default, never touches it. A
target that is too much for the GPU makes the picture stutter: choose a lower one. The change takes
0.5 s to 120Hz and 1.1 s to 24Hz on the machine here, the film waiting for it.

**Two, three or four times the film** (since 3.8). *2x the film* makes one picture between two of
the film's, *3x* two and *4x* three, whatever the screen's rate, and the screen is never switched. A
24 fps film on a screen at 180Hz has 6.5 pictures made for each of its own with *Screen's own*, and
a rate switches the screen, to 144Hz for 48 fps: 2x makes one, 48 a second on the screen as it is.
Every picture of the film is shown as it is, where *Screen's own* on 60Hz shows one in two and makes
the rest again at another moment. The GPU has that much less to do, and there is that much less of
what a made picture gets wrong. What it costs is evenness: each picture goes on the refresh nearest
its place, and where the screen is no multiple of what is shown they are not all held as long.

| 24 fps, 2x | Refreshes each picture is held |
|---|---|
| 60Hz | 1, 1, 1, 2: it judders, *Screen's own* is better |
| 120Hz | 2, 3 |
| 144Hz | 3 |
| 180Hz | 4, 4, 4, 3 |
| 240Hz | 5 |

A made picture is of the very moment its refresh shows it at, not of the half way it is nearest to:
half a refresh from it or so, 3.0 ms at most at 180Hz. The film on the screen then strays from its
time a fifth to a half less than with the pictures made half way, a third or a quarter of the way:
1.37 ms RMS for 1.73 at 180Hz with 2x, 1.44 for 2.89 at 100Hz with 4x. Where the screen is a
multiple of what is shown, 2x at 144Hz, the frames are those of the rate itself, 48 fps, to the
refresh, its hiccup glided over by half a second of made pictures as at any rate; where it has no
more refreshes than that, 3x or 4x of a 24 fps film at 60Hz, every one has its picture as with
*Screen's own*, and the statistics say so. A player that puts the screen at the film's own rate
leaves no refresh to make a picture for: the switch is to be turned off in the player.
`dlssnr_harness --tcadence` plays five minutes of each of seventy-three films, screens and multiples
from 60 to 240Hz through the schedule: every picture of the film there, none late, the holds as
above, and the film no further from its sound than a refresh or so. 144, 165, 180 and 240Hz are
known here from that simulation alone: the screen of the machine stops at 120.

On the screen, in the MPC-HC copy full screen at 4K and 120Hz on an RTX 4060, the 800-line test film
at 23.976 fps through the video processor with RTX Video HDR, 22 s a run: past the film's first
seconds, every frame of 2x, 3x and 4x was on the refresh it was planned for, with VFG and with
OccFGv3, by the pacing trace. What the GPU was busy, as `nvidia-smi` has it:

| At 120Hz | Screen's own | 4x | 3x | 2x |
|---|---|---|---|---|
| Pictures shown a second | 120 | 96 | 72 | 48 |
| NVIDIA VFG, medium | 95 % | 74 % | 60 % | 38 % |
| OccFGv3 | 49 % | 44 % | - | 30 % |
| OccFGv3 + RIFE (DirectML) | 95 % | - | 79 % | 45 % |

At a picture every refresh there, RIFE's motion, 13 to 17 ms each, has time for two pictures of the four at
most, and OccFGv3 makes the others alone; with three times the film and with twice it keeps up. At 60Hz with 2x the three are busy 36, 28 and 39 % of
the time, and OccFGv3 36 % with *Screen's own*.

**A film that does not fit the screen's rate** -- 23.976 fps on 60Hz, 29.97 on 60, 23.976 on
120 -- owes it a refresh now and then, the cadence's hiccup (*Cadence slips*), and it is
interpolated. The film and the screen are held to the rate that would fit, 24 fps on 60Hz, so
that the drawn pictures keep refreshes of their own, one in five; the film moves 0.1% against its
clock meanwhile, and once it is past half a notch -- a notch is what takes it from one fit to the
next, a refresh, half one in a 3:2 cadence -- it glides a notch back, shown 2% slower over half a
second or so, every refresh of that stretch a picture made between two drawn ones. Every 8.3 s
for 23.976 fps on 60 or 120Hz. Nothing is seen of it, and the film stays with its sound. Where
the two do not come near a fit, 24 fps at 50Hz, each refresh is simply of its own instant and
nothing is owed. `dlssnr_harness --tcadence` plays five minutes of thirty-four pairs of a film and
a screen through the schedule, 24 to 240Hz, each check of it a frame for every refresh, none
late, the film within a notch of its time and as many hiccups as the two rates owe. The first
version of the frame generation drew the film towards the fit and never gave the refresh back:
29.97 fps on 60Hz, 23.976 on 120 and the like left their sound by a millisecond a second there,
138 and 124 ms by the time pictures began to be lost. The film strays 17 and 8.6 ms in all on the
same two now.

**On a screen at the film's own rate nothing is made**: every refresh already shows a picture of its
own. The frame generation then stands aside: no motion is measured for it, no picture kept, no
model loaded, no sample asked for earlier, and the statistics' *Frame gen* line says *nothing to
make* with the two rates. A hiccup owed there -- the target 24 and a 23.976 fps film, one every
42 s -- is interpolated too, as *Otherwise, an interpolated frame* does it but by the generator chosen
here, whatever the Presentation tab's two boxes say.

**Some frames wait in the swap chain.** The pictures made between two drawn ones need the second
drawn, and the render thread is free to draw it once it has presented the next to last frame of the
interval before: the frame held back leaves it 2.37 refreshes to the last moment the first of them
can be ready, 39.5 ms at 60Hz and under 20 at 120. Full screen in the MPC-HC copy,
at 4K with the machine's own settings (FSRCNNX 16 AR, RTX Video HDR), that first frame came a refresh
late in nearly every interval and every frame after it with it; put back on its time it was late
again at the next one, 31 refreshes of 2065 without a frame of their own at 120Hz and 28 of 1708 at
100Hz. Two things gave it the time. Where every refresh has a frame they are presented earlier, one
of them waiting at 60Hz, three at 100, four at 120 and more, each told how many refreshes after the
one before it (`Present`'s sync interval): 52 to 55 ms at 60 to 120Hz (`--tcadence`), more than a
24 fps film's interval lasts, all of which a GPU that keeps up may need for it: the last picture of
the interval before to make, this one to draw, the first to make from it. And each picture is made
once the one before has been presented: the GPU does them in the order they are asked for, and with
all of them made first the first waited for the last, 17 ms of drawing and five times 4. The swap
chain has seven buffers with the frame generation on. At 60Hz none waited until VFG's medium model
at 12 ms a picture was seen to miss one first picture in four.

Full screen in the copy with none waiting at 60Hz and two at 100 and 120, EchoFG, the refreshes DXGI
gives the frames over 20 s:

| Film | Target | Refreshes with a frame of their own | The film against its time |
|---|---|---|---|
| 24 fps | 60 | 1019 of 1019 | 2.7 to 3.0 ms after |
| 24 fps | 120 | 2380 of 2380 | 4.0 to 3.6 ms before |
| 25 fps | 100 | 1900 of 1900 | 3.4 to 3.8 ms after |
| 25 fps | 120 | 2324 of 2330 | 0.5 ms before to 8.2 after |
| 23.976 fps | 60 | 1195 of 1195 | 3.4 ms before to 5.3 after |
| 23.976 fps | 120 | 2748 of 2748 | 6.1 ms before to 2.6 after |

The 25 fps film at 120Hz is as far as the GPU goes there: busy 75 to 93% of the time, and every 2.6 s
some pictures of that film take it more than 30 ms, which shows as a repeat and a frame left out.
With the frames that wait now, the test film at 23.976 fps but where said, over 25 s:

| Generator, the motion's lines | Target | Refreshes with a frame of their own | Pictures without time |
|---|---|---|---|
| VFG medium, 800 | 60 | 1508 of 1508 | 0 |
| VFG medium, 540 | 60 | 1496 of 1496 | 0 |
| VFG low, 800 | 60 | 1493 of 1493 | 1 |
| EchoFG on Optical Flow | 60 | 1502 of 1502 | 0 |
| EchoFG on EchoStorm's vectors | 60 | 1495 of 1495 | 0 |
| VFG medium, 540 (25 fps) | 50 | 1190 of 1190 | 1 |
| EchoFG (25 fps) | 100 | 2544 of 2544 | 1 |
| VFG low, 540 | 120 | 3098 of 3098 | 1 |
| EchoFG | 120 | 3096 of 3096 | 1 |
| VFG medium, 540 | 120 | 873 of 879 of those followed | 40 and more |

The last is as far as the GPU goes: 16 ms of drawing and four times 6.5 in 41.7. In
the bench's window under DLSS 5 NR and DLSS SR, the drawn picture taking 22 ms of GPU, the first
picture of an interval had no time 475 times at 120Hz and 480 at 100Hz in 12 s; since, 21 and 6 in
the whole run, as the film starts and starts again after a pause.

**A frame shown on another refresh than its own** moves every one after it by as much, as each
follows the one before: the screen in another mode as the film starts, or a refresh the desktop
misses, left every frame a refresh late for as long as the film played -- 16.7 ms at 60Hz -- and the
render thread waiting in every `Present`, 2401 of 2560 of them at 120Hz. Seen so for a tenth of a
second or two, as many frames are left out, and the film is back on its time; should the GPU be the
one that cannot, it is tried less often, down to every five seconds at 120Hz, and the film is that
refresh late between. A picture then has that much longer to be made, its refresh being that much
later: held to the one it was chosen for, none could be, and none was for as long as the film stayed
late (in the bench's window under VFG's high model, 525 pictures made of 2032 and EchoFG in the end;
1414 and the medium model now). A player that goes full screen as the film starts has the first
pictures composed by the desktop, a refresh later than the rest: that depth, no longer measured once
frames wait, is taken down when every `Present` waits and the film is on time. `dlssnr_harness
--tcadence` plays them. A film that starts late, the screen having changed mode under it, is brought
back to its time the way a hiccup is, 2% at a time.

**Measured**, the target and the screen, the bench's window on an HDR desktop, EchoFG, the frames
counted on the refreshes DXGI gives them: every target from 24 to 120Hz put the screen in its rate
before the film ran and back after it was closed, and the player's own 24 and 25Hz were given as 60,
100 or 120. The test film at 23.976 fps was shown on every refresh for a minute at 60 and 120Hz with
seven hiccups interpolated on the way, one every 8.3 s, none late: from its moment to 7.2 ms after at
60Hz (5 and 95%), 4.3 before to 3.1 after at 120. At the target 24 it owed two in 70 s, both hidden on
a change of shot. VFG's medium model took 3.9 ms a picture, and 2.1 with its motion on 360 lines.

### Optical Flow, once

DLSS 5 NR's stabilizer and the network, DLSS SR, the DLAA Picture cleaner and the frame
generation all want the motion of the picture, and each used to measure it: two Optical Flow
sessions on the same picture with DLSS 5 NR and DLSS SR together, each with its own global
motion, and a third scene cut test for the cadence slips. The renderer now measures it once, on
the first picture of the chain in RGB, before DLSS 5 NR and anything that enlarges it
(`CMotionStage`), and each takes it at its own size and in its own shape: the raw vectors and
their trust for the stabilizer and a picture made between two, the cleaned ones for DLSS (sent
out of the picture on a cut for DLSS SR, not for DLSS 5 NR). `--tmotionshare` sets each against
what it measured on its own before, on scenes whose motion is known exactly: DLSS SR alone and
DLSS 5 NR at 100 % get the very same vectors; DLSS 5 NR at 55 % gets cleaned vectors closer to
the truth (0.756 px against 0.912) and raw ones 4 % further (1.338 against 1.281); beside DLSS
SR, 0.217 against 0.228; the Picture cleaner after the scaling, measured on the film and scaled
to 4K, 0.198 against 0.204 measured on the enlarged picture, with its own vectors either way.
The statistics have a *Motion* step, which says who takes the vectors cleaned and how, and who
raw: drawings of the one measurement, never two measurements. `--tmotionshare` counts them, one a
picture.

**The Motion vectors group**, on the Frame generation tab, holds what decides that measurement:
*Motion vectors resolution*, which was DLSS 5 NR's own until then and is now a fraction of the
film's picture, and a list for each step that takes the vectors, its best measured in *Auto*
(December 2026; until then two lists, *Given to DLSS* and *EchoFG stands on*, and a box):

- *For DLSS SR*, as it enlarges: *Auto (Camera)*, the camera model's, or *Raw*;
- *For DLSS 5 NR*, its network's: *Auto (Camera)* or *Raw*. Its stabilizer always takes the raw
  vectors with the trust only they carry, which it was measured with;
- *For DLAA*, the Picture cleaner's and DLSS SR's where it enlarges nothing: *Auto (Camera,
  strict)*, *Camera* or *Raw* (*The DLAA Picture cleaner*);
- *For EchoFG, OccFG*, the frame generation's and the hiccups' made pictures: *Auto (Raw)*, Optical Flow
  as it comes or EchoStorm where it does not run; *Camera + raw, Edge Aegis*; *EchoStorm*;
  *EchoStorm, Edge Aegis*.

Raw ones leave the picture on a cut as the cleaned ones do, through `ps_motion_view.hlsl`. VFG
takes none: it measures its own, at *Motion vectors resolution* too. So does EchoStorm, where
EchoFG stands on it (*EchoStorm's size*, below). The camera model and its strict drawing come from
one measurement: where DLSS 5 NR or DLSS SR takes the first and the DLAA the second, the stage
draws its blocks twice. A setting saved by an older build is read into the lists: *Given to DLSS*
at *Raw* gives *Raw* to DLSS SR and DLSS 5 NR, anything else *Auto*; *EchoFG stands on* at an
entry no longer offered gives *Auto*, and at *EchoStorm* with the Edge Aegis box ticked
*EchoStorm, Edge Aegis*. The old keys are still written, for an older build to read.

**The camera model** (*Camera* in the lists, and the Auto of DLSS SR's and DLSS 5 NR's, since
December 2026) refines the global motion on frames blurred first and as a camera moves, a translation, a zoom
and a rotation (*Still backgrounds and the edges*). What it gains depends on who takes it. DLSS SR:
the pans 0.5 to 0.8 dB on grained film, a still picture under old film grain a little grainier.
The Picture cleaner: 4.6 dB over every scene on film grain, 4.8 strict (*Its vectors*).
DLSS 5 NR: nothing, its stabilizer's shimmer against the source's within 0.01 of the cleaned
vectors' on every scene of `--tstab`. EchoFG on cleaned vectors (`--tfgmotion`): 37.42 dB on the
film at 1080p either way, where the raw vectors give 38.33, 34.44 and 34.45 with one picture in
four played, 37.11 at 4K either way; on the bench's scenes, whose motion is known, its vectors
are off by 0.194 pixel against 0.183 at 1080p and by 0.227 against 0.244 at 4K; its pair
measured costs 1.50 ms of GPU at 1080p against 1.32. So *For EchoFG, OccFG* offers neither alone, only
the camera field with the raw vectors given back (*Camera + raw, Edge Aegis*). *Cleaned*, the
global motion as a translation, was in the lists until then: the camera model is as good or
better for every step it was measured for.

What else the motion could be was measured before the list was made (`dlssnr_harness --tfgmotion
--fgvariants`, RTX 4060, the film of *Frame generation* one picture in two and in four, EchoFG
making the pictures between, PSNR against the pictures truly there):

| EchoFG's motion | 1080p, one in two | GPU | 1080p, one in four (at 2/4) | 4K, one in two | GPU |
|---|---|---|---|---|---|
| Optical Flow raw, Auto (1/2 at 1080p, 1/4 at 4K) | 38.33 | 1.16 ms | **33.77** | 38.63 | 1.43 ms |
| the same, Full size | 38.40 | 2.70 ms | 33.76 | 38.67 | 8.63 ms |
| the same, 2/3 | 38.39 | 1.34 ms | 33.70 | 38.69 | 4.29 ms |
| the same, a vector every 2 pixels | **38.43** | 2.35 ms | 33.76 | 38.71 | 2.84 ms |
| the same, a vector every pixel | 38.42 | 6.28 ms | 33.72 | **38.72** | 6.79 ms |
| the same, NVIDIA's slow preset | 38.41 | 1.65 ms | 33.74 | 38.70 | 1.91 ms |
| the same, its frame blurred as DLSS SR has it | 38.35 | 1.16 ms | 33.77 | 38.64 | 1.57 ms |
| EchoStorm | 38.18 | 1.40 ms | 33.40 | 38.44 | 1.98 ms |
| Optical Flow and EchoStorm combined, a pixel at a time | 38.26 | +0.25 ms | 33.61 | 38.53 | +1.31 ms |
| Optical Flow cleaned as DLSS SR has it | 37.42 | 1.56 ms | 33.07 | 37.13 | 1.96 ms |

Everything finer than Auto stays within 0.1 dB of it, for up to six times the cost, and NVIDIA's
finer grids and slow preset measured worse on the synthetic scenes than its default (0.357 and
0.603 px against 0.327 at 1080p, the slow preset 2.18 px along the edges against 0.31): none is
offered. The frame generation branch's combination stays below Optical Flow raw at every size;
it was better than the cleaned vectors it was then built on, which is what it was measured
against there. The blur DLSS SR's flow frame takes changes a picture made by 0.02 dB at most,
so the measurement keeps it whenever DLSS SR or the DLAA runs.

### EchoStorm's size

Where EchoFG stands on EchoStorm, the frame maker measures the pair itself, at the size of the
pictures it makes or at half or a quarter of it (`CEchoFlow::SetAnalysisScale`), and *Motion vectors
resolution* chooses which: the one that has at least the lines asked for of the film's picture. A
1920x800 film on a 4K screen has its pictures made at 3840x1600: Full gives EchoStorm half size,
1920x800, and 1/2 a quarter. At Auto EchoStorm keeps its own rule, the pictures' size up to 2560
pixels wide and half of it above, as MPC-NeuralRenderer has it, and Optical Flow its own, about 540
lines. The frame generation's pictures and the hiccups' interpolated frames take the same. The
*Motion* step says the size: `EchoStorm 1920x800, for EchoFG`.

What each size is worth (`dlssnr_harness --tfgmotion --fgechoscale`: the film one picture in two,
EchoFG making the picture between in the cells the filter gives it; the scenes whose motion is
known for the error and the cost; RTX 4060, December 2026):

| EchoStorm on the pair | Film 1080p | Film 4K | Error, scenes 1080p | Scenes 4K | GPU a pair, 1080p | 4K |
|---|---|---|---|---|---|---|
| the pictures' size | **38.18 dB** | 38.41 dB | 2.066 px | 5.644 px | 1.32 ms | 4.61 ms |
| half | 38.16 dB | **38.44 dB** | **1.667 px** | **5.076 px** | 0.77 ms | 1.81 ms |
| a quarter | 38.09 dB | 38.43 dB | 2.654 px | 5.288 px | 0.48 ms | 1.31 ms |

The three are within 0.1 dB of one another on the film: the size changes what EchoStorm costs more
than what EchoFG makes. At 4K the pictures' size costs two and a half times half of it and makes
nothing better, which is the rule Auto keeps.

### Edge Aegis

**Edge Aegis** is Veyra's: its FlowRefine and FlowFill (`Shaders/d3d11/cs_motion_edge.hlsl`,
`CEdgeAegis`) on the vectors EchoFG is given. Each block's vector is refined along the edges by
matching the two pictures again with the vectors of its neighbours, checked against the vectors
measured the other way round, and a pixel whose vector still matches badly or does not come back
takes the vector of the nearest pixel of most alike colour that holds. Veyra runs it on Optical
Flow's vectors; here *For EchoFG, OccFG* offers it on EchoStorm's, *EchoStorm, Edge Aegis* (a box of its
own under the list until December 2026), and on Optical Flow's in *Camera + raw, Edge Aegis*,
below, for the frame generation's pictures and the hiccups' interpolated frames alike. On
EchoStorm's the frame maker measures the pair both ways, from nothing each time, and runs the two
passes on the forward vectors. The bench's
rows of it include the filter's shader, and `--tfgmotion` has `CEdgeAegis` give what they give
to the bit on every picture of its scenes.

What it is worth (`dlssnr_harness --tfgmotion`, RTX 4060; the scenes whose motion is known, the
film one picture in two at 1080p and at 4K, EchoFG making the picture between):

| EchoStorm on the pair | Error on the scenes, 1080p | Film 1080p | Film 4K | GPU a pair, 1080p | GPU a pair, 4K |
|---|---|---|---|---|---|
| as it comes | 2.066 px | **38.18 dB** | 38.35 dB | 1.31 ms | 1.84 ms |
| with Edge Aegis | 1.862 px | 38.12 dB | 38.20 dB | 3.51 ms | 7.75 ms |
| with Edge Aegis at half resolution | | | **38.36 dB** | | |

**Edge Aegis at half resolution on 4K sources**, under the lists, runs the two passes on a picture more than 2560 wide
at half its size each way -- the pictures each pixel the mean of the four under it, the vectors
likewise -- and brings the vectors back by sampling between them. There it is better than the
picture's size and costs a third: on the film at 4K 38.36 dB, the edges 39.04 against 38.89, for
2.1 ms against 6.1 for the two passes, and the vectors' error on the scenes at 4K 4.410 pixels
against 4.745 (`--tfgmotion --fgea`, and the scenes). It is on by default, live with either
entry that has Edge Aegis, and does nothing below that width.

It brings the vectors nearer the truth where the motion is one piece, and makes a film's
pictures a shade worse: what it fills from the neighbours is not always what was there. On
Optical Flow's raw vectors EchoFG made 0.14 dB less with it (38.33 to 38.19), and what an
object uncovers was all it made better. An HDR picture costs what an SDR one does: Refine read
each picture's luma once turned to its SDR view, where it turned 90 samples a pixel at first and
took 6.0 ms at 1080p for 1.4 in SDR.

### Camera + raw, Edge Aegis

*Camera + raw, Edge Aegis*, in *For EchoFG, OccFG* (December 2026), gives EchoFG the camera
model's field (*The camera model*) with Optical Flow's raw vector taken back a pixel at a time
where it matches the picture before better, and runs Edge Aegis on that, checked against Optical
Flow's vectors the other way round. The camera field keeps a background in one piece under grain;
the raw vector gives a subject the motion of its own the camera field drew to the motion of the
whole; Edge Aegis mends the edges between them. Optical Flow is measured once, both ways, with the
camera model's settings, and the motion stage draws three fields from it: the camera one, the raw
one and the raw one backward. The frame maker merges them once a pair (`CEdgeAegis::RunMerged`,
the `Merge` pass of `cs_motion_edge.hlsl`), and *Edge Aegis at half resolution on 4K sources*
applies to its Edge Aegis as to EchoStorm's.

It stands on the camera field, or on the strict one where that is the only cleaned field measured
(*For DLAA* at Auto and no other step on the camera model): once the raw vectors are given back
the two make the same pictures within 0.01 dB (38.16 and 38.16 on the clean
film at 1080p, 34.57 and 34.58 under heavy grain, 34.74 and 34.74 at 4K), the proof taking away
only what the raw measure gives back. On the camera field nothing is cleaned twice.

What it is worth (`dlssnr_harness --tfgmotion --fgfilmonly --fgcombine`, RTX 4060, December 2026:
the film one picture in two, EchoFG making the picture between, PSNR against the picture truly
there; the heavy grain is the DLAA bench's, deviation 0.018 at 1.1 px and a new grain each
picture, measured against the picture before it; the edges are the band of 64 px at 1080p and 128
at 4K that a pan brings new picture into; the GPU time is a picture of the film's, the 1080p one
on the clean film):

| EchoFG's motion | Clean 1080p | edges | Heavy grain 1080p | edges | Heavy grain 4K | edges | GPU 1080p | GPU 4K |
|---|---|---|---|---|---|---|---|---|
| Optical Flow, raw | **38.33** | **38.91** | **34.57** | 33.80 | **34.82** | 34.30 | 0.93 ms | 1.18 ms |
| Optical Flow, camera | 37.42 | 38.37 | 34.06 | 33.84 | 33.91 | 33.90 | | |
| Camera + raw, Edge Aegis | 38.15 | 38.84 | **34.57** | **34.21** | 34.74 | **34.47** | 3.05 ms | 9.86 ms |
| the same, Edge Aegis at half resolution | | | | | 34.74 | **34.47** | | 6.46 ms |

Under heavy grain it is level with Optical Flow raw over the whole picture at 1080p and 0.08 dB
below at 4K, and better along the edges by 0.41 and 0.17 dB; on clean film it is 0.18 dB below
raw, the edges 0.07. *Auto* stays on Optical Flow raw, which nothing passes over the whole picture.
The merge and Edge Aegis take 1.57 ms of the 3.05 at 1080p; at 4K 7.23 ms at the picture's size
and 3.46 at half of it, for the same picture, which is why the half is on by default there. The
bench runs the filter's own motion stage and `CEdgeAegis`, and checks them against its own Combine
and R/F passes on the same three fields: the same to the bit, 96 pictures of 96 at each size.

## When the graph's clock stops

Every picture is scheduled against the reference clock the graph gets from one of its filters,
which is normally the audio renderer. The statistics name it:

    Frames        :   101, skipped: 0/0, failed: 0, turns late: 27 (turn +254 ms, clock +636 ms, base +0 ms)
    Clock         : MPC Audio Renderer

A clock that stops while the sound goes on playing — seen with one third-party audio renderer
after a very fast pause and play on a 24Hz display — makes every picture look one frame
further into the future than the one before it, and the picture slows to a crawl while
everything else carries on. The renderer catches that and says so:

    Clock         : SaneAR Audio Renderer, stopped -- pictures paced by the stream

From then on it paces the pictures itself, one frame duration apart, until a picture's turn
arrives again, which is a clock that runs. *turns late* counts the pictures taken that way,
with how far away the turn still was, how far the clock moved since the last one, and how far
the filter's own time base moved with it; *turns lost* counts the rarer case of a turn
cancelled after it was given. All three stay at zero on a clock that keeps time, and the first
thing to try when they do not is another audio renderer.

---

## The pointer that stayed on the picture

A fault as old as the renderer, in MPC-HC in fullscreen: change the **HDR output** list (or the
swap effect), close the options, and the mouse pointer stays over the film for good instead of
going away after two seconds.

Those are the settings for which the renderer makes its video window again. Once it has set
the owner, MPC-HC disables whatever the renderer put in its video area, so that the mouse falls
through to its own window: that window is the one that counts two seconds and hides the
pointer. The window made again was enabled, as any new window is. It took the mouse for itself,
the player's window never saw it again, and nothing hid the pointer until the film was closed.

The replacement is now made disabled when the window it replaces was. A player that leaves the
renderer's window enabled sees no difference.

It was found by watching, not by reading. `mpchc_drive.exe --attach 40` follows a running
MPC-HC while a hand does the handling; the trace of the fault reads, in order: a `VRWindow`
made, the old one destroyed, and from then on the pointer `SHOWING` over a `VRWindow`, where
until then the window under it had always been the player's own. `mpchc_drive.exe <player>
<film> --combo 1044 --select -1,0,1` then brings it about by itself with the swap effect: on
the build before, the pointer shows for 4.5 s of 4.5 after each change; on this one it is
hidden after 1.2 s, as it is when nothing was changed.

A first attempt had blamed the thread. MPC-HC opens a film on a worker thread and the options
apply from the interface thread, so the window made again changed threads; it is now made on
the thread of the first (`playback_test --rewindow`, `vrwindow_threads.ps1`). That is tidier
and was not the fault: the pointer stayed exactly as before.

---

## Settings

All the settings are on one page of the renderer's properties, in ten tabs, and are stored
under `HKCU\Software\MPC-BE Filters\MPC Video Renderer Plus`, apart from the original
renderer's (*In MPC-BE and in MPC-HC*). Each tab opens on a line saying what it
is for, and each control has a tooltip saying what it does and what it needs; where a list offers
several methods, the tooltip gives each a line, with what a picture costs on an RTX 4060.
The tables below say more, with the measurements. DLSS needs the
64-bit filter: in the 32-bit one the **DLSS 5 NR** tab is not there.

**Default**, at the bottom of the page, puts every tab back to its defaults, the video delay
included, and presets 8 to 10 back to the three the filter comes with (see *Presets*). It keeps
the DLSS 5 NR tab, which has its own button, DLSS Super Resolution, the Picture cleaner, the HDR
curve's tune key and presets 1 to 7.

### Source

| Setting | Default | What it does |
|---|---|---|
| Use Direct3D 11 (recommended) | on (Windows 8 and later) | Renders with Direct3D 11 instead of Direct3D 9. Everything this fork adds needs it: DLSS, the neural upscalers, the chroma replacement, sharpening, HDR output and render ahead. On Windows 7 the video processor is not available with it |
| Bit depth | Auto | The textures the renderer works in. Auto takes 16-bit float for HDR output (HDR video sent in HDR, and RTX Video HDR), 10-bit for another source above 8 bits, 8-bit otherwise: in HDR, 10-bit textures round at every step and leave two to five times the banding (see *Dithering*). Before 3.0 Auto took 10-bit for HDR output. DLSS 5 NR works in 16-bit float whatever this says; RTX Video HDR does not run in 8-bit |
| GPU video processor: NV12, P010/P016, YUY2, Other supported formats | all ticked | The formats the hardware video processor converts. Hardware deinterlacing, RTX Video Super Resolution and RTX Video HDR work on these only. A format left unticked is converted and resized by the shaders, with the methods of the Chroma and Scaling tabs |
| Deinterlacing: Hardware | On | The video processor's deinterlacing, for an interlaced source in a format it converts. *On, with future frames* is a workaround for drivers on which interlaced video judders |
| Double the frame rate when deinterlacing | on | One picture a field: 50i plays as 50p, with twice the pictures to process. The hardware deinterlacing's: greyed while *Deinterlacing: Hardware* is Off, as it is on Windows 7 under Direct3D 11 |
| Blend fields when the shaders convert (4:2:0) | off | An interlaced 4:2:0 source the shaders convert (its format unticked, or Dolby Vision) has its two fields blended rather than combed. Progressive video is untouched |

### Chroma

| Setting | Default | What it does |
|---|---|---|
| Chroma upsampling: Method | EWA Lanczos Sharp | Rebuilds the colour of 4:2:0 and 4:2:2 video at full resolution when the shaders convert the picture, or for the replacement below; greyed while the video processor converts every format. Ordered best first, as they measured on film along the luma's edges (see *libplacebo's other polar kernels*), and each entry keeps its own number, so a setting already saved still means what it did. EWA Lanczos Sharp, EWA Ginseng and Jinc (EWA) are within a few hundredths of a decibel of one another and stay inside the conversion shader, as does EWA Lanczos4 Sharpest, which keeps more colour overall and less along edges; RAVU-zoom and FSRCNNX 8 AR put Cb and Cr through an mpv prescaler, RAVU-zoom being the one for drawn lines. All but Catmull-Rom, Bilinear and Nearest-neighbor need Direct3D 11 and 4:2:0 in planes; Catmull-Rom stands in elsewhere. Catmull-Rom was the default before 3.0 |
| Use this method instead of the video processor's chroma upsampling | off | The chroma replacement (see *Who resizes while DLSS runs*). The shaders rebuild the chroma of a progressive 4:2:0 or 4:2:2 picture with the method above and hand the video processor a 4:4:4 one, so the processor stays in the chain and RTX Video HDR goes on working. Interlaced pictures keep the processor's chroma; a stream only marked as one that may be interlaced keeps this until a picture really is. It costs RTX Video Super Resolution, which the driver does not apply to a 4:4:4 picture: *Video Super Resolution* greys while this is ticked, and the statistics say `D3D11 (no Super Resolution: chroma by shaders)`. Needs Direct3D 11 |

### Scaling

One thing resizes the picture: DLSS Super Resolution if it is ticked, the video processor if
*Use the video processor for resizing* is, the Upscaling and Downscaling lists otherwise (see
*Who resizes while DLSS runs*). The lists grey when they have nothing to do.

| Setting | Default | What it does |
|---|---|---|
| Use the video processor for resizing | on | The video processor resizes instead of the shaders: fast, and below the Upscaling and Downscaling methods, which grey. With DLSS 5 NR on it enlarges what the network leaves. Greyed while a Dolby Vision film plays, which the shaders process whole |
| Video Super Resolution | Off | The driver's Super Resolution (NVIDIA RTX, or Intel UHD 610 and later) while the video processor enlarges, for sources up to the size chosen. Needs the processor resizing, every format ticked on the Source tab, Windows 10, Direct3D 11 and the 64-bit filter. Greyed while DLSS SR or the chroma replacement is on. With DLSS 5 NR it runs after the network on a 4:2:0 picture, halving the colour resolution again. Deblocking and Debanding (Detail tab) step aside on the films it takes |
| Upscaling | Jinc2m | Enlarges when the shaders resize. ArtCNN C4F16 DS, Anime4K CNN x2 M AR, RAVU-zoom and the four FSRCNNX entries enlarge the luma with a network; AR holds what it invented to the range the source covers. Ordered best first, each entry keeping its own number. The networks need Direct3D 11; Catmull-Rom stands in elsewhere and while DLSS SR is enlarging |
| Use a lighter filter for small enlargements | off, Jinc2m | Under 5 % on both sides, a slightly cropped 4K film on a 4K screen for instance, the method in the list beside it is used instead: a network costs as much there as for a large enlargement, for nothing visible. The statistics name the method really in use |
| Downscaling | Spline36 | Reduces when the shaders resize. Ordered best first (`--tdownscale`, see *Spline36, and what a downscaler is for*): Lanczos and Spline36 are close, Bicubic sharp behind them |
| Use DLSS Super Resolution for upscaling | off | Enlarges with DLSS Super Resolution, in place of the video processor and of the Upscaling method, which greys; it cleans grain and compression noise too. Up to 4 times; the Upscaling method finishes a larger enlargement. Works with or without DLSS 5 NR. Experimental (see *DLSS Super Resolution*): moving subjects can still shimmer on grainy film. Greyed while the Picture cleaner (Detail tab) is on, and in the 32-bit filter, which has no DLSS |
| Also run when no enlarging is needed (DLAA) | off | DLSS runs on a picture already at the screen's size, rebuilding it without enlarging it, and on a larger one once the *Downscaling* method has brought it to the screen's size. A whole pass at the output size: 70 ms a frame at 4K on an RTX 3050, 14 ms at 1080p; 7.7 ms at 2560x1440 after the downscaler on an RTX 4060. Needs *Use DLSS Super Resolution* |
| Preset | Auto | DLSS Super Resolution's model: J and K are DLSS 4's, L and M DLSS 4.5's; Auto lets DLSS choose for the ratio. Applies on the next picture. The Picture cleaner on the Detail tab has its own |
| DLL | empty | `nvngx_dlss.dll` or its folder. Empty means search next to the filter and up; the Picture cleaner uses it too. *Detected* or *Missing* beside it: whether the filter finds it |

*Apply DLAA after scaling* and its *Run it after DLSS 5 NR* were in DLSS Super Resolution's box
until the Picture cleaner took them to the Detail tab; a line in the box says where they went.

### Detail

| Setting | Default | What it does |
|---|---|---|
| Deblocking | Off | Takes out the 8x8 blocks and the ringing of MPEG-2 and XviD-like sources, on the decoded planes before anything converts or resizes the picture. *Neural Deblock*, a network, the one for H.264, HEVC and AV1 short of bits, whose flat patches lie on no grid: it takes them out and keeps the detail; *Grid Deblock (DVD, XviD, DivX)*, which touches nothing where the picture shows no grid; *PP7 (soft)* and *SPP (soft)*, which soften the picture with its blocks. See *Deblocking and debanding*. Progressive video. Steps aside on a film RTX Video Super Resolution takes, and the line under the two says so; until December 2026 it greyed as soon as Super Resolution was chosen. Greyed without Direct3D 11 |
| Strength | 3 | Five levels, each made for one strength of damage, for each method: level 3 for MPEG-2 at quantizer 8, and for the network a film neither hardly damaged nor ruined. Greyed while Deblocking is Off |
| Grain | Off | Lays a fine grain, new with every picture, where the deblocking or the debanding repaired something, so that a wall or a face is not left too smooth. Where they changed nothing, no grain is added. 3 is about what RTX Video Super Resolution leaves there. See *The grain* |
| Debanding | off | Smooths the steps compression leaves in gradients, on the decoded planes. Same conditions as Deblocking |
| Strength | 3 | Five levels; see *Deblocking and debanding*. Greyed while Debanding is off |
| Sharpening: Method | Off | *Adaptive-Sharpen*, *Unsharp + Clamp* or *AMD CAS*, run after the resize, so it also reaches a film already at the screen's size. See *Sharpening* for what each is worth. Needs Direct3D 11 |
| Sharpening: Strength | 3 | Five levels (*Intensity* until 3.8), and a level is the same amount of sharpening whichever method is chosen: Adaptive-Sharpen's +4, +8, +13, +20 and +28 per cent of mean gradient, the other two set to give the same, calibrated through the filter. 3 is where the quality measurements settle. Greyed while Sharpening is Off |
| Apply DLAA Picture cleaner | off | DLSS's DLAA on the picture, to clean it: grain, compression noise, jagged edges. It resizes nothing. One or the other with *Use DLSS Super Resolution* (Scaling tab), which cleans as it enlarges; uses its DLL. GPU heavy at the screen's size: 4.4 ms a picture at 4K on an RTX 4060 with its Auto preset, 1.3 ms before the scaling on a 1080p film. Was *Apply DLAA after scaling* on the Scaling tab, and keeps its setting. Experimental: a heavily grained film keeps some of its grain. See *The DLAA Picture cleaner, before or after the scaling*. Needs an NVIDIA RTX card, the 64-bit filter -- greyed in the 32-bit one -- and Direct3D 11 |
| Before scaling / After scaling | After scaling | Where it runs: on the film at its own size before anything resizes it, or on the picture at the size it is shown at, whoever resized it. After cleaned film grain best (`--tdlaa`); before costs less wherever the film is smaller than the screen, and the video processor then resizes on a second turn after it. Greyed with the box |
| Preset | Auto | The cleaner's own DLSS model, apart from DLSS Super Resolution's: J, K, L or M, or Auto, which lets DLSS choose; the statistics' *DLAA* step names it. Greyed with the box |
| Run it after DLSS 5 NR | off | Where DLSS 5 NR runs on the same side of the resizing (after it with *Apply after upscaling*, before it otherwise), the cleaner after the network instead of before it. Live only then |
| Use dithering | on | A very fine noise before output, so that skies and fades to black show no banding. Only where the textures are deeper than the swap chain: with 10-bit integer textures and a 10-bit swap chain nothing dithers (see *Dithering*) |
| A new pattern each picture | off | The dither's pattern moved every picture instead of held in place: the eye averages several pictures and sees less of the noise, and no fixed pattern. Direct3D 11; greyed while *Use dithering* is off (see *Dithering*) |
| Hide the channel logo | off | Hides a TV channel's logo, worked out from under it where it is see-through and filled in from round it where it is opaque, before anything else touches the picture. Each logo found is kept, and recognised on the next films of the same size. See *Hiding a channel's logo*. Stays on with RTX Video Super Resolution; needs Direct3D 11 |
| Margin | 1 px | The pixels round the logo worked with it, 0 to 3, for an edge the encoder smeared. Greyed while the box is unticked |
| Find the logo | | Looks for the logo on the film playing and hides it: found in about 15 seconds of the film, hidden from about 30, finished in two minutes. Ticks the box and takes effect at once, with no Apply. The line under it says what it is doing |
| Forget the logos | | Forgets every logo kept, after asking, and stops hiding the one on screen |
| Logo | Auto | The logos kept for pictures the size of the film playing, by their size and where they sit, the last used first. *Auto*: the one on screen is recognised, or found with *Find the logo*. A logo chosen here is hidden at once on the film playing, with no Apply, and ticks the box |

### DLSS 5 NR

| Setting | Default | What it does |
|---|---|---|
| Enable DLSS 5 NR | off | The network on every picture, at the source's size or reduced to the *Working size*, and after the resizing with *Apply after upscaling*; the resizing is unchanged. Forces 16-bit float internal textures. Needs an NVIDIA RTX card, Direct3D 11 and `nvngx_dlssnr.dll` |
| Apply after upscaling | off | Runs on the resized picture instead of the source's: much heavier on an enlarged one, four times the pixels from 1080p to 4K, and lighter on a reduced one |
| Toggle key | F12 | Switches DLSS 5 NR on and off during playback. The filter swallows this key; *None* gives no shortcut |
| DLL | empty | Empty means search the locations listed above. *Detected* or *Missing* beside it: whether the filter finds it there |
| Temporal stabilizer: Strength | 100 | 0–100. Where the history is trusted, the current picture weighs from 1 down to 0.25 at 100, the measured setting. 0 turns the stabilizer off; the network keeps its motion vectors, which *For DLSS 5 NR* on the Frame generation tab sets. Applies live |
| Style | Default | Default / Natural / Cinematic. Applies live |
| Preset | 0 | **No effect with the DLL builds seen so far** — they ship a single network and every preset falls back to it |
| Auto mask | on | The network finds skin (faces, hands) by itself and gives it *Skin detail* rather than *Detail*. Off, the whole picture is treated alike and *Skin detail*, which then does nothing, greys: on a 1950 film, the output without it measured the same with Skin detail at 0, 0.50, 0.90 and 2.00, and with it the network changed a face by 19 thousandths of luma more at the defaults (`--tautomask`) |
| Intensity | 1.50 | 0 to 2.00. 1.00 is the network's own result; above it, its changes are amplified |
| Local tone | 0.30 | Low on purpose: the local terms amplify frame-to-frame variation |
| Detail | 0.50 | Fine detail added by the network |
| Skin detail | 0.90 | −1.00 to 2.00. On the skin Auto mask finds; greyed while it is off |
| Working size | Auto | 50–100 %, in steps of 5, and Auto: the largest of them that loses no picture on this card and this film, found in its first seconds; 100 % without render ahead. Until December 2026 the default was 100 %. See *A working size below the picture's*: the network runs on the picture reduced, and its change is carried back onto the picture. Taken on Apply, which starts the network again. Registry `DlssNRWorkingScale`, 0 for Auto, which an older build reads as 100 |

**Default** on this tab resets the tuning: Style, Preset, Auto mask, the four sliders under them,
the working size (Auto), the stabilizer, *Apply after upscaling*, on the Scaling tab the DLSS SR preset and DLAA, and on
the Detail tab the Picture cleaner's preset and *Run it after DLSS 5 NR*. It leaves alone whether
DLSS 5 NR, DLSS SR and the Picture cleaner are on and where the cleaner runs, the toggle key, both
DLL paths and the Motion vectors lists.

### HDR

| Setting | Default | What it does |
|---|---|---|
| Prefer Dolby Vision over PQ and HLG | off | For a file that carries Dolby Vision and an HDR10 or HLG layer: the Dolby Vision layer is played, adapted to the output. Dolby Vision is processed whole by the shaders, without the video processor (see *The exception: Dolby Vision*). Off, the HDR10 or HLG layer is played |
| HDR output | Passthrough (Windows 10 and later) | *Passthrough* sends HDR video unchanged and the display tone maps it. *Tone map* adapts it to the *Display peak* and outputs HDR: Spline, the curve of the SDR conversion's *Metadata* method brought to the display's peak, ACES, Reinhard, Hable, Mobius or BT.2390. Spline and BT.2390 leave ordinary white where it is; ACES takes the 203 nits of a film mastered at 4000 down to 36 on an 800-nit display, by its formula. Until December 2026 ACES came first. *Off (SDR)* outputs SDR. Needs Windows 10, Direct3D 11 and an HDR display with Windows HDR on, or allowed to turn on below. RTX Video HDR needs Passthrough or a tone map method |
| Display peak | 1000 nits | The display's real peak, 100 to 10000, for the tone mapping methods. *Nits* until 3.8 |
| Measured peak | off | The tone mapping takes the content's peak from each picture, measured on the GPU and smoothed over a few seconds, instead of the one the file carries (MaxCLL), for every method: for files whose metadata is missing or wrong. Needs a tone map method. The statistics add an `HDR measured` line, the brightest of the last picture measured and the peak used; the measurement's time is in Finish |
| Dolby Vision | ST 2094-10 | For Dolby Vision with dynamic metadata, while a tone map method is chosen. *ST 2094-10* is Dolby Vision's own curve, scene by scene from the metadata, whatever the method above; *Same as HDR* is the method above. Up to upstream 0.10.9 only BT.2390 turned into ST 2094-10, so a film tone mapped with another method now changes unless this is set to *Same as HDR* |
| Windows HDR | Don't change | Whether the filter may turn Windows HDR on by itself when HDR video starts: in fullscreen only, or always. Not for RTX Video HDR, which needs it on already. *On/off* turns it back off afterwards |
| Subtitle and OSD brightness | the leftmost | How bright subtitles, the player's messages and the statistics are drawn over an HDR picture |
| Convert to SDR | on | HDR video not output in HDR is converted to SDR, so that it does not look washed out |
| Method | Metadata | How that conversion is done. *Fixed*: one curve for every film, the only one up to upstream 0.10.9. *Metadata*: a curve made for the content's peak (MaxCLL, else the mastering display's, else 1000 nits) and the SDR brightness. *Measured*: the same curve, from the peak of each picture, measured on the GPU and smoothed. Where the shaders convert the picture rather than the video processor (Dolby Vision among them), *Measured* works as *Metadata*. Its window and its floor are upstream's registry-only values (`SdrPeakWindowMs`, 3000; `SdrPeakFloorNits`, 640), which no preset holds; whether it starts over at a cut is the box below |
| SDR brightness | 125 nits | The target of that conversion, 25 to 400. Applies as the slider is dragged |
| RTX Video HDR | off | The NVIDIA driver turns SDR video into HDR. Needs HDR output on Passthrough or a tone map method, an HDR display with Windows HDR on, an RTX card, the 64-bit filter, a bit depth other than 8-bit and a format the video processor converts. The statistics star it (`RTX Video HDR*`) while it runs. The driver leaves out a picture the processor writes in fewer than 640x360 pixels, and the line then adds `left out by the driver under 640x360`; where the shaders resize, the processor first enlarges such a picture just past that, which the Processor step says (`to 740x312 for RTX Video HDR`) -- see *RTX Video HDR on a small picture*. The driver applies it only when the NVIDIA app has it on, as bright as the app says: the statistics give both, and what the driver wrote (*What the driver is set to, and what it writes*) |
| Reset at scene changes | off | Beside *Measured peak*; *Start over at a scene cut* until 3.8. The measured peak, of the tone mapping (*Measured peak*) and of the conversion to SDR (*Measured*), is smoothed over three seconds; with this, a jump in the mean brightness is taken for a cut and the smoothing starts over, so that the new scene's peak is used from its first picture (`SdrPeakSceneCuts`, upstream's registry-only value, on the page since 3.0). A cut that changes the highlights and not the mean is not seen as one; a one-frame flash is drawn with its own peak and leaves the smoothing alone. Available while one of the two measurements is in use; not carried by a preset (see *Following the peak*) |

### HDR curve

See *The HDR curve*. Direct3D 11 and Windows 10; it changes nothing to a picture that leaves in SDR.

| Setting | Default | What it does |
|---|---|---|
| Adjust the light of HDR pictures | off | A curve on the light of every picture sent in HDR: HDR10, HDR10+, Dolby Vision, and SDR video turned into HDR by RTX Video HDR. After the tone mapping, before sharpening; subtitles and the OSD are not touched. Registry `HdrCurve` |
| Preset | Custom | Veyra's: *Dark lift*, *Highlight guard*, *Dark and bright*, *Bright room*, *Dark room*, *Punch*, written for a 1000-nit display and scaled to the display's peak below; *Custom* applies the values as typed. Choosing one shows its values; typing a value makes it *Custom*. Registry `HdrCurvePreset` |
| Strength | 100 % | 0 changes nothing, 200 % does twice as much; the cap does not follow it. Applies as the slider is dragged, a per cent at a time. Registry `HdrCurveStrength` |
| Display peak | 1000 nits | The display's real peak: the same setting as on the HDR tab, written into it as it is typed, and here because passthrough greys that one while the curve uses it. The presets' roll-off and cap are scaled by it over 1000. Registry `HdrDisplayNits`, upstream's |
| Shadow lift | 0 | In hundredths of an exposure value, −200 to 200: 100 doubles the darkest parts, a negative value darkens them. Registry `HdrCurveShadowLift` |
| Shadows up to | 10 nits | Where the lift has faded out, 1 to 100; nothing brighter moves with it. Registry `HdrCurveShadowRange` |
| Mid grey | 203 nits | Where the mid grey goes, 100 to 500, the peak held: 203, the HDR reference white, changes nothing. Registry `HdrCurveMidGrey` |
| Highlights roll off from | 0 (none) | Where the highlights start to be softened, 100 to 2000 nits. Registry `HdrCurveHighlightStart` |
| Roll-off | 100 % | 10 to 200: at 100 the brightest highlights approach the cap, or 1000 nits, and never pass it. Registry `HdrCurveRollOff` |
| Peak cap | 0 (none) | The brightest the picture may be, 100 to 4000 nits, with no colour above it. The HDR10 metadata then says no more than the cap. Registry `HdrCurvePeakCap` |
| Auto tune key | None | A key, with what is held with it, that tunes the curve to the film playing (*Tuning it to the film*) and keeps what it found as the values above, *Custom*, at 100 %. Not taken by a preset, and refused when the DLSS 5 NR toggle or a preset has it. Needs HDR output. Registry `HdrCurveTuneKey`, in no preset |

### Frame generation

See *Frame generation*. Direct3D 11 and render ahead.

| Setting | Default | What it does |
|---|---|---|
| Pictures made by | Off | *Auto*: NVIDIA VFG where its runtime is installed and the GPU takes it, OccFGv3 elsewhere. *NVIDIA VFG*: the same, but nothing where it cannot run. *OccFGv3*: on any card, motions of its own, which hold on façades and other repeated patterns where Optical Flow's do not, and a small network to weigh them (*OccFGv3*, under *Frame generation*). *EchoFG*: on any card, the lightest. Too slow for the GPU, VFG gives way to OccFGv3, and OccFGv3 to EchoFG. *RIFE*: the RIFE network, for GPUs well above an RTX 4060, from its own zip, 64-bit only; each picture it has not made by its refresh is EchoFG's (*RIFE*, under *Frame generation*). *OccFGv3 + RIFE*: OccFGv3 with the motion RIFE's network finds at half size, the best pictures measured here, 15 ms each at 1080p on an RTX 4060; needs the same zip. With any of them on, the Presentation tab's two hiccup boxes are greyed: the hiccups are interpolated. Registry `FrameGen` |
| VFG model | Medium | *Low*, *Medium*, *High*: NVIDIA VFG's model, with *Auto* or *NVIDIA VFG*, and with the frame generation off for the hiccups' interpolated frame (*Otherwise, an interpolated frame (VFG, else OccFGv3)*); 64-bit only. On the film at 1080p, RTX 4060: 38.44 dB for 1.1 ms of GPU a picture, 38.85 for 4.4 ms, 38.93 for 31.6 ms. When the GPU has no time for it, the renderer takes the one below, then OccFGv3, then EchoFG, and the statistics say so. Registry `FrameGenVfgQuality` |
| Target | Screen's own | *2x*, *3x* and *4x the film*: one, two or three pictures made between two of the film's, the screen left alone. 24 to 240 fps: the screen is put in that rate as the film starts and back three seconds after it is closed, and every refresh has its picture; a display mode the player asks for meanwhile is given that rate instead. A screen without it: its slowest multiple, or left as it is. *Screen's own* leaves it alone, every refresh with its picture. Registry `FrameGenTarget`, 0 for the screen's own, 2 to 4 for the film's so many times over, 24 to 240 for a rate |
| Motion vectors resolution | Auto | 1/4, 1/3, 1/2, 2/3, Full or Auto: the fraction of the film's picture Optical Flow measures the motion on, once a picture, for DLSS 5 NR, DLSS SR, the DLAA Picture cleaner and EchoFG; that NVIDIA VFG's low and medium models measure their own on; and that EchoStorm takes on the pair EchoFG is given, at the pictures' size, half or a quarter, whichever has at least those lines (*EchoStorm's size*). Auto is as fine as the finest of those that run asks for (*Optical Flow, once*), VFG's 540 lines, and EchoStorm's own rule. Called *Optical Flow resolution* until December 2026. Was DLSS 5 NR's own, on its working picture; the saved value is kept and means the film's picture now. Applies on the next picture. Registry `DlssNRFlowDivider` |
| Motion vectors: For DLSS SR | Auto (Camera) | The vectors DLSS Super Resolution takes as it enlarges. *Auto (Camera)*: each block drawn to the global motion found on blurred frames as a camera moves, unless it moves on its own (*The camera model*). *Raw*: Optical Flow as it comes, which made DLSS SR shimmer more (*DLSS Super Resolution*). Both leave the picture on a cut. Greyed without DLSS SR. Registry `MotionForDlssSR`, 0 *Auto*, 1 *Raw* |
| Motion vectors: For DLSS 5 NR | Auto (Camera) | The vectors DLSS 5 NR's network takes, *Auto (Camera)* or *Raw*: with the first it shimmers less (*Temporal stabilizer*, the vectors to the network). Its stabilizer always takes the raw ones. Greyed without DLSS 5 NR. Registry `MotionForDlssNR`, 0 *Auto*, 1 *Raw* |
| Motion vectors: For DLAA | Auto (Camera, strict) | The vectors the Picture cleaner takes, and DLSS SR where it enlarges nothing (its DLAA box). *Auto (Camera, strict)*: the camera model's, a block keeping a motion of its own only where it matches the two frames at least twice as well as the global motion (*Its vectors*). *Camera*, *Raw*: as for DLSS SR. Greyed without either. Registry `MotionForDlaa`, 0 *Auto*, 1 *Raw*, 2 *Camera* |
| Motion vectors: For EchoFG, OccFG | Auto (Raw) | What the frame generation's and the hiccups' made pictures stand on; NVIDIA VFG measures its own. *Auto (Raw)*: Optical Flow raw where it runs, EchoStorm elsewhere. *Camera + raw, Edge Aegis*: better edges under heavy grain (its own section). *EchoStorm*, *EchoStorm, Edge Aegis*: EchoFG's own estimate on the pair, with Edge Aegis or without (*Edge Aegis*). Registry `MotionForMade`, 0 *Auto*, 5 *Camera + raw, Edge Aegis*, 3 *EchoStorm*, and 3 with `MotionEdgeAegis` 1 for *EchoStorm, Edge Aegis*, as older builds read it; 1, 2 and 4, entries no longer offered, are read as *Auto* |
| Motion vectors: Edge Aegis at half resolution on 4K sources | on | Edge Aegis on a picture more than 2560 wide at half its size, the vectors brought back, with either entry that has it: the same picture under *Camera + raw, Edge Aegis* for two thirds of the time, a better one on EchoStorm's for a third (*Edge Aegis*). Registry `MotionEdgeAegisHalf` |

### Presentation

| Setting | Default | What it does |
|---|---|---|
| Swap effect | Flip (recommended) | How pictures are handed to Windows. Render ahead needs Flip to give each picture a refresh. *Discard* is the older mode, for drivers that misbehave with Flip. HDR output always uses Flip |
| Use exclusive fullscreen | off | In fullscreen the filter takes the display directly instead of going through the desktop: less latency, but menus drawn over the film may not show and Alt+Tab is slower |
| Reinitialize device when changing display | off | Creates the Direct3D device again when the window moves to another screen |
| Wait for VBlank before Present | off | Upstream's timing, with render ahead off: waits for the next refresh before each picture. Greyed while render ahead is on, which never waits for it |
| Adjust the frame presentation time | on | Upstream's timing, with render ahead off: holds each picture until half a refresh before its time. Greyed while render ahead is on, which always holds the pictures it does not schedule |
| Render ahead: a refresh chosen for each picture | on | See *Render ahead* and *A refresh chosen for every picture*. Gives every picture a refresh chosen in advance, and starts each early enough for it. Needs Direct3D 11, and the flip model for the first of the two. Registry `DlssRenderAhead` |
| *Frame pacing workarounds*, greyed with render ahead off: | | |
| Hide the cadence hiccup at a scene change | off | See *Cadence slips: on a scene cut, or a picture made between two*. The refresh a film at 23.976, 29.97 or 59.94 fps owes a screen at 60Hz every few seconds -- two pictures in a row held three refreshes at 23.976 -- waits for the next scene change, where it is not seen. It runs only where such hiccups come often: 23.976, 29.97 and 59.94 fps at 60Hz (and 120 or 144Hz), 23.976 fps on a 24Hz mode and 24 fps on 23.976Hz; elsewhere nothing is copied or measured and the statistics' *Hiccups* line says `none at this frame rate`. Called *Hide the 60Hz hiccup on scene changes* until December 2026. Registry `CadenceSlips` 1 |
| Otherwise, an interpolated frame (VFG, else OccFGv3) | off | When no scene change comes in time, the refresh added shows a frame made between the two pictures: NVIDIA VFG's where it runs, with the Frame generation tab's *VFG model*, stepped down before the first hiccup where it has no time for a refresh, high to medium to low; OccFGv3's otherwise, and for a hiccup VFG has no time for, then EchoFG's where OccFGv3 has none either, on the motion *For EchoFG, OccFG* gives it. See *NVIDIA VFG's, since December 2026*. Needs the box above, and Direct3D feature level 11_1. Called *Otherwise, show an interpolated frame (EchoFG)* until December 2026. Registry `CadenceSlips` 2 |
| Windows 23Hz stutter: rebuild the swap chain | on | See *A swap chain that starts skipping flips*. A bug of Windows' graphics kernel, which after a while at 23.976Hz holds every picture to 1/23 s: the swap chain is rebuilt when pictures ready in time are shown late. Unticked, the stutter stays as Windows leaves it. Registry `SwapChainRenew` |
| Show statistics | off | The statistics over the picture; Ctrl+J while a film plays. MPC-HC and MPC-BE have that key themselves, and keep it if it is given to something else there; in any other player the filter takes it, since January 2027, unless a preset or the HDR curve's tune has it |
| Size | Fixed size | Whether the statistics keep their size or grow with the window. Out of the presets since December 2026, as the rest of this tab |
| Video delay | 0 ms | See *A video delay, for a sound that arrives late*. Every picture shown that long after its time, −200 to +500 ms, to the nearest refresh. Applies as the slider is dragged |

Nothing on this tab is part of a preset (see *Presets*).

### Presets

The **Presets** tab holds ten sets of settings. Each line has a name, a key, *Save* and
*Load*:

- *Save* keeps the settings as the page shows them at that moment, applied or not, but those
  left out below, and writes them at once, without waiting for Apply.
- *Load* brings a preset back into the page and lights Apply; nothing is in force until
  Apply is pressed, so what was loaded can be read first. *Load* is greyed on a line nothing
  was saved in.
- The **key** recalls the preset while a film plays, without opening the options: the
  preset is applied, becomes the current settings, and its name stays on the picture for two
  seconds (Direct3D 11), larger than the statistics and on a dark box, paused or playing. The filter swallows the key, as it does the DLSS 5 NR toggle key,
  and a key already given to another preset or to that toggle is refused. A name or a key
  changed without *Save* is written on Apply.
- The key is two lists: what is **held** (nothing, Ctrl, Shift, Alt or any of them together)
  and the key itself (F1 to F12, the digits, the letters, the numeric pad, Home, End, Insert,
  Delete, Page Up, Page Down, Pause, Scroll Lock). Ctrl+1 and Shift+1 are two different keys,
  and neither is 1: the filter swallows the exact combination and leaves the rest to the
  player. While a text box is being typed in, it swallows nothing.

A preset is every setting there is, with exceptions that belong to the installation, the
room or the screen and not to a taste: the two DLL paths, the DLSS 5 NR toggle key, the HDR
curve's tune key, the Measured method's tuning -- *Reset at scene changes* on the HDR tab, and
the two values only the registry holds --, whether the statistics are showing -- a preset saved
while they were up used to bring them up with it -- and their size, and the whole Presentation
tab, the video delay with it. The presentation options went out in 2.5, the statistics' size in
December 2026: presets saved before hold the *Discard* swap effect and the wait for a vertical
blank, and recalling one turned the scheduled presentation off for every SDR picture. Recalling
one that changes the bit depth restarts the rendering, the same short break the option causes
from the page. Direct3D 11 is chosen as the filter is made, so a preset that changes it takes
effect at the next film, as the option does from the page. Between two presets that differ only
in the picture, the change is immediate. Measured with `playback_test --presets`,
which saves a Catmull-Rom preset on F6 in the first slot and a Lanczos3 one with
Adaptive-Sharpen on Ctrl+F7 in the last, and presses F7, Ctrl+F7, Ctrl+F6 and F6 during
playback: F7 alone and Ctrl+F6 change nothing, the Scaling line follows the other two, and no frame is skipped.

They are stored beside the settings, in `HKCU\Software\MPC-BE Filters\MPC Video
Renderer Plus\Presets\1` to `\10`, under the same value names as the settings themselves plus
`Name` and `Key` (the virtual key, plus 0x100 for Shift, 0x200 for Ctrl, 0x400 for Alt), written and read by the same code: a setting added later is in the presets
without anyone thinking of it.

The filter comes with three presets, in the last three slots, as the maintainer plays films with
them:

| Slot | Name | Key | What it holds |
|---|---|---|---|
| 8 | Faster Quality | Shift+8 | The light chain: Jinc2m enlarges, Catmull-Rom on the colour, the bit depth on Auto, no sharpening |
| 9 | Movie High Quality | Shift+9 | FSRCNNX 16 AR enlarges, RAVU-zoom for small enlargements, EWA Lanczos Sharp on the colour, CAS at level 3, 16-bit float, RTX Video HDR, the channel's logo hidden |
| 10 | Anim High Quality | Shift+0 | Anime4K CNN x2 M AR enlarges, small enlargements too, RAVU-zoom on the colour, CAS at level 2, debanding at level 1, 16-bit float, RTX Video HDR, the channel's logo hidden |

All three leave the resizing to the shaders (*Use the video processor for resizing* off), use the
Chroma tab's method instead of the video processor's, shrink with Spline36, prefer Dolby Vision
over PQ and HLG and give the dither a new pattern each picture; everything else is the default.
They are written in `Source/ShippedPresets.h`.

They go in once, the first time a version that has them starts: each in its slot if nothing was
saved there and the slot has no name nor key, so a preset of one's own is never overwritten, and
without its key when another preset, the DLSS 5 NR toggle or the HDR curve's tune already
answers it. `ShippedPresets` in the filter's key says they went in. The page's *Default* puts
them back in slots 8 to 10 on Apply, whatever those hold, and leaves slots 1 to 7 as they are;
`Reset_Settings.cmd` empties everything, and the next start puts them in again.

The feature is also reachable programmatically through `IExFilterConfig`:
`Flt_SetBool("dlssNR", true/false)` and `Flt_GetBool("dlssNR", &b)`. `Flt_GetString("statsText")`
returns the statistics as they are drawn on the picture, for tools that log them;
`playback_test` reads the steps by their names, whatever number they were given.

---

## Reading the statistics

The statistics (*Show statistics*, or Ctrl+J) follow a picture through the renderer:
what comes in, each step it goes through in the order the renderer takes them with what that
step costs, then how it reaches the screen. A step that does not run has no line. The
bench's account of a 1080p film at 25 fps in a 4K window on an HDR desktop, DLSS 5 NR and DLSS SR
on, on the RTX 4060 (`playback_test --file <film> --window 3840x2160 --only 4`, 2 December 2026, in the
words of 3.8.1):

    -- Source ----------------------------------------------------------------------
    Input format  : NV12 1920x1080
      Range: 16-235*, Matrix: BT.709*
      Primaries: BT.709*, Function: BT.709*
      ChromaLocation: Left(MPEG-2)*
    Frame rate    :  25.000p in,  25.002 drawn
    Codec         : AVC1
    Video bitrate : avg 2.40 Mb/s, current 2.17 Mb/s
    File avg      : 2.57 Mb/s (whole file)
    -- Audio -----------------------------------------------------------------------
    Audio input   : AAC (ADTS), 48000 Hz, 2 ch, depth N/A, 188 kb/s
    Audio decoded : Float PCM, 48000 Hz, 2 ch, 32-bit, 3072 kb/s
    Audio render  : Float PCM, 48000 Hz, 2 ch, 32-bit, 3072 kb/s
    -- Hardware --------------------------------------------------------------------
    CPU           : 3.0% total, 1.4% player
    GPU           : 61.9%, decode 0.0%
    VRAM / DRAM   : 1561 MiB / 566 MiB (player only)
    -- Pipeline, in R16G16B16A16_FLOAT -------------------------------------- GPU ms
    1 Chroma      : 4:2:0 -> 4:4:4 Jinc (EWA), for the processor                 0.4
    2 Processor   : D3D11 VP to R10G10B10A2_UNORM                                2.2
    3 Motion      : Optical Flow 960x540: camera for DLSS 5 NR, DLSS SR; raw     1.4
                    for the stabilizer
    4 DLSS 5 NR   : default, preset 0, intensity 1.50                           15.0
        stabilizer: 100                                                          0.3
    5 Scaling     : 1920x1080 -> 3840x2160 DLSS SR Perf/M                        6.2
    6 Finish      : AMD CAS 4, dither                                            0.3
      Total       : of 40.0 ms a picture                                        25.8
      HDR         : Passthrough, RTX Video HDR*
      NVIDIA app  : Super Resolution 4, RTX Video HDR on
      RTX HDR set : peak 790 nits, mid grey 45, contrast 118, saturation 90
      RTX HDR out : peak 795, over 3 s 795, mean 6 nits; display 8300 nits
    -- Timing ----------------------------------------------------------------------
    Clock         : Audio renderer
    Render ahead  :  59 ms early, ready in  28.6 (max  30.0)
    CPU (ms)      : copy   0.2, draw   1.5, wait  46.4, Present   0.1
    Swap chain    : Flip discard, R10G10B10A2_UNORM, 6 buffers
    Frame sync    : a refresh chosen for each picture
    On screen     :   -4.1 ms, repeated 0, dropped 0, late 0
    Frames        :   426 received, 0 skipped, 0 failed

With NVIDIA VFG making the pictures between, at 60Hz, the pipeline reads so (the machine's own
settings, a 1920x800 film in the same window):

    -- Pipeline, in R16G16B16A16_FLOAT -------------------------------------- GPU ms
    1 Logo        : no logo yet (Find the logo)
    2 Chroma      : 4:2:0 -> 4:4:4 EWA Lanczos Sharp, for the processor          0.3
    3 Processor   : D3D11 VP to R10G10B10A2_UNORM                                2.9
    4 Motion      : NVIDIA VFG's own, 800 lines
    5 Scaling     : 1920x800 -> 3840x2160 FSRCNNX 16 AR                          4.6
    6 Finish      : dither                                                       0.2
      Frame gen   : NVIDIA VFG, medium, 60 fps                                 (9.5)
        pictures  : 1418 made, 12 at cuts, 0 too late
      Total       : 7.9 drawn + 1.5 x 9.5 made, of 41.7 ms                      22.2

**The pipeline**, in the order a picture goes through it. The heading names the format the
steps work in.

| Step | What it says |
|---|---|
| Logo | Hiding a channel's logo: looking for it, with how far along; the logo found, its size and corner, kept from another film or chosen in the list, and whether it is `hidden` or `not on screen` (advertising, a fade); `no logo yet (Find the logo)`, with no time, before one is found. Asked for and not done, it says why: interlaced pictures, an RGB, packed or three-plane source |
| Artifacts | The deblocking and debanding, and their levels. Asked for and not done, it says why: RTX Video Super Resolution chosen, interlaced pictures, an RGB or packed source. With Neural Deblock or Grid Deblock, a *block grid* line under it: `none`, or `found`, how many times the steps on the codec's 8 x 8 grid are the others, and how far a pixel may be moved |
| Chroma | The chroma replacement: the shaders rebuild 4:2:0 or 4:2:2 colour with the Chroma upsampling method and hand the processor a 4:4:4 picture, a prescaler's time included |
| Processor | The video processor converts the picture, its chroma too unless the step above took it. When it is the one resizing it does that in the same call, the step says `resizes`, and its time is the resizing's too: the Scaling step then has none of its own. RTX Video Super Resolution and RTX Video HDR run inside it and are in its time. The processor works on an engine of its own, which the timestamps around it once missed altogether -- 0.0 ms with Super Resolution and RTX Video HDR at 4K, of 21.6 for the picture; it is now timed from its call to its output being ready, 17.4 ms of 20.8 there |
| Convert | The shaders convert the picture instead, with the chroma method named, a chroma prescaler's time included |
| Motion | All the motion the chain stands on, on this one line: Optical Flow measured once for everything that wants it (*Optical Flow, once*), its size, who takes its vectors with the camera model (`camera`), the camera model proved (`camera, strict,`) and raw, and its time; and where the pictures made stand on motion of their own, NVIDIA VFG's and the lines it measures it on, or Optical Flow or EchoStorm measured on the pair EchoFG is given, with their size (and Edge Aegis when it runs). VFG's as long as VFG makes them, though OccFGv3 make one in its place. Under *Camera + raw, Edge Aegis* the measurement once says `camera and raw for EchoFG`, and the frame maker's merge `Edge Aegis for EchoFG`, timed as a pair's motion is; measured on the pair, `camera and raw, Edge Aegis`. Those on the pair are measured as the first picture of a pair is made, timed apart from it, and their time is here: with the frame generation they are measured once a picture of the film, as the stage is, and counted in the total; for a hiccup's interpolated frame, once in a while, and in brackets. VFG's is in its own time, under *Frame gen* |
| DLSS 5 NR | The network's style, preset and intensity, or why it is not running. *working* is the reduction and the composition at a working size below the picture's; *stabilizer* the stabilizer, on the motion measured once (*Motion*). The network runs on a Direct3D 12 device of its own and is timed there, by timestamps on its queue |
| Scaling | From what size to what size, and what does it, with all it costs: the processor's second turn after DLSS 5 NR or the Picture cleaner, DLSS SR, or an mpv prescaler, each with the resize shader that finishes the job; under DLSS SR a *motion* line only when it was given no vectors, and why. `SuperResolution*` when the driver's Super Resolution runs, and `(No Super Resolution when chroma by shaders)` when it was asked for on a 4:4:4 picture. When the processor resized in its own step, a time here is only the resize shader copying the picture to its place -- a film with black bars, or one in a window -- and the line says `placed by the shaders`: 0.5 ms for a 2.39:1 film on a 4K screen, which is not Super Resolution's (that is in the processor's time). With *DLSS SR* ticked and not enlarging, a sub-line says why |
| DLAA | *Apply DLAA Picture cleaner*: DLSS's DLAA, its preset and the size it runs at; its vectors are on the *Motion* step. Where it runs: before the *Scaling* step at the film's size, or after it at the size the picture is shown at; before DLSS 5 NR on the same side, or after it with *Run it after DLSS 5 NR*. Asked for and not running, it says why |
| Finish | What runs at the size the picture is shown at: a correction, the tone mapping, the sharpening and its level, the player's shaders, the grain, the dither |
| Cadence | With *Hide the cadence hiccup at a scene change*: the picture copied out of the back buffer and measured for a scene change, every picture while a hiccup may come. Under it, *VFG*, *OccFGv3* or *EchoFG* makes `one frame per hiccup` (*Otherwise, an interpolated frame (VFG, else OccFGv3)*): VFG with its model, the others with the reason it is not VFG's, or OccFGv3's, where there is one: `no VFG compatible GPU`, `VFG runtime not detected`, `VFG too slow`, `VFG error -5`, `OccFGv3 too slow`; VFG's with how many it failed on, if any. VFG's time is a low one of its last nine, the others' the median of their last nine on the GPU, each brought to the GPU's clock of the moment; in brackets, since it is made every few seconds and not for every picture. A driver leaves a GPU that is a third busy at a fraction of its clock, so that the same frame may read 5 ms and 20 from one moment to the next. OccFGv3's also follows the picture, having motions to choose between only where those around a point disagree: 3.8 ms on one shot at 4K and 4.1 on another. The motion it stands on, where it is measured on the pair, is on the *Motion* step; the two together decide whether one is made |
| Frame gen | With *Frame generation*: who makes the pictures -- VFG and its model, with the one left as too slow for this GPU; OccFGv3 or EchoFG, with why it is not the one before; *RIFE, else EchoFG* or *OccFGv3 + RIFE*, and under it a line *RIFE*: what it runs on, and of the pictures to make how many it made in time --, the rate held, *every refresh* without a target or on a screen that has no mode for it, and in brackets what one picture made costs the GPU; their motion is on the *Motion* step, and EchoFG's time here is the picture alone. Under it, how many were made, and how many shown as the drawn picture nearer them, at a cut (`at cuts`) or for want of time (`too late`); *VFG*, the frames it failed on and who made them, only where there are any; and *screen*, the display mode the player asked for and was given the target's rate instead of. Where the film is on the screen against its time is *On screen*'s. On a screen no faster than the film, *nothing to make* and the two rates; `off` and why, where *NVIDIA VFG* is chosen and does not run, or where the last of them was too slow (`off (EchoFG too slow)`) |

Each time is the mean of the last 32 pictures, measured on the GPU with timestamps read back
later, never waited for, and only while the statistics are shown. A step whose text does not
fit before its time goes on under it, so that the column stays where it is. A time in brackets is
not in the total: a frame made for a hiccup, a picture of the frame generation's. With the frame
generation, **Total** says what the drawn picture costs and what the pictures made in a frame's
time cost besides -- `7.9 drawn + 1.5 x 9.5 made, of 41.7 ms`, and 22.2 in the
column: those are most of what the GPU does then. The motion EchoFG's pictures stand on is
measured once a picture of the film, and is in the drawn picture's part with the *Motion* step;
each made picture is counted at what the picture alone costs, the first of an interval's, an upper
bound. What the frame generation reckons with is the two together. Otherwise it adds them up
against how long a picture lasts: the first thing to look at when pictures come late. A chain
whose total comes near the frame has no room left.

Under the total, unnumbered, **HDR** says what becomes of HDR: passthrough, tone mapping or
conversion to SDR, and RTX Video HDR, with the display's peak and the film's. It is not a pass of its own and has no time: passthrough
computes nothing, RTX Video HDR is in the processor's time, and a tone mapping or a conversion
to SDR is in Finish's. **HDR measured** follows it while the peak is measured (*Measured peak*,
or the *Measured* method of the conversion to SDR): the brightest of the last picture measured
and the peak the curve was given, smoothed over the window. The GPU measures the picture just
before the correction or the tone mapping reads it, so that time is in Finish's too.
**HDR curve** gives the curve's preset and strength and the values they come to on this
display, and the peak the HDR10 metadata now says where a cap lowered it; `changes nothing
here` where the picture leaves in SDR. Its time is in Finish's, which names it (see *The HDR
curve*). **NVIDIA app**, **RTX HDR set** and **RTX HDR out** say what the NVIDIA app has the driver do
with RTX Video and what the driver wrote (see *What the driver is set to, and what it writes*).

**The timing**, in the order it happens to a picture. Its figures change with every picture,
so each keeps its width -- the offsets to a tenth of a millisecond -- and a line does not move
as they change:

- *Clock*: whose clock every picture is scheduled against, normally the audio renderer's.
- *Render ahead* (see *Render ahead*): how early a sample is asked for, how long a picture then
  takes from its sample to the GPU being done with it (the mean and the slowest of the last 32,
  CPU and waits included, so above the total).
- *CPU (ms)*: the last picture on the render thread. *copy* hands the sample to the GPU,
  *draw* issues every step, DLSS 5 NR's included, which it no longer waits for (it did
  until the two devices waited for each other on the GPU), *wait* is the wait for the moment to
  present -- a refresh chosen in advance, a vertical blank, the picture's time -- and
  *Present* the call itself. The wait was once counted as Present.
- *Swap chain* and *Frame sync*: the swap effect, its format and how many buffers it has, with what
  it was made again for under it, and what decides when each picture is presented.
- *Sync offset* and *On screen*: the refresh chosen for the picture, and where DXGI saw it go.
  Once the second is known the first is left out: it says nothing the second does not. See *A
  film at the screen's own rate* and *A refresh chosen
  for every picture*. *Video delay* follows them when one is set.
- *Hiccups*, with the hiccup hidden on scene changes: `none at this frame rate` where the film owes the
  screen none, or how each ended. A hiccup is a refresh more, not a picture
  lost: a 23.976 fps film on a 60Hz screen has to give one of its pictures a refresh more every
  8.3 s or so to stay with the sound. The line says how each ended: on a scene change, where it
  does not show; covered by an interpolated frame, made between the two pictures for that
  refresh; or `visible`, no scene change having come in time and no interpolated frame being
  had, so the picture before stayed on the screen a refresh more, which a nearly still shot
  hides. In brackets, how many of the visible ones had an interpolated frame that the GPU had
  not finished by its refresh: shown, it would have come a refresh late and made it worse, so it
  was left out (`too late`). The others had no time to be made at all. With *Otherwise, show
  an interpolated frame* unticked there are no interpolated ones:
  `Hiccups : 9 on scene changes, 1 interpolated, 1 visible`. With the frame generation making
  pictures, how many of them it interpolated, none of them ever visible (*A film that does not
  fit the screen's rate*).
- *Frames*: the samples received, those left undrawn -- for coming too late, or a deinterlaced
  film's second fields --, and the pictures that failed; *turns lost*
  and *turns late* when a picture's turn in the renderer was taken away or came late, the
  last late one's details on the line under.

Every count starts over as the film starts, or starts again after a pause or a seek: until 3.8.1
*Frames* alone did, and eleven hiccups stood over 85 pictures.

The sync offset graph, bottom right, draws the *Sync offset* of the last pictures. With a
refresh chosen for each picture it draws instead where DXGI says the last picture shown really
was, the *On screen* figure: the plan cannot show a picture the compositor took a refresh late,
and that is the one thing worth seeing there. The green block along the bottom of the
statistics moves a pixel for every picture drawn.

### Source, audio and hardware (OSD Plus)

Three seconds after the statistics first come up, they also say what the film is made of and
what the machine is doing. This is **OSD Plus**, by **rampageX** (`github.com/rampageX/MPCVR-Plus`),
taken into MPCVR-Plus with his thanks. Labels are white and each section's values have a colour
of their own, kept at the *Subtitle and OSD brightness* over an HDR picture.

The whole of the statistics goes out in six calls at most, the labels in one and each section's
values in one, with spaces where the rest is: every printable ASCII character of Consolas
advances as a space does. Two calls a line made 64 to 70 a picture, each setting the pipeline
again. A film in the bench, statistics shown, two runs of each alternated: the render
thread's drawing a picture went from a median of 0.74 and 0.76 ms to 0.70 and 0.71 without DLSS,
and from 2.04 to 2.00 with DLSS 5 NR and DLSS SR, about half of what OSD Plus had added. A label
with any other character keeps a call of its own for its value. `osd_draw_test` (see
*Diagnostic tools*) requires the same pixels both ways.

The lines OSD Plus adds, a film through LAV in the bench
(`playback_test --file <film> --stats 1`):

    Codec         : AV01
    Video bitrate : avg 2.29 Mb/s, current 1.44 Mb/s
    File avg      : 3.02 Mb/s (whole file)
    -- Audio -----------------------------------------------------------------------
    Audio input   : Opus, 48000 Hz, 6 ch, 32-bit, 211 kb/s
    Audio decoded : Float PCM, 48000 Hz, 6 ch, 32-bit, 9216 kb/s
    Audio render  : Float PCM, 48000 Hz, 6 ch, 32-bit, 9216 kb/s
    -- Hardware --------------------------------------------------------------------
    CPU           : 4.9% total, 4.0% player
    GPU           : 22.8%, decode 0.0%
    VRAM / DRAM   : 462 MiB / 216 MiB (player only)

- *Codec* is the coded format the decoder reads, and *Video bitrate* the video stream's own,
  as the splitter counts it, or as the stream declares it where the splitter does not say.
  *File avg* is the file's size over its length, every stream and the container in it, for a
  file on a local disk only. *Source info* says why one of them is missing.
- *Audio* follows the sound actually heard, from the decoder's input to the audio renderer's,
  across a change of track with MPC-BE's audio switcher; where several inputs are connected and
  none says which one plays, it does not guess. A depth the stream does not declare stays N/A.
- *Hardware* is sampled once a second on a thread of its own: the CPU, the player's share of it,
  the busiest engine of the GPU the picture is rendered on and its video decoder, and the memory
  the player uses, its own and no other program's. *VRAM* is what it holds in the GPU's memory,
  as DXGI counts it. *DRAM* is its private working set, the figure of Task Manager's *Memory*
  column: the pages in RAM that are the player's alone, without the DLLs it shares with other
  programs and without what Windows has paged out. In the bench it read 216 and 397 MiB where
  Windows' own counter of the same (`Win32_PerfFormattedData_PerfProc_Process`) read 215-216
  and 395-396, without DLSS and with DLSS 5 NR and DLSS SR. A Windows that does not give that
  figure shows N/A. The sampling pauses while the statistics are hidden, and starts again three
  seconds after a new film, so that opening one is not slowed by it.

---

## Known limitations

**Some shimmer remains.** With Optical Flow about 1.1× the input's flicker is left on moving
content. Lowering **Local tone** and **Detail** still helps, which is why they default
low.

**Where Optical Flow is unsure** — large flat or dark areas, occlusions, transparency — trust
falls and those pixels get the network's output for that picture alone. The clamp keeps any
mistake within the local range of the effect.

**Memory.** ~500 MB of VRAM at 1080p for DLSS, more at higher resolutions, plus a 159 MB
module resident while the session is up. The stabilizer adds about 62 MB at 1080p and 242 MB
at 2160p, plus what the Optical Flow engine allocates.

**Cost.** Two CPU stalls per frame for the cross-device synchronisation, plus the network
itself and the stabilizer. Fine for video framerates; this is not a low-latency design. Render
ahead keeps pictures on time as long as a picture takes less than about a frame.

**With RTX Video Super Resolution or DLSS SR on an NVIDIA card, turn on Windows'
hardware-accelerated GPU scheduling** (Settings, System, Display, Graphics, the default
graphics settings; it takes a restart). Without it a picture is shown twice now and then and
the next one never, a jolt the sync offset graph shows as a spike. NVIDIA's display service
(`NVDisplay.Container.exe`) has a thread, started in `_nvtopps.dll`, that wakes about once a
second and works some 3 ms. While an AI upscaler runs it works 10 to 50 ms now and then, and
for as long the driver reports no GPU work done and Windows' scheduler sends none: the
compositor's flip waits behind it, and one that goes more than about 40 ms after the vertical
blank loses the refresh. Every hold-up fell on that thread's period, 1.006 s; without an AI
upscaler its turns never passed 3.5 ms and nothing was held up. Hardware decoding, the
statistics and the film's cuts had nothing to do with it. A film from 15:27 to 21:27 at
23.976Hz in MPC-HC 2.8.4, 4K HDR, the video processor resizing with RTX Video Super
Resolution and RTX Video HDR, RTX 4060 (driver 32.0.16.1742), traced with ETW (xperf: the GPU
scheduler, the compositor, DXGI, thread switches) beside the pacing trace:

| GPU scheduling | GPU held up 8 ms or more | the compositor's flip, after the blank | pictures shown twice |
|---|---|---|---|
| hardware-accelerated off, 7 runs of 6.5 min | 5 to 11 a run (none in one), up to 41 ms | median 8 ms; at worst 32 to 41 ms in six runs | 4 in all, 0 to 2 a run |
| **hardware-accelerated on**, 2 runs of 6.5 min | **none** | **median 1.5 ms, at worst 5.3** | **none** |

NVIDIA's thread was just as slow with the scheduling on, up to 49.9 ms; it no longer holds the
GPU up. Going round the compositor is no way out: with RTX Video Super Resolution Windows
composes every picture of the swap chain whatever its window, where without it the same swap
chain goes on an overlay plane of its own, and the hold-up stops the whole GPU anyway.

**Settings change while the film plays.** They all take effect on the picture that follows,
with no restart: the formats the processor may take, RTX Video HDR, Super Resolution, the
chroma of the list and the box that moves it. One case used to freeze the picture with the
sound still running -- anything that stopped HDR output, RTX Video HDR unticked first among
them -- and it was not what it looked like: HDR output needs the modern presentation model,
*Swap effect: Discard* asks for the older one, and Windows never takes a window back to it.
The swap chain then presented every picture, in time and without error, while the screen kept
the last one. A window that has carried the flip model now keeps it, which shows everything
the old model showed. `playback_test --toggle` watches the desktop itself for exactly this.

---

## Diagnostic tools

`tools/dlssnr_probe/` holds four programs; `build.cmd` builds them.

**`dlssnr_probe.exe`** — talks to the snippet directly and reports what it says about
itself: caller validation, the parameter vtable layout, `GetFeatureRequirements`, which
NVAPI entry points it resolves and which the driver refuses, and a full D3D12
create/evaluate cycle. Useful on a new GPU, a new driver or a different DLL build.

```
dlssnr_probe.exe                 report only, nothing altered
dlssnr_probe.exe --spoof-auto    report the architecture the DLL asks for
dlssnr_probe.exe --spoof 1B0     report a specific architecture id
```

**`dlssnr_harness.exe`** — compiles `Source/DLSS/DlssNR.cpp` and the renderer's own
`Tex2D_t` against a real D3D11 device and runs 300 frames with toggles, resolution changes
and preset changes, then a teardown with work in flight. Not a mock: it is the filter's
code. Run it before putting a build in a player.

```
dlssnr_harness.exe --frames 300
```

It should end with `0 check(s) failed`.

Its temporal suites measure the network on sequences whose true motion is known, and write
their tables next to the program. Run them from `tools/dlssnr_probe`: the reference passes
compile the shaders from `Shaders/d3d11`, and `build.cmd` also embeds them the way the filter
does, so the filter's own classes (`DlssOpticalFlow.cpp`, `DlssStabilizer.cpp`,
`DlssCompose.cpp`) run unchanged.

```
dlssnr_harness.exe --temporal     motion vector conventions, depth, history
dlssnr_harness.exe --tmask        ControlMask values on still and moving content
dlssnr_harness.exe --toracle      a perfect motion map as the mask
dlssnr_harness.exe --teffect      how much of the effect each ControlMask value leaves
dlssnr_harness.exe --tflow        NVIDIA Optical Flow: direction, units, accuracy, timings
dlssnr_harness.exe --tstab        the post-DLSS stabilizer variants on real pictures, and the vectors the network
                                  is given: the shimmer, a moving object itself and the trail it leaves
dlssnr_harness.exe --tstabport    the filter's stabilizer class against those passes, redraws included
dlssnr_harness.exe --tstabsharp   the stabilizer's history read by a bilinear or by Catmull-Rom, on the network's own output (--clip <in.yuv> <w> <h> <first> <n>: on a film)
dlssnr_harness.exe --tstabbench   what the stabilizer costs at 1080p and 2160p, at each Optical Flow divider,
                                  with the network's cleaned vectors and without
dlssnr_harness.exe --tnrscale     DLSS 5 NR at a working size: each way of carrying its change back, and the cost
                                  (--nrflow N: the stabilizer's Optical Flow at N working pixels per flow pixel, 1.5 for 2/3)
dlssnr_harness.exe --tpipeline    the whole DLSS chain as the renderer runs it: CPU and GPU time per stage
dlssnr_harness.exe --tsr          DLSS Super Resolution: bring-up, presets, scales, costs, NR next to it
dlssnr_harness.exe --tsrq         DLSS SR against the resize shaders on moving film frames
dlssnr_harness.exe --tsrstill     DLSS SR on still, grained pictures: shimmer, grain along the edges, moving subjects
dlssnr_harness.exe --tsrport      DLSS SR's vectors from the filter against the same made on the CPU, and their GPU time
dlssnr_harness.exe --tsrclip <dir> DLSS SR on a real film's frames: the shimmer of what holds still once the film's
                                  own motion is taken out, for each way of making the vectors and each preset
                                  (--tsrclipnr: through DLSS 5 NR first; --tsrclipwhich now,rob,...: those rows;
                                  --tsrcrops: a crop of every frame, to look at; --tsrclipscale 1: the DLAA,
                                  the frames kept at their size)
dlssnr_harness.exe --tdlaa        the DLAA as a picture cleaner on grained film: a camera over a 4K frame (still,
                                  weave, pans, a zoom, an object), grained as the four grained films the grain
                                  was read off are, with exact, no, raw and cleaned vectors and each preset;
                                  then the DLAA before the scaling against after it, and DLSS SR, at the
                                  screen's size, and what each costs (--tdlaapart a|b: one part; --srrefs N)
dlssnr_harness.exe --tsrcut <dir> DLSS SR across a film's cuts: the dark trail a bright shot kept of a darker one,
                                  with the cut detection, without it, and against a reset of DLSS on the cut, and
                                  the pictures the detection called a cut against the clip's own
                                  (--tsrcutnr: DLSS 5 NR and its stabilizer instead; --tsrcrops: the crops)
dlssnr_harness.exe --tautomask <dir> DLSS 5 NR with and without its auto mask on a film's frames: where the two
                                  differ, by kind of pixel, with maps of the difference (--skin N: skin detail x100)
dlssnr_harness.exe --tcutscan <film> the cut detection alone over minutes of a film, decoded by ffmpeg: its four
                                  measures on every picture, with ffmpeg's own scene score beside them
                                  (--cutfrom <s> --cutfor <s>: the stretch, 300 s by default)
dlssnr_harness.exe --tcadence     the cadence slips' schedule against a simulated screen: 23.976, 29.97
                                  and 59.94 at 60Hz with cuts every 4 s, every 29 s and none, 24, 25
                                  and 30 left alone, a film at the screen's own rate drifting both ways,
                                  a made picture too long for a 2 put on a 3, DXGI's refresh count
                                  losing refreshes against its times; the frame generation's, at the
                                  screen's rate, at a target's, and the film's pictures 2, 3 and 4 times over
dlssnr_harness.exe --tcadencecut <film>   the cadence slips' own cut detector over a stretch of a film,
                                  beside ffmpeg's scene score (--cutfrom, --cutfor; --hdr: as PQ)
dlssnr_harness.exe --tcadencemade the picture made for a slip: EchoStorm's own synthesis and the
                                  filter's Direct3D 11 port on the same pair, to the byte, in cells
                                  of 2 and of 4 (with EchoStorm's code in external\framegen\echostorm);
                                  four pictures of one pair from the pair's passes kept, against the
                                  same made from nothing, to the byte, straight and through the frame
                                  maker; and what each part costs
dlssnr_harness.exe --techoperf    EchoFG on the GPU pass by pass, the port against EchoStorm's own
                                  Direct3D 12 code run in turn with it, and the other ways it can be
                                  run (cells of 1, 2, 4; the motion at a quarter and at the full size),
                                  each with its picture against the one truly between the two
                                  (--techotriplet <prefix> [--hdr]: <prefix>_1.png .. _3.png, three
                                  pictures of a film in a row, the second the one to make)
dlssnr_harness.exe --tupscale     the resize shaders and the mpv prescalers on film frames
dlssnr_harness.exe --tupscalecost what EfRLFN costs at film sizes
dlssnr_harness.exe --tchroma      the chroma upsamplers on 4:2:0 made from film frames
dlssnr_harness.exe --tmpvport     the filter's prescaler runner against the harness's
                                  (ArtCNN included: it is the one made of compute passes)
```

One suite a call: the harness refuses two named together and says so, where it used to run
the first and leave the others out without a word. `--tframes N` sets the frames per run;
`--tstrong` uses the strongest network settings;
`--timage <file>` picks the photo for `--teffect`, `--tflow` and `--tstab` (a Windows 11
wallpaper by default), and the 4K film frame for `--tnrscale` (`upscale_refs\4K1.png`).
`--nonr` skips the DLSS 5 NR session for the suites that do not need it, `--srdll <path>`
points at `nvngx_dlss.dll`, and `--srrefs N` limits `--tsrq`,
`--tsrstill` and `--tsrport` to the first N references. `--tupscale`, `--tchroma`,
`--tmpvport` and the three DLSS SR suites read 4K film frames from
`tools/dlssnr_probe/upscale_refs/`. `--tupscale` also runs the mpv shaders it finds
translated under `tools/dlssnr_probe/upscalers/hlsl/` (`Shaders/mpv/mpv_shaders.py` puts them
there); the three the filter embeds need nothing but the build.

`--tsrclip` takes a folder of a film's frames as ffmpeg extracts them (`fNNNN.png`), and the
film's own motion from frame to frame, `motion.txt`, which `python clip_motion.py <folder>`
writes beside them: neither is in the repository. A film weaves, the whole picture moving by a
fraction of a pixel from one frame to the next, and a still wall can only be judged once that
motion is taken out.

`python clip_shots.py <film>` finds a film's shots and says how each moves -- still, weave, pan,
zoom, a subject moving on its own -- which is how the passages these suites measure on are
chosen.

`--tsrcut` takes the same kind of folder, a few seconds around a cut, and finds the cuts in it
itself. `--tcutscan` needs `ffmpeg` and `ffprobe` on the path, and writes `cutscan_<film>.csv`,
a line a picture.

A neural upscaler, EfRLFN, was measured too and not integrated: 922 ms per 1080p frame on the
RTX 3050 with DirectML (`--tupscalecost`), and no better than Catmull-Rom or Lanczos on clean
film frames (`--tupscale`).

**`vp_rebuild_test.exe`** — checks that rebuilding the hardware video processor keeps the
picture, which is what used to show a green frame when DLSS was toggled while paused.

**`shader444_test.exe`** — compiles the chroma pass the filter generates for the chroma
replacement, for each source format and each chroma method, since a compute shader has rules a
pixel shader has not. One that does not compile leaves the picture to the video processor
without a word, so nothing on screen says it happened.

**`osd_audio_test.exe` and `osd_draw_test.exe`** — the statistics' own checks. The first takes
rampageX's cases for which audio input the statistics follow and the bit depth they show. The
second draws the statistics with the filter's own font and `COsdPlusText`, in one call a colour,
and the way they were drawn before, two calls a line, at eleven font sizes from 14 to 48 points,
on 8-bit, 10-bit and half-float pictures, in SDR and in PQ at the three OSD brightnesses, with
characters outside ASCII and a line longer than the font draws in one go: it requires the same
bytes every time, and that every printable ASCII character advances as a space does, which is
what the one call a colour stands on.

**`vp444_probe.exe`** — asks the driver, through the renderer's own `CD3D11VP`, what the
video processor really does with each input format: which it takes, how its conversion
compares, and how much enabling Super Resolution, RTX Video HDR or deinterlacing changes the
picture, for 4:2:0 and 4:4:4 alike. `--film` runs it on film frames, `--pack` checks the
packing into AYUV and Y410 is exact, `--views` which bind flags still make an input view, and
`--hdrconv` which conversions the processor declares. `--after` is the processor's second
turn, after DLSS 5 NR: a picture written back from R'G'B' by the filter's own shaders, in P010
and in Y410, SDR and PQ -- whether the processor takes it, how exact the trip is, whether
Super Resolution acts on it, and what a second trip costs a film frame. `--native [png]` is
Super Resolution with nothing to enlarge, on a processor of its own that asks for it without
upstream's size check: at what sizes the driver acts, what it changes, whether it takes out
what a codec left, and what it costs. `--place` is where the processor puts a chroma sample of a 4:2:0
picture, format by format, and whether what the filter does about it brings a patch of colour back to its
place; `--kernel` after it shows how each sample is spread. The numbers quoted in the chroma section above
come from it.

**The pacing trace, and `pacing_report.py`** — what became of every picture on its way to the
screen, in any player. Set the environment variable `MPCVR_PACING_TRACE` to a file name before
the player starts and the renderer writes a line a picture there, a thousand pictures at a
time as the film plays -- forty seconds of a 24 fps film, so that a long session can be read
while it goes on -- and the rest when the player closes: when the sample arrived, was drawn
and presented, what the reference clock said, the refresh it was meant for, and DXGI's account
of the swap chain before and after the call. Nothing is written, and nothing is kept, without
the variable.

```
set MPCVR_PACING_TRACE=C:\temp\pacing.csv
mpc-hc64.exe film.mkv
python pacing_report.py C:\temp\pacing.csv [--skip 3] [--rows 40] [--plot]
```

The report says, for each stretch between two seeks: how the pictures went on the screen -- put
together with the desktop, on a plane of their own, flipped -- and when that changed; the screen's
real period and the clock's rate against the performance counter; on which refresh each picture was shown and how many
were shown a refresh too long or not at all, with the times; how long after its own time each
reached the screen; where in a refresh `Present` was called, how long after the moment chosen for
it, and how long it took to return; and how many pictures were presented and never seen.
Every figure in *A refresh chosen for every picture* comes from it.

The same line says whether DLSS 5 NR and DLSS Super Resolution really ran on the picture,
which motion the stabilizer had, and where DLSS 5 NR's time went: the render thread waiting
for the network of the picture before, recording, and the network's own time on the GPU,
the picture before's. A note is written whenever what the two sessions say of themselves
changes. `pacing_report.py trace.csv --dlss` reads only that (playback_test --only 4, 1080p
to 4K):

```
  # dlss: NR on (ready 1920x1080 preset 0; stabilizer: Optical Flow 960x540) SR on (ready 1920x1080 -> 3840x2160, Performance, preset M)
      0.0 s to    18.3 s, film at      0.0 s:   428 picture(s), NR on   425 (flow 425, detector 0, vectors 425), SR on   425, enlarged by the processor     0, not shown 3, longest wait 722 ms
            drawing 1.9 ms (median), 77.6 at most; of which DLSS 5 NR waited 0.0 ms for the picture before, recorded for 0.5, and ran 14.2 on the GPU
```

A trace written before the two devices waited for each other on the GPU holds, in the same
columns, the render thread's waits for the input and for the GPU.

`pacing_report.py trace.csv --cuts` lists the pictures DLSS SR's cut detection called a cut, at
their time in the stream (from the last seek), and the ten that came closest without being
called: the detection's measures are read back from the GPU a few pictures later, never waited
for, and written on the line of the picture they belong to.

`pacing_report.py trace.csv --peak` follows the HDR peak measurement across the cuts the cadence
slips' detector found (*Following the peak*): each picture's own peak, the peak the curve was
given and how many pictures the window held, read back the same way, a few pictures later.

A session that stops by itself shows there as pictures DLSS no longer ran on under a note
that still asks for it, and nowhere else: the film goes on playing. To see what the renderer
does about it, `MPCVR_DLSSNR_FAIL_AT=100` in the player's environment makes every hundredth
evaluation of DLSS 5 NR give up (see *An evaluation that fails*).

The first note of a trace is the swap chain: its size, how many buffers it has and whether it
is exclusive. `MPCVR_SWAPCHAIN_BUFFERS=n` forces that count (see *A refresh chosen for every
picture*), `MPCVR_PRESENT_INTERVAL=1` has a picture wait for the one before it, and
`MPCVR_GPU_STALL=<pictures>,<copies>` holds the GPU up every so many pictures (*A refresh the system
misses*, there). `MPCVR_SWAPCHAIN_RENEW=0` leaves flips the system holds back as they are, with a note
each time the swap chain would have been renewed (see *A swap chain that starts skipping
flips*), for as long as the system's own tools need them to last, and `MPCVR_FLIP_HOLD=<pictures>`
holds one back every so many pictures until it has been renewed: 24 or 25 at 23.976Hz is what the
system does there, without the half hour it takes to come to it. `MPCVR_VFG_TEST=86` has the filter take
the GPU for an RTX 30 (its compute capability, 8.6) that NVIDIA VFG runs on all the same, `86,fail` for
one that refuses it, and `fail` has VFG's model refused on the GPU as it is; `miss8` has it fail on one
frame in eight, `miss1` on every one (`86,miss8`, both). `MPCVR_DWM_KEEPALIVE=0`
leaves DWM to compose when it likes in a window (see *Why the times went astray*).

With the hiccup hidden on scene changes, a picture's flags say whether it was a slip taken on a cut, a forced
one, or a picture made for one (written on a line of its own, at its own time between the two),
and whether the slips' detector called it a cut; its cut columns hold that detector's measures
when DLSS Super Resolution's own does not run. `pacing_report.py` counts the slips of a 3:2
cadence and how each was taken. `MPCVR_CADENCE_NOCUT=1` traces what the detector says and takes
no slip on it, so that every slip is forced and, with *Otherwise, an interpolated frame (VFG, else OccFGv3)*,
covered by one;
`MPCVR_CADENCE_DUMP=<folder>` keeps the first six made pictures (see *Cadence slips*).

Each line also has, since 2.5: when the GPU was seen done with the picture while it waited for
its `Present` (0 when it was not done by then), the picture's stamp and the time the schedule
went by (see *What the screen shows*), the GPU time of the video processor's turn and of every
step together while the statistics show (−1 otherwise), and in its flags how DXGI put the last
picture shown on the screen: composed with the desktop, from an overlay plane, or flipped
straight.

**`cadence_watch.exe` and `cadence_report.py`** — what the screen showed, image by image, in any
player and with any renderer, upstream's included. The watch takes every image Windows puts on
the screen through the desktop duplication, with the time it went there, and writes for each a
signature of the film's picture in 64 small tiles (away from the statistics and the subtitles)
and where the statistics' green block is, which moves a pixel for every picture drawn. Times are
on the performance counter, as in the pacing trace, so the two files line up to the
microsecond.

```
cadence_watch.exe --out C:\temp\screen.csv --seconds 120 [--delay 8] [--shot C:\temp\osd.bmp [--shotrect l,t,r,b]]
python cadence_report.py C:\temp\screen.csv [--hz 23.976] [--fps 23.976] [--list 40]
```

The report gives the screen's measured rate, on how many refreshes each new picture of the film
stayed, and each fault with its time and how long after a cut it came: a picture held longer or
shorter than the film's rate on that screen allows, two held alike in a 3:2 cadence (a break),
a picture that is the one before again, or the one before that (a single-frame flash in the
film does that too), and the green block moving other than one pixel. `--shot` keeps a picture
of the statistics as the watch starts; with `--shotrect`, the part of the screen it names in
fractions of it, at its own size: the statistics' graph at the bottom right of a window, say. The duplication is work for the compositor: it doubled
the rare refreshes the compositor missed at 23.976Hz.

**`freeze_dump.exe`** — run against a player that hangs (by name, by process id, or with no
argument at all), it asks Windows what every thread is waiting for, names any cycle as the
deadlock it is, and walks each stack with the filter's own names, from the pdb beside its .ax.
It reads and changes nothing, and writes `freeze_dump.txt` beside itself.

**`playback_test.exe`** — plays a synthetic film through the built x64 filter
(`_bin\Filter_x64\MpcVideoRenderer64.ax`) in a DirectShow graph, in a window, on the system
clock: DLSS off, DLSS SR, and DLSS 5 NR with SR, render ahead off and on. It reads the filter's
statistics ten times a second and reports the Sync offset, skipped and late pictures, and how
long pause, run and stop take; it fails when a state change takes more than a second. The
settings go to the filter for the run only, nothing is saved.

With `--scalers` it plays a still NV12 picture through the shader video processor with each
Upscaling and Chroma upsampling method in turn, reports what the statistics say they did and
cost, saves each displayed picture as `scalers_<n>.bmp` and compares them with the Catmull-Rom
one — a wrong pass shows up as a large difference. It also saves the same picture with the
statistics drawn over it, as `scalers_<n>_stats.bmp`, which is how the overlay's box is checked.
`--vp` leaves the hardware video processor the formats it is set for, to see it convert.

`--mainpage` shows the settings page of the built filter for a few seconds and saves it as
`proppage.bmp`, without a player; `--section N` opens one of the ten tabs, and with no
`--section` the page says which tab it came back to on its own; `--click <id>` then clicks one control and saves
the page again as `proppage_clicked.bmp`, which is how the greying is checked. `--mainpage`
also prints the *Chroma upsampling* and *Upscaling* lists as the page really built them, each
entry with the number it carries and which one is selected: a picture says nothing about that,
and the order of those lists is the point of them. `--chroma` plays one picture, a 4K film
frame halved, as 4:2:0 and as 4:4:4 at its own size, and measures what each chroma upsampler
rebuilds against the 4:4:4 one — every method the list offers, and each of them again through
the video processor with the chroma replacement on, which is where a chroma pass that
leaves a render target behind shows up as a colour cast. The hardware processor's own chroma
comes out between Nearest and Bilinear, 1.5 dB under Catmull-Rom along luma edges.

`--toggle` changes one setting at a time while the film plays, from the thread that owns the
window as the player does, and checks three things: that the call comes back, that the
renderer goes on drawing, and that **the screen itself keeps moving**. The last one is not the
same as the others: a swap chain can present picture after picture, in time and without error,
into a window the desktop no longer updates, and nothing inside the filter can see it. The
suite watches the desktop through the duplication API, which shows what Windows really
composes. A call that does not come back in time prints every thread's stack and what each is
waiting for. `--gpu` sends the pictures as D3D11 textures, the way a hardware decoder does,
which makes the renderer run on the decoder's device; `--hdr` asks for HDR passthrough, which
only means something while the desktop is already in HDR, and never switches the display
itself; `--switch` walks the video processor's own extras -- RTX Video HDR, Super Resolution --
as the chroma moves to the shaders and back; `--hdroff --file <HDR chart>` turns HDR output off
and on while an HDR picture plays and reads the screen each time against the state that unticking
and ticking *Convert to SDR* gives, which caught HDR output left in PQ for an SDR picture (meant
for a still chart: a grey window of a Calman set); `--file <path> [--seek <seconds>]` plays a real
film through LAV Splitter and LAV Video, the ones the installed player carries, with the sound
rendered silently so the graph is clocked as the player clocks it; the stills `--afternr` and
`--vpturns` compare are read paused at `--seek` once the graph says it is there, and a `seek`
line says what was done when it was not. The program
carries a Windows 10 manifest, without which the version helpers answer 6.2 and the pages grey
what the player would not; it turns HDR passthrough off for its runs in exchange, since the
filter may then switch the display's own HDR state, which is not what is being measured.

```
playback_test.exe [--seconds 20] [--size 800x450] [--window 1280x720] [--fps 23.976] [--only N]
playback_test.exe --scalers       each Upscaling and Chroma upsampling method (--vp: hardware)
playback_test.exe --greying       what the page greys, for every state the renderer can be in and each DLSS box
playback_test.exe --afternr --file <mkv> --seek 1740   who enlarges after DLSS 5 NR, on one still of a real film (--nrafter: the network after the upscaling)
playback_test.exe --vpturns --file <film> --rtxhdr 1 --hdrout 1   the shaders, the processor, the processor with Super Resolution: one still each, read off the desktop unclipped (vpturns_N.pfm)
playback_test.exe --file <film> --hdrtm 7 --measurepeak 1   HDR output: -1 off, 0 passthrough, 1..7 a tone mapping; --dovitm 0|6, --sdrtm 0..2, --tosdr, --prefdovi
playback_test.exe --file <film> --aftergrab   the same paused picture on the screen before and after GetCurrentImage (a player's Save image)
playback_test.exe --file <film> --hdrcurve N   the HDR curve with preset N (1..6): its step in the statistics, and the same paused picture off an HDR desktop with it and without it
playback_test.exe --file <film> --hdrtune   the curve tuned to the film as its key does it, then again measuring only: the places, the time, the film back on its picture and playing, the values in the filter and the registry, the same twice (the registry put back)
playback_test.exe --file <film> --hdrtunescan   the tune measuring only: each place's percentiles, key and peak, for hdr_tune_targets.py
playback_test.exe --file <film> --cancelat S | --playat S | --stopat S   the tune stopped by its key, by the player's Play, by its Stop with the graph let go at once (the tune's thread looked for after)
playback_test.exe --file <film> --bykey   the tune started by Ctrl+F9 pressed with SendInput, the window in front
playback_test.exe --file <film> --seektime N   N paused seeks over the film, exact and to the key frame, each timed
playback_test.exe --hz 30 --fps 30 --jolt   a film at the screen's own rate, and the queue it builds
playback_test.exe --presets     two presets saved, each recalled by its key while it plays
playback_test.exe --statskey    Ctrl+J, which the filter takes in a player that has not got it; copied as mpc-hc64.exe, it is left alone
playback_test.exe --rewindow    the video window made again from another thread, and whose it is
mpchc_drive.exe <mpc-hc64.exe> <film>   a real MPC-HC taken through the options; is the pointer hidden after?
mpchc_drive.exe --attach 40     watch a running MPC-HC: windows made or lost, pointer shown or hidden, each timed
dlssnr_harness.exe --tdownscale  what each downscaler keeps and what it lets fold back
dlssnr_harness.exe --tdownport   and that those shaders are the kernels they are written from
dlssnr_harness.exe --tdither     the dither before output: the final passes that ship against their sum, held still and
                                 moved, what rounding, the dither and ten-bit textures leave of a ramp, and what half
                                 floats cost at 4K (--study: pictures for CAMBI)
dlssnr_harness.exe --ttonemap    the measured peak HDR tone mapping follows, against libplacebo's, across cuts
dlssnr_harness.exe --thdrcurve   the HDR curve: the shader that ships against its sum, what it keeps, and the sum
                                 against Veyra's for every preset, strength and display peak
dlssnr_harness.exe --thdrtune    its tune: the measuring shader that ships against the CPU's bins, the percentiles
                                 against exact ones, and the sums on made-up films (left alone at the targets, the
                                 knee, the bounds, the curve monotonic, nothing turned back)
python hdr_tune_targets.py <log>...   the tune's targets and bands from --hdrtunescan reports of HDR masters, and
                                 where another film stands against them
dlssnr_harness.exe --tupscale|--tdownscale --mpvextra <dir>   more mpv shaders, translated by mpv_shaders.py, beside
                                 the ones measured: candidates kept out of upscalers\hlsl and of the battery
playback_test.exe --scalers --size 1920x1038 --window 2496x1349   every upscaler at a small ratio
playback_test.exe --sharpencal --file <film> --window 3200x1334 --vpscale 0 --calup 5   each sharpener's gain in detail against its strength, and its levels read back
playback_test.exe --scalers --size 3836x2160 --window 3840x2160 --small 5   the stand-in under 5 %
playback_test.exe --dlaa --size 1920x1080 --window 1920x1080   DLSS SR with nothing to enlarge
playback_test.exe --dlaaafter [--dlaaafternr]   the Picture cleaner after whoever resized, DLSS SR off; checks
                                  its step is there, after the Scaling step, gives way to DLSS SR,
                                  and keeps its order with DLSS 5 NR
playback_test.exe --dlaabefore [--dlaaafternr]  the same before the resizing: its step before the Scaling step,
                                  and its order with DLSS 5 NR before the resizing
playback_test.exe --mainpage 10 --hover 1042   the tip that comes up on a control, greyed or not
playback_test.exe --mainpage 10   the settings page for 10 s, --click <id> clicks one control
playback_test.exe --mainpage 10 --section 4   on one of the seven tabs; --apply presses Apply
playback_test.exe --frame 10      the page in a real property frame, as a player puts it up
playback_test.exe --frame 10 --themed   and with a player painting its controls over it
playback_test.exe --chroma <png>  each chroma upsampler, the hardware one included, against 4:4:4
playback_test.exe --chroma <png> --ewa   libplacebo's polar kernels instead, through the Jinc (EWA) entry
playback_test.exe --chroma <png> --size 1920x800 --upscale [--ewa]   the same enlarged to twice the size, against the 4K original too
playback_test.exe --chroma10 <png> the same in 10 bits: P010 against Y410 (--interlaced: who converts)
playback_test.exe --rotate <png> --size 1280x720 --offdesktop   the picture turned by 90, 180 and 270 degrees through each path, against itself (--rotate10: P010; --only N: one path; --verbose: the pictures saved)
playback_test.exe --clean <png>   the picture coded as MPEG-2 intra blocks, deblocked by each path (--clean10: P010)
playback_test.exe --file <film> --deblock 3 --deband 2   a real film with the artifact removal at those levels (--spp, --neural, --ongrid: SPP, Neural Deblock, Grid Deblock)
dlssnr_harness.exe --tgrain       the grain over the cleaning: its levels, nothing where nothing was cleaned, where it falls, what it costs
dlssnr_harness.exe --tclean       the four deblockings and the debanding at their five levels, their shaders against the references, an undamaged picture to the bit
dlssnr_harness.exe --tclean --study   the comparison the methods were chosen on (--ladder, --cost, --withnr: parts of it)
dlssnr_harness.exe --tclean --netfilm <in.yuv> <w> <h> <level> <out.yuv>   a clip through the network, 8 bits in, 10 out
dlssnr_harness.exe --tclean --files <clips.bin>   every method on clips.py's real clips; --net <x.net>: another network than the filter's
python deblock_net\clips.py learn|judge|soft   the film clips the deblocking network learns on, and those that judge it (FFmpeg); soft: as television has them
python deblock_net\open_clips.py learn|judge   clips of films anyone may use, HDR10, skies and fades among them, through the graphics cards' encoders too; it reads a list of its own, open_sources.json
python deblock_net\train_gpu.py train|eval|film   the network's trainer, on the graphics card (PyTorch), and its scores on the clips above
deblock_net\train.exe            the same network's trainer, on the processor (train.cpp says how to build and call it); to_resource.py embeds what either makes
dlssnr_harness.exe --warp ...     any suite that takes no NVIDIA card, on Direct3D's software device: exactness checked while the card is busy
python clean_refs.py              real encodes and FFmpeg's filters on them, then --tclean --files clean_refs and --cambi
dlssnr_harness.exe --tlogo        six logos laid over a film, found, fitted and taken out; the shaders against the reference
dlssnr_harness.exe --tlogo --study   the comparison the hiding was made on, every logo through x264 too
dlssnr_harness.exe --tlogo --real --film <film>   the analysis on a real recording: logo_*.png of what it found and did
playback_test.exe --logo --file <film>   Find the logo pressed on a real film, through each path, then the list of logos kept tried; logo_*_hidden.bmp, _shown.bmp
playback_test.exe --toggle       each setting changed in full playback, as the player does
playback_test.exe --toggle --gpu --hdr --switch   as a hardware decoder feeds it, in HDR
playback_test.exe --toggle --file <mkv> --seek 1740   a real film, split and decoded
playback_test.exe --file <film> --cadence N   the cadence slips: 0 where they fall, 1 on a cut, 2 else made
playback_test.exe --file <film> --peakcuts 0|1   the measured peak starts over at a cut or not (pacing_report.py --peak)
playback_test.exe --nrscale 70 --nrscaleto 100   DLSS 5 NR's working size, and another taken while it plays; 0 is Auto
playback_test.exe --file <film> --framegen N --fgtarget N   the frame generation (0 off .. 3 EchoFG, 5 RIFE, 8 OccFGv3, 9 OccFGv3 + RIFE), the screen put at N Hz for it (2 to 4: so many times the film)
playback_test.exe --file <film> --framegen 2 --vfgquality N   NVIDIA VFG's model, 0 low .. 2 high (--hz N: the screen at N Hz for the run)
playback_test.exe --file <film> --framegen 3 --fgtarget 60 --playerhz N   N Hz asked for as a player does, the graph built: the mode the renderer gave, put back after
playback_test.exe --file <film> --motionsr N --motionnr N --motiondlaa N --motionmade N --flowdivider N   the motion vectors of each list, Optical Flow's resolution (--edgeaegishalf 0|1, --nrstab N: the stabilizer)
dlssnr_harness.exe --tfgmotion --fgvariants   Optical Flow run otherwise and the combined vectors, on the scenes and EchoFG on the film
dlssnr_harness.exe --tfggen --fggens echo,occ3 --fgpasses   OccFGv3 against EchoFG, and what each of its passes costs; --fgfilm <file> and
                                  --fgstretches first:count,..: raw 1920x1080 RGB frames in place of the bench's film; occ3rife
                                  among the generators: OccFGv3 with RIFE's motion
python tools\dlssnr_probe\occ_flow\to_hlsl.py [trained.pt]   OccFGv3's network written as the filter's shaders; windows.py, scenes.py and train.py
                                  beside it gather what it learns from and train it; windows.py rife and train.py --rife rules, for
                                  OccFGv3 + RIFE (dlssnr_harness --fgrifedump, RIFE's motion for many pairs)
dlssnr_harness.exe --tfggen --fggens echo,riferender   RIFE as the filter runs it, against EchoFG (--fgsize 2160, --fgstep 4): its
                                  runtime beside the harness (MPCVR_RIFE_DIR), its model in models\rife; on TensorRT
                                  for RTX where MPCVR_RIFE_TRT_DIR names its folder (MPCVR_RIFE_ENGINE=dml|trt forces one)
python rife_convert.py <vs-mlrt's rife_v4.26.onnx> rife_v4.26_fp16_flow.onnx --fp16 --flow   the filter's RIFE model
python tools\rife_folder.py       _bin\RIFE, the RIFE zip's folder: ONNX Runtime, DirectML, the C++ runtime, the model, the licences
playback_test.exe --filter <ax>   any of the above with another build of the x64 filter
playback_test.exe --chroma <png> --size 1280x720 --parity <folder> [--filter <ax>]   every choice that shows on a still picture, 117 of them, in a window off the desktop;
                                 python parity_compare.py <one folder> <the other's>: two builds set side by side, picture by picture
```

---

## Corrections

Earlier releases of this fork said things about the video processor that later measurements
disproved. They are listed here rather than quietly removed, because the tooltips and this
manual carried them for two versions and someone may remember them.

| It used to say | What is true |
|---|---|
| *RTX Video HDR (no tone mapping on 10-bit 4:2:0)* in the statistics, and the same claim in the tooltip and here | The driver tone maps a 10-bit 4:2:0 picture as well as any other: **36.7**, against 36.9 on 8-bit and 37.7 on 4:4:4. The 0.000 that started it was measured with the processor already told its input and output were PQ BT.2020, the one arrangement in which the extension does nothing. The statistic is gone and the star is unconditional |
| "tick *Replace VP chroma upsampling* as well and RTX Video HDR starts working on a 10-bit source" | It never needed the pre-pass. What it needed was for the renderer to keep the processor out of PQ passthrough on a 10-bit source, which is what upstream does and what 1.45 had undone |
| 8-bit 52.25 → 30.19, 10-bit 49.60 → 51.61, pre-pass → 30.22, given as the picture moving end to end | Void. They came from a bench whose `--file` never built the film's graph: every "film" run played its own 800x450 RGB32 pattern, which the renderer converts with shaders and which never brings the hardware processor in at all. Measured again on a real 10-bit film, the same configuration now moves 51.61 → **30.38**, the 8-bit signature |
| Super Resolution "is not requested" while the pre-pass is on | It is requested exactly as upstream requests it. The driver answers that it will and then leaves the 4:4:4 picture alone; the page greys the control and the scaling line says so, but nothing is taken away from the driver |
| *Use the video processor for resizing*, "which DLSS 5 NR and DLSS SR suspend on their own": the scaling lists came back live with DLSS 5 NR ticked, *Request Super Resolution* greyed, and the statistics read `D3D11 SuperResolution*` over a picture the shaders had enlarged | DLSS 5 NR takes the resizing from nobody. The processor was held at the source's size for it and never handed the picture afterwards, so the shaders enlarged whatever the box said -- and the driver's Super Resolution, still asked for, ran before the network at the picture's own size: **2.29** levels of change with nothing to enlarge, and 16 ms a picture at 1080p. The processor now enlarges what the network leaves, Super Resolution with it, and the lists grey as the box says. Only DLSS SR takes the resizing (*Who resizes while DLSS runs*) |

Two structural faults found with them, both this fork's own and both now fixed: a method of
ours sat in the middle of `IVideoRenderer` and a field of ours in the middle of `Settings_t`,
while the interface kept upstream's identifier -- so any caller built against upstream's
header reached `SetSettings` when it asked for `GetSettings`. See *Following upstream*.

---

## Following upstream

This fork branched at upstream's 0.10.7. It adds over a hundred files of its own while
changing fewer than forty of upstream's, and in those it deletes barely a hundred lines: it
adds, it almost never replaces, which is why a new upstream version merges cheaply. The
procedure, the inventory of what the fork adds and the traps already met are in
**[MERGING-UPSTREAM.md](MERGING-UPSTREAM.md)**. Any update starts with

    git fetch upstream
    python tools\upstream_check.py

which is read-only and reports what the merge will cost before anything is touched: the
upstream commits that reach this fork's code, a trial merge with the conflicts you will
really get, resource numbers used by both sides, and whether the generated shader files
will need regenerating.

---

## Licence and credits

MPC Video Renderer is by **Aleksoid1978** and contributors and is licensed **GPLv3**; see
`LICENSE.txt`. This fork is a derivative work and carries the same licence.

**OSD Plus**, the statistics' source, audio and hardware lines and their colours
(`Source/OsdPlus/`), is by **rampageX** (`github.com/rampageX/MPCVR-Plus`, GPLv3), taken from
his release 1.0.5 with thanks. The settings page's dark theme in MPC-BE
(`Source/SettingsPage/HostDialogTheme.h`) is his too, from his pull request #6.

Where the NVIDIA app keeps RTX Video's switches and sliders (`Source/NvidiaAppSettings.h`) was
learnt from **FrankyRenderer** by **mryx007** (`github.com/mryx007/FrankyRenderer`,
GPL-3.0-or-later), which reads them the same way.

The NGX ABI declarations in `Source/DLSS/NGXTypes.h` are hand-written from the publicly
documented shape of the interface. NVIDIA DLSS, NGX and the `nvngx_*` / `_nvngx.dll`
binaries are NVIDIA property under their own licences and are not distributed here;
`nvngx_dlss.dll` comes from NVIDIA's own DLSS repository under its licence.

The prescalers under `Shaders/mpv/` are translated from mpv user shaders and keep their
authors' notices: **FSRCNNX** is Copyright (C) 2017-2021 **igv**
(`github.com/igv/FSRCNN-TensorFlow`) and **RAVU** is by **Bin Jin**
(`github.com/bjin/mpv-prescalers`), both under the **GNU Lesser General Public License 3.0 or
later**, whose text is in `Shaders/mpv/LICENSE.LGPL-3.0.txt`. **ArtCNN** is Copyright (c) 2024
**João Chrisóstomo** (`github.com/Artoriuz/ArtCNN`) under the **MIT** licence, whose text is in
`Shaders/mpv/LICENSE.MIT.txt`, as is **Anime4K**, Copyright (c) 2019-2021 **bloc97**
(`github.com/bloc97/Anime4K`), taken at version 3.2 from the copy in hooke007's mpv_PlayKit.
The release zip carries both licence texts. Only the shaders are taken; the translation to HLSL
and everything that runs them is part of this fork and GPLv3 like the rest.

The **Adaptive-Sharpen** pass in `Shaders/d3d11/ps_sharpen.hlsl` is translated from
**bacondither**'s mpv shader, version 2021-10-17 (`github.com/bacondither/Adaptive-sharpen`),
Copyright (c) 2015-2021 bacondither, under the **BSD 2-clause** licence; its notice travels
with the pass. The **AMD CAS** pass beside it is AMD FidelityFX Contrast Adaptive Sharpening,
Copyright (c) Advanced Micro Devices, Inc., under the **MIT** licence, its algorithm written
again for this pass.

The **debanding** in `Shaders/d3d11/cs_deband.hlsl` is a translation of **libplacebo**'s
`pl_shader_deband` (v7.351.0, `code.videolan.org/videolan/libplacebo`), Copyright its authors,
under the **GNU Lesser General Public License 2.1 or later**, which allows it to be offered
under the GPL as the rest of the renderer; its notice travels with the pass. The **deblocking**
in `Shaders/d3d11/cs_deblock.hlsl` follows FFmpeg's `pp7` filter and, for SPP, the grid table
of its `spp` filter (both MPlayer's, by Michael Niedermayer, GPL 2 or later).

**Hiding a channel's logo** (`Source/Logo/`, `Shaders/d3d11/cs_logo_*.hlsl`) is written for
this renderer from published descriptions, with no code taken: the blending model and the
per-pixel fit are those of AviUtl's **delogo** filter and its **logoscan** analyser, by MakKi
(`github.com/makiuchi-d/delogo-aviutl`); the edge share that finds the logo and the test of a
picture without it, those of **LogoScan** (`github.com/DeepRegular/LogoScan`); time-averaged
edges after Özay and Sankur (EUSIPCO 2009) and the iterative refinement after Erofeev et al.
(GraphiCon 2011); the fill is Gortler et al.'s push-pull. FFmpeg's `removelogo` and `delogo`
were the anchors it was measured against.

**EchoStorm**'s motion estimate, its FlowFix and its frame synthesis, EchoFG
(`Source/FrameGen/echo/`, `Shaders/d3d11/cs_echo_*.hlsl`), are ported from its Direct3D 12 code
at revision 8d3eac3 (`github.com/Echo-Storm/ls-addon-manager`), Copyright (c) 2026 Echo-Storm and
andreiday, under the **MIT** licence, whose text is in `Source/FrameGen/echo/EchoStorm-LICENSE.txt`;
its notice travels with each file. Here they make the picture a cadence slip adds.

**The HDR curve** (`Source/HdrCurve.h`, `Shaders/d3d11/ps_hdr_curve.hlsl`) is **Veyra**'s
(`github.com/Likely7/Veyra-NRVideo`, GPL-3.0, commit c663312: `include/veyra/engine/HdrOutputTuning.h`,
`shaders/PresentBlit.hlsl`): the curve, its presets, and how the strength and the display's peak
resolve them, written again for this renderer's PQ BT.2020 picture.

**RIFE** (`Source/FrameGen/rife/`, `Shaders/d3d12/cs_rife_*.hlsl`) runs Practical-RIFE's network,
version 4.26, by **hzwer** (`github.com/hzwer/Practical-RIFE`), under the **MIT** licence
(`Source/FrameGen/rife/RIFE-LICENSE.txt`), as the **vs-mlrt** project (AmusementClub) exports it to
ONNX; `rife_convert.py` converts it to half floats and cuts its end off, which the filter's pass
does in its place. It runs on **ONNX Runtime** (Microsoft, MIT), whose C headers are in
`Source/FrameGen/rife/ort/` with their licence, and **DirectML** (Microsoft). None of them is in the
filter's zip: the RIFE zip carries them, with their licences. **TensorRT for RTX** (NVIDIA, its own
licence) and NVIDIA's plugin of ONNX Runtime's for it (Apache 2.0) are in neither: the user takes
them from NVIDIA.

`Source/DLSS/NvOF/` holds the two interface headers of the NVIDIA Optical Flow SDK 5.0.7,
copied unchanged. Each carries its own permission notice ("This copyright notice applies to
this header file only"), which allows copying and redistribution. Nothing else from the SDK
is used or included; the Optical Flow engine, `nvofapi64.dll`, comes with the NVIDIA driver.
