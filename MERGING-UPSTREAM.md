# Following upstream

This is a fork of [Aleksoid1978/VideoRenderer](https://github.com/Aleksoid1978/VideoRenderer),
branched at its **0.10.7** release. Upstream keeps moving, with its own bug fixes, and this
document is how those come here without losing anything of ours or breaking something in
silence.

## Why it is easier than it looks

Measured on 25 September 2026 against upstream as last fetched here, on 10 September —
`tools\upstream_check.py` recomputes every line of this, so take its report over the table:

| | |
|---|---|
| This fork's commits since 0.10.7 | 151 files, **+34 555 / −138** |
| of which files entirely its own | **113** — nothing can conflict there |
| of which upstream files changed | **38**, +3 246 / −138 |
| Upstream since 0.10.7 (26 commits) | 20 files, +130 / −74 |
| Files changed on **both** sides | **8** |
| Trial merge | **2 conflicts** |

Those 138 deleted lines are the whole story: this fork **adds**, it almost never replaces.
`git merge` therefore does nearly all the work by itself.

**So the danger is not the conflict — it is the silence.** Git will merge, cleanly and
without a word, code whose meaning upstream has changed underneath us. Nothing detects
that but reading. Step 2 below is that reading, and the battery in step 8 is what catches
what the reading missed.

And a thing worth saying plainly, because it is the usual worry: **git cannot forget one
of our changes.** The merge carries the whole branch by construction. What can be lost is
meaning, never code.

## The procedure

### 1. Look before you leap

```
git fetch upstream
python tools\upstream_check.py
```

The report is read-only — no fetch of its own, no merge, no file written. It gives you:
where we stand, the upstream commits that touch our files, a risk table, a **trial merge**
with the conflicts you will actually get, a check for resource numbers used by both sides
and for names each side gave to a different control,
whether the generated files will need regenerating, and whether the batch files of this
working folder have the line endings cmd.exe needs.

### 2. Read the commits it lists — the step that matters

For each commit in its section 2, open it and ask one question: **does it change the
meaning of something this fork is grafted into?** Not "does it conflict" — git answers
that — but "does our code still mean what it meant".

Take two real examples from the 26 commits waiting today:

- `77fd16e` *"SuperRes works only with 8-bit textures"* and `95502cd` *"Super Resolution
  on Nvidia can work with 10/16-bit textures"* — upstream reworked exactly the lines where
  this fork decides whether to ask for Super Resolution alongside RTX Video HDR and the
  4:4:4 pre-pass. A clean merge here would be a wrong merge.
- `46ed311` *"don't show SuperResolution\* in the statistics when nothing is being
  enlarged"* — our statistics line says the same kind of thing for its own reasons.

Note what you find. You will need it at step 4 and at step 8.

### 3. Branch

```
git checkout -b upstream-<version> dlss5
```

Never merge into `dlss5` directly: the branch is what lets you throw the attempt away.

### 4. Merge

```
git merge upstream/master        # or the release tag: git merge 0.10.9
```

Resolve with what you learned at step 2. `git rerere` is enabled, so each resolution is
remembered and replayed on the next merge — the second time round costs minutes.

If a resolution is not obvious, prefer **their structure with our addition inside it**
rather than the other way round: it keeps us close to upstream and makes the next merge
smaller.

### 5. Regenerate, if the report asked

The mpv prescaler passes, their tables, and marked blocks of `compile_shaders.cmd` and
`MpcVideoRenderer.rc2` are **generated**, not written by hand:

```
python Shaders\mpv\mpv_shaders.py renderer
Shaders\compile_shaders.cmd
```

### 6. Build both

```
build_mpcvr.cmd Build Release x64
build_mpcvr.cmd Build Release Win32
```

Zero warnings. x86 has no DLSS but must still compile: the DLSS pass is compiled out of it.

### 7. Rebuild the tools

```
tools\dlssnr_probe\build.cmd
```

They compile the filter's own sources (`DlssNR.cpp`, `DlssSR.cpp`, `MpvShader.cpp`…), so a
change upstream made to a shared header shows up here first.

### 8. Measure, and compare

```
cd tools\dlssnr_probe
run_all.cmd
python compare_report.py baseline\run_all_report.txt run_all_report.txt
```

One command to measure, one to compare. Every check reading zero is necessary and not
sufficient: a merge can pass everything and still cost half a decibel. `compare_report.py`
lines the two reports up row by row, ignores the timings — which say more about the
machine's mood than about the code — and prints only what moved by more than 0.1, plus
anything that **stopped being measured**, which is the worse failure of the two.

The four `port` suites earn their keep here: they run **the filter's code** and the
harness's own on the same picture and demand the same result to the last half float. If
upstream moved something under us, that is where it rings.

### 9. Play a real film

```
playback_test.exe --file <some.mkv> --seek 60
```

Then in MPC-BE, with `Ctrl+J` open: DLSS, the prescalers and the chroma method must be
announced as before, and the picture must look like it did.

### 10. Land it

Merge the branch into `dlss5`, replace the baseline with the new report (noting the card
and the date), update `README-DLSS5.md` if a feature changed, and package.

---

## What this fork adds, and what proves each of it

The answer to "did we keep everything?". Each line is a feature and the check that would
notice its absence.

| What the fork adds | Where it lives | What proves it |
|---|---|---|
| DLSS 5 neural reconstruction (NGX feature 18) | `Source/DLSS/DlssNR.cpp`, `Source/DX11VideoProcessorDlss.cpp` | `--frames 300` |
| DLSS 5 NR at a working size below the picture's | `Source/DLSS/DlssCompose.cpp` | `--tnrscale` |
| Temporal stabilizer on Optical Flow | `Source/DLSS/DlssStabilizer.cpp`, `DlssOpticalFlow.cpp` | `--tstab`, `--tstabport` |
| DLSS Super Resolution 4.5 | `Source/DLSS/DlssSR.cpp`, `Source/DX11VideoProcessorDlss.cpp` | `--tsr`, `--tsrport`, `--tsrstill` |
| The motion measured once a picture for DLSS 5 NR, its stabilizer, DLSS SR, the DLAA, the frame generation and the cadence slips' cut, each taking it cleaned or raw as the Motion vectors group says | `Source/Motion/MotionStage.cpp`, `Shaders/d3d11/ps_motion_view.hlsl`, `MeasureMotion` in `Source/DX11VideoProcessorDlss.cpp`, `IDC_MOTION_*` on `IDD_SECTION_FRAMEGEN` | `--tmotionshare`, `--tstabport`, `--tsrport`, `--tfgmotion --fgvariants`, `playback_test --greying` |
| Render ahead | `Source/DX11VideoProcessorPresent.cpp`, `DX11VideoProcessor.cpp` | `playback_test --seconds` |
| Cadence slips on a scene cut, or covered by a picture made between two (EchoFG, or NVIDIA VFG where its runtime is), watched only where they come often (`kSlipsOften`) | `Source/DLSS/DlssTiming.cpp` (`CPresentSchedule`), `Source/DX11VideoProcessorCadence.cpp`, `Source/Cadence/`, `Source/FrameGen/` (`FrameMaker.cpp`, `echo/`, `vfg/`) | `--tcadence`, `--tcadencemade`, `--tfgport` |
| Frame generation: every refresh, or every k-th, the film at its own moment, made by NVIDIA VFG (its model asked for, stepped down for want of time) or EchoFG, the hiccups interpolated, and the screen put in its target's rate, a display mode the player asks for included; its tab | `Source/DLSS/DlssTiming.cpp` (`ChooseFrames`), `Source/DX11VideoProcessorCadence.cpp` (`FgPresentFrames`, `FgEvery`, `FgNothingBetween`, `FgWantScreen`, `CadenceSlips`), `Source/VideoRenderer.cpp` (`Pause`: `FilmStarts`), `Source/FrameGen/ScreenRate.*` with its `ChangeDisplaySettingsExW` hook beside upstream's `SetWindowPos` one in `Source/DX11VideoProcessor.cpp` (made and removed with theirs, and `ToggleHDR`'s own call under `ScreenRate::OwnCall`; every call through it a `ScreenRate::Changing`, which the frame generation's judging waits out), `Source/FrameGen/EdgeAegis.*` and `Shaders/d3d11/cs_motion_edge.hlsl` (Edge Aegis), `Source/FrameGen/`, `Source/SettingsPage/` (`IDD_SECTION_FRAMEGEN`, `Greying.h`) | `--tcadence`, `--tfgport`, `playback_test --greying` |
| The settings page, ten tabs in one, made under upstream's main page CLSID | `Source/SettingsPage/`, `Source/dllmain.cpp` (`MainProp`), `GetPages` in `Source/VideoRenderer.cpp` | `playback_test --mainpage`, `--frame`; `mpchc_drive --class MPC-BE --shots` |
| The statistics laid out as the pipeline, each step with its GPU time | `Source/DX11VideoProcessorStats.cpp` (`GetStatsText`), `Source/DLSS/DlssTiming.cpp` | `playback_test --file <film> --only 4`, `--afternr` |
| mpv prescalers: FSRCNNX 8/16, RAVU-zoom, ArtCNN, Anime4K, the AR entries | `Source/Upscale/`, `Source/DX11VideoProcessorMpv.cpp`, `Shaders/mpv/` | `--tmpvport`, `--tupscale`, `--scalers` |
| Chroma: Jinc (EWA), libplacebo's EWA Lanczos Sharp (the default), EWA Ginseng and EWA Lanczos4 Sharpest, RAVU-zoom, FSRCNNX 8 AR | `Source/Shaders.cpp` (`kEwaKernels`), `Source/DX11VideoProcessorMpv.cpp` | `--tchroma`, `--chroma`, `--chroma10`, `--chroma --ewa [--upscale]` |
| The artifact removal on the decoded planes: debanding, and four deblockings -- on the codec's grid, our own network, PP7 and SPP | `Source/Clean/`, `Source/DX11VideoProcessorClean.cpp`, `Shaders/d3d11/cs_deblock*.hlsl`, `cs_deband.hlsl`, `Source/res/deblock_net.bin` and `Shaders/d3d11/deblock_net_weights.hlsli` (made by `tools/dlssnr_probe/deblock_net`) | `--tclean`, `playback_test --clean` |
| The chroma of a 4:2:0 picture moved against where the video processor's driver puts it | `Source/VPChromaPlace.cpp`, `Source/DX11VideoProcessorClean.cpp` (`UpdateVPChromaBack`, `CleanToVPInput`), `Shaders/d3d11/ps_vp_chroma_place.hlsl` | `vp444_probe --place`, `--chroma`, `--chroma10` |
| Hiding a channel's logo | `Source/Logo/`, `Source/DX11LogoHider.cpp`, `Shaders/d3d11/cs_logo_*.hlsl` | `--tlogo`, `playback_test --logo` |
| The sharpening of the picture as it is shown, and the moving dither | `Source/DX11VideoProcessorSharpen.cpp`, `Shaders/d3d11/ps_sharpen.hlsl` | `--tsharpen`, `--tdither` |
| 4:4:4 pre-pass ("Use this method instead of the video processor's chroma upsampling") | `Source/DX11VideoProcessorMpv.cpp`, `Source/Shaders.cpp` | `shader444_test`, `--chroma10`, `vp444_probe` |
| The flip model kept on a window (no more freeze) | `Source/DX11VideoProcessor.cpp` | `playback_test --toggle`, `--switch` |
| Every setting applied while the film plays | `Source/VideoRenderer.cpp`, `DX11VideoProcessor.cpp` | `--toggle`, `--switch`, `--gpu` |
| The measured peak's start over at a cut on the HDR tab, the jumping picture drawn with its own peak (upstream drew it with the scene before's) | `Shaders/d3d11/cs_hdr_resolve.hlsl`, `Shaders/d3d9/hdr_peak_state.hlsl` (`provisional`), `Source/SettingsPage/` (`IDC_SDR_PEAK_CUTS`) | `--ttonemap`; `playback_test --file <make_hdr_scenes.py's film> --peakcuts 1 --cadence 1` with `MPCVR_PACING_TRACE`, then `pacing_report.py --peak` |
| The HDR curve on every picture that leaves in HDR, its tab, and the HDR10 metadata held under its cap | `Source/HdrCurve.h`, `Source/DX11VideoProcessorHdrCurve.cpp`, `Shaders/d3d11/ps_hdr_curve.hlsl`, the step in `Process` and `GetPostScaleSteps`, `SendHdrMetadata` in `Render` (`DX11VideoProcessor.cpp`), `IDD_SECTION_HDRCURVE` | `--thdrcurve`, `playback_test --greying`, `playback_test --file <film> --hdrcurve 3 --rtxhdr 1 --hdrout 1` |
| The HDR curve tuned to the film on a key: the renderer pauses and moves its own graph from a thread of its own, measures the curve's input at sixteen places, puts the film back | `Source/VideoRendererHdrTune.cpp`, `Source/HdrCurveTune.h`, `Source/HdrCurveTuneProbe.h`, `Shaders/d3d11/cs_hdr_tune_hist.hlsl`, `MeasureHdrTune` (`DX11VideoProcessorHdrCurve.cpp`), the flush count in `EndFlush`, the aborts in `Run`, `Stop`, `JoinFilterGraph` (`VideoRenderer.cpp`), the key in `ToggleKeyProc` (`VideoRendererSettings.cpp`), controls 4020-4024 | `--thdrtune`, `playback_test --file <film> --hdrtune`, `--cancelat`, `--playat`, `--stopat`, `--bykey` |
| Lanczos weights kept finite at integer scale | `Shaders/d3d11/ps_interpolation_lanczos*.hlsl` | `--tupscale` |
| The paused picture kept across a processor rebuild | `Source/D3D11VP.h`, `DX11VideoProcessor.cpp` | `vp_rebuild_test` |
| `Tex2D_t::CheckCreate` minding the texture type | `Source/DX11Helper.h` | it compiles, and `--frames 300` |
| Settings under a key of its own, copied once from the original's | `Source/VideoRendererSettings.cpp` (`OPT_REGKEY_VIDEORENDERER`, `TakeSettingsOver`), `Source/SettingsPage/SettingsPage.cpp` (`kRegKey`), `distrib/Reset_Settings.cmd` | `playback_test --file <film>`: `settings kept:`; the key in `regedit` |
| The measurement tools themselves | `tools/dlssnr_probe/` | `build.cmd` |

## Traps we have already fallen into

- **The Direct3D 11 statistics are ours.** `CDX11VideoProcessor::GetStatsText`, in
  `DX11VideoProcessorStats.cpp`, lays the overlay out as the pipeline, and upstream's lines -- *VideoProcessor*, *Scaling*,
  *PostProcessing*, *Presentation* -- have become its steps. An upstream commit that changes
  what one of them says merges into a function that is no longer upstream's, or conflicts
  with it: carry what it says into the step it belongs to, by hand. Upstream touches them
  rarely (`46ed311` is the one change since 0.10.7). `playback_test` reads the steps by name
  and prints them under its old labels, so the report stays comparable.
- **What is ours alone lives in files of ours.** The parts of `CDX11VideoProcessor` upstream
  has nothing of are in `DX11VideoProcessorDlss.cpp`, `...Mpv.cpp`, `...Present.cpp`,
  `...Cadence.cpp`, `...Clean.cpp`, `...HdrCurve.cpp`, `...Sharpen.cpp` and `...Stats.cpp`;
  `DX11VideoProcessor.cpp` keeps upstream's code with ours grafted in where
  it has to be. Moving them out on 25 October 2026 took 1 812 of the 3 071 lines we had
  added to upstream's file out of it, and its contact points with ours from 181 to 140. A
  trial merge with upstream as fetched that day still gave the same 7 conflicts there, all
  in code both sides change: the gain is in what there is to read, not in what conflicts.
  A new function of ours goes in one of those files, and a helper of upstream's that it
  needs is declared in `DX11VideoProcessorShared.h`, not copied. `VideoRenderer.cpp` is kept
  the same way: the settings, the presets and the keys are in `VideoRendererSettings.cpp`,
  the HDR curve's tune in `VideoRendererHdrTune.cpp`. In December 2026 our parts of
  `Configure`, `UpdateTexures`, `Process` and `Render` followed, each a function called where
  the text was, and the settings: of upstream 0.11.1's files, `DX11VideoProcessor.cpp` went
  from 1 939 lines of ours to 1 334, `VideoRenderer.cpp` from 1 415 to 520 and `PropPage.cpp`
  from 271 to none.
- **A compute pass sets no render target of its own.** If the caller has just drawn into a
  texture the pass reads, that texture is still bound as a render target and Direct3D
  silently drops its shader resource view: the pass reads zeros. It cost a black picture
  with ArtCNN and a green wash with FSRCNNX on chroma. Any dispatch placed after a draw
  needs `OMSetRenderTargets(0, nullptr, nullptr)` first. Symptom to recognise: a plane that
  reads *exactly* zero — black for luma, green for chroma.
- **Resource numbers.** Ours live in reserved ranges (see the head of `Source/resource.h`)
  precisely so a merge can never give two resources the same number. Section 5 of the
  pre-flight checks it. Never number a new resource inside upstream's range.
- **Resource names.** The ranges keep the numbers apart, not the names. We had called our
  DLSS 5 NR box `IDC_CHECK20` (1200) when upstream's numbering stopped at 1065; 0.11 gave
  the same name to its Measured peak box (1040). `resource.h` then conflicted on two
  `#define`s of one name, and keeping either would have made every use of the name on the
  other side drive the wrong control, with no error anywhere. Ours became
  `IDC_DLSSNR_ENABLE`. Section 5 of the pre-flight now lists such names too: rename ours,
  and every use of it in our files, before resolving `resource.h`. A new control of ours
  takes a name that says what it is, never the next free `IDC_CHECKnn`.
- **Generated files.** `Source/Upscale/MpvShaderTables.h` and the marked blocks of
  `compile_shaders.cmd` and `MpcVideoRenderer.rc2` are written by
  `Shaders/mpv/mpv_shaders.py`. Regenerate, never merge them by hand.
- **Settings are saved by name**, never by position, and are rows of one table: `kSettings` in
  `Source/VideoRendererSettings.cpp`, read and written by the same two functions for the
  filter's own key and the presets'. Upstream has a line a setting in the constructor and
  another in `SaveSettings`, under a list of `OPT_*` names, none of which `VideoRenderer.cpp`
  holds here any more: a setting it adds conflicts there. Resolve it by leaving its lines out
  and giving the table a row, with upstream's name, default and range. The enum values in
  `Settings_t` are append-only for the same reason, and the two scaling lists carry their
  value as combo item data so their order can change without moving anybody's setting.
- **`IVideoRenderer` and `Settings_t` are upstream's, plus ours at the end.** The interface
  keeps upstream's identifier, so anything built against upstream's header finds each method
  by its place in the table and each field by its offset. A method or a field of ours put in
  the middle moves every one of upstream's that follows it, and nothing says a word: it
  compiles, it links, `QueryInterface` succeeds. Measured, when `GetVideoProcessorUse()` sat
  in the middle of the interface: setting any option on a stock build did nothing at all,
  because the call landed one slot along -- our `SetSettings` reached upstream's
  `SaveSettings`, which wrote its own defaults to the registry. Append, always, and if the
  `settings kept:` line of `playback_test --file` ever disagrees with what was asked for,
  this is why.
- **Batch files.** `.gitattributes` has git write every `*.cmd` and `*.bat` to the working
  folder with Windows line endings, because cmd.exe loses labels in one with Unix endings
  (`CLAUDE.md` says how). What git stores is left alone -- Unix endings, upstream's own
  blobs -- so a merge sees nothing of the rule: the 0.10.8 merge played again with it gave
  the same two conflicts, both replayed by `git rerere`, and the same files. Do not go the
  other way and commit a batch file with Windows endings in it. Every line then differs from
  upstream's, and the first change upstream makes to the file is a conflict the size of the
  file: 439 lines for `build_mpcvr.cmd`, tried. `-X ignore-cr-at-eol` hides that conflict
  and leaves the file with both kinds of ending.
- **A known conflict point**, already met: the order of `superRes` and `rtxHDR` in
  `InitializeD3D11VP` (upstream moved it; keep their order, keep our condition).
- **Upstream's settings page is upstream's text**: `Source/PropPage.cpp`, `PropPage.h` and the
  `IDD_MAINPROPPAGE` dialog are theirs to the byte, and nobody can open that page
  (`dllmain.cpp` makes ours for its CLSID). A change of theirs there merges by itself; what
  it adds for the user -- a new box, a new entry in a list -- goes in `Source/SettingsPage/`
  by hand, and what it saves in the settings' table. The information page in the same file is the one in use.
- **Upstream's Super Resolution test under Windows' automatic colour management** lives in
  `VPSuperResAllowed` (`Source/DX11VideoProcessorDlss.cpp`), not where upstream asks it.
  This fork asks it once for each turn of the processor, with the depth that turn takes:
  ten bits after DLSS 5 NR. And where upstream refuses Super Resolution under ACM, the
  first turn writes eight bits instead (`VPSuperResOutputsEightBits`), as on an HDR
  desktop. A change upstream makes to that test, or to `m_bACMEnabled`, is carried there.
  `ACM: On` in the statistics is shown for any display (`SetDisplayInfo` in
  `Source/VideoProcessor.cpp`); upstream shows it only for one that can show HDR.

## If a merge ever goes badly wrong

The fork's work is 15 commits on a linear branch. `git rebase --onto <new upstream>
<old base> dlss5` replays them one at a time, which turns one big merge into fifteen small
ones and says exactly which of our changes upstream broke. It rewrites history, so do it on
a scratch branch and only if merging has failed.
