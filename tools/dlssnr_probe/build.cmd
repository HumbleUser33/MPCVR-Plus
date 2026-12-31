@ECHO OFF
REM Builds the DLSS 5 NR probe and the caller shim it needs.
REM The shim source is shared with the NgxShim project -- there is only one copy.

SETLOCAL
PUSHD %~dp0

REM The batch files have to have Windows line endings: with Unix ones cmd.exe loses
REM labels, and a step of the battery was once left out that way. Git writes them so,
REM but a tool that rewrites one can put Unix endings back without git showing it.
python ..\batch_endings.py || EXIT /B 1

FOR /F "usebackq tokens=*" %%i IN (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath`) DO SET VSPATH=%%i
IF "%VSPATH%"=="" (
  ECHO Visual Studio not found.
  EXIT /B 1
)

REM The compiler the filter is built with, so that the tools measure the code a release
REM carries. Under Visual Studio 2026 that is the v143 one when it is installed with its
REM MFC -- the rule of Directory.Build.props, which says why. Under Visual Studio 2022 the
REM same lines name the compiler it would have taken anyway.
SET VCVER=
SET "V143=%VSPATH%\VC\Auxiliary\Build\Microsoft.VCToolsVersion.v143.default.txt"
IF EXIST "%V143%" FOR /F "usebackq tokens=*" %%v IN ("%V143%") DO (
  IF EXIST "%VSPATH%\VC\Tools\MSVC\%%v\atlmfc\include\afx.h" SET VCVER=-vcvars_ver=%%v
)
CALL "%VSPATH%\Common7\Tools\VsDevCmd.bat" -arch=amd64 -host_arch=amd64 -no_logo %VCVER% || EXIT /B 1
ECHO MSVC %VCToolsVersion%

ECHO Building the caller shim (nvngx.dll)...
cl /nologo /EHsc /std:c++20 /O2 /MT /LD "..\..\NgxShim\ngxshim.cpp" /Fe:nvngx.dll ^
   /link /DEF:"..\..\NgxShim\ngxshim.def" || EXIT /B 1

ECHO Building the probe...
SET MH=..\..\external\minhook\src
cl /nologo /EHsc /std:c++20 /O2 /MT probe.cpp ^
   "%MH%\hook.c" "%MH%\buffer.c" "%MH%\trampoline.c" "%MH%\hde\hde64.c" ^
   /Fe:dlssnr_probe.exe || EXIT /B 1

ECHO Building the harness (compiles the filter's own DLSS code)...
SET SRC=..\..\Source
REM The filter's project looks in Include as well: Helper.h takes MediaTypes.h and
REM IMediaSideData.h from there since upstream 0.10.9.
SET INC=..\..\Include
REM The stabilizer's shaders, compiled and embedded the way the filter does it
REM (Shaders\compile_shaders.cmd, Source\res\MpcVideoRenderer.rc2).
SET SH=..\..\Shaders\d3d11
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_stab_flowframe.cso "%SH%\ps_dlss_stabilize.hlsl" /DPASS=0 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_stab_flowmotion.cso "%SH%\ps_dlss_stabilize.hlsl" /DPASS=1 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_stab_stabilize.cso "%SH%\ps_dlss_stabilize.hlsl" /DPASS=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_stab_sharp.cso "%SH%\ps_dlss_stabilize.hlsl" /DPASS=2 /DSHARP=1 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_stab_snapmotion.cso "%SH%\ps_dlss_stabilize.hlsl" /DPASS=3 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_5_0 /Fo ps_dlss_stab_blockmotion.cso "%SH%\ps_dlss_stabilize.hlsl" /DPASS=4 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_dlss_global_motion.cso "%SH%\cs_dlss_global_motion.hlsl" >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_dlss_global_step.cso "%SH%\cs_dlss_global_refine.hlsl" /DPASS=1 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_dlss_global_solve.cso "%SH%\cs_dlss_global_refine.hlsl" /DPASS=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_dlss_global_blur.cso "%SH%\cs_dlss_global_refine.hlsl" /DPASS=3 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_dlss_scene_cut.cso "%SH%\cs_dlss_scene_cut.hlsl" /DPASS=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_dlss_scene_sums.cso "%SH%\cs_dlss_scene_cut.hlsl" /DPASS=1 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_compose_diff.cso "%SH%\ps_dlss_compose.hlsl" /DPASS=0 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_compose_joint.cso "%SH%\ps_dlss_compose.hlsl" /DPASS=1 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_compose_sums.cso "%SH%\ps_dlss_compose.hlsl" /DPASS=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_compose_ab.cso "%SH%\ps_dlss_compose.hlsl" /DPASS=3 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_compose_abx.cso "%SH%\ps_dlss_compose.hlsl" /DPASS=4 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_compose_aby.cso "%SH%\ps_dlss_compose.hlsl" /DPASS=5 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_compose_guided.cso "%SH%\ps_dlss_compose.hlsl" /DPASS=6 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_compose_reducex.cso "%SH%\ps_dlss_compose.hlsl" /DPASS=7 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_compose_reducey.cso "%SH%\ps_dlss_compose.hlsl" /DPASS=8 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_dlss_compose_effect.cso "%SH%\ps_dlss_compose.hlsl" /DPASS=9 >NUL || EXIT /B 1
REM The cadence slips: their scene cut frame, and EchoStorm's motion and synthesis.
fxc /nologo /O2 /T cs_5_0 /Fo cs_scene_cut_luma.cso "%SH%\cs_scene_cut_luma.hlsl" >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_grid_measure1.cso "%SH%\cs_deblock_grid.hlsl" /DPASS=0 /DCHANNELS=1 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_grid_measure2.cso "%SH%\cs_deblock_grid.hlsl" /DPASS=0 /DCHANNELS=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_grid_decide.cso "%SH%\cs_deblock_grid.hlsl" /DPASS=1 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_grid_filter1.cso "%SH%\cs_deblock_grid.hlsl" /DPASS=2 /DCHANNELS=1 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_grid_filter2.cso "%SH%\cs_deblock_grid.hlsl" /DPASS=2 /DCHANNELS=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_grain_sums.cso "%SH%\cs_grain_dose.hlsl" /DPASS=0 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_grain_dose.cso "%SH%\cs_grain_dose.hlsl" /DPASS=1 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_5_0 /Fo ps_grain.cso "%SH%\ps_grain.hlsl" /DQUANTIZATION=255 >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_5_0 /Fo ps_grain_10.cso "%SH%\ps_grain.hlsl" /DQUANTIZATION=1023 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_means2.cso "%SH%\cs_deblock_net.hlsl" /DPASS=0 /DPLANES=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_means3.cso "%SH%\cs_deblock_net.hlsl" /DPASS=0 /DPLANES=3 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_halve.cso "%SH%\cs_deblock_net.hlsl" /DPASS=1 /DPLANES=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_first2.cso "%SH%\cs_deblock_net.hlsl" /DPASS=2 /DPLANES=2 /DLAYER=0 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_first3.cso "%SH%\cs_deblock_net.hlsl" /DPASS=2 /DPLANES=3 /DLAYER=0 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_down.cso "%SH%\cs_deblock_net.hlsl" /DPASS=3 /DPLANES=2 /DLAYER=1 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_middle1.cso "%SH%\cs_deblock_net.hlsl" /DPASS=4 /DPLANES=2 /DLAYER=2 /DDILATION=1 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_middle2.cso "%SH%\cs_deblock_net.hlsl" /DPASS=4 /DPLANES=2 /DLAYER=3 /DDILATION=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_middle3.cso "%SH%\cs_deblock_net.hlsl" /DPASS=4 /DPLANES=2 /DLAYER=4 /DDILATION=4 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_middle4.cso "%SH%\cs_deblock_net.hlsl" /DPASS=4 /DPLANES=2 /DLAYER=5 /DDILATION=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_middle5.cso "%SH%\cs_deblock_net.hlsl" /DPASS=4 /DPLANES=2 /DLAYER=6 /DDILATION=1 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_up.cso "%SH%\cs_deblock_net.hlsl" /DPASS=5 /DPLANES=2 /DLAYER=7 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_join.cso "%SH%\cs_deblock_net.hlsl" /DPASS=6 /DPLANES=2 /DLAYER=8 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_last2.cso "%SH%\cs_deblock_net.hlsl" /DPASS=7 /DPLANES=2 /DLAYER=9 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_last3.cso "%SH%\cs_deblock_net.hlsl" /DPASS=7 /DPLANES=3 /DLAYER=9 >NUL || EXIT /B 1
REM The same with their weights read from a buffer, for another network (--net) and to check the first against
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_any_first2.cso "%SH%\cs_deblock_net.hlsl" /DPASS=2 /DPLANES=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_any_first3.cso "%SH%\cs_deblock_net.hlsl" /DPASS=2 /DPLANES=3 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_any_down.cso "%SH%\cs_deblock_net.hlsl" /DPASS=3 /DPLANES=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_any_middle.cso "%SH%\cs_deblock_net.hlsl" /DPASS=4 /DPLANES=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_any_up.cso "%SH%\cs_deblock_net.hlsl" /DPASS=5 /DPLANES=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_any_join.cso "%SH%\cs_deblock_net.hlsl" /DPASS=6 /DPLANES=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_any_last2.cso "%SH%\cs_deblock_net.hlsl" /DPASS=7 /DPLANES=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_any_last3.cso "%SH%\cs_deblock_net.hlsl" /DPASS=7 /DPLANES=3 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_any_deep.cso "%SH%\cs_deblock_net.hlsl" /DPASS=8 /DPLANES=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_any_rise.cso "%SH%\cs_deblock_net.hlsl" /DPASS=9 /DPLANES=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_lines.cso "%SH%\cs_deblock_net.hlsl" /DPASS=11 /DPLANES=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_bends.cso "%SH%\cs_deblock_net.hlsl" /DPASS=12 /DPLANES=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_store2.cso "%SH%\cs_deblock_net.hlsl" /DPASS=10 /DPLANES=2 >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_net_store3.cso "%SH%\cs_deblock_net.hlsl" /DPASS=10 /DPLANES=3 >NUL || EXIT /B 1
FOR %%p IN (0 1 2 3 4 5) DO fxc /nologo /O2 /T cs_5_0 /Fo cs_echo_flow%%p.cso "%SH%\cs_echo_flow.hlsl" /DPASS=%%p >NUL || EXIT /B 1
FOR %%e IN (Luma TileMode Decide Apply) DO fxc /nologo /O2 /T cs_5_0 /Fo cs_echo_fix_%%e.cso "%SH%\cs_echo_flowfix.hlsl" /E %%e >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_motion_view.cso "%SH%\ps_motion_view.hlsl" >NUL || EXIT /B 1
FOR %%e IN (Clear Err0 Box5 ErrA Splat Hyp1 Hyp2 Holes Synth GrainStat MakeView) DO fxc /nologo /O2 /T cs_5_0 /Fo cs_echo_synth_%%e.cso "%SH%\cs_echo_synth.hlsl" /E %%e >NUL || EXIT /B 1
FOR %%e IN (Half Field Refine Median FromA Own Keep Judge Weigh Draw Grain) DO fxc /nologo /O2 /T cs_5_0 /Fo cs_echo_judge_%%e.cso "%SH%\cs_echo_judge.hlsl" /E %%e >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_echo_judge_features.cso echo_judge\features.hlsl /E Features >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_echo_judge_featuresL.cso echo_judge\features.hlsl /E Features /DLEARNED >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_echo_judge_JudgeL.cso "%SH%\cs_echo_judge.hlsl" /E Judge /DLEARNED >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_echo_judge_WeighL.cso "%SH%\cs_echo_judge.hlsl" /E Weigh /DLEARNED >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_half.cso "%SH%\cs_occ3_net.hlsl" /E main /DHALF >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_quarter.cso "%SH%\cs_occ3_net.hlsl" /E main /DQUARTER >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_small.cso "%SH%\cs_occ3_net.hlsl" /E main /DSMALL >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_fields.cso "%SH%\cs_occ3_net.hlsl" /E main /DFIELDS >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_coarse.cso "%SH%\cs_occ3_net.hlsl" /E main /DCOARSE >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_coarsemean.cso "%SH%\cs_occ3_net.hlsl" /E main /DCOARSEMEAN >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_floor.cso "%SH%\cs_occ3_net.hlsl" /E main /DFLOOR >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_blocks.cso "%SH%\cs_occ3_motion.hlsl" /E Blocks >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_try32.cso "%SH%\cs_occ3_motion.hlsl" /E Try >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_settle32.cso "%SH%\cs_occ3_motion.hlsl" /E Settle >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_take32.cso "%SH%\cs_occ3_motion.hlsl" /E Take >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_try16.cso "%SH%\cs_occ3_motion.hlsl" /E Try /DSMALL >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_settle16.cso "%SH%\cs_occ3_motion.hlsl" /E Settle /DSMALL >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_take16.cso "%SH%\cs_occ3_motion.hlsl" /E Take /DSMALL >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_carry.cso "%SH%\cs_occ3_net.hlsl" /E main /DCARRY >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_own.cso "%SH%\cs_occ3_net.hlsl" /E main /DOWN >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_way.cso "%SH%\cs_occ3_net.hlsl" /E main /DWAY >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_tries.cso "%SH%\cs_occ3_net.hlsl" /E main /DTRIES >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_gather.cso "%SH%\cs_occ3_net.hlsl" /E main /DGATHER >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_score.cso "%SH%\cs_occ3_net.hlsl" /E main /DSCORE >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_weigh.cso "%SH%\cs_occ3_net.hlsl" /E main /DWEIGH >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_smooth.cso "%SH%\cs_occ3_net.hlsl" /E main /DSMOOTH >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_draw.cso "%SH%\cs_occ3_net.hlsl" /E main /DDRAW >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_sketch0.cso "%SH%\occ3_net\sketch0.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_sketch1.cso "%SH%\occ3_net\sketch1.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_look.cso "%SH%\occ3_net\look.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_down16.cso "%SH%\occ3_net\down16.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_mid16.cso "%SH%\occ3_net\mid16.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_down32.cso "%SH%\occ3_net\down32.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_deep0.cso "%SH%\occ3_net\deep0.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_deep1.cso "%SH%\occ3_net\deep1.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_up16.cso "%SH%\occ3_net\up16.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_join16.cso "%SH%\occ3_net\join16.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_up8.cso "%SH%\occ3_net\up8.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_join8.cso "%SH%\occ3_net\join8.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_last8.cso "%SH%\occ3_net\last8.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_correct.cso "%SH%\occ3_net\correct.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_net_context.cso "%SH%\occ3_net\context.hlsl" /E main >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_tries_rife.cso "%SH%\cs_occ3_net.hlsl" /E main /DTRIES /DRIFE >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_score_rife.cso "%SH%\cs_occ3_net.hlsl" /E main /DSCORE /DRIFE >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ3_weigh_rife.cso "%SH%\cs_occ3_net.hlsl" /E main /DWEIGH /DRIFE >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_rife_motion.cso "%SH%\..\d3d12\cs_rife_unpack.hlsl" /DMOTION >NUL || EXIT /B 1
FOR %%e IN (Luma Refine Fill Down VecDown Up Merge) DO fxc /nologo /O2 /T cs_5_0 /Fo cs_motion_edge_%%e.cso "%SH%\cs_motion_edge.hlsl" /E %%e >NUL || EXIT /B 1
fxc /nologo /O2 /T cs_5_0 /Fo cs_occ_synth.cso "%SH%\cs_occ_synth.hlsl" /E OccSynth >NUL || EXIT /B 1
FOR %%e IN (pack unpack) DO fxc /nologo /O2 /T cs_5_0 /Fo cs_rife_%%e.cso "%SH%\..\d3d12\cs_rife_%%e.hlsl" >NUL || EXIT /B 1
rc /nologo /fo detector_shaders.res detector_shaders.rc || EXIT /B 1

REM ONNX Runtime with DirectML, when it has been fetched into external\onnxruntime.
REM Without it the suite builds and runs, minus the neural rows.
SET ORT=..\..\external\onnxruntime\onnxruntime
SET DML=..\..\external\onnxruntime\directml
SET ORTFLAGS=
SET ORTLIB=
IF EXIST "%ORT%\build\native\include\onnxruntime_cxx_api.h" (
  ECHO   with ONNX Runtime and DirectML
  SET ORTFLAGS=/DHAVE_ONNXRUNTIME /I%ORT%\build\native\include
  SET ORTLIB=%ORT%\runtimes\win-x64\native\onnxruntime.lib
  COPY /Y "%ORT%\runtimes\win-x64\native\onnxruntime.dll" . >NUL
  COPY /Y "%DML%\bin\x64-win\DirectML.dll" . >NUL
)

REM EchoStorm's own code, when it has been fetched into external\framegen\echostorm (as the
REM frame generation branch has it): --tcadencemade then checks the filter's Direct3D 11
REM port of its synthesis against it, and --techoperf times its motion and synthesis beside
REM the port's. Without it the suites run, minus those.
SET ECHOS=..\..\external\framegen\echostorm
SET ECHOFLAGS=
SET ECHOSRC=
IF EXIST "%ECHOS%\engine\own_synth.cpp" (
  ECHO   with EchoStorm's own code, for the port check
  SET ECHOFLAGS=/DHAVE_ECHOSTORM /I%ECHOS%
  SET ECHOSRC=%ECHOS%\engine\own_synth.cpp %ECHOS%\engine\flow_estimator.cpp %ECHOS%\engine\flow_fix.cpp
)

cl /nologo /EHsc /std:c++20 /O2 /MT /DNOMINMAX /DWINVER=0x0601 /D_WIN32_WINNT=0x0601 ^
   /DUNICODE /D_UNICODE /I"%INC%" /I"%SRC%" %ORTFLAGS% %ECHOFLAGS% harness.cpp %ORTLIB% %ECHOSRC% ^
   "%SRC%\DLSS\DlssNR.cpp" "%SRC%\DLSS\DlssOpticalFlow.cpp" "%SRC%\DLSS\DlssStabilizer.cpp" "%SRC%\Motion\MotionStage.cpp" ^
   "%SRC%\DLSS\DlssSR.cpp" "%SRC%\DLSS\DlssCompose.cpp" "%SRC%\Upscale\MpvShader.cpp" ^
   "%SRC%\DX11Helper.cpp" "%SRC%\Utils\Util.cpp" "%SRC%\Logo\LogoAnalysis.cpp" ^
   "%SRC%\Times.cpp" "%SRC%\DLSS\DlssTiming.cpp" "%SRC%\Cadence\SceneCut.cpp" "%SRC%\Clean\Deblock.cpp" "%SRC%\Clean\Grain.cpp" "%SRC%\FrameGen\echo\EchoFlow.cpp" ^
   "%SRC%\FrameGen\echo\EchoSynth11.cpp" "%SRC%\FrameGen\FrameMaker.cpp" "%SRC%\FrameGen\ScreenRate.cpp" "%SRC%\FrameGen\vfg\VfgGenerator.cpp" ^
   "%SRC%\FrameGen\rife\RifeGenerator.cpp" ^
   "%SRC%\FrameGen\EdgeAegis.cpp" ^
   "%SRC%\FrameGen\occ\OccSynth11.cpp" "%SRC%\FrameGen\occ\OccSynth3.cpp" ^
   "%MH%\hook.c" "%MH%\buffer.c" "%MH%\trampoline.c" "%MH%\hde\hde64.c" ^
   detector_shaders.res /Fe:dlssnr_harness.exe || EXIT /B 1

ECHO Building the video processor rebuild test (the paused green frame)...
REM /wd4838 as common.props has it for the filter: D3D11VP.cpp, upstream's, puts an int
REM into a UINT field where it asks for Super Resolution and RTX Video HDR.
cl /nologo /EHsc /std:c++20 /O2 /MT /wd4838 /DNOMINMAX /DWINVER=0x0601 /D_WIN32_WINNT=0x0601 ^
   /DUNICODE /D_UNICODE /I"%INC%" /I"%SRC%" vp_rebuild_test.cpp ^
   "%SRC%\D3D11VP.cpp" "%SRC%\DX11Helper.cpp" ^
   /Fe:vp_rebuild_test.exe /link strmiids.lib || EXIT /B 1

ECHO Building the video processor probe (what it does with 4:2:0 and with 4:4:4)...
cl /nologo /EHsc /std:c++20 /O2 /MT /wd4838 /DNOMINMAX /DWINVER=0x0601 /D_WIN32_WINNT=0x0601 ^
   /DUNICODE /D_UNICODE /I"%INC%" /I"%SRC%" vp444_probe.cpp shader444_guids.cpp ^
   "%SRC%\D3D11VP.cpp" "%SRC%\DX11Helper.cpp" "%SRC%\VPChromaPlace.cpp" ^
   "%SRC%\Shaders.cpp" "%SRC%\Helper.cpp" "%SRC%\csputils.cpp" ^
   "%SRC%\Utils\Util.cpp" "%SRC%\Utils\CPUInfo.cpp" ^
   /Fe:vp444_probe.exe /link strmiids.lib windowscodecs.lib mfuuid.lib || EXIT /B 1

ECHO Building the 4:4:4 chroma pass test (the shaders the filter generates, compiled)...
cl /nologo /EHsc /std:c++20 /O2 /MT /DNOMINMAX /DWINVER=0x0601 /D_WIN32_WINNT=0x0601 ^
   /DUNICODE /D_UNICODE /I"%INC%" /I"%SRC%" shader444_test.cpp shader444_guids.cpp ^
   "%SRC%\Shaders.cpp" "%SRC%\Helper.cpp" "%SRC%\csputils.cpp" ^
   "%SRC%\Utils\Util.cpp" "%SRC%\Utils\CPUInfo.cpp" "%SRC%\DX11Helper.cpp" ^
   /Fe:shader444_test.exe /link strmiids.lib windowscodecs.lib mfuuid.lib || EXIT /B 1

ECHO Building the playback test (render ahead in a DirectShow graph, needs the x64 filter built)...
cl /nologo /EHsc /std:c++20 /O2 /MT /DNOMINMAX /DWINVER=0x0601 /D_WIN32_WINNT=0x0601 /DNDEBUG ^
   /DUNICODE /D_UNICODE /I"%INC%" /I"%SRC%" /I"..\..\external\BaseClasses" playback_test.cpp ^
   /Fe:playback_test.exe /link "..\..\_bin\lib\Release_x64\BaseClasses.lib" dbghelp.lib d3d11.lib ^
   /MANIFEST:EMBED /MANIFESTINPUT:playback_test.manifest || EXIT /B 1

ECHO Building the player tap (the reported freeze, against the installed player)...
cl /nologo /EHsc /std:c++20 /O2 /MT /DNOMINMAX /DWINVER=0x0601 /D_WIN32_WINNT=0x0601 ^
   /DUNICODE /D_UNICODE player_tap.cpp ^
   /Fe:player_tap.exe /link dbghelp.lib d3d11.lib dxgi.lib || EXIT /B 1

ECHO Building the freeze dump (what a frozen player is waiting for)...
cl /nologo /EHsc /std:c++20 /O2 /MT /DNOMINMAX /DWINVER=0x0601 /D_WIN32_WINNT=0x0601 ^
   /DUNICODE /D_UNICODE freeze_dump.cpp ^
   /Fe:freeze_dump.exe /link dbghelp.lib || EXIT /B 1

ECHO Building the player driver (a real MPC-HC taken through the renderer's options)...
cl /nologo /EHsc /std:c++20 /O2 /MT mpchc_drive.cpp ^
   /Fe:mpchc_drive.exe /link user32.lib gdi32.lib || EXIT /B 1

ECHO Building the OSD audio test (which input the statistics follow, rampageX's cases)...
cl /nologo /EHsc /std:c++20 /O2 /MT osd_audio_test.cpp ^
   /Fe:osd_audio_test.exe || EXIT /B 1

ECHO Building the OSD draw test (the statistics in one call a colour, with the filter's font)...
fxc /nologo /O2 /T vs_4_0 /Fo vs_simple.cso "%SH%\vs_simple.hlsl" >NUL || EXIT /B 1
fxc /nologo /O2 /T ps_4_0 /Fo ps_font.cso "%SH%\ps_font.hlsl" >NUL || EXIT /B 1
rc /nologo /fo osd_draw_shaders.res osd_draw_shaders.rc || EXIT /B 1
REM /wd4838 as common.props has it for the filter: FontBitmap.h narrows its rectangles.
cl /nologo /EHsc /std:c++20 /O2 /MT /wd4838 /DNOMINMAX /DWINVER=0x0601 /D_WIN32_WINNT=0x0601 ^
   /DUNICODE /D_UNICODE /I"%INC%" /I"%SRC%" osd_draw_test.cpp ^
   "%SRC%\D3DUtil\D3D11Font.cpp" "%SRC%\DX11Helper.cpp" "%SRC%\Utils\Util.cpp" ^
   osd_draw_shaders.res /Fe:osd_draw_test.exe || EXIT /B 1

ECHO Building the cadence watch (what the screen showed, image by image)...
cl /nologo /EHsc /std:c++20 /O2 /MT /DUNICODE /D_UNICODE cadence_watch.cpp ^
   /Fe:cadence_watch.exe || EXIT /B 1

DEL /Q *.obj *.exp *.cso *.res 2>NUL

ECHO.
ECHO Run dlssnr_harness.exe, vp_rebuild_test.exe, shader444_test.exe and playback_test.exe
ECHO before putting a build in the player.
ECHO.
ECHO Done. Usage:
ECHO   dlssnr_probe.exe                  report only, nothing altered
ECHO   dlssnr_probe.exe --spoof-auto     report the architecture the DLL asks for
ECHO   dlssnr_probe.exe --spoof 1B0      report a specific architecture id
ECHO.
ECHO   other flags: --dll ^<path^>  --w 1920  --h 1080  --no-shim
POPD
