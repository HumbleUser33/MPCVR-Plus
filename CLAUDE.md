# MPCVR-DLSS5

A fork of [Aleksoid1978/VideoRenderer](https://github.com/Aleksoid1978/VideoRenderer),
branched at its 0.10.7 release. It adds NVIDIA DLSS 5 neural reconstruction, a temporal
stabilizer, DLSS Super Resolution, mpv prescalers on luma and chroma, and a 4:4:4 chroma
pre-pass before the hardware video processor. `README-DLSS5.md` is the manual.

It is published as **MPCVR-Plus**: `origin` is HumbleUser33/MPCVR-Plus, the branch is
`dlss5`, and `upstream` is Aleksoid1978/VideoRenderer.

## Working with the maintainer

- **Answer in French.** The maintainer writes in French. Code, comments, commit messages and
  the manual stay in English.

- **Commit locally; push, tag or publish only when asked, each time.** The maintainer tries a
  build in their own player before anything goes out, and makes the tags and the GitHub
  releases themselves. A release is the zip `build_mpcvr.cmd` leaves in `_bin`, renamed
  `MPCVR-Plus-<version>.zip`, with a `changelog-<version>.md` beside it, and since 3.5 the
  RIFE zip it makes beside it once `tools\rife_folder.py` has assembled `_bin\RIFE`, renamed
  `MPCVR-Plus-RIFE-<version>.zip`, the name the manual gives it. `git ls-remote
  --tags origin` says which numbers are taken; the local tag list does not.
  `PLUS_VERSION_STR` in `Include/Version.h` is that number, shown at the foot of the settings
  window: raise it before the build a release is made of.

- **The installed player is theirs.** Never write into its folder or its registry keys. Try a
  build in a copy of the player's folder, with the `.ax` under test put in its `MPCVR\`.

## Before changing anything, know this

- **Bringing in a new upstream version goes through [MERGING-UPSTREAM.md](MERGING-UPSTREAM.md).**
  Start with `python tools\upstream_check.py`, which is read-only and says what the merge
  will cost. Do not merge upstream by improvisation.

- **Resource numbers live in reserved ranges.** Upstream owns everything below 1900, and
  every control below 1200. Ours go in 4000-4019 (dialogs), 1900-1999 (shaders),
  2000-2099 (generated), 2100-2149 (EchoStorm's motion and synthesis, numbered as the
  frame generation branch numbers them), 2150-2169 (the deblocking network's layers),
  2170-2219 (OccFGv3's passes and its network's layers), 1200-1399 (controls) and, once that was full,
  4020-4099 (controls). The head of `Source/resource.h` says so,
  and section 5 of the pre-flight checks it. A number used by both sides compiles without
  a word and loads the wrong resource.

- **Some files are generated; do not edit them by hand.**
  `Shaders/mpv/<shader>/passNN.hlsl`, `Source/Upscale/MpvShaderTables.h` and the marked
  blocks of `Shaders/compile_shaders.cmd` and `Source/res/MpcVideoRenderer.rc2` all come
  from `python Shaders\mpv\mpv_shaders.py renderer`; `Shaders/d3d11/deblock_net_weights.hlsli` comes from
  `python tools\dlssnr_probe\deblock_net\to_resource.py Source\res\deblock_net.bin`.

- **Settings are saved by name**, and the enum values in `Source/IVideoRenderer.h` are
  append-only. The Upscaling, Downscaling and Chroma upsampling lists are shown in measured
  quality order and carry their value as combo item data, so the display order can change
  without moving anybody's saved setting. The lists that still save the position they sit on
  are `IDC_COMBO4`, `6`, `7`, `8`, `9` and `IDC_SHARPEN`, and those must not be reordered.

- **`IVideoRenderer` and `Settings_t` are append-only, at the end.** The interface keeps
  upstream's identifier, so a caller built against upstream's header finds methods by their
  place in the table and fields by their offset. One of ours inserted in the middle moves
  all of upstream's that follow, silently: `playback_test --file` prints a `settings kept:`
  line for exactly this.

- **One thing resizes the picture, and DLSS 5 NR is not it.** DLSS SR if it is ticked, the
  video processor if *Use the video processor for resizing* is, the shader lists otherwise.
  DLSS 5 NR gives the picture back at the size it took it, whatever its *Working size*, and
  leaves the resizing where it was. With the processor resizing, the processor takes a second
  turn on what the network leaves, or its only turn before the network with *Apply after
  upscaling* (`VPResizesFirst()`, `VPResizesAfterNR()`, `VPScalePass`). The driver's Super
  Resolution is asked for on the turn that resizes and on no other.
  `Source/SettingsPage/Greying.h` is the page's side of the same rule, and
  `playback_test --greying` fails when the two part.

- **A compute pass sets no render target.** If the caller has just drawn into a texture the
  pass reads, Direct3D drops that texture's shader resource view and the pass reads zeros
  (black for luma, green for chroma). Unbind the render targets before any dispatch placed
  after a draw. This has bitten twice.

- **Line endings stay as committed.** Most files are LF, a dozen are CRLF (the solution, the
  two `.props`, `VideoRenderer.cpp`, `stdafx.*`...), `Source/VideoRenderer.h` mixes both, and
  `Source/resource.h` opens with a UTF-8 BOM that a rewrite once dropped. The working
  folder's own git config says `core.autocrlf=false`, where Git for Windows defaults to
  `true`: a fresh clone wants `git clone -c core.autocrlf=false`. Patch such a file in
  place, with nothing that rewrites the whole of it (`sed -i` does), and write a patch script
  to a file rather than through a shell heredoc, which turns the `\n` inside its strings
  into real line breaks.

- **Batch files are the exception: `.gitattributes` has git write them with Windows line
  endings.** In one with Unix endings cmd.exe looks for a label 512 bytes at a time and
  misses one that the edge of a read cuts in two. A `CALL` is then not made, the script goes
  on, and all there is to see is one line on stderr; a `GOTO` ends the script; and a read
  that starts on the `:Name` of another line takes that line for the label. Three lines
  added to `tools/dlssnr_probe/run_all.cmd` and a step of the battery was no longer run.
  The rule covers every `*.cmd` and `*.bat`, upstream's among them, and changes nothing of
  what git stores, which stays LF as upstream has it. Never commit one as CRLF:
  `MERGING-UPSTREAM.md` says what that costs.

- **Git applies that rule only when it writes the file.** A working folder older than the
  rule keeps its LF batch files, and a tool that rewrites one can put LF back: `git status`
  then shows nothing, or ` M` with an empty diff. `python tools\batch_endings.py` says which
  files are at fault and `--fix` puts them right; `tools\dlssnr_probe\build.cmd` runs it
  first and `upstream_check.py` ends on it. That ` M` is git going by the size the file had:
  it stays, on a file whose endings alone were changed, until git reads the file again, which
  `git add` does and a refresh does not. `--fix` adds what it puts right for that reason. The other way round, a commit older than the
  rule checked out in the same folder shows the batch files as modified, which is only the
  CRLF left on disk: `git checkout -- "*.cmd"` clears it.

## Building and measuring

```
build_mpcvr.cmd NoWait                 REM Win32 then x64, always; zero warnings expected
tools\dlssnr_probe\build.cmd           REM the measurement tools
tools\dlssnr_probe\run_all.cmd         REM the whole battery, one report
```

`run_all.cmd` ends by masking the working folder and the user's profile in the report
(`mask_report.py`), so that it can be committed as the reference. Compare the report with
`tools/dlssnr_probe/baseline/`. "0 failures" is necessary and not
sufficient — the numbers are what tell you nothing regressed.

The tools compile the filter's own sources, so they measure the shipped code, not a copy of
it. `--tstabport`, `--tsrport` and `--tmpvport` run the filter's code and the
harness's own on the same picture and require the same result to the last half float.
`--tdownport` does it for the downscaling shaders against the kernels they are written from.

`playback_test` is the exception: it loads the built filter,
`_bin\Filter_x64\MpcVideoRenderer64.ax`. Build the filter before it, and run `build.cmd`
again after changing a source the other tools share.

### What the build needs

- **`build_mpcvr.cmd` is upstream's and reads five words only**: `Debug`, `Sign`, `NoWait`,
  `VS2019`, `VS2022`. Anything else is ignored and both platforms are built. Without
  `NoWait` it waits for a key on an error.

- **From a Claude Code shell, clear `NoDefaultCurrentDirectoryInExePath` first.** It is set
  there, and cmd then no longer runs a script or a program named without its path from the
  current folder, which is how these scripts are called and how `run_all.cmd` calls the tools.

  ```
  PowerShell   $env:NoDefaultCurrentDirectoryInExePath = $null
               cmd.exe /c "set NoDefaultCurrentDirectoryInExePath=& call build_mpcvr.cmd NoWait"
  bash         NoDefaultCurrentDirectoryInExePath= cmd.exe //c "set NoDefaultCurrentDirectoryInExePath=& call build_mpcvr.cmd NoWait" < /dev/null
  ```

- **git on `PATH`.** The pre-build step, `update_revision.cmd`, writes `revision.h` from git
  and leaves it empty when it finds none. **`python` a real Python 3 with numpy**, which the
  shader generator imports; on a fresh Windows, `python` is a Microsoft Store stub that does
  nothing.

- **Releases are built with MSVC 14.44**, the v143 tools of Visual Studio 2022. Visual Studio
  2026 builds with v145 (14.5x), which no longer targets Windows 7: the Win32 filter it makes
  imports `GetSystemTimePreciseAsFileTime` and will not load there. So under 2026
  `Directory.Build.props` takes 14.44 when it is installed with its MFC, and `build.cmd`
  does the same for the tools. That is three individual components in the Visual Studio
  installer: *MSVC v143 - VS 2022 C++ x64/x86 build tools (v14.44-17.14)*, and *C++ v14.44
  (17.14) MFC* and *ATL for v143 build tools (x86 & x64)*; the first does not bring the
  other two. Each project prints `MSVC <version>` as it builds. **If that line says 14.5x
  the components are missing and the build has gone back to v145 without another word: read
  it before packaging anything.** `PlatformToolset=v143` is not the way under 2026 (it is
  MSB8020); the older compiler is taken by its version, which is what the file does.

### Running the battery

- **It needs a display that is awake and nobody at the machine**, for about 70 minutes on an
  RTX 4060. The playback steps present to the screen and watch the desktop. Once Windows has
  put the display to sleep its vertical blanks stop coming (`IDXGIOutput::WaitForVBlank`
  returns at once) and nothing those steps time means anything. Hold the display awake for
  the run (`SetThreadExecutionState` with `ES_DISPLAY_REQUIRED`); that does not wake one
  already asleep, an input does.

- **A step that dies prints no verdict**, so its absence from the summary is not a pass.
  `run_all.cmd` writes the exit code of a step that ends on anything but zero, and
  `compare_report.py` calls the step MISSING and its rows gone: run the comparison every
  time, it is what notices. The report also ends on a step of its own, "every step ran",
  which counts the steps it holds against those `run_all.cmd` names.

- **The numbers are the machine's.** `baseline/` says which card measured it and what moves
  from one card to another with no change in the code. Compare on the machine the baseline
  comes from, or measure a new one there first.

### What is not in the repository

A copy of the working folder carries all of this; a clone carries none of it, and
`.gitignore` names each one. The two submodules, `external/BaseClasses` and
`external/minhook`, come with `git clone --recursive`.

- `nvngx_dlssnr.dll` and `nvngx_dlss.dll`, at the root: NVIDIA's, never committed and never
  put in a release zip. The harness's DLSS suites need them.
- `tools/dlssnr_probe/upscale_refs/`: the 4K film frames every picture-quality suite reads,
  and a film, `film.mkv`. Not ours to redistribute. `run_all.cmd` measures on `4K1.png` from there, and
  plays the film for the `playback_test --file` steps, which need the hardware video processor
  on real pictures. Those steps also take LAV Filters from where an installed MPC-HC or MPC-BE
  keeps them (`file_graph.inl`), read and never written.
- `tools/dlssnr_probe/upscalers/`: the mpv shaders the generator translates, with glslang and
  SPIRV-Cross in its `tools` folder.
- `tools/TestBattery/`: short test films, one a format. The six HDR ones (01 to 06) are the
  masters the HDR curve's tune takes its targets from (`hdr_tune_targets.py`). Not ours to
  redistribute either.
- `external/onnxruntime/` and `tools/dlssnr_probe/models/`: ONNX Runtime with DirectML, and the
  models it runs. `tools\rife_folder.py` makes the RIFE zip's folder from them (`models/rife`),
  and the harness its neural rows (EfRLFN, measured and not integrated). The tools build
  without them, minus those rows.
- `Optical_Flow_SDK_5.0.7/`: reference only. The two headers the filter compiles are in
  `Source/DLSS/NvOF`.
- `_bin/`: every build product, the release zips and their changelogs.

## In a real player

The manual's *Diagnostic tools* section lists every program and what each switch does. What
it does not say:

- **A player writes its settings as it closes**, a copy of it too. Before driving one with
  `mpchc_drive`, export `HKCU\Software\MPC-HC` and
  `HKCU\Software\MPC-BE Filters\MPC Video Renderer Plus`, and import them back afterwards.
  The filter's settings are under that key since 2.8; `...\MPC Video Renderer` is the original
  renderer's, which MPC-HC's own copy uses, and the filter copies it once into its own when it
  has none (`TakeSettingsOver`).
- **A test puts back what it moved**: the display mode if it changed it, the filter's
  registry key if it wrote it.
- **Never send a window of another process a message whose parameter points into our own
  memory.** The pointer means nothing over there.
- **Measuring the renderer is not measuring the screen.** A swap chain can present every
  picture on time into a window the desktop no longer updates, and every number the filter
  prints stays perfect. `playback_test --toggle` watches the desktop itself for this; a
  screen copy made with GDI does not see flip-model content.
- **A window's pacing depends on what else moves on the desktop.** With nothing else moving,
  DWM composes only when a picture arrives and does not keep time; anything animating beside
  the player -- the program driving the test among them -- hides that. The filter keeps DWM
  composing in a window (`DwmKeepAlive`); `MPCVR_DWM_KEEPALIVE=0` takes that away. Judge a
  window with the desktop left alone, the run started in the background and nobody at the machine.
- **For anything about pacing, trace the real player.** With `MPCVR_PACING_TRACE=<file>` in
  the player's environment the renderer writes a line a picture, and
  `tools\dlssnr_probe\pacing_report.py` says on which refresh each was shown and how long
  after its time. The bench's window does not behave as a fullscreen player does: a
  `Present` reaches the screen a refresh sooner in it once it has settled, and one called
  3 ms after a refresh was in time or not from picture to picture there, which fullscreen in
  MPC-HC it always was. What holds in one has to be measured in the other.
- **The toggle key and the preset keys take a real key.** A keyboard hook on the player's
  thread reads them, and a posted `WM_KEYDOWN` never goes through it: eight toggles sent that
  way did nothing at all. `SendInput` or `keybd_event`, with the player's window in front --
  and check that it is first, or the key goes to whatever window is.
- **Ask the trace whether DLSS ran.** A session that has switched itself off does not stop
  the film and shows nowhere else: `pacing_report.py trace.csv --dlss` says, stretch by
  stretch, on how many pictures DLSS 5 NR and DLSS SR really ran, and what they said of
  themselves when it changed. `MPCVR_DLSSNR_FAIL_AT=n` makes every n-th evaluation fail.
- **Judge a heavy chain at the film's rate, in the television's own mode.** At 25 Hz a
  picture has to be ready 67 ms before its refresh, and one that takes most of a frame to
  draw leaves no room: a chain of 31 to 33 ms a picture that plays in time with the screen at
  60 Hz can fall behind at 25 Hz, so a run at 60 Hz does not clear it.
- **A chain that waits for the GPU shows what the swap chain costs it.** With the two
  buffers upstream gives an SDR picture, every picture of a heavy chain waited for the next
  refresh before it was drawn; the filter gives three, and seven with the frame generation on.
  `MPCVR_SWAPCHAIN_BUFFERS=n` in the player's environment forces the count, and the trace's
  first note says how many the swap chain has and whether it is exclusive.
- **A setting changes what is measured.** The bench takes the filter's settings from the
  registry, the maintainer's own: with *Swap effect: Discard* there is no flip model, DXGI
  gives no refresh times, and none of the scheduled presentation runs. Set what the test is
  about, and put it back.

## House style

Comments and commit messages say *why*, in plain English, in the voice the surrounding code
already uses. Numbers in the manual and in commit messages come from the tools in
`tools/dlssnr_probe`, measured on the machine at hand — never from memory or estimate.
