@ECHO OFF
REM (C) 2018-2023 see Authors.txt
REM
REM This file is part of MPC-BE.
REM
REM MPC-BE is free software; you can redistribute it and/or modify
REM it under the terms of the GNU General Public License as published by
REM the Free Software Foundation; either version 3 of the License, or
REM (at your option) any later version.
REM
REM MPC-BE is distributed in the hope that it will be useful,
REM but WITHOUT ANY WARRANTY; without even the implied warranty of
REM MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
REM GNU General Public License for more details.
REM
REM You should have received a copy of the GNU General Public License
REM along with this program.  If not, see <http://www.gnu.org/licenses/>.

PUSHD %~dp0

IF /I %PROCESSOR_ARCHITECTURE%==AMD64 (
  SET fxcfolder=x64
) ELSE (
  SET fxcfolder=x86
)

SET fxcexe="%ProgramFiles(x86)%\Windows Kits\10\bin\10.0.19041.0\%fxcfolder%\fxc.exe"
IF EXIST %fxcexe% GOTO fxc_OK
SET fxcexe="%ProgramFiles(x86)%\Windows Kits\10\bin\10.0.18362.0\%fxcfolder%\fxc.exe"
IF EXIST %fxcexe% GOTO fxc_OK
SET fxcexe="%ProgramFiles(x86)%\Windows Kits\10\bin\10.0.17763.0\%fxcfolder%\fxc.exe"
IF EXIST %fxcexe% GOTO fxc_OK
SET fxcexe="%ProgramFiles(x86)%\Windows Kits\10\bin\%fxcfolder%\fxc.exe"
IF EXIST %fxcexe% GOTO fxc_OK
SET fxcexe="%ProgramFiles(x86)%\Windows Kits\8.1\bin\%fxcfolder%\fxc.exe"
IF EXIST %fxcexe% GOTO fxc_OK

SET fxcexe="fxc.exe"
where /q %fxcexe%
IF %ERRORLEVEL% EQU 0 goto fxc_Ok

CALL :SubColorText "0C" "fxc.exe not found!" & ECHO.
EXIT /B

:fxc_OK

SET workdir=..\_bin\shaders
IF NOT EXIST "%workdir%\" MKDIR "%workdir%"

CALL :SubColorText "0A" "=== Compiling D3D9 shaders ===" & ECHO.

SET fxc_ps3=%fxcexe% /nologo /O2 /T ps_3_0

%fxc_ps3% /Fo "%workdir%\resizer_mitchell4_x.cso"        "d3d9\interpolation_spline4.hlsl" /DMETHOD=0 /DAXIS=0
%fxc_ps3% /Fo "%workdir%\resizer_mitchell4_y.cso"        "d3d9\interpolation_spline4.hlsl" /DMETHOD=0 /DAXIS=1
%fxc_ps3% /Fo "%workdir%\resizer_catmull4_x.cso"         "d3d9\interpolation_spline4.hlsl" /DMETHOD=1 /DAXIS=0
%fxc_ps3% /Fo "%workdir%\resizer_catmull4_y.cso"         "d3d9\interpolation_spline4.hlsl" /DMETHOD=1 /DAXIS=1
%fxc_ps3% /Fo "%workdir%\resizer_lanczos2_x.cso"         "d3d9\interpolation_lanczos2.hlsl" /DAXIS=0
%fxc_ps3% /Fo "%workdir%\resizer_lanczos2_y.cso"         "d3d9\interpolation_lanczos2.hlsl" /DAXIS=1
%fxc_ps3% /Fo "%workdir%\resizer_lanczos3_x.cso"         "d3d9\interpolation_lanczos3.hlsl" /DAXIS=0
%fxc_ps3% /Fo "%workdir%\resizer_lanczos3_y.cso"         "d3d9\interpolation_lanczos3.hlsl" /DAXIS=1

%fxc_ps3% /Fo "%workdir%\downscaler_box_x.cso"           "d3d9\convolution.hlsl" /DFILTER=0 /DAXIS=0
%fxc_ps3% /Fo "%workdir%\downscaler_box_y.cso"           "d3d9\convolution.hlsl" /DFILTER=0 /DAXIS=1
%fxc_ps3% /Fo "%workdir%\downscaler_bilinear_x.cso"      "d3d9\convolution.hlsl" /DFILTER=1 /DAXIS=0
%fxc_ps3% /Fo "%workdir%\downscaler_bilinear_y.cso"      "d3d9\convolution.hlsl" /DFILTER=1 /DAXIS=1
%fxc_ps3% /Fo "%workdir%\downscaler_hamming_x.cso"       "d3d9\convolution.hlsl" /DFILTER=2 /DAXIS=0
%fxc_ps3% /Fo "%workdir%\downscaler_hamming_y.cso"       "d3d9\convolution.hlsl" /DFILTER=2 /DAXIS=1
%fxc_ps3% /Fo "%workdir%\downscaler_bicubic05_x.cso"     "d3d9\convolution.hlsl" /DFILTER=3 /DAXIS=0 /DA=-0.5
%fxc_ps3% /Fo "%workdir%\downscaler_bicubic05_y.cso"     "d3d9\convolution.hlsl" /DFILTER=3 /DAXIS=1 /DA=-0.5
%fxc_ps3% /Fo "%workdir%\downscaler_bicubic15_x.cso"     "d3d9\convolution.hlsl" /DFILTER=3 /DAXIS=0 /DA=-1.5
%fxc_ps3% /Fo "%workdir%\downscaler_bicubic15_y.cso"     "d3d9\convolution.hlsl" /DFILTER=3 /DAXIS=1 /DA=-1.5
%fxc_ps3% /Fo "%workdir%\downscaler_lanczos_x.cso"       "d3d9\convolution.hlsl" /DFILTER=4 /DAXIS=0
%fxc_ps3% /Fo "%workdir%\downscaler_lanczos_y.cso"       "d3d9\convolution.hlsl" /DFILTER=4 /DAXIS=1
%fxc_ps3% /Fo "%workdir%\downscaler_spline36_x.cso"      "d3d9\convolution.hlsl" /DFILTER=5 /DAXIS=0
%fxc_ps3% /Fo "%workdir%\downscaler_spline36_y.cso"      "d3d9\convolution.hlsl" /DFILTER=5 /DAXIS=1

%fxc_ps3% /Fo "%workdir%\convert_yuy2.cso"               "d3d9\convert_color.hlsl" /DC_YUY2=3

CALL :SubColorText "0A" "=== Compiling D3D11 shaders ===" & ECHO.

SET fxc_ps4=%fxcexe% /nologo /O2 /T ps_4_0

%fxc_ps4% /Fo "%workdir%\ps_resizer_mitchell4_x.cso"     "d3d11\ps_interpolation_spline4.hlsl" /DMETHOD=0 /DAXIS=0
%fxc_ps4% /Fo "%workdir%\ps_resizer_mitchell4_y.cso"     "d3d11\ps_interpolation_spline4.hlsl" /DMETHOD=0 /DAXIS=1
%fxc_ps4% /Fo "%workdir%\ps_resizer_catmull4_x.cso"      "d3d11\ps_interpolation_spline4.hlsl" /DMETHOD=1 /DAXIS=0
%fxc_ps4% /Fo "%workdir%\ps_resizer_catmull4_y.cso"      "d3d11\ps_interpolation_spline4.hlsl" /DMETHOD=1 /DAXIS=1
%fxc_ps4% /Fo "%workdir%\ps_resizer_lanczos2_x.cso"      "d3d11\ps_interpolation_lanczos2.hlsl" /DAXIS=0
%fxc_ps4% /Fo "%workdir%\ps_resizer_lanczos2_y.cso"      "d3d11\ps_interpolation_lanczos2.hlsl" /DAXIS=1
%fxc_ps4% /Fo "%workdir%\ps_resizer_lanczos3_x.cso"      "d3d11\ps_interpolation_lanczos3.hlsl" /DAXIS=0
%fxc_ps4% /Fo "%workdir%\ps_resizer_lanczos3_y.cso"      "d3d11\ps_interpolation_lanczos3.hlsl" /DAXIS=1
%fxc_ps4% /Fo "%workdir%\ps_resizer_jinc2.cso"           "d3d11\ps_jinc2.hlsl"
%fxc_ps4% /Fo "%workdir%\ps_resizer_jinc2_dither.cso"    "d3d11\ps_jinc2.hlsl" /DQUANTIZATION=255
%fxc_ps4% /Fo "%workdir%\ps_resizer_jinc2_dither10.cso"  "d3d11\ps_jinc2.hlsl" /DQUANTIZATION=1023

%fxc_ps4% /Fo "%workdir%\ps_downscaler_box_x.cso"        "d3d11\ps_convolution.hlsl" /DFILTER=0 /DAXIS=0
%fxc_ps4% /Fo "%workdir%\ps_downscaler_box_y.cso"        "d3d11\ps_convolution.hlsl" /DFILTER=0 /DAXIS=1
%fxc_ps4% /Fo "%workdir%\ps_downscaler_bilinear_x.cso"   "d3d11\ps_convolution.hlsl" /DFILTER=1 /DAXIS=0
%fxc_ps4% /Fo "%workdir%\ps_downscaler_bilinear_y.cso"   "d3d11\ps_convolution.hlsl" /DFILTER=1 /DAXIS=1
%fxc_ps4% /Fo "%workdir%\ps_downscaler_hamming_x.cso"    "d3d11\ps_convolution.hlsl" /DFILTER=2 /DAXIS=0
%fxc_ps4% /Fo "%workdir%\ps_downscaler_hamming_y.cso"    "d3d11\ps_convolution.hlsl" /DFILTER=2 /DAXIS=1
%fxc_ps4% /Fo "%workdir%\ps_downscaler_bicubic05_x.cso"  "d3d11\ps_convolution.hlsl" /DFILTER=3 /DAXIS=0 /DA=-0.5
%fxc_ps4% /Fo "%workdir%\ps_downscaler_bicubic05_y.cso"  "d3d11\ps_convolution.hlsl" /DFILTER=3 /DAXIS=1 /DA=-0.5
%fxc_ps4% /Fo "%workdir%\ps_downscaler_bicubic15_x.cso"  "d3d11\ps_convolution.hlsl" /DFILTER=3 /DAXIS=0 /DA=-1.5
%fxc_ps4% /Fo "%workdir%\ps_downscaler_bicubic15_y.cso"  "d3d11\ps_convolution.hlsl" /DFILTER=3 /DAXIS=1 /DA=-1.5
%fxc_ps4% /Fo "%workdir%\ps_downscaler_lanczos_x.cso"    "d3d11\ps_convolution.hlsl" /DFILTER=4 /DAXIS=0
%fxc_ps4% /Fo "%workdir%\ps_downscaler_lanczos_y.cso"    "d3d11\ps_convolution.hlsl" /DFILTER=4 /DAXIS=1
%fxc_ps4% /Fo "%workdir%\ps_downscaler_spline36_x.cso"   "d3d11\ps_convolution.hlsl" /DFILTER=5 /DAXIS=0
%fxc_ps4% /Fo "%workdir%\ps_downscaler_spline36_y.cso"   "d3d11\ps_convolution.hlsl" /DFILTER=5 /DAXIS=1

%fxc_ps4% /Fo "%workdir%\ps_convert_yuy2.cso"            "d3d11\ps_convert_color.hlsl" /DC_YUY2=3

%fxc_ps4% /Fo "%workdir%\ps_final_pass_10.cso"           "d3d11\ps_final_pass.hlsl" /DQUANTIZATION=1023

REM The HDR curve, on every picture that leaves in HDR (Source\HdrCurve.h).
%fxc_ps4% /Fo "%workdir%\ps_hdr_curve.cso"               "d3d11\ps_hdr_curve.hlsl"
%fxc_ps4% /Fo "%workdir%\ps_hdr_curve_dither.cso"        "d3d11\ps_hdr_curve.hlsl" /DQUANTIZATION=255
%fxc_ps4% /Fo "%workdir%\ps_hdr_curve_dither10.cso"      "d3d11\ps_hdr_curve.hlsl" /DQUANTIZATION=1023

%fxc_ps4% /Fo "%workdir%\ps_convert_bitmap_to_pq1.cso"   "d3d11\ps_convert_bitmap_to_pq.hlsl" /DSDR_PEAK_LUM=50
%fxc_ps4% /Fo "%workdir%\ps_convert_bitmap_to_pq2.cso"   "d3d11\ps_convert_bitmap_to_pq.hlsl" /DSDR_PEAK_LUM=30

%fxc_ps4% /Fo "%workdir%\ps_dlss_stab_flowframe.cso"     "d3d11\ps_dlss_stabilize.hlsl" /DPASS=0
%fxc_ps4% /Fo "%workdir%\ps_dlss_stab_flowmotion.cso"    "d3d11\ps_dlss_stabilize.hlsl" /DPASS=1
%fxc_ps4% /Fo "%workdir%\ps_dlss_stab_stabilize.cso"     "d3d11\ps_dlss_stabilize.hlsl" /DPASS=2
%fxc_ps4% /Fo "%workdir%\ps_dlss_stab_sharp.cso"         "d3d11\ps_dlss_stabilize.hlsl" /DPASS=2 /DSHARP=1
%fxc_ps4% /Fo "%workdir%\ps_dlss_stab_snapmotion.cso"    "d3d11\ps_dlss_stabilize.hlsl" /DPASS=3

%fxc_ps4% /Fo "%workdir%\ps_dlss_compose_diff.cso"      "d3d11\ps_dlss_compose.hlsl" /DPASS=0
%fxc_ps4% /Fo "%workdir%\ps_dlss_compose_reducex.cso"   "d3d11\ps_dlss_compose.hlsl" /DPASS=7
%fxc_ps4% /Fo "%workdir%\ps_dlss_compose_reducey.cso"   "d3d11\ps_dlss_compose.hlsl" /DPASS=8
%fxc_ps4% /Fo "%workdir%\ps_dlss_compose_effect.cso"    "d3d11\ps_dlss_compose.hlsl" /DPASS=9

SET fxc_cs5=%fxcexe% /nologo /O2 /T cs_5_0
%fxc_cs5% /Fo "%workdir%\cs_dlss_global_motion.cso"      "d3d11\cs_dlss_global_motion.hlsl"
%fxc_cs5% /Fo "%workdir%\cs_dlss_global_step.cso"        "d3d11\cs_dlss_global_refine.hlsl" /DPASS=1
%fxc_cs5% /Fo "%workdir%\cs_dlss_global_solve.cso"       "d3d11\cs_dlss_global_refine.hlsl" /DPASS=2
%fxc_cs5% /Fo "%workdir%\cs_dlss_global_blur.cso"        "d3d11\cs_dlss_global_refine.hlsl" /DPASS=3
%fxc_cs5% /Fo "%workdir%\cs_dlss_scene_cut.cso"         "d3d11\cs_dlss_scene_cut.hlsl" /DPASS=2
%fxc_cs5% /Fo "%workdir%\cs_dlss_scene_sums.cso"        "d3d11\cs_dlss_scene_cut.hlsl" /DPASS=1

SET fxc_ps5=%fxcexe% /nologo /O2 /T ps_5_0
%fxc_ps4% /Fo "%workdir%\ps_mpv_luma.cso"                "d3d11\ps_mpv_prescale.hlsl" /DPASS=1
%fxc_ps5% /Fo "%workdir%\ps_mpv_combine.cso"             "d3d11\ps_mpv_prescale.hlsl" /DPASS=2
%fxc_ps4% /Fo "%workdir%\ps_mpv_chroma_plane.cso"        "d3d11\ps_mpv_prescale.hlsl" /DPASS=3
%fxc_ps5% /Fo "%workdir%\ps_mpv_combine_ar.cso"          "d3d11\ps_mpv_prescale.hlsl" /DPASS=4
%fxc_ps5% /Fo "%workdir%\ps_mpv_chroma_ar.cso"           "d3d11\ps_mpv_prescale.hlsl" /DPASS=5

SET fxc_ps5=%fxcexe% /nologo /O2 /T ps_5_0
REM The stabilizer's block motion: shader model 5 for the texels it gathers four at a time.
%fxc_ps5% /Fo "%workdir%\ps_dlss_stab_blockmotion.cso"   "d3d11\ps_dlss_stabilize.hlsl" /DPASS=4
REM Sharpening. PASS 2 is the unsharp mask held to what the neighbours cover;
REM PASS 5 is adaptive-sharpen, which needs shader model 5 for its 25 taps; PASS 3 is
REM AMD's contrast adaptive sharpening.
%fxc_ps4% /Fo "%workdir%\ps_sharpen_unsharp.cso"        "d3d11\ps_sharpen.hlsl" /DPASS=2
%fxc_ps5% /Fo "%workdir%\ps_sharpen_adaptive.cso"       "d3d11\ps_sharpen.hlsl" /DPASS=5
%fxc_ps4% /Fo "%workdir%\ps_sharpen_cas.cso"            "d3d11\ps_sharpen.hlsl" /DPASS=3
REM The same, ending on the dither when they are the last step before it.
%fxc_ps4% /Fo "%workdir%\ps_sharpen_unsharp_dither.cso"     "d3d11\ps_sharpen.hlsl" /DPASS=2 /DQUANTIZATION=255
%fxc_ps4% /Fo "%workdir%\ps_sharpen_unsharp_dither10.cso"   "d3d11\ps_sharpen.hlsl" /DPASS=2 /DQUANTIZATION=1023
%fxc_ps5% /Fo "%workdir%\ps_sharpen_adaptive_dither.cso"    "d3d11\ps_sharpen.hlsl" /DPASS=5 /DQUANTIZATION=255
%fxc_ps5% /Fo "%workdir%\ps_sharpen_adaptive_dither10.cso"  "d3d11\ps_sharpen.hlsl" /DPASS=5 /DQUANTIZATION=1023
%fxc_ps4% /Fo "%workdir%\ps_sharpen_cas_dither.cso"         "d3d11\ps_sharpen.hlsl" /DPASS=3 /DQUANTIZATION=255
%fxc_ps4% /Fo "%workdir%\ps_sharpen_cas_dither10.cso"       "d3d11\ps_sharpen.hlsl" /DPASS=3 /DQUANTIZATION=1023

REM Artifact removal on the decoded planes: one channel (a plane of its own) or two
REM (Cb and Cr together). The deblocking is PP7 (MODE 1) or SPP over 8 grids (MODE 0),
REM Source\Clean\CleanParams.h.
SET fxc_cs5=%fxcexe% /nologo /O2 /T cs_5_0
%fxc_cs5% /Fo "%workdir%\cs_deblock1.cso"  "d3d11\cs_deblock.hlsl" /DMODE=1 /DCHANNELS=1
%fxc_cs5% /Fo "%workdir%\cs_deblock2.cso"  "d3d11\cs_deblock.hlsl" /DMODE=1 /DCHANNELS=2
%fxc_cs5% /Fo "%workdir%\cs_deblock_spp1.cso"  "d3d11\cs_deblock.hlsl" /DMODE=0 /DSHIFTS=8 /DCHANNELS=1
%fxc_cs5% /Fo "%workdir%\cs_deblock_spp2.cso"  "d3d11\cs_deblock.hlsl" /DMODE=0 /DSHIFTS=8 /DCHANNELS=2
%fxc_cs5% /Fo "%workdir%\cs_deband1.cso"   "d3d11\cs_deband.hlsl" /DCHANNELS=1
%fxc_cs5% /Fo "%workdir%\cs_deband2.cso"   "d3d11\cs_deband.hlsl" /DCHANNELS=2
REM The grain laid where the cleaning took the patches out: how much, and the grain
%fxc_cs5% /Fo "%workdir%\cs_grain_sums.cso" "d3d11\cs_grain_dose.hlsl" /DPASS=0
%fxc_cs5% /Fo "%workdir%\cs_grain_dose.cso" "d3d11\cs_grain_dose.hlsl" /DPASS=1
%fxc_ps5% /Fo "%workdir%\ps_grain.cso"      "d3d11\ps_grain.hlsl" /DQUANTIZATION=255
%fxc_ps5% /Fo "%workdir%\ps_grain_10.cso"   "d3d11\ps_grain.hlsl" /DQUANTIZATION=1023
REM The chroma moved against where the video processor puts it
%fxc_ps5% /Fo "%workdir%\ps_vp_chroma_place.cso" "d3d11\ps_vp_chroma_place.hlsl"
%fxc_cs5% /Fo "%workdir%\cs_grid_measure1.cso"  "d3d11\cs_deblock_grid.hlsl" /DPASS=0 /DCHANNELS=1
%fxc_cs5% /Fo "%workdir%\cs_grid_measure2.cso"  "d3d11\cs_deblock_grid.hlsl" /DPASS=0 /DCHANNELS=2
%fxc_cs5% /Fo "%workdir%\cs_grid_decide.cso"  "d3d11\cs_deblock_grid.hlsl" /DPASS=1
%fxc_cs5% /Fo "%workdir%\cs_grid_filter1.cso"  "d3d11\cs_deblock_grid.hlsl" /DPASS=2 /DCHANNELS=1
%fxc_cs5% /Fo "%workdir%\cs_grid_filter2.cso"  "d3d11\cs_deblock_grid.hlsl" /DPASS=2 /DCHANNELS=2
%fxc_cs5% /Fo "%workdir%\cs_net_means2.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=0 /DPLANES=2
%fxc_cs5% /Fo "%workdir%\cs_net_means3.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=0 /DPLANES=3
%fxc_cs5% /Fo "%workdir%\cs_net_halve.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=1 /DPLANES=2
%fxc_cs5% /Fo "%workdir%\cs_net_first2.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=2 /DPLANES=2 /DLAYER=0
%fxc_cs5% /Fo "%workdir%\cs_net_first3.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=2 /DPLANES=3 /DLAYER=0
%fxc_cs5% /Fo "%workdir%\cs_net_down.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=3 /DPLANES=2 /DLAYER=1
%fxc_cs5% /Fo "%workdir%\cs_net_middle1.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=4 /DPLANES=2 /DLAYER=2 /DDILATION=1
%fxc_cs5% /Fo "%workdir%\cs_net_middle2.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=4 /DPLANES=2 /DLAYER=3 /DDILATION=2
%fxc_cs5% /Fo "%workdir%\cs_net_middle3.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=4 /DPLANES=2 /DLAYER=4 /DDILATION=4
%fxc_cs5% /Fo "%workdir%\cs_net_middle4.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=4 /DPLANES=2 /DLAYER=5 /DDILATION=2
%fxc_cs5% /Fo "%workdir%\cs_net_middle5.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=4 /DPLANES=2 /DLAYER=6 /DDILATION=1
%fxc_cs5% /Fo "%workdir%\cs_net_up.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=5 /DPLANES=2 /DLAYER=7
%fxc_cs5% /Fo "%workdir%\cs_net_join.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=6 /DPLANES=2 /DLAYER=8
%fxc_cs5% /Fo "%workdir%\cs_net_last2.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=7 /DPLANES=2 /DLAYER=9
%fxc_cs5% /Fo "%workdir%\cs_net_last3.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=7 /DPLANES=3 /DLAYER=9
%fxc_cs5% /Fo "%workdir%\cs_net_lines.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=11 /DPLANES=2
%fxc_cs5% /Fo "%workdir%\cs_net_bends.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=12 /DPLANES=2
%fxc_cs5% /Fo "%workdir%\cs_net_store2.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=10 /DPLANES=2
%fxc_cs5% /Fo "%workdir%\cs_net_store3.cso" "d3d11\cs_deblock_net.hlsl" /DPASS=10 /DPLANES=3

REM Hiding a channel's logo, Source\Logo\LogoParams.h: the planes copied out (the luma
REM the logo is looked for in, its box, the whole plane), and the logo taken out.
%fxc_cs5% /Fo "%workdir%\cs_logo_luma.cso"    "d3d11\cs_logo_pack.hlsl" /DMODE=0 /DCHANNELS=1
%fxc_cs5% /Fo "%workdir%\cs_logo_crop1.cso"   "d3d11\cs_logo_pack.hlsl" /DMODE=1 /DCHANNELS=1
%fxc_cs5% /Fo "%workdir%\cs_logo_crop2.cso"   "d3d11\cs_logo_pack.hlsl" /DMODE=1 /DCHANNELS=2
%fxc_cs5% /Fo "%workdir%\cs_logo_copy1.cso"   "d3d11\cs_logo_pack.hlsl" /DMODE=2 /DCHANNELS=1
%fxc_cs5% /Fo "%workdir%\cs_logo_copy2.cso"   "d3d11\cs_logo_pack.hlsl" /DMODE=2 /DCHANNELS=2
%fxc_cs5% /Fo "%workdir%\cs_logo_fill1.cso"   "d3d11\cs_logo_remove.hlsl" /DPASS=0 /DCHANNELS=1
%fxc_cs5% /Fo "%workdir%\cs_logo_fill2.cso"   "d3d11\cs_logo_remove.hlsl" /DPASS=0 /DCHANNELS=2
%fxc_cs5% /Fo "%workdir%\cs_logo_remove1.cso" "d3d11\cs_logo_remove.hlsl" /DPASS=1 /DCHANNELS=1
%fxc_cs5% /Fo "%workdir%\cs_logo_remove2.cso" "d3d11\cs_logo_remove.hlsl" /DPASS=1 /DCHANNELS=2

REM Cadence slips: the frame the scene cut detector compares (Source\Cadence\SceneCut.cpp).
%fxc_cs5% /Fo "%workdir%\cs_scene_cut_luma.cso"  "d3d11\cs_scene_cut_luma.hlsl"
%fxc_cs5% /Fo "%workdir%\cs_hdr_tune_hist.cso"   "d3d11\cs_hdr_tune_hist.hlsl"
REM EchoStorm's motion estimate, a pass for each PASS, and its FlowFix, an entry point for
REM each pass (Source\FrameGen\echo\EchoFlow.cpp), as the frame generation branch has them.
%fxc_cs5% /Fo "%workdir%\cs_echo_luma.cso"       "d3d11\cs_echo_flow.hlsl" /DPASS=0
%fxc_cs5% /Fo "%workdir%\cs_echo_down.cso"       "d3d11\cs_echo_flow.hlsl" /DPASS=1
%fxc_cs5% /Fo "%workdir%\cs_echo_global.cso"     "d3d11\cs_echo_flow.hlsl" /DPASS=2
%fxc_cs5% /Fo "%workdir%\cs_echo_search.cso"     "d3d11\cs_echo_flow.hlsl" /DPASS=3
%fxc_cs5% /Fo "%workdir%\cs_echo_median.cso"     "d3d11\cs_echo_flow.hlsl" /DPASS=4
%fxc_cs5% /Fo "%workdir%\cs_echo_pixel.cso"      "d3d11\cs_echo_flow.hlsl" /DPASS=5
%fxc_cs5% /Fo "%workdir%\cs_echo_fix_luma.cso"   "d3d11\cs_echo_flowfix.hlsl" /E Luma
%fxc_cs5% /Fo "%workdir%\cs_echo_fix_tiles.cso"  "d3d11\cs_echo_flowfix.hlsl" /E TileMode
%fxc_cs5% /Fo "%workdir%\cs_echo_fix_decide.cso" "d3d11\cs_echo_flowfix.hlsl" /E Decide
%fxc_cs5% /Fo "%workdir%\cs_echo_fix_apply.cso"  "d3d11\cs_echo_flowfix.hlsl" /E Apply
REM A consumer's view of the shared motion (Source\Motion\MotionStage.cpp).
%fxc_ps4% /Fo "%workdir%\ps_motion_view.cso"     "d3d11\ps_motion_view.hlsl"
REM EchoFG, EchoStorm's frame synthesis: an entry point for each pass (Source\FrameGen\echo\EchoSynth11.cpp).
%fxc_cs5% /Fo "%workdir%\cs_echo_synth_clear.cso" "d3d11\cs_echo_synth.hlsl" /E Clear
%fxc_cs5% /Fo "%workdir%\cs_echo_synth_err0.cso" "d3d11\cs_echo_synth.hlsl" /E Err0
%fxc_cs5% /Fo "%workdir%\cs_echo_synth_box5.cso" "d3d11\cs_echo_synth.hlsl" /E Box5
%fxc_cs5% /Fo "%workdir%\cs_echo_synth_erra.cso" "d3d11\cs_echo_synth.hlsl" /E ErrA
%fxc_cs5% /Fo "%workdir%\cs_echo_synth_splat.cso" "d3d11\cs_echo_synth.hlsl" /E Splat
%fxc_cs5% /Fo "%workdir%\cs_echo_synth_hyp1.cso" "d3d11\cs_echo_synth.hlsl" /E Hyp1
%fxc_cs5% /Fo "%workdir%\cs_echo_synth_hyp2.cso" "d3d11\cs_echo_synth.hlsl" /E Hyp2
%fxc_cs5% /Fo "%workdir%\cs_echo_synth_holes.cso" "d3d11\cs_echo_synth.hlsl" /E Holes
%fxc_cs5% /Fo "%workdir%\cs_echo_synth_synth.cso" "d3d11\cs_echo_synth.hlsl" /E Synth
%fxc_cs5% /Fo "%workdir%\cs_echo_synth_grainstat.cso" "d3d11\cs_echo_synth.hlsl" /E GrainStat
%fxc_cs5% /Fo "%workdir%\cs_echo_synth_makeview.cso" "d3d11\cs_echo_synth.hlsl" /E MakeView
%fxc_cs5% /Fo "%workdir%\cs_echo_judge_half.cso" "d3d11\cs_echo_judge.hlsl" /E Half
%fxc_cs5% /Fo "%workdir%\cs_echo_judge_field.cso" "d3d11\cs_echo_judge.hlsl" /E Field
%fxc_cs5% /Fo "%workdir%\cs_echo_judge_refine.cso" "d3d11\cs_echo_judge.hlsl" /E Refine
%fxc_cs5% /Fo "%workdir%\cs_echo_judge_median.cso" "d3d11\cs_echo_judge.hlsl" /E Median
%fxc_cs5% /Fo "%workdir%\cs_echo_judge_froma.cso" "d3d11\cs_echo_judge.hlsl" /E FromA
%fxc_cs5% /Fo "%workdir%\cs_echo_judge_own.cso" "d3d11\cs_echo_judge.hlsl" /E Own
%fxc_cs5% /Fo "%workdir%\cs_echo_judge_keep.cso" "d3d11\cs_echo_judge.hlsl" /E Keep
%fxc_cs5% /Fo "%workdir%\cs_echo_judge_judge.cso" "d3d11\cs_echo_judge.hlsl" /E Judge
%fxc_cs5% /Fo "%workdir%\cs_echo_judge_weigh.cso" "d3d11\cs_echo_judge.hlsl" /E Weigh
%fxc_cs5% /Fo "%workdir%\cs_echo_judge_draw.cso" "d3d11\cs_echo_judge.hlsl" /E Draw
%fxc_cs5% /Fo "%workdir%\cs_echo_judge_grain.cso" "d3d11\cs_echo_judge.hlsl" /E Grain
REM The same judge with the motion RIFE finds among those it weighs
%fxc_cs5% /Fo "%workdir%\cs_echo_judge_judge_learned.cso" "d3d11\cs_echo_judge.hlsl" /E Judge /DLEARNED
%fxc_cs5% /Fo "%workdir%\cs_echo_judge_weigh_learned.cso" "d3d11\cs_echo_judge.hlsl" /E Weigh /DLEARNED
REM OccFGv3: its passes, then its network's layers, their weights written in them (tools/dlssnr_probe/occ_flow)
%fxc_cs5% /Fo "%workdir%\cs_occ3_half.cso" "d3d11\cs_occ3_net.hlsl" /E main /DHALF
%fxc_cs5% /Fo "%workdir%\cs_occ3_quarter.cso" "d3d11\cs_occ3_net.hlsl" /E main /DQUARTER
%fxc_cs5% /Fo "%workdir%\cs_occ3_small.cso" "d3d11\cs_occ3_net.hlsl" /E main /DSMALL
%fxc_cs5% /Fo "%workdir%\cs_occ3_fields.cso" "d3d11\cs_occ3_net.hlsl" /E main /DFIELDS
%fxc_cs5% /Fo "%workdir%\cs_occ3_coarse.cso" "d3d11\cs_occ3_net.hlsl" /E main /DCOARSE
%fxc_cs5% /Fo "%workdir%\cs_occ3_coarsemean.cso" "d3d11\cs_occ3_net.hlsl" /E main /DCOARSEMEAN
%fxc_cs5% /Fo "%workdir%\cs_occ3_floor.cso" "d3d11\cs_occ3_net.hlsl" /E main /DFLOOR
%fxc_cs5% /Fo "%workdir%\cs_occ3_blocks.cso" "d3d11\cs_occ3_motion.hlsl" /E Blocks
%fxc_cs5% /Fo "%workdir%\cs_occ3_try32.cso" "d3d11\cs_occ3_motion.hlsl" /E Try
%fxc_cs5% /Fo "%workdir%\cs_occ3_settle32.cso" "d3d11\cs_occ3_motion.hlsl" /E Settle
%fxc_cs5% /Fo "%workdir%\cs_occ3_take32.cso" "d3d11\cs_occ3_motion.hlsl" /E Take
%fxc_cs5% /Fo "%workdir%\cs_occ3_try16.cso" "d3d11\cs_occ3_motion.hlsl" /E Try /DSMALL
%fxc_cs5% /Fo "%workdir%\cs_occ3_settle16.cso" "d3d11\cs_occ3_motion.hlsl" /E Settle /DSMALL
%fxc_cs5% /Fo "%workdir%\cs_occ3_take16.cso" "d3d11\cs_occ3_motion.hlsl" /E Take /DSMALL
%fxc_cs5% /Fo "%workdir%\cs_occ3_carry.cso" "d3d11\cs_occ3_net.hlsl" /E main /DCARRY
%fxc_cs5% /Fo "%workdir%\cs_occ3_own.cso" "d3d11\cs_occ3_net.hlsl" /E main /DOWN
%fxc_cs5% /Fo "%workdir%\cs_occ3_way.cso" "d3d11\cs_occ3_net.hlsl" /E main /DWAY
%fxc_cs5% /Fo "%workdir%\cs_occ3_tries.cso" "d3d11\cs_occ3_net.hlsl" /E main /DTRIES
%fxc_cs5% /Fo "%workdir%\cs_occ3_gather.cso" "d3d11\cs_occ3_net.hlsl" /E main /DGATHER
%fxc_cs5% /Fo "%workdir%\cs_occ3_score.cso" "d3d11\cs_occ3_net.hlsl" /E main /DSCORE
%fxc_cs5% /Fo "%workdir%\cs_occ3_weigh.cso" "d3d11\cs_occ3_net.hlsl" /E main /DWEIGH
%fxc_cs5% /Fo "%workdir%\cs_occ3_smooth.cso" "d3d11\cs_occ3_net.hlsl" /E main /DSMOOTH
%fxc_cs5% /Fo "%workdir%\cs_occ3_draw.cso" "d3d11\cs_occ3_net.hlsl" /E main /DDRAW
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_sketch0.cso" "d3d11\occ3_net\sketch0.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_sketch1.cso" "d3d11\occ3_net\sketch1.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_look.cso" "d3d11\occ3_net\look.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_down16.cso" "d3d11\occ3_net\down16.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_mid16.cso" "d3d11\occ3_net\mid16.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_down32.cso" "d3d11\occ3_net\down32.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_deep0.cso" "d3d11\occ3_net\deep0.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_deep1.cso" "d3d11\occ3_net\deep1.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_up16.cso" "d3d11\occ3_net\up16.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_join16.cso" "d3d11\occ3_net\join16.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_up8.cso" "d3d11\occ3_net\up8.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_join8.cso" "d3d11\occ3_net\join8.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_last8.cso" "d3d11\occ3_net\last8.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_correct.cso" "d3d11\occ3_net\correct.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_net_context.cso" "d3d11\occ3_net\context.hlsl" /E main
%fxc_cs5% /Fo "%workdir%\cs_occ3_tries_rife.cso" "d3d11\cs_occ3_net.hlsl" /E main /DTRIES /DRIFE
%fxc_cs5% /Fo "%workdir%\cs_occ3_score_rife.cso" "d3d11\cs_occ3_net.hlsl" /E main /DSCORE /DRIFE
%fxc_cs5% /Fo "%workdir%\cs_occ3_weigh_rife.cso" "d3d11\cs_occ3_net.hlsl" /E main /DWEIGH /DRIFE
REM Edge Aegis, Veyra's FlowRefine and FlowFill on EchoFG's vectors (Source\FrameGen\EdgeAegis.cpp).
%fxc_cs5% /Fo "%workdir%\cs_motion_edge_refine.cso" "d3d11\cs_motion_edge.hlsl" /E Refine
%fxc_cs5% /Fo "%workdir%\cs_motion_edge_fill.cso" "d3d11\cs_motion_edge.hlsl" /E Fill
%fxc_cs5% /Fo "%workdir%\cs_motion_edge_luma.cso" "d3d11\cs_motion_edge.hlsl" /E Luma
%fxc_cs5% /Fo "%workdir%\cs_motion_edge_down.cso" "d3d11\cs_motion_edge.hlsl" /E Down
%fxc_cs5% /Fo "%workdir%\cs_motion_edge_vecdown.cso" "d3d11\cs_motion_edge.hlsl" /E VecDown
%fxc_cs5% /Fo "%workdir%\cs_motion_edge_up.cso" "d3d11\cs_motion_edge.hlsl" /E Up
%fxc_cs5% /Fo "%workdir%\cs_motion_edge_merge.cso" "d3d11\cs_motion_edge.hlsl" /E Merge
REM RIFE's input and output, on its Direct3D 12 device (Source\FrameGen\rife\RifeGenerator.cpp).
%fxc_cs5% /Fo "%workdir%\cs_rife_pack.cso" "d3d12\cs_rife_pack.hlsl"
%fxc_cs5% /Fo "%workdir%\cs_rife_unpack.cso" "d3d12\cs_rife_unpack.hlsl"
%fxc_cs5% /Fo "%workdir%\cs_rife_motion.cso" "d3d12\cs_rife_unpack.hlsl" /DMOTION

REM mpv prescalers: generated by mpv\mpv_shaders.py, do not edit this block
SET fxc_ps5=%fxcexe% /nologo /O2 /T ps_5_0
SET fxc_cs5=%fxcexe% /nologo /O2 /T cs_5_0

%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_8-0-4-1_pass00.cso" "mpv\FSRCNNX_x2_8-0-4-1\pass00.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_8-0-4-1_pass01.cso" "mpv\FSRCNNX_x2_8-0-4-1\pass01.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_8-0-4-1_pass02.cso" "mpv\FSRCNNX_x2_8-0-4-1\pass02.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_8-0-4-1_pass03.cso" "mpv\FSRCNNX_x2_8-0-4-1\pass03.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_8-0-4-1_pass04.cso" "mpv\FSRCNNX_x2_8-0-4-1\pass04.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_8-0-4-1_pass05.cso" "mpv\FSRCNNX_x2_8-0-4-1\pass05.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_8-0-4-1_pass06.cso" "mpv\FSRCNNX_x2_8-0-4-1\pass06.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_8-0-4-1_pass07.cso" "mpv\FSRCNNX_x2_8-0-4-1\pass07.hlsl"

%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_16-0-4-1_pass00.cso" "mpv\FSRCNNX_x2_16-0-4-1\pass00.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_16-0-4-1_pass01.cso" "mpv\FSRCNNX_x2_16-0-4-1\pass01.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_16-0-4-1_pass02.cso" "mpv\FSRCNNX_x2_16-0-4-1\pass02.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_16-0-4-1_pass03.cso" "mpv\FSRCNNX_x2_16-0-4-1\pass03.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_16-0-4-1_pass04.cso" "mpv\FSRCNNX_x2_16-0-4-1\pass04.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_16-0-4-1_pass05.cso" "mpv\FSRCNNX_x2_16-0-4-1\pass05.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_16-0-4-1_pass06.cso" "mpv\FSRCNNX_x2_16-0-4-1\pass06.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_FSRCNNX_x2_16-0-4-1_pass07.cso" "mpv\FSRCNNX_x2_16-0-4-1\pass07.hlsl"

%fxc_ps5% /Fo "%workdir%\mpv_ravu-zoom-ar-r3_pass00.cso" "mpv\ravu-zoom-ar-r3\pass00.hlsl"

%fxc_cs5% /Fo "%workdir%\mpv_ArtCNN_C4F16_DS_pass00.cso" "mpv\ArtCNN_C4F16_DS\pass00.hlsl"
%fxc_cs5% /Fo "%workdir%\mpv_ArtCNN_C4F16_DS_pass01.cso" "mpv\ArtCNN_C4F16_DS\pass01.hlsl"
%fxc_cs5% /Fo "%workdir%\mpv_ArtCNN_C4F16_DS_pass02.cso" "mpv\ArtCNN_C4F16_DS\pass02.hlsl"
%fxc_cs5% /Fo "%workdir%\mpv_ArtCNN_C4F16_DS_pass03.cso" "mpv\ArtCNN_C4F16_DS\pass03.hlsl"
%fxc_cs5% /Fo "%workdir%\mpv_ArtCNN_C4F16_DS_pass04.cso" "mpv\ArtCNN_C4F16_DS\pass04.hlsl"
%fxc_cs5% /Fo "%workdir%\mpv_ArtCNN_C4F16_DS_pass05.cso" "mpv\ArtCNN_C4F16_DS\pass05.hlsl"
%fxc_cs5% /Fo "%workdir%\mpv_ArtCNN_C4F16_DS_pass06.cso" "mpv\ArtCNN_C4F16_DS\pass06.hlsl"
%fxc_cs5% /Fo "%workdir%\mpv_ArtCNN_C4F16_DS_pass07.cso" "mpv\ArtCNN_C4F16_DS\pass07.hlsl"

%fxc_ps5% /Fo "%workdir%\mpv_Anime4K_Upscale_CNN_x2_M_pass00.cso" "mpv\Anime4K_Upscale_CNN_x2_M\pass00.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_Anime4K_Upscale_CNN_x2_M_pass01.cso" "mpv\Anime4K_Upscale_CNN_x2_M\pass01.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_Anime4K_Upscale_CNN_x2_M_pass02.cso" "mpv\Anime4K_Upscale_CNN_x2_M\pass02.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_Anime4K_Upscale_CNN_x2_M_pass03.cso" "mpv\Anime4K_Upscale_CNN_x2_M\pass03.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_Anime4K_Upscale_CNN_x2_M_pass04.cso" "mpv\Anime4K_Upscale_CNN_x2_M\pass04.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_Anime4K_Upscale_CNN_x2_M_pass05.cso" "mpv\Anime4K_Upscale_CNN_x2_M\pass05.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_Anime4K_Upscale_CNN_x2_M_pass06.cso" "mpv\Anime4K_Upscale_CNN_x2_M\pass06.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_Anime4K_Upscale_CNN_x2_M_pass07.cso" "mpv\Anime4K_Upscale_CNN_x2_M\pass07.hlsl"
%fxc_ps5% /Fo "%workdir%\mpv_Anime4K_Upscale_CNN_x2_M_pass08.cso" "mpv\Anime4K_Upscale_CNN_x2_M\pass08.hlsl"
REM end of the mpv prescalers

EXIT /B

:SubColorText
FOR /F "tokens=1,2 delims=#" %%A IN (
  '"PROMPT #$H#$E# & ECHO ON & FOR %%B IN (1) DO REM"') DO (
  SET "DEL=%%A")
<NUL SET /p ".=%DEL%" > "%~2"
FINDSTR /v /a:%1 /R ".18" "%~2" NUL
DEL "%~2" > NUL 2>&1
EXIT /B
