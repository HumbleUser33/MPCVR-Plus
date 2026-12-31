# MPCVR-Plus

A fork of [Aleksoid1978/VideoRenderer](https://github.com/Aleksoid1978/VideoRenderer)
with more features: upscalers and chroma upsampling chosen by measurement, a 4:4:4
pre-pass before the hardware video processor, deblocking, debanding and sharpening, a TV
channel's logo hidden, an HDR curve, frame pacing locked to the audio clock, frame
generation, a rebuilt settings page — and, optionally, NVIDIA **DLSS 5 neural
reconstruction**, **DLSS Super Resolution** and the **DLAA Picture cleaner**.

Every one of them is optional, and with all of them off the rendering is bit-identical to
upstream. A fresh installation has three of them on: EWA Lanczos Sharp for the chroma
(upstream's is Bilinear), render ahead, and the swap chain rebuilt against Windows' 23Hz
stutter. The rest waits until you turn it on.

**→ [What it does, what it needs, how to build it](README-DLSS5.md)** · **[Releases](../../releases)**

------------------

## What's been changed

Everything here was measured, on an RTX 4060 unless said otherwise. The manual has the
numbers and how they were taken.

### NVIDIA DLSS

- **DLSS 5 neural reconstruction**, applied to film picture by picture: it rebuilds the
  picture. A temporal stabilizer driven by NVIDIA Optical Flow keeps it from shimmering,
  and the network gets the motion vectors too.
  - An RTX 3050 is too slow, but an RTX 4060 handles 1080p easily (with a DLSS NR DLL
    modded for RTX 40).
  - *Working size* (50 to 100 %, or Auto, which finds what the card has the time for) runs the
    network on a reduced picture and carries its
    change back at full size. A 4K HDR film drew 910 of 912 pictures at 55 % on the
    RTX 4060, 440 of 873 at 100 %.
  - *Apply after upscaling* runs it at the screen's size: very heavy in 4K, for an
    RTX 4080 or 4090 (not tested).
  - It comes back by itself after an evaluation the GPU did not answer.
- **DLSS Super Resolution 4.5** for upscaling (experimental), fed motion vectors made for
  video: the camera's motion (pan, zoom, rotation), and the subjects that move apart from
  it. It degrains and denoises as a side effect. A scene cut drops its history, so nothing
  of one shot trails into the next. It also runs as DLAA, on a picture already at the
  screen's size or after downscaling.
- **The DLAA Picture cleaner** (Detail tab, experimental): DLSS in its DLAA mode cleans
  film grain, compression noise and jagged edges, before or after the scaling, and resizes
  nothing. On a grained 1080p film shown in 4K: 44.78 dB before the scaling and 46.31 dB
  after, against 41.57 dB for Catmull-Rom alone.

### Scaling

- **Seven upscalers that enlarge with a small network**, the way mpv's prescalers do. Both
  lists are ordered best first, measured on 1080p film brought to 4K; whether you prefer
  sharp or precise is your choice.
  - **ArtCNN C4F16 DS**: the best on grainy or compressed film and on drawn lines. It
    cleans as it enlarges, so on a clean master it takes some detail with the noise.
  - **Anime4K CNN x2 M AR**: made for animation, second on grainy or compressed film.
  - **RAVU-zoom**: most of the gain for a quarter of the time, and no ringing at all.
  - **FSRCNNX 8 / 16**: the sharpest edges.
  - **FSRCNNX 8 AR / 16 AR**: the same with anti-ringing, which takes back the bright halo
    a network leaves along dark lines, four to five times less overshoot.
- FSRCNNX runs each layer in one pass where mpv cuts it into four: the same picture, faster.
- **A lighter filter for small enlargements** (under 5 %, a slightly cropped 4K film on a
  4K screen), where a network would cost as much as for a big one.
- **Spline36 for downscaling**, the Downscaling list ranked by measurement, and a method
  that reduces at every ratio.
- The default upscaling is still Jinc2m; I prefer FSRCNNX 16 AR, less sharp.

### Chroma

- **"Use this method instead of the video processor's chroma upsampling"**: the shaders
  rebuild the colour and hand the GPU's video processor a full 4:4:4 picture. The
  processor's own chroma comes out between Nearest and Bilinear: 5 to 7 dB less colour
  on 10-bit film.
  - Deinterlacing, RTX Video HDR and HDR passthrough carry on. Interlaced video keeps the
    processor's own chroma, since it alone can deinterlace.
  - RTX Video Super Resolution does not take a 4:4:4 picture: untick this option to have
    it.
- **The processor's colour put back in its place.** Some NVIDIA drivers show the colour of 4:2:0
  video half a pixel too far right and a whole one too high, and a red neon sign then moves
  between two presets. The filter asks the driver where it puts it and hands it a picture moved
  the other way: 5.5 dB more colour on an 8-bit film with an RTX 4060, and RTX Video Super
  Resolution goes on working.
- **Six more chroma methods**, ordered by measurement: libplacebo's **EWA Lanczos Sharp**
  (the default now), **EWA Ginseng** and **EWA Lanczos4 Sharpest**, **Jinc (EWA)**,
  **RAVU-zoom** (the best on drawn lines) and **FSRCNNX 8 AR**. The EWA ones and Jinc cost
  about 0.4 ms a 1080p picture.

### Detail

- **Deblocking**, four ways: *Neural Deblock*, a network of our own, which takes out the flat
  patches HEVC and H.264 leave when short of bits and keeps the detail; *Grid Deblock*, for DVD,
  XviD and DivX, which leaves a picture without blocks untouched; PP7 and SPP, which soften the
  whole picture. And **debanding** (libplacebo's), on the decoded picture: the
  artifact removal madVR has.
- **Grain**, off by default: a fine texture laid only where the deblocking or the debanding
  repaired something, for a wall or a cheek the codec had wiped smooth.
- **Hide the channel logo**: *Find the logo* finds a TV channel's logo on the film playing,
  its exact shape, and hides it. A list keeps the logos found.
- **Sharpening**, three methods: Adaptive-Sharpen (best quality, heavier), Unsharp + Clamp
  (lighter) and AMD CAS. A level means the same amount of sharpening whichever runs.
- Deblocking, debanding and sharpening each have five calibrated levels.
- **Dithering with a new pattern each picture**, so its noise does not stay in place.

### HDR

- **The HDR curve** (a tab of its own): Veyra's curve on the light of each pixel, with its
  presets (*Dark lift*, *Highlight guard*, *Dark and bright*, *Bright room*, *Dark room*,
  *Punch*), for every picture that leaves in HDR, RTX Video HDR above all. **Auto tune**,
  on a key of your choice, tunes it to the film playing.
- **The measured peak can start over at a scene cut**, when HDR is converted to SDR.
- **RTX Video HDR on small films**: the driver ignores a picture under 640x360, so a smaller
  film is enlarged first.
- RTX Video HDR and RTX Video Super Resolution work together on a 10-bit source.
- *Auto* bit depth uses 16-bit float for HDR output.

### Frame generation (a tab of its own)

A 24 fps film on a 60Hz screen holds one picture three refreshes and the next two, and the
motion judders. Frame generation gives every refresh a picture of its own moment, made
between two:

- **NVIDIA VFG**, the Video Frame Generation of NVIDIA's Video Effects SDK (RTX 40 and
  later): 38.85 dB at 1080p and 39.14 dB at 4K on the bench, against EchoFG's 38.37 dB at
  1080p.
- **OccFGv3**, motions of our own and a small network to weigh them, on any card: as good as VFG, and
  façades of windows all alike no longer torn (38.49 dB on a flight over a city, VFG 38.34, OccFGv2 30.26);
  3.5 ms a picture at 1080p on an RTX 4060, 4.1 at 4K.
- **OccFGv2**, EchoFG with passes of our own, which keep what moves from leaving a trail on what
  it uncovers: 38.64 dB on the same bench, 2.9 ms a picture at 1080p.
- **EchoFG**, a port of EchoStorm's frame interpolation: the cheapest, 0.5 ms a picture there.
- Too slow for the GPU, VFG gives way to OccFGv3, and OccFGv3 to EchoFG.
- **How many** is yours to choose: one for every refresh; two, three or four times the film, on
  a fast screen that stays at its own rate; or a rate the screen is switched to.
- **RIFE** (Practical-RIFE 4.26), from a zip of its own, optionally on NVIDIA's TensorRT for
  RTX: 39.21 dB at 4K, for GPUs well above an RTX 4060. Where it falls behind, EchoFG takes over.
- **OccFGv3 + RIFE**, with the same zip: RIFE finds the motion on a smaller picture and OccFGv3
  makes the frame. The best of the bench: a fast hand comes out whole (38.25 dB on a tracking shot, OccFGv3
  37.89, VFG 37.70) and façades hold; 14.4 ms a picture at 1080p, 15.4 at 4K. A motion that comes too late is left out,
  and OccFGv3 goes on alone.
- **OccFGv2 + RIFE**, the same with OccFGv2: as good on most films, but façades tear.
- The motion is measured once a picture by Optical Flow for everything that wants it
  (DLSS 5 NR, DLSS SR, the DLAA, EchoFG, OccFGv2 and OccFGv3), with a list for each step. Edge Aegis (Veyra's)
  mends the vectors at the edges of what moves.

### Frame pacing

- **Render ahead**, so all of that stays locked to the audio clock: no late pictures, no
  drift.
- **A refresh chosen for every picture**: each picture is presented for the refresh nearest
  its own time, through three buffers instead of two. A chain too heavy for the film's rate
  leaves the next picture out instead of freezing.
- **The 60Hz hiccup** of a 23.976 fps film is put on a scene change, or replaced by a
  picture made between the two (VFG, else OccFGv3, else EchoFG).
- **Windows workarounds**: the stutter after 30 to 55 minutes at 23.976 Hz in fullscreen
  (the swap chain is rebuilt), and irregular motion in a window when nothing else moves on
  the desktop (Windows' compositor is kept composing).
- **Video delay** (-200 to +500 ms), for sound that arrives late through an amplifier.
- **A clock that stops** (seen with the SaneAR audio renderer after a very fast pause and
  play) no longer slows the picture to a crawl: the renderer paces the pictures itself, and
  the statistics name the clock. MPC Audio Renderer is still the one to use.

### Settings, presets, statistics

- **One settings page, ten tabs**, in the order the picture travels through them. Options
  grey when they have nothing to do, and each tooltip says what it does and what it costs.
- **Ten presets**, each with a name and a key to recall it while the film plays. Three come
  with the filter: *Faster Quality*, *Movie High Quality* and *Anim High Quality*
  (Shift+8, Shift+9, Shift+0).
- **Settings under a key of their own** (`MPC Video Renderer Plus`), copied once from the
  original renderer's, so that the two can live on one machine.
- **The statistics (Ctrl+J)** follow the picture: each step and its GPU time, how each
  picture was timed, and, with rampageX's OSD Plus, the codec, the audio path, the
  machine's load and the player's VRAM and RAM. The settings page follows MPC-BE's dark
  theme, also by rampageX.

### Fixed

- Turning RTX Video HDR, Super Resolution and the like on or off while the film plays no
  longer freezes the picture: the change takes effect on the next frame, no restart.
- Lanczos no longer produces invalid pixels at an exact integer scale factor (x2, x3...).
- The mouse pointer no longer stays over the film in MPC-HC after a change in fullscreen.
- *Save image* with RTX Video HDR and a tone map no longer turns the picture black.

With RTX Video Super Resolution or DLSS SR on an NVIDIA card, turn on Windows'
hardware-accelerated GPU scheduling.

------------------

## The files each feature needs

What each feature takes besides the filter's zip, the files it cannot run without, and
where their owners give them out. All of it is for the 64-bit filter,
`MpcVideoRenderer64.ax`; "beside the filter" is the folder that file is in, `MPCVR\` in
MPC-HC. A feature whose files are missing does not run, and its tab or the statistics say
what was not found. The Win32 filter has none of DLSS, VFG or RIFE.

| Feature | Files it needs | Where they go | Where to take them | Terms |
|---|---|---|---|---|
| RTX Video Super Resolution and HDR, Optical Flow (the stabilizer, the motion vectors), DLSS's runtime | Nothing to copy: `nvofapi64.dll`, `_nvngx.dll` and `nvcuda.dll` come with the driver | Installed by it | The NVIDIA driver: [nvidia.com/drivers](https://www.nvidia.com/drivers), or the NVIDIA App | NVIDIA's |
| DLSS Super Resolution, *DLAA after scaling*, the Picture cleaner | `nvngx_dlss.dll`, 310.5 or later (310.9.16 there in December 2026, 59 MB), under that name | `dlss\` beside the filter, beside the filter itself, or where the *DLL* field says | [NVIDIA/DLSS on GitHub](https://github.com/NVIDIA/DLSS/tree/main/lib/Windows_x86_64/rel), folder `lib/Windows_x86_64/rel` | NVIDIA's DLSS SDK licence |
| DLSS 5 NR | `nvngx_dlssnr.dll`, and `dlss\nvngx.dll` from the filter's zip | `dlss\` beside the filter, or where the *DLL* field says | NVIDIA publishes no download of it: it comes only inside the games that use DLSS 5, under their licence. Copies posted elsewhere on the web are not NVIDIA's | NVIDIA's, not redistributable |
| NVIDIA VFG (*Pictures made by*) | `NVVideoEffects.dll`, `nvVFXVideoFrameGeneration.dll`, `NVCVImage.dll`, `nvngxruntime.dll`, `cudart64_12.dll`: 5 of the 19 files of the package's `nvvfx\libs`, 211 MB. RTX 40 and later | A folder `nvidia-vfx` beside the filter | NVIDIA's package index, no account: [pypi.nvidia.com/nvidia-vfx](https://pypi.nvidia.com/nvidia-vfx/), `nvidia_vfx-0.2.0.0-cp312-abi3-win_amd64.whl` (436 MB). A `.whl` is a zip: its folder `nvvfx\libs` holds them | NVIDIA's licences, in the `.whl`'s `nvidia_vfx-0.2.0.0.dist-info\licenses` |
| The Visual C++ runtime, for NVIDIA VFG | `msvcp140.dll`, `vcruntime140.dll` | Installed in Windows; most PCs have it | Microsoft's Visual C++ Redistributable: [vc_redist.x64.exe](https://aka.ms/vs/17/release/vc_redist.x64.exe) | Microsoft's |
| RIFE, OccFGv3 + RIFE, OccFGv2 + RIFE | The folder `RIFE`: `onnxruntime.dll`, `DirectML.dll`, `msvcp140.dll`, `vcruntime140.dll`, `vcruntime140_1.dll`, `rife_v4.26_fp16_flow.onnx` | Beside the filter | `MPCVR-Plus-RIFE-<version>.zip`, beside the filter's `MPCVR-Plus-<version>.zip` on this project's release page (`build_mpcvr.cmd` makes it as `MpcVideoRenderer-RIFE-<build>.zip`) | Their licences, in the folder |
| Both on TensorRT for RTX (optional) | `onnxruntime_providers_nv_tensorrt_rtx.dll`, `tensorrt_rtx_1_8.dll`, `tensorrt_onnxparser_rtx_1_8.dll`, `cudart64_12.dll`: 4 of the package's, 192 MB; its `tensorrt_plugins.dll` and its Python files are not needed, and the whole folder works as well. RTX 30 and later | A folder `onnxruntime_ep_nv_tensorrt_rtx` in `RIFE` | [pypi.org](https://pypi.org/project/onnxruntime-ep-nv-tensorrt-rtx-cu12/#files), no account: `onnxruntime_ep_nv_tensorrt_rtx_cu12-0.5.1-py3-none-win_amd64.whl` (105 MB), the version tested. Its folder `onnxruntime_ep_nv_tensorrt_rtx` is the one | NVIDIA's [TensorRT for RTX licence](https://docs.nvidia.com/deeplearning/tensorrt-rtx/latest/reference/sla.html); the plugin Apache 2.0 |

### What the folder looks like with every feature

The example is MPC-HC's; with MPC-BE it is the same beside the `MpcVideoRenderer64.ax` it uses.
Nothing in it is required but the filter itself: leave out what you do not want, and only that
feature is missing.

```
C:\Program Files\MPC-HC\
└── MPCVR\
    ├── MpcVideoRenderer64.ax                          the filter, from its zip
    │
    ├── dlss\
    │   ├── nvngx.dll                                  from the filter's zip: DLSS 5 NR needs it
    │   ├── nvngx_dlss.dll                             DLSS Super Resolution, DLAA
    │   └── nvngx_dlssnr.dll                           DLSS 5 NR
    │
    ├── nvidia-vfx\                                    NVIDIA VFG (RTX 40 and later)
    │   ├── cudart64_12.dll
    │   ├── NVCVImage.dll
    │   ├── nvngxruntime.dll
    │   ├── nvVFXVideoFrameGeneration.dll
    │   └── NVVideoEffects.dll
    │
    └── RIFE\                                          the RIFE zip: RIFE, OccFGv3 + RIFE, OccFGv2 + RIFE
        ├── DirectML.dll
        ├── msvcp140.dll
        ├── onnxruntime.dll
        ├── rife_v4.26_fp16_flow.onnx
        ├── vcruntime140.dll
        ├── vcruntime140_1.dll
        │
        └── onnxruntime_ep_nv_tensorrt_rtx\           optional: both of them on TensorRT (RTX 30 and later)
            ├── cudart64_12.dll
            ├── onnxruntime_providers_nv_tensorrt_rtx.dll
            ├── tensorrt_onnxparser_rtx_1_8.dll
            └── tensorrt_rtx_1_8.dll
```

- About 680 MB in all, nearly all of it NVIDIA's.
- The two `cudart64_12.dll` are not the same version: each stays in the folder it came in.
- The RIFE zip also holds a `README.txt` and a folder `licenses`, which nothing needs to run.
- To see what was found: the *Installed libraries* line of the *Frame generation* tab says it for
  VFG, RIFE and TensorRT -- `GPU not compatible` for VFG on a card older than the RTX 40, which has no use
  for its files --, and the statistics (Ctrl+J) name what runs, or say why it does not. Their *RIFE* line
  begins with `TensorRT` or `DirectML`, whichever runs it.

Where each file of the RIFE zip comes from, and how to install the filter in MPC-BE and in
MPC-HC: [What you need](README-DLSS5.md#what-you-need), in the manual.

For the unmodified renderer, go to [upstream](https://github.com/Aleksoid1978/VideoRenderer) —
that is where the releases, the issue tracker and the actual development are.

---

## About MPC Video Renderer

MPC Video Renderer is a free and open-source video renderer for DirectShow. The renderer can potentially work with any DirectShow player, but full support is available only in the MPC-BE.

## Key features

* Can work with DXVA2 and Direct3D 11 hardware decoder.
* DVXA2 and Direct3D11 Video Processor with hardware de-interlacing for NV12, YUY2, P010 formats.
* Shader video processor for various YUV, RGB and grayscale formats.
* Various frame resizing algorithms, including Super Resolution.
* Subtitle and OSD display.
* Rotation and flip of the video frame.
* Dithering when the final color depth is reduced from 10/16 bits to 8 bits.
* HDR video support (HDR10, HLG and partially Dolby Vision).
* Automatic HDR to SDR conversion.
* Transferring HDR10 data to the display.

## Minimum system requirements

* An SSE2-capable CPU
* Windows 7¹ or newer
* DirectX 9.0c (PS 3.0) video card

¹For Windows 7, you must have D3DCompiler_47.dll file. It can be installed via update KB4019990.

## Recommended system requirements

* An SSE2-capable CPU
* Windows 10 or newer
* DirectX 10/11 video card

## License

MPC Video Renderer's code is licensed under [GPL v3]. This fork is a derivative work
and carries the same licence.

## Download

[Releases](https://github.com/Aleksoid1978/VideoRenderer/releases)

[Nightly builds](https://github.com/Aleksoid1978/VideoRenderer/wiki/Nightly-builds)

## Links

[Topic in MPC-BE forum (Russian)](https://mpc-be.org/forum/index.php?topic=381)

[MPC-BE](https://github.com/Aleksoid1978/MPC-BE)

## Donate

<https://mpc-be.org/forum/index.php?topic=240>
