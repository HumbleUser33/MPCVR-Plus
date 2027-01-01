@ECHO OFF
REM Everything this fork adds, measured in one go, into one report.
REM
REM Step 8 of MERGING-UPSTREAM.md: run it after a merge, then
REM
REM   python compare_report.py baseline\run_all_report.txt run_all_report.txt
REM
REM "0 failures" is necessary and not sufficient -- a merge can pass every check and
REM still cost half a decibel somewhere, so the numbers are what you compare.
REM
REM   run_all.cmd [report.txt]
REM
REM Build the filter (build_mpcvr.cmd Build Release x64 and Win32) and the tools
REM (build.cmd) first: this only measures.
REM
REM This file has to have Windows line endings, as every batch file here, and
REM .gitattributes has git write them. With Unix ones cmd.exe looks for a label 512
REM bytes at a time and misses one that the edge of a read cuts in two: three lines
REM added here, and the CALL of "chroma through the filter, 8-bit" no longer found
REM :Run. One line on stderr, and the script went on to the step after.

SETLOCAL ENABLEDELAYEDEXPANSION
PUSHD "%~dp0"

SET "REPORT=%~1"
IF "%REPORT%"=="" SET "REPORT=%~dp0run_all_report.txt"
SET "REF=upscale_refs\4K1.png"
SET "FILM=upscale_refs\film.mkv"

IF NOT EXIST "dlssnr_harness.exe" (
  ECHO dlssnr_harness.exe is missing. Run build.cmd first.
  POPD & EXIT /B 1
)

ECHO MPCVR-DLSS5, the whole battery> "%REPORT%"
ECHO Started %DATE% %TIME%>> "%REPORT%"
FOR /F "tokens=*" %%v IN ('git -C "%~dp0..\.." log -1 --format^=%%h%%d') DO ECHO Commit %%v>> "%REPORT%"
ECHO.>> "%REPORT%"

REM One quoted command per step: nothing is shifted or re-split, so a step cannot go
REM missing over a quoting subtlety.
CALL :Run "the filter's own code, 300 frames"  "dlssnr_harness.exe --frames 300"
REM One suite a step: the harness runs a single suite a call. This step named three, the
REM detector's, the stabilizer's and DLSS SR's, and from the start only DLSS SR's ran -- the
REM stabilizer's port check never reached a report. The stabilizer's own default pictures
REM are Windows wallpapers the HTPC does not have: it measures on the film frame.
CALL :Run "the DLSS passes against the harness" "dlssnr_harness.exe --tsrport --nomodels"
CALL :Run "the stabilizer against the harness"  "dlssnr_harness.exe --tstabport --timage" "%REF%"
REM The motion measured once for every consumer, against each one's own: the same vectors
REM where they must be, no worse elsewhere, and the view of a turned screen.
CALL :Run "the motion measured once for everyone" "dlssnr_harness.exe --tmotionshare --nonr"
CALL :Run "the prescalers against the harness" "dlssnr_harness.exe --tmpvport --nonr --nomodels"
CALL :Run "the pipeline"                       "dlssnr_harness.exe --tpipeline --nonr --nomodels"
CALL :Run "upscalers on film"                  "dlssnr_harness.exe --tupscale --nonr --nomodels"
CALL :Run "chroma upsamplers on film"          "dlssnr_harness.exe --tchroma --nonr"
CALL :Run "sharpeners on film"                 "dlssnr_harness.exe --tsharpen --nonr --nomodels"
CALL :Run "the dither before output"           "dlssnr_harness.exe --tdither --nonr"
CALL :Run "the grain over the cleaning"        "dlssnr_harness.exe --tgrain --nonr"
CALL :Run "the peak HDR tone mapping follows"  "dlssnr_harness.exe --ttonemap --nonr"
REM The HDR curve: the shader against its sum, and the sum against Veyra's.
CALL :Run "the HDR curve against its sum"      "dlssnr_harness.exe --thdrcurve --nonr"
REM Its tune: the shader that measures against the CPU, the sums on made-up films.
CALL :Run "the HDR curve's tune, its sums"     "dlssnr_harness.exe --thdrtune --nonr"
REM Deblocking and debanding on the decoded planes, at their five levels, and their
REM shaders against the reference in double precision.
CALL :Run "artifact removal on film"           "dlssnr_harness.exe --tclean --nonr --srrefs 4"
REM The channel's logo: six logos laid over the film, one across a black bar's edge, found,
REM fitted and taken out, three of them through x264; the shaders against the reference,
REM and what they cost.
CALL :Run "a channel's logo hidden on film"     "dlssnr_harness.exe --tlogo --nonr"
REM The cadence slips: the schedule against a simulated screen, and the picture made for
REM a slip no cut came in time for, against EchoStorm's own where its code is at hand.
CALL :Run "the cadence slips' schedule"        "dlssnr_harness.exe --tcadence --nonr"
CALL :Run "the picture made for a cadence slip" "dlssnr_harness.exe --tcadencemade --nonr --timage" "%REF%"
REM NVIDIA VFG as the filter runs it, its textures handed to CUDA, against the bench's: the
REM same picture to the bit, its model's loading and its GPU time (where its runtime is).
CALL :Run "the filter's VFG against the bench's" "dlssnr_harness.exe --tfgport --nonr"
CALL :Run "video processor rebuild"            "vp_rebuild_test.exe"
CALL :Run "the generated 4:4:4 chroma pass"    "shader444_test.exe"
REM Where this driver puts the chroma of a 4:2:0 picture, and whether what the filter does
REM about it still brings it back: a driver put right one day shows here.
CALL :Run "where the processor puts the chroma"   "vp444_probe.exe --place"
CALL :Run "playback, 10 s"                     "playback_test.exe --seconds 10"
CALL :Run "the upscalers through the filter"   "playback_test.exe --scalers --seconds 4"
REM The same with the picture kept in its shape, as a player shows it: a prescaler then
REM makes it the size it is shown at, and it is only to be put in its place between the
REM bars, which the first step after does by reading it where it lies.
CALL :Run "the upscalers through the filter, with bars" "playback_test.exe --scalers --letterbox --size 1920x800 --window 3840x2160 --seconds 2"
CALL :Run "chroma through the filter, 8-bit"   "playback_test.exe --chroma %REF% --seconds 3"
CALL :Run "chroma through the filter, 10-bit"  "playback_test.exe --chroma10 %REF% --seconds 3"
REM A film taken upright, which the player turns: each path against the same picture unturned.
CALL :Run "a picture the player turns, 8-bit"  "playback_test.exe --rotate %REF% --size 1280x720 --offdesktop"
CALL :Run "a picture the player turns, 10-bit" "playback_test.exe --rotate10 %REF% --size 1280x720 --offdesktop"
CALL :Run "artifact removal through the filter, 8-bit"  "playback_test.exe --clean %REF% --seconds 3"
CALL :Run "artifact removal through the filter, 10-bit" "playback_test.exe --clean10 %REF% --seconds 3"
CALL :Run "settings changed while playing"     "playback_test.exe --toggle --seconds 3"
CALL :Run "the processor's extras, both ways"  "playback_test.exe --switch --toggle --seconds 3"
REM With HDR passthrough, on an HDR desktop: RTX Video HDR, and the HDR curve on its picture.
CALL :Run "HDR settings changed while playing"  "playback_test.exe --toggle --hdr --seconds 3"
CALL :Run "pictures from a decoder's device"   "playback_test.exe --gpu --toggle --seconds 3"
CALL :Run "Ctrl+J in a player without it"      "playback_test.exe --statskey --only 0 --seconds 5"
CALL :Run "the Settings page and its lists"    "playback_test.exe --mainpage 2"
CALL :Run "the Settings page, DLSS 5 NR"       "playback_test.exe --mainpage 2 --section 4"
CALL :Run "the Settings page, Detail"          "playback_test.exe --mainpage 2 --section 3"
REM And the display's peak typed on it, which the HDR tab's Nits must follow; nothing applied.
CALL :Run "the Settings page, HDR curve"       "playback_test.exe --mainpage 2 --section 6 --typenits 800"
CALL :Run "the Settings page, Presentation"    "playback_test.exe --mainpage 2 --section 7"
REM Five graphs made and unmade in one process, DLSS off and on: what a player does
REM from one film to the next. It was called "the DLSS page" and ran a switch that no
REM longer existed, so it played these without saying so -- and it is where the fault of
REM a second film with DLSS Super Resolution was caught, one run in four.
CALL :Run "DLSS through the filter, five graphs" "playback_test.exe --seconds 20"
REM The rules of the page alone, with no film: what greys with each DLSS box ticked.
CALL :Run "what the Settings page greys"       "playback_test.exe --greying"
CALL :Run "the audio input the statistics follow" "osd_audio_test.exe"
REM The statistics' text in one call a colour, against two calls a line: the same pixels.
CALL :Run "the statistics drawn in one call a colour" "osd_draw_test.exe"
REM "Use the video processor for resizing" with DLSS 5 NR: the processor's second turn,
REM against the shaders on the same still of a real film, as an SDR picture and as a PQ
REM one. Nothing above reaches it -- the bench's own film is RGB, which never brings the
REM hardware processor in. It needs the film, and the LAV Filters of an installed player.
REM And with "Apply after upscaling": the processor's one turn enlarges, the network after it.
CALL :Run "the processor enlarging after DLSS 5 NR" "playback_test.exe --afternr --seek 1740 --seconds 4 --window 2880x1200 --file" "%FILM%"
CALL :Run "the processor enlarging before DLSS 5 NR" "playback_test.exe --afternr --nrafter --seek 1740 --seconds 4 --window 2880x1200 --file" "%FILM%"
CALL :Run "the processor after DLSS 5 NR, PQ picture" "playback_test.exe --afternr --seek 1740 --seconds 4 --window 2880x1200 --hdrout 1 --rtxhdr 1 --file" "%FILM%"
REM The HDR curve on what RTX Video HDR makes of the film: shadows raised and a cap, read off
REM the desktop with the curve and without it.
CALL :Run "the HDR curve on an RTX Video HDR picture" "playback_test.exe --hdrcurve 3 --seek 1740 --seconds 4 --hdrout 1 --rtxhdr 1 --only 0 --file" "%FILM%"
REM The curve tuned to the film: sixteen places, back on its picture and playing, the values
REM kept, and the same again with the curve on; then the tune cancelled by its key, the
REM player playing during it, and the player stopping with the graph let go at once.
CALL :Run "the HDR curve tuned to the film" "playback_test.exe --hdrtune --seek 1740 --seconds 1 --hdrout 1 --rtxhdr 1 --only 0 --file" "%FILM%"
CALL :Run "the HDR curve's tune cancelled" "playback_test.exe --cancelat 1.5 --seek 1740 --seconds 1 --hdrout 1 --rtxhdr 1 --only 0 --file" "%FILM%"
CALL :Run "the HDR curve's tune and the player's Play" "playback_test.exe --playat 1.5 --seek 1740 --seconds 1 --hdrout 1 --rtxhdr 1 --only 0 --file" "%FILM%"
CALL :Run "the HDR curve's tune and the player's Stop" "playback_test.exe --stopat 1.5 --seek 1740 --seconds 1 --hdrout 1 --rtxhdr 1 --only 0 --file" "%FILM%"
CALL :Run "a snapshot leaves RTX Video HDR's picture as it was" "playback_test.exe --aftergrab --seek 1740 --seconds 4 --rtxhdr 1 --hdrtm 1 --measurepeak 1 --stats 1 --only 0 --file" "%FILM%"

REM Every step named above has to be in the report: one left out prints no verdict, so
REM nothing below would say it. Counted, and given a verdict of its own. Counted here
REM and not by FIND /C, which is another program altogether where Git's tools come first
REM on the path.
SET /A NAMED=0
SET /A RAN=0
FOR /F %%l IN ('FINDSTR /B /C:"CALL :Run " "%~f0"') DO SET /A NAMED+=1
FOR /F %%l IN ('FINDSTR /B /C:"[CMD ] " "%REPORT%"') DO SET /A RAN+=1
ECHO ========================================================================>> "%REPORT%"
ECHO [STEP] every step ran>> "%REPORT%"
ECHO ========================================================================>> "%REPORT%"
>> "%REPORT%" ECHO %RAN% of the %NAMED% steps this file names are in the report.
IF "%NAMED%"=="%RAN%" >> "%REPORT%" ECHO 0 failure(s)
IF NOT "%NAMED%"=="%RAN%" >> "%REPORT%" ECHO 1 failure(s)
ECHO.>> "%REPORT%"
ECHO Finished %DATE% %TIME%>> "%REPORT%"
REM The working folder and the user's profile taken out of the report, so that it can be
REM committed as the reference without saying whose disk it was measured on.
python "%~dp0mask_report.py" "%REPORT%" >NUL 2>&1 || ECHO The report keeps this PC's paths: python did not run mask_report.py.
ECHO.
ECHO Report: %REPORT%
FINDSTR /C:"[STEP]" /C:"failure(s)" /C:"check(s) failed" "%REPORT%"
ECHO.
ECHO Now: python compare_report.py baseline\run_all_report.txt "%REPORT%"
POPD
ENDLOCAL
EXIT /B 0

:Run
SET "WHAT=%~1"
SET "LINE=%~2"
REM A third argument is a file name, which may hold spaces: it goes last, in quotes of its own.
IF NOT "%~3"=="" SET LINE=%LINE% "%~3"
ECHO   %WHAT%
ECHO ========================================================================>> "%REPORT%"
ECHO [STEP] %WHAT%>> "%REPORT%"
REM The redirection goes first: after a line that ends on "--seconds 4", cmd reads "4>>"
REM as a handle, and the line went to the console without its number.
>> "%REPORT%" ECHO [CMD ] %LINE%
ECHO ========================================================================>> "%REPORT%"
%LINE% >> "%REPORT%" 2>&1
REM A program that dies ends on a negative code, which IF ERRORLEVEL 1 does not see: the
REM sharpening suite once ran out of memory part of the way through and nothing here said so.
IF NOT "!ERRORLEVEL!"=="0" >> "%REPORT%" ECHO [STEP] %WHAT% -- exit code !ERRORLEVEL!
ECHO.>> "%REPORT%"
EXIT /B 0
