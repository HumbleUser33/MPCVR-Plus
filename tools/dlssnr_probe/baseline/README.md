# The reference numbers

`run_all_report.txt` here is what the whole battery measured on 1 January 2027, on an
RTX 4060 (driver 621.40) with the Windows desktop in HDR, Windows' hardware-accelerated GPU
scheduling on and NVIDIA's *Prefer maximum performance* set in the driver's global settings,
all fifty-four steps green. The filter and the tools are the code of `1d1abbbe`, as the
report's commit line says, both built by MSVC 14.44, and every step is of the one run. `run_all.cmd` masks
the working folder and the user's profile in it (`<repo>`, `%USERPROFILE%`). It is the thing a
merge from upstream is compared against, at step 8 of
[MERGING-UPSTREAM.md](../../../MERGING-UPSTREAM.md):

```
cd tools\dlssnr_probe
run_all.cmd
python compare_report.py baseline\run_all_report.txt run_all_report.txt
```

Why a stored report rather than pass/fail alone: every check reading zero is necessary and
not sufficient. A merge can pass all of them and still cost half a decibel of detail, or
quietly stop exercising a path. The comparison catches both — it ignores the timings, which
say more about the machine's mood than about the code, and it flags a row that has **stopped
being measured** as loudly as one that moved.

## What the numbers depend on

The first lines of the report record the date and the commit, and the card is named further
down. The tables move with:

- **the GPU and its driver** — another card gives other times and other numbers, as the
  next section measures, so regenerate the baseline on the machine you compare on;
- **the reference pictures** in `upscale_refs/`, which are not in the repository (they are
  film frames). Comparing two reports means comparing runs over the same folder;
- **the DLSS DLLs** present, for the suites that need them;
- **the film** in `upscale_refs/` and **LAV Filters** where an installed MPC-HC or MPC-BE keeps
  them (`file_graph.inl`), for the two steps that play a real film. Without either they fail,
  and say which.

So the baseline is a local artefact of a known-good state, not a universal truth. When a
merge lands and the numbers are explained, replace this file with the new report — that is
step 10.

## 1 January 2027: a GPU short of time, turned pictures, Ctrl+J

Against the report of 31 December (`c9c06e5a`), 4657 rows compared, 19 moved, 1 gone and 75 new, no failure in either; fifty-four steps
where there were fifty-one, on the same machine, driver and saved settings. The code since is `4385c995` to `1d1abbbe`: NVIDIA VFG tried on
every card and its failures said, what a turned picture's chroma goes through, Ctrl+J, and what the filter does on a GPU that has not the
time.

- **Three steps are new**: "a picture the player turns", in eight and ten bits, each way through the chain at 90, 180 and 270 degrees against
  the same way unturned, and "Ctrl+J in a player without it", with real keys.
- **The other new rows** are in "the cadence slips' schedule": a generator held up now and then that is kept and one that has not the time that is left,
  at five of the screen's and the film's rates; the frames back in step after the GPU was held up; the pictures left undrawn on a GPU behind the
  film, against the film drawn whatever its refresh; and what the made frames' shortfalls ask of DLSS 5 NR's working size.
- **Two rows moved for the code**, and both are checks that pass: "24@60, a late start" waits 16 times for 39 and leaves out 14 frames for
  18 before it is in step, "24@50, a late start" waits 14 times for 10. Once settled, the film is as far from its time as it was.
- The other 17 are none of them the code's: 10 of the logo step, its logos through x264, by 0.5 dB or 1.1 codes at most, as from one run to the next; 3 of "HDR
  settings changed while playing", 0.7 of a picture a second counted over a moment; 4 of times, VFG's, 6.2 ms a picture for 6.3, the
  Total of the HDR curve's step, 0.1 ms, and the pipeline's from upload to done, 9.96 ms for 9.66.
- The row gone is a place of the film the HDR curve's tune measured in "the HDR curve's tune and the player's Play", which a clock stops: 7 places
  for 8.
- **What this report does not hold** is a slow GPU: the battery runs on the card as it is. The manual's table of a GPU held to lower
  clocks comes from films played in a copy of the player, and the schedule's rows above are its arithmetic.

## 31 December 2026: OccFGv3 + RIFE, and OccFGv2 gone

Against the report of 30 December (`521559bc`), 4657 rows compared, 27 moved, none gone and none new, no failure in either;
fifty-one steps, on the same machine, driver and saved settings. The code since is `df3bfc47` to `c9c06e5a`: OccFGv3 with RIFE's motion
beside its own, and OccFGv2 and OccFGv2 + RIFE taken out, OccFGv3 having done better than either in as much time.

- **What changed is in words and tables the comparison does not read**, so it was read by eye. In "the picture made for a cadence slip",
  what was asked of OccFGv2 is asked of OccFGv3, at 1080p and 2160p: its picture stepped down is EchoFG's and its own again once
  asked for, the pictures made from a pair's kept passes are to the byte those made from nothing, and the passes are kept only
  under the pair's own name. What it takes there: 3.34 ms for the first picture of a pair and 1.71 for each after it at 1080p, 4.17 and 2.10 at
  2160p. *What the Settings page greys* has lost OccFGv2's rows and gained OccFGv3 + RIFE's.
- The 27 rows that moved are none of them the code's: 14 of the logo step, its logos through x264 alone, by 0.7 dB at most, as from one run to
  the next; 5 of "HDR settings changed while playing", 0.7 of a picture a second counted over a moment; 8 of times, VFG's, 6.34 ms a picture for
  6.53, the Totals of the snapshot step and of the HDR curve's, 0.1 ms, and the pipeline's from upload to done, 9.66 ms for 12.77.
- **What this report does not hold** is RIFE, whose models are not in the repository, nor the shots both generators were made for:
  [FG_BENCH.md](../FG_BENCH.md) gives the figures and the commands.

## 30 December 2026: OccFGv3

Against the report of 29 December (`5b3637e3`), 4656 rows compared, 21 moved, none gone and 1 new, no failure in either;
fifty-one steps, on the same machine, driver and saved settings. The code since is `e785bf20` and `521559bc`: OccFGv3 in the list and in
OccFGv2's place where VFG does not run, and what trained it.

- **What is new** is in "the picture made for a cadence slip": OccFGv3 through the frame maker, its own picture and EchoFG's once stepped
  down, at 1080p and 2160p, and against the picture truly there. The step down from VFG goes through it now. The page's
  rules (*what the Settings page greys*) have its rows too.
- The 21 rows that moved are none of them the code's: 13 of the logo step, its logos through x264 alone, by 0.8 dB at most, as from one run to the
  next; 2 of "HDR settings changed while playing", pictures a second counted over a moment; 6 of times, VFG's, 6.5 ms a picture for 6.4, and the
  pipeline's from upload to done.
- **What this report does not hold** is the shots OccFGv3 was made for: they are not in the repository, and [FG_BENCH.md](../FG_BENCH.md) gives
  the figures and the command.

## 29 December 2026: cards without VFG, slow cards, and the statistics in fewer words

Against the report of 28 December (`74519cbc`), 4640 rows compared, 406 moved, 1 gone and 17 new, no failure
in either; fifty-one steps, on the same machine, driver and saved settings. The code since is `f6c6f897` to
`5b3637e3`: VFG asked for only on a card that has it, the hiccups watched once the film's rate is sure and
their frame timed anew at each size, and the statistics in fewer words.

- **Three steps are not of the one run.** The two of "artifact removal through the filter" failed, nine times
  each, with every picture as it was to the hundredth of a decibel: the bench looked for words the statistics
  had lost. `5c309c36` has it read the new ones, and has "the picture made for a cadence slip" measure its costs
  before its new check and not after: the copy of a 4K picture read 0.095 ms there, and reads 0.009 again, as in
  the reports before. The three were run again once it had ended, as the battery runs them and by the same
  filter, and stand in the report in the place of the first ones.
- **The new rows** are checks: 9 of "the cadence slips' schedule", a film's rate measured on stamps rounded to
  the millisecond, and 4 of the hiccup's frame timed anew at three sizes. The other 4 are the picture from
  which each of the 9 that owes hiccups was watched.
- 390 rows moved in "the cadence slips' schedule", and one of them says something. The others are checks that
  say `ok` and are matched by their place in the step: the new ones stand before them, and every line the step
  had is in it still, to the character. The one is "23.976@60 else made, DXGI's count going back 1", 9 made
  for 6 with the same intervals played: the counts go on when the presentation is started again part of the
  way through a film, and only a start, a pause or a seek clears them.
- The row gone is a place of the film the HDR curve's tune measured in "the HDR curve's tune and the player's
  Play": it is stopped after 1.5 s, and had measured 7 places by then for 8. The seven read what they did.
- 16 rows moved elsewhere, none of them the code's:
  - 13 of the logo step, its logos through x264 alone, as from one run to the next, by 0.9 dB at most;
  - 1 of "HDR settings changed while playing", 0.7 of a picture a second counted over a moment;
  - 2 of times: VFG's, 6.38 ms a picture for 6.25, and the pipeline's from upload to done, 8.25 for 10.49.
- **What this report does not hold** is a slower card: no step of the battery lowers the GPU's clock. It was
  measured in MPC-HC with the clock held down, and the manual gives the figures.

## 28 December 2026: two, three and four times the film

Against the report of the same morning (`44e16c57`), 4229 rows compared, 52 moved, none gone and 411 new, no
failure in either; fifty-one steps, on the same machine, driver and saved settings. The code since is
`63b34f9a` to `80719092`: the frame generation's target as a multiple of the film's own pictures, which leaves
the screen at its rate.

- **The new rows are all of "the cadence slips' schedule"**: 73 cases of a film, a screen and a multiple, from
  60 to 240 Hz, five minutes each, with the checks made of them.
- 35 rows moved there, and one of them says something. The others are checks that say `ok` and are matched by
  their place in the step: the new ones stand before some of them, and every line the step had is in it still,
  to the character. The one is "24@60, a late start", 18 pictures left out for 15: the simulated screen holds a
  frame for the interval it was presented with, as DXGI does, where it held it for the next one's.
- 17 rows moved elsewhere, none of them the code's:
  - 13 of the logo step, its logos through x264 alone, as from one run to the next. One is lower than the
    last nine references have it, 39.99 dB where they go from 40.51 to 41.48: the step played again four times gave
    40.79, 40.71, 40.55 and 41.11, and nothing it runs has changed;
  - 2 of "HDR settings changed while playing", 0.7 of a picture a second counted over a moment;
  - 2 of the pipeline's times, 10.49 ms for 9.90 from upload to done.
- **What this report does not hold** is a multiple on a real screen: no step of the battery plays one. It was
  measured in MPC-HC at 60 and 120 Hz, and the manual gives the figures.

## 28 December 2026: Neural Deblock's weights in its shaders

Against the report of 27 December (`a4238007`), 4228 rows compared, 15 moved, none gone and 1 new, no failure
in either; fifty-one steps, on the same machine, driver and saved settings. The code since is `efde3747` to
`23f1b203`: RIFE's generators changed one for the other without ONNX Runtime refusing the second, the texts of
the settings window, the DLSS DLLs told found or missing, and Neural Deblock twice as fast.

- **The times are not among the rows**, so the comparison says nothing of what this was for: in "artifact
  removal on film" the network takes 2.98 ms at 1080p for 5.65, and 9.60 ms at 4K for 18.17. Of its scores
  there two moved at all, by 0.001 dB.
- The new row is of a check in the same step: the network with its weights in its shaders gives, to the bit,
  the picture it gives with them read from a buffer, at three sizes.
- 15 rows moved, none of them the code's:
  - 10 of the logo step, its logos through x264 alone, as from one run to the next; the largest 40.62 to
    39.95 dB, which was 39.99 in the reference before the last;
  - 3 of "HDR settings changed while playing", 0.7 of a picture a second counted over a moment;
  - the brightest pixel of "the HDR curve on an RTX Video HDR picture", 610.2 to 615.7 nits. Played again,
    three times by this filter and three by 3.7's, in turns, both gave the one or the other: 610.2 twice and
    615.7 once, 615.7 twice and 610.2 once. It is 5.5 nits apart, as 612.4 is from the 606.9 of a picture
    without Super Resolution, so the report of 27 December had most likely missed it too, and what the
    correction of the chroma moves here is 3.3 nits;
  - the pipeline's upload to done, 9.90 ms for 10.17.

## 27 December 2026: the chroma of an NVIDIA processor put back in its place

Against the report of 26 December (`8a5174ec`), 4208 rows compared, 38 moved, none gone and 20 new, no failure
in either; fifty-one steps where there were fifty, on the same machine, driver and saved settings. The code
since is `370aebc7`, the chroma this card's processor puts beside its place handed to it moved the other way,
and `efde3747`, the player's Play during the HDR curve's tune.

- **Four steps are not of the same run**, those of the curve's tune on a film. In the battery "the HDR curve's
  tune and the player's Play" failed: the tune never saw the player play, and went to its end. The chroma has
  no part in it. The tune learnt of the Play when the graph passed it on, between two of its seeks if there was
  room, which the references had after 7 to 15 places of sixteen; played again, the step failed once in six.
  `efde3747` asks the graph itself before each place, and six runs out of six stopped after 7 or 8. The four
  steps were run again on that filter as the battery runs them, and stand in the report in the place of the
  first ones; nothing else of it was touched.
- The new step is "where the processor puts the chroma", `--place`, and the 20 new rows are its own: where the
  driver lands a chroma sample, half a pixel right and one up of its place, and a patch of colour once the
  filter has moved it, 0.02 of a pixel from its place at most.
- 38 rows moved:
  - 4 are what the correction is for, the hardware processor's own chroma in "chroma through the filter": 46.84
    to 52.40 dB in 8 bits, 45.96 to 50.05 in 10, and 43.29 to 49.23 and 43.04 to 48.57 on the edges;
  - 20 of the three steps of the curve's tune that measure: the brightest pixel of a place 1 to 3 nits from
    what it was, and once its 90th percentile by 0.1. With `MPCVR_VP_CHROMA_PLACE=0` the sixteen places give
    the old report's figures, every one;
  - 1 of "the HDR curve on an RTX Video HDR picture", its brightest pixel, 606.9 to 610.2 nits. Without the
    correction it is 612.4, what it was in the four references before the last; and 606.9, to the tenth, is
    what it is with Super Resolution off;
  - 11 of the logo step, its logos through x264 alone, as from one run to the next; the largest of its
    scores 39.99 to 40.62 dB, the better;
  - 2 times: the Total of the snapshot step, 0.1 ms, and the pipeline's upload to done, 10.17 ms for 9.76.

## 26 December 2026: the grain, OccFGv2 with RIFE's motion, and faint lines given back

Against the report of 24 December (`b1b581c8`), 4206 rows compared, 28 moved, 3 gone and 5 new, no failure
in either; fifty steps where there were forty-nine, on the same machine, driver and saved settings. The code
since is `b1ecc795` to `8a5174ec`: a grain where the cleaning took patches out, OccFGv2 weighing the motion
RIFE finds, Neural Deblock giving back the faint lines it takes for the edge of a patch, and the block grid
on a line of its own in the statistics.

- **Two steps are not of the same run.** Both "artifact removal through the filter" failed in the battery,
  six times each, and the fault was the bench's: it scored the deblocking with the grain that this machine's
  settings had kept over it. `b96bcd25` puts the grain off there. The two steps were run again as the battery
  runs them, on the filter it had measured, and stand in the report in the place of the first ones; nothing
  else of it was touched.
- The new step is "the grain over the cleaning", `--tgrain`, which answers in verdicts. The 5 new rows are of
  "artifact removal on film": a faint line across a flat wall, at the angles Neural Deblock looks along.
- The 3 rows gone are of "the HDR curve's tune and the player's Play", where the player plays again while the
  tune measures and stops it: after seven places of sixteen this time, ten before. Those seven are the same.
- 28 rows moved:
  - 13 of the logo step, its logos through x264 alone, as from one run to the next; the largest 45.26 to
    45.96 dB, the better;
  - 8 of the two steps run again, the block grid told on a line of its own and no longer on theirs. Their
    scores are those of before to 0.01 dB;
  - 1 of "artifact removal on film": Neural Deblock 5 on the film hardly compressed, 52.90 to 53.01 dB on its
    flat surfaces. Of that step's 2195 figures 209 moved at all, every other one by less than 0.1 dB;
  - the brightest pixel of "the HDR curve on an RTX Video HDR picture", 612.4 to 606.9 nits. It had not moved
    in four references, so the step was played again, four times by this filter and four by 3.6's, in turns:
    606.9 every time, so it is not the code's. Found the day after: that is the picture without Super
    Resolution, which the driver gives to one program at a time and did not give to the bench that evening;
  - 2 of "HDR settings changed while playing", 0.7 of a picture a second counted over a moment, and 3 times:
    the Totals of the snapshot step and of the HDR curve's, 0.1 ms, and the pipeline's upload to done, 9.76 ms
    for 10.23.

## 24 December 2026: the code of 3.6

Against the report of the evening before (`eb36a337`), 4205 rows compared, 16 moved, none gone and 1 new, no
failure in either; forty-nine steps, on the same machine, driver and saved settings. The code since is
`29ca612f` to `b1b581c8`: a scene cut told again, the settings window's title, VFG giving way to OccFGv2 and
OccFGv2 to EchoFG, and two switches for the tests.

- The new row is of "the HDR curve's tune and the player's Play": one place more measured before Play stops
  it. What the code since adds is told in verdicts and sentences, which the comparison does not count as rows:
  the cut detector's answer read the one time the renderer reads it, 59 of 59 told at both sizes, and the
  whole way down from VFG to EchoFG, both in "the picture made for a cadence slip".
- 16 rows moved, none of them the code's:
  - 11 of the logo step, its logos through x264 alone, as from one run to the next;
  - 3 of "HDR settings changed while playing", 0.7 of a picture a second counted over a moment, and the Total
    of the HDR curve's step, 0.1 ms;
  - the pipeline's upload to done, 10.23 ms for 7.88: the three batteries before measured 11.71 to 12.40,
    and the low one was that evening's.

## 23 December 2026, evening: the deblocking network, OccFGv2 and Auto

Against the report of that morning (`56e93939`), 4197 rows compared, 113 moved, 6 gone and 14 new, no
failure in either; forty-nine steps, on the same machine, driver and saved settings. The code since is
`56e93939` to `eb36a337`: six HDR buffers again, a stronger deblocking network, OccFGv2 beside EchoFG, the
lists in the order of the last measures, *Working size*'s Auto.

- The 14 new rows are Auto's, played on the times of the manual's tables, in "the cadence slips' schedule".
- The 6 gone are of "the HDR curve's tune and the player's Stop", where the player plays again while the tune
  measures and stops it: after nine places of sixteen this time, fifteen before. Those nine are
  the same.
- 113 rows moved:
  - 53 of "artifact removal on film" and 8 of "artifact removal through the filter", the new network. Played
    on the MPEG-2 picture it gains 0.39 to 0.43 dB, for 0.02 to 0.06, and leaves the grid at 1.20 to 1.21, for
    1.41 to 1.46; PP7 is at 1.25 to 1.28;
  - 6 more of the second, the network switched on under a paused picture: further from the picture before,
    as it takes out more;
  - 25 of the Settings page's five steps, the places of RAVU-zoom, EWA Lanczos4 Sharpest and Catmull-Rom,
    and of FSRCNNX 16 and 8 AR, in their lists;
  - 12 of the logo step, its logos through x264 alone, as from one run to the next;
  - 3 of "HDR settings changed while playing", and 6 times: VFG's, the Total of the snapshot step, and the
    pipeline's upload to done, back from 12.22 ms to 7.88, where it was on 13 December.

## 23 December 2026, morning: the whole code gone over

Against the report it replaces (`bb12afe2`, 13 December), 3941 rows compared, 252 moved, none gone
and 256 new, no failure in either; forty-nine steps, as before. The machine, its driver and the
filter's saved settings are those of 13 December. The code since is the audit's, `80f1bb7f` to
`56e93939`: faults put right in the filters, two deblockings that keep the picture sharp, EchoFG and
the motion made cheaper, pictures presented with a sync interval of 0, HDR output with three
buffers, the settings in one table.

- The 256 new rows, for most: "artifact removal on film" (159), the grid's filter and the network
  beside PP7 and SPP; "artifact removal through the filter" (43 in each depth), the same two played,
  and on every run that cleans nothing the settings changed under a paused picture and the 3D
  conversion turned on in the middle of the film; "the generated 4:4:4 chroma pass" (24), the EWA
  kernels; "the cadence slips' schedule" (8), refreshes the system misses; and "the dither before
  output" (5), the dither put on by the last step.
- 252 rows moved:
  - 127 of "the cadence slips' schedule", none of them in truth: four tests came in the middle and
    the rows after are matched some places off. Without those four the step is the same to the
    character;
  - 66 of "upscalers on film", all Lanczos3, which reads its second sample now: from -0.23 to +4.7
    dB, and +0.9 on average;
  - 30 of the Settings page's five steps, the places of Lanczos3, Catmull-Rom, Spline36 and Bicubic
    sharp in their lists;
  - 4 of "chroma through the filter", all Catmull-Rom's, 0.31 to 0.75 dB up;
  - 3 times of the harness's own passes, the cleaned vectors worked out in 1.55 ms for 1.67;
  - 11 of the logo step, its logos through x264, as from one run to the next; the largest 49.17 to
    48.66 dB;
  - 3 of "HDR settings changed while playing", one picture more or less in a window of 1.5 s;
  - 1 of "the picture made for a cadence slip", the cell EchoFG works in, 2 to 4;
  - 7 times: VFG's, which go between 6.3 and 6.9 ms from one run to the next with the harness of
    either date; the Total of the snapshot step and of the HDR curve on an RTX Video HDR picture; and
    the pipeline's upload to done, 7.96 to 12.22 ms. That last is the machine's: the harness of 13
    December, run in turns with this one the same night, gave 11.4 to 13.0 ms and this one 11.4 to
    12.4, the GPU's own time the same 7.8 in both reports.

## 13 December 2026: RIFE in the frame generation's list, OccFG out of it

Against the report it replaces (`507414df`, 7 December), 3940 rows compared, 18 moved, none
gone and 1 new, no failure in either; forty-nine steps, as before. The machine is the one of
7 December, NVIDIA's driver 621.40 from the same folder of the driver store, and the filter's
settings were the saved ones. The code since: OccFG on the bench and then in the list to be
judged by eye (`ebffc70d`, `5bc205ab`, `2743d11a`, `c9e92066`), and out of the list again,
kept on the bench (`68544373`); EchoFG keeping the pair's passes from one picture of the pair to
the next (`1f38df30`); RIFE on the bench, then in the list from a zip of its own, its licence,
and on NVIDIA's TensorRT for RTX where the user puts it (`d3a4751b`, `f22d6e07`, `74e8b234`,
`2bfbcb3e`); and the manual's table of the files each feature needs (`bb12afe2`). The filter is
build 2928, of `2bfbcb3e`, which differs from `bb12afe2` only in the manual.

A first run the same afternoon is not this one: a window of another program lay over the
player's, its figures changing, and the three steps that read the desktop failed on one block
of it (`--afternr`, 202 levels), the stills saved beside the program showing it, and "the
upscalers through the filter, with bars" counted pictures dropped and shown late. With the
desktop left alone everything passed.

- The new row: "the HDR curve's tune and the player's Play" measured 8 places before the player
  played, where it measured 7. The table is as long as what fits in 1.5 s.
- 18 rows moved:
  - 11 of the logo step, its logos through x264, as from one run to the next; the largest
    40.34 to 39.92 dB;
  - 3 of "HDR settings changed while playing", 23.3 to 24.0 and twice 24.0 to 24.7 pictures a
    second: 36 and 37 pictures counted in a window of 1.5 s that holds 35.96 of the film's;
  - "the HDR curve on an RTX Video HDR picture", the brightest 606.9 to 612.4 nits before the
    curve and 634.8 to 640.1 after it, both by the same 5.5, the shadows and mid tones the same
    to 0.01: the picture RTX Video HDR gave is the one of 24 November's reference (`e5f1140d`),
    which printed these same two values, and the row goes between the two from run to run;
  - 3 times printed bare: the pipeline's upload to done (8.22 to 8.04, 10.05 to 8.20, 0.45 to
    0.67 ms) and the Total of the snapshot step (2.1 to 2.2 ms).
- What the comparison does not count, being words or times: "what the Settings page greys"
  holds RIFE's rows beside the other generators'; "the picture made for a cadence slip" checks
  that EchoFG's pictures from the pair's kept passes are those made from nothing, at both sizes,
  every check `[ok`; and the log NVIDIA's NGX runtime prints is 330 lines shorter in "playback,
  10 s" and in "DLSS through the filter, five graphs".

None of these is a change in what the code computes.

## 7 December 2026: a motion list for each step, the Picture cleaner, the presets shipped

Against the report it replaces (`5035f01d`, 2 December), 3892 rows compared, 42 moved, none
gone and 48 new, no failure in either; forty-nine steps, as before. The machine is the one of
2 December, NVIDIA's driver 621.40 from the same folder of the driver store, and the filter's
settings were the saved ones, the HDR curve set off for the run. The code since: the DLAA as a
picture cleaner before or after the scaling, and its bench (`5176d437`, `52cba92d`,
`abda93f2`, `966b18dc`, `ce5c4b10`); the global motion refined on blurred frames as a camera,
and the kept vectors proved for the cleaner (`4325346d`, `3bf5394e`, `6c6d0ac2`); a motion
vectors list for each step, Cleaned gone and Edge Aegis an entry of EchoFG's (`a81087b9`); the
hiccups' interpolated frame by NVIDIA VFG, else EchoFG (`113e0ac5`); the settings page's texts
(`c2c3e1b7`); the three presets the filter comes with (`507414df`); and the report masked from
a worktree (`adc07711`).

- The 48 new rows: "the DLSS passes against the harness" (`--tsrport`) checks the camera
  model's vectors and the Picture cleaner's (camera, strict) against the CPU as it checks the
  translation's, in both of its runs: 16 rows for each of its three scenes, every check `[ok`.
- 42 rows moved:
  - 27 of that same step, as "shape changed" or values a row apart: each frame prints one line
    more, the zoom and rotation checked to float precision, so the rows after it are matched
    one place off. With that line set aside the translation's blocks are the same to the
    character; its table of times gained two columns (camera model, Picture cleaner's) and its
    other columns moved by 0.03 ms at most, less than from one reference to the next;
  - 11 of the logo step, its logos through x264 (the sections below); the largest 47.48 to
    47.95 dB;
  - "HDR curve on, Dark and bright", 24.0 to 23.3 pictures a second while the settings change:
    35 pictures counted in a window of 1.5 s that holds 36, none skipped. The same table moved
    by one picture the other way on 2 December;
  - 3 times printed bare: the pipeline's upload to done (8.03 to 8.22, 8.95 to 10.05 ms), and
    the Total of the snapshot step and of the HDR curve on an RTX Video HDR picture (2.2 to
    2.1 ms).

None of these is a change in what the code computes.

## 2 December 2026: the motion measured once, and the frame generation

Against the report it replaces (`b7fe1402`, 24 November), 3624 rows compared, 14 moved, 1 gone
and 269 new, no failure in either; forty-nine steps where there were forty-seven. The machine
is the one of the sections below with NVIDIA's driver 621.40 where it was 621.24, from another
folder of the driver store, and the card ran at its full clocks (DLSS off ready in 3.2 ms, 3.3
before). The filter's settings were the saved ones, the HDR curve set off for the run as on
24 November. The code since: the motion measured once a picture for every step that follows it
(`49fc6eb5`, `c943dbbc`); one frame maker for the cadence slips' pictures and the frame
generation's, EchoFG and NVIDIA VFG (`362eff4f`, `5423706d`); the frame generation shown on
every refresh or at a target rate, its settings, tab and statistics (`cbc08b0e` to `5035f01d`);
FSRCNNX run a layer a pass and Edge Aegis at half resolution on 4K (`a8394103`); and the frame
generation bench (`c191bc09`, `ab389140`, `c0b94e02`, `9de21111`).

- The 269 new rows:
  - "the cadence slips' schedule" (197): the frame generation's schedule for films of 23.976 to
    60 fps on screens of 23.976 to 240 Hz, clocks off by up to 300 ppm -- the time the first
    frame of an interval has, the drawn pictures kept, a refresh missed, a late start or a late
    GPU, and the rate a television or a monitor is given;
  - "the filter's VFG against the bench's" (42), a step of its own: the filter's VFG making the
    bench's picture to the bit at 1080p and 4K, its low and medium models taking the lines their
    motion is measured on, a pair asked for as instants or as indices, and the environment left
    as it was once VFG is let go;
  - "the motion measured once for everyone" (22), a step of its own: DLSS SR and DLSS 5 NR (at
    100 %, at 55 %, beside DLSS SR) reading the vectors of the one motion stage, cleaned and
    raw, the same as before or no worse where the size differs;
  - "the picture made for a cadence slip" (8): EchoStorm's own synthesis, now beside the
    harness, against the filter's port to the byte in cells of 2 and of 4, and the frame maker
    making the same picture from the motion it is given. They come before the step's second
    `[ok` row, which is the one counted as "shape changed" below.
- 14 rows moved:
  - 8 of the logo step, its logos through x264, which does not encode the film the same from
    one run to the next (the sections below); the largest 48.67 to 49.04 dB;
  - "HDR curve at 150 %", 23.3 to 24.0 pictures a second while the settings change;
  - RTX Video HDR's brightest on screen, 612.4 to 606.9 nits before the curve and 640.1 to 634.8
    after: both by 0.9 %, the shadows and mid tones the same to the hundredth. The curve gives
    the same ratio, so the change is in the driver's highlights;
  - 3 times printed bare: the pipeline's upload to done (8.19 to 8.95, 0.72 to 0.46 ms) and the
    snapshot step's Total (2.1 to 2.2 ms);
  - 1 "shape changed", the cadence slip's rows above.
- 1 row gone: the HDR curve's tune before the player's Play measured 7 places in 1.7 s where it
  measured 8 in 1.8 s. Two of its pictures took one refresh more (328 to 344 ms, 218 to 234 ms),
  and the Play, at 1.5 s, came before the eighth. The step's verdict, the film back on its
  picture and the values kept are as before.

None of these is a change in what the code computes.

## 24 November 2026: the HDR curve, and its tune to the film

Against the report it replaces (`13ec7929`, 22 November), 3477 rows compared, 11 moved, none
gone and 147 new, no failure in either; forty-seven steps where there were thirty-eight. The
machine, its driver and RTX Video HDR's settings are those of the sections below, the driver
from the same folder of the driver store in both reports, and the card ran at its full clocks
(DLSS off ready in 3.3 ms, 3.4 before). The filter's settings were the registry's of the day,
with the HDR curve set off for the run and put back after: the steps that do not ask for the
curve measure the picture without it. The code since: the driver's Super Resolution at the
picture's own size, measured and said in the statistics (`683145ca`, `568190e4`, `a8846a01`);
the HDR curve, Veyra's, on every picture that leaves in HDR, with its tab (`b0c188df`,
`5c08dcc2`, `fb023252`); and the curve tuned to the film on a key (`f8ac353c`, `b7fe1402`).

- The 147 new rows are the curve's, in nine steps of its own:
  - "the HDR curve against its sum" (32): the shader against the curve computed on the CPU,
    and the presets against Veyra's values;
  - "the HDR curve's tune, its sums" (29): the tune's histograms from the GPU against the
    CPU's, the percentiles read from them within 0.002 bin, and the tune on made-up films --
    one at the targets left as it is, 4000 nits brought under an 800-nit cap from BT.2390's
    knee, sunk shadows lifted by +0.90 EV and wanting less a second time;
  - "the Settings page, HDR curve" (29), the tab and the display's peak typed into it;
  - "HDR settings changed while playing" (14): the curve, RTX Video HDR and the chroma
    replacement switched while a film plays, the screen moving on through each;
  - "the HDR curve on an RTX Video HDR picture" (11): *Dark and bright* at 100 %, the shadows
    on screen 1.58 to 2.58 nits;
  - "the HDR curve tuned to the film" (17): 16 places of 16 measured in 3.3 s, the film back
    on its picture to the millisecond and playing, lift +1.00 EV to 3 nits kept in the filter
    and in the registry, and the same values from a second tune made through the curve;
  - "the HDR curve's tune cancelled" (7) and "the HDR curve's tune and the player's Play" (8):
    7 and 8 places measured before the key or the Play, nothing kept the one way and the
    values kept the other, the film back on its picture both times;
  - "the HDR curve's tune and the player's Stop" prints a verdict and no row: the graph let go
    at once, the tune's thread gone 5 s after.
- 10 rows of the logo step, all of its three logos through x264, which does not encode the film
  the same from one run to the next (the sections below); the largest in decibels, 41.21 to
  40.59.
- 1 row is a time printed bare: the pipeline's slowest picture from upload to done, 0.42 to
  0.72 ms.

None of the eleven is the new code's. Super Resolution at the picture's own size is in no step:
the battery's films are enlarged, and `vp444_probe --native` and `playback_test --vpturns`
measured it, as the manual says.

## 22 November 2026: Optical Flow at 2/3, and DLAA after scaling

Against the report it replaces (`c925178c`, 19 November), 3476 rows compared, 15 moved, none
gone and 1 new, no failure in either; thirty-eight steps, as before. The machine, its driver
and RTX Video HDR's settings are those of the sections below, and the card ran at its full
clocks (DLSS off ready in 3.4 ms, 3.1 before). The code since: the statistics' *Render ahead*
and *Hiccups* lines worded for what they count (`178c3e1d`), the tools built without a warning
(`c863bd88`), Optical Flow at 2/3 of DLSS 5 NR's working picture (`7c027b29`), DLSS SR's DLAA
after the downscalers (`561371de`), and DLSS's DLAA after scaling as an option of its own
(`13ec7929`).

- The new row is the check `--tstabport` gained with 2/3, "the stabilizer against the
  harness": the flow frame at 1.5 working pixels a flow pixel against the same box computed on
  the CPU, `[ok]`. The 31 rows of that step before it read as they did.
- 11 rows of the logo step, all of its three logos through x264, which does not encode the film
  the same from one run to the next (the sections below); the largest in decibels, 40.27 to
  40.71.
- 4 rows are times printed bare: the statistics' total in "a snapshot leaves RTX Video HDR's
  picture as it was", 2.0 to 2.1 ms; one row of "the DLSS passes against the harness", the
  vectors' GPU time a picture, the share of blocks keeping their own vector the same; and two of
  "the pipeline", its slowest picture from upload to done, 9.56 to 8.13 and 0.82 to 0.42 ms.

None of them is the new code's. The *Render ahead* line now ends on `after Present` where it
read `not in time`, which the comparison leaves out as a time. The 2/3 notch, DLSS SR's DLAA and
the DLAA after scaling are reached by no step with the settings the battery runs: they were
measured with `--tstabbench`, `--tnrscale --nrflow`, `playback_test --dlaa` and `--dlaaafter`, as
the manual says. The steps of the Settings page and "what the Settings page greys", with its new
table of the DLAA after scaling against DLSS SR, print verdicts and no numbers: all green.

## 19 November 2026: Super Resolution under automatic colour management

Against the report it replaces (`27088fd5`, 18 November), 3468 rows compared, 20 moved, none
gone and 8 new, no failure in either; thirty-eight steps where there were thirty-seven. The
machine, its driver and RTX Video HDR's settings are those of the section below, and the card
ran at its full clocks (DLSS off ready in 3.1 ms, 3.4 before). The code since: the video window
made again without waiting with no limit on the thread that holds it (`3667fee3`), the driver's
Super Resolution under Windows' automatic colour management with DLSS 5 NR (`eae20268`), and
`playback_test --nrafter` with the step that runs it (`c925178c`).

- The 8 new rows are that step's, "the processor enlarging before DLSS 5 NR": DLSS 5 NR
  applied after the upscaling, the processor enlarging in its one turn before the network.
  With Super Resolution, the still against the shaders' enlargement shifts by R +0.39, G +0.28,
  B +0.61 and its blocks by 0.60 in 8-bit levels; without it, with the chroma replaced or
  not, by 0.07 at most and its blocks by 0.18.
- 14 rows of the logo step, all of its three logos through x264, which does not encode the
  film the same from one run to the next (the sections below); the largest in decibels, 48.85
  to 48.57.
- 6 rows are times printed bare: three of "the DLSS passes against the harness", the vectors'
  GPU time a picture (1.32 to 1.49 ms the largest), the share of blocks keeping their own
  vector the same; two of "the pipeline", its slowest picture from upload to done, 8.23 to 9.56
  and 0.45 to 0.82 ms; and the statistics' total in "a snapshot leaves RTX Video HDR's picture
  as it was", 2.1 to 2.0 ms.

The fix for automatic colour management is in no step: Windows does not apply it to an HDR
desktop, and the filter does not look for it there. It was measured with `playback_test
--afternr`, with and without `--nrafter`, on the desktop in SDR with the management on; the
manual gives the figures, where it says what the driver's Super Resolution does on an HDR
desktop.

## 18 November 2026: 3.0, and chroma sited top-left

Against the report it replaces (`8be64abe`, 17 November), 3236 rows compared, 89 moved, none
gone and 232 new, no failure in either; thirty-seven steps where there were thirty-four. The
machine is the one of the sections below, with the NVIDIA driver at 621.24 where it was 621.14,
and RTX Video HDR set in the NVIDIA app to a peak of 790 nits, mid grey 45, contrast 118 and
saturation 90, which the statistics now print. The playback steps render as fast as before
(DLSS off ready in 3.4 ms, DLSS SR 3.7, NR + SR 9.0; 3.4, 3.9 and 9.2 in the report before):
the card ran at its full clocks. The code since: release 3.0 -- EWA Lanczos Sharp, EWA Ginseng
and EWA Lanczos4 Sharpest for the chroma, Anime4K CNN x2 M AR, a new dither pattern each
picture, the measured peak starting over at a scene cut, the hiccup watched only where it
comes, the NVIDIA app's settings in the statistics -- and the 4:4:4 chroma pass compiling again
on chroma sited top-left (`27088fd5`).

- The 232 new rows are 3.0's. Three steps of its own: "the dither before output" (14 rows),
  "the peak HDR tone mapping follows" (17) and "a snapshot leaves RTX Video HDR's picture as it
  was" (8). Anime4K in "upscalers on film" (132, with and without its anti-ringing) and in "the
  prescalers against the harness" (11); the three EWA kernels in the two chroma steps (3 each);
  the cases of the hiccup watched and not watched in "the cadence slips' schedule" (26); the
  lists' new entries in the four steps of the Settings page (4 each); and an On screen line in
  the two steps of the upscalers through the filter.
- 72 rows of the Settings page, 18 in each of its four steps: the lists in measured order,
  read by position, with the new entries put in among them.
- 10 rows of the logo step, its logos through x264, which does not encode the film the same
  from one run to the next (the sections below); the largest in decibels, 48.49 to 49.24.
- 4 rows of the two chroma steps, RTX Video HDR on, the processor's own chroma and the 4:4:4
  pass alike: psnr-rgb 22.61 to 22.93 and 22.62 to 22.94 in 8 bits, 22.45 to 22.79 and 22.54 to
  22.88 in 10. RTX Video HDR's own settings or the new driver; with it off nothing moved.
- 2 rows of "the DLSS passes against the harness" and one of "the pipeline", times printed
  bare: the vectors' GPU time a picture, 1.76 to 1.97 ms the largest, and the pipeline's slowest
  picture from upload to done, 0.77 to 0.45 ms. The share of blocks keeping their own vector,
  printed beside, did not move.

The top-left fix moves none of them: the battery's chroma steps site the chroma left, and there
the code the filter generates is the same to the byte. `shader444_test`, "the generated 4:4:4
chroma pass", now compiles each method for the three sitings and the shaders' own conversion
too, 240 shaders, which the comparison does not count as rows: they print no number.

## 17 November 2026: DWM kept composing in a window

Against the report it replaces (`5e8e7124`, 16 November), 3232 rows compared, 25 moved, none
gone and 4 new, no failure in either. The machine, its driver and the settings are those of the
section below. The code since: the schedule holding DXGI's count and times against its grid of
refreshes (`eccf6abb`), `cadence_watch --shotrect`, and DWM kept composing on every refresh
while the picture plays in a window (`8be64abe`). The run was left alone, nothing else moving on
the desktop.

- The 4 new rows are the two cases `eccf6abb` added to "the cadence slips' schedule", 23.976
  at 60 Hz with the made picture, DXGI's times late with its count right and the refreshes moved
  by 5 ms: a row and a check each, both green. The 13 rows of that step that moved are the ones
  after them, compared by their place: line for line, the step is the one of the report before
  with those four lines put in.
- 11 rows of the logo step, its three logos through x264, which does not encode the film the
  same from one run to the next (the sections below); the largest in decibels, 49.20 to 48.49.
- one row of "the pipeline", its times printed bare: its slowest picture from upload to done,
  16.35 ms in the report before, 8.18 now.

None of them is the keep-alive's: the steps that play in a window are judged on times, which
the comparison leaves out. What it changes is measured in the manual, under *Why the times went
astray*.

## 16 November 2026: the machine installed afresh, and the 60 Hz cadence

Against the report it replaces (`c86cfba`, 5 November), 3155 rows compared, 22 moved, none gone
and 77 new, no failure in either.

The machine is the same HTPC with Windows installed again (11 November): the NVIDIA driver 621.14
in place of 32.0.16.1742, hardware-accelerated GPU scheduling on, the desktop in HDR at 3840x2160
and 60 Hz. Under that driver a card playing a film is left in its video states, P3 and P5, 450
to 570 MHz of its 2865, and every GPU time is five or six times what it is at full clock:
*Prefer maximum performance* holds it at P0, set in the driver's global settings (set for
MPC-HC alone it did not hold). The code since: the swap chain renewed when Windows holds its
flips back, the cadence slips with their scene cut detector and EchoFG's made picture, the
Workarounds box, the statistics' *Hiccups* and *Cadence* lines, and the schedule going by
DXGI's times where its refresh count goes astray (`697190c8`).

It was taken with the settings exported before the reinstall, imported for the run and put
back after: those of the report before. The settings that came since are at their defaults,
the cadence slips off and the swap chain renewal on.

The 77 new rows are the steps that came with the cadence slips: 50 of "the cadence slips'
schedule", 25 of "the Settings page, Presentation", 2 of "the picture made for a cadence
slip". None of the 22 that moved is a measurement of the code. A battery run on this machine
on 11 November, at `c9dc91b3`, the 2.8 release and before any of the code above, tells the
machine's part from the code's; that report is not kept, its logo step having found no
`ffprobe` on the path:

- 13 rows of the logo step, through x264, which does not encode the film the same from one run
  to the next (the sections below): between two batteries of this day on the same code, 11 of
  its rows moved by more than 0.1, the largest 45.37 to 44.86 dB;
- two rows of "the stabilizer against the harness", a percentage of 120 now 115, and one of
  "the processor enlarging after DLSS 5 NR", a still's shift of 0.61 now 0.50: the same on
  11 November, so the reinstall's;
- four rows of the two chroma steps, the hardware processor with RTX Video HDR on, with and
  without the 4:4:4 pre-pass: in 10 bits 30.15 / 29.15 / 23.73 now 29.86 / 28.77 / 22.54
  (psnr-c, psnr-e, psnr-rgb), and 30.08 / 29.05 / 23.11 on 11 November. With RTX Video HDR
  off the rows are the same to 0.01 in all three reports, and the two batteries of the 16th
  give the same rows with it on, to 0.01. The 2.8 filter (2818) and this one (2839), run in
  turn on the step in 10 bits that afternoon, gave the same figures to 0.01, 29.86 / 28.80 /
  22.45: what moved the picture since the 11th is the driver's RTX Video HDR on this machine,
  under the same driver -- its own settings or the display's, not traced further -- and not the
  filter;
- two rows of "the pipeline", its times printed bare.

The letterboxed upscalers through the filter counted 1 to 54 pictures shown late in each of
eleven runs on 11 November; none now, the card held at P0, as on 5 November.

The first battery of the 16th, at `697190c8`, passed every check and had one step end on
0xC0000005: "the picture made for a cadence slip" released its WIC factory after
`CoUninitialize`, on its way out of the suite, as `--techoperf` did too. `5e8e7124` releases it
first, as the clean suite does, and that is the only difference between the two batteries'
code: of their 3232 rows, 12 moved, 11 of the logo through x264 and the pipeline's bare time.

## With AMD CAS, a settings key of its own, and no hang on a Dolby Vision film

Against the report it replaces (`03f1c21`, 3 November), 3155 rows compared, 13 moved, one gone
and one new, no failure in either. The settings now come from the filter's own key, copied
from the original renderer's, so the battery measured the same settings as before.

- The gone row and the new one are a fault of the report before, not of the code: in the
  block of the channel's name through x264, two outputs had crossed and the line read
  `pictures looked at  found  60  1.000 1.79`, its `box` and the `pictures fitted on` header
  lost. This report prints them as the other blocks do, and the comparison's rank for the
  `60` row of that logo moved with it.
- Eleven rows of the logo step, all of the three logos through x264: x264 does not encode the
  film the same from one run to the next, as the section below found; the largest, the logo
  across the bar through x264, 46.55 to 46.30 dB.
- The pipeline's bare "frame, upload to done", its maximum at 19.76 ms where it read 9.56, as it
  has flipped since the 25th of October, and a 95th percentile of 0.57 where it was 0.74.

The sharpeners on film (`--tsharpen`) did not move: AMD CAS was among the six measured there
since 1.6. Its levels are checked through the filter by `playback_test --sharpencal`, which is
not a step of the battery.

## With a logo across a black bar

Against the report it replaces (`03f1c21`, 3 November), 3099 rows compared, 56 new and none
gone, no failure in either. The new rows are the logo step's sixth logo, half over the bar
above the picture, as laid and through x264, and two lines each logo now prints: the spread of
its colour, and the picture's rows found blended with a bar. Thirteen rows moved by more than
0.1:

- ten in the logo step, its rows 6 and 7, which are other logos than they were: the sixth logo
  is 6 now, the translucent one through x264 is 7 and the channel's name through x264 8. Read
  logo by logo, those two moved by 0.47 and 0.21 dB, the better, and so did what is left on
  screen with the logo not taken out (12.59 to 12.60, its chroma 46.37 to 46.49), which reads
  nothing of the code: x264 does not encode the film the same from one run to the next. The
  bars told on every picture move them by 0.04 dB at most (`--tlogo --study`);
- the pipeline's bare "frame, upload to done", its maximum at 9.56 ms where it read 16.12, as
  it has flipped since the 25th of October;
- the two runs of the upscalers through the filter that had shown one picture late, none now.

What hiding a logo costs grew by 0.012 to 0.022 ms a picture at 1080p, the bars told on every
picture, and the outlined logo, where a dark scene of the film passes for a bar, is at 51.07
dB against 51.08.

## With the channel's logo hidden

Against the report it replaces (`0b092d1`, 2 November), 2973 rows compared, 126 new and none
gone. The new rows are the step of the logo's hiding, `--tlogo` (five logos found, fitted and
taken out, two of them through x264, the shaders against the reference and their cost), and
the logo's column in the step that checks what the settings page greys. Four rows moved by
more than 0.1, all times: the pipeline's bare "frame, upload to done", whose maximum read
16.12 ms where the report before had 7.95 (run again alone, 16.69; it has flipped between
about 10.5 and 17.5 since the 25th of October, as the sections below record), and one picture
shown late in two runs of the upscalers through the filter, gone when the step was run again.
No picture moved: the logo's hiding is off unless it is asked for.

## With SPP beside PP7

Against the report it replaces (`2d241d4`, 1 November), 2883 rows compared, 145 new and 55
gone, and 61 moved by more than 0.1. All but two of the moved and all of the gone are the
layout of the artifact removal's own tables, not their values: the deblocking levels are
printed for each method, so what was row `1` is now `PP7 1`, and the 55 PP7 rows and 55
debanding rows are the same to 0.001 as before; the SPP port checks come before the
debanding's, so four `[ok` rows compared by position read another line. The other two are
the pipeline's bare times again ("frame, upload to done"), faster: the first 10.94 ms to
7.77. The new rows are SPP's levels, port checks and costs, its two runs in `--clean` and
`--clean10`, and its toggle in the steps that change settings while a film plays. No
picture moved.

## With the artifact removal

Against the report it replaces (`223984b`, 30 October), 2669 rows compared, 214 new and
none gone: the new rows are the four steps of the deblocking and debanding -- `--tclean`,
`--clean`, `--clean10` and the Detail tab -- and their toggles in the three steps that change
settings while a film plays. Two rows moved by more than 0.1, both the pipeline's bare
times ("frame, upload to done"), the first after hardware-accelerated GPU scheduling was
turned on (31 October); no picture moved.

## From the RTX 3050 to the RTX 4060

The report this one replaces was measured on 30 September 2026 on an RTX 3050, at `4013957`;
the history keeps it. Of the 2546 rows the two share, 34 moved by more than 0.1, and none of
them because of the code:

- **28 in the two "chroma through the filter" steps.** The hardware video processor's own
  chroma is worse on this card: 52.25 → 46.84 psnr-c on an 8-bit source, 49.60 → 45.96 on a
  10-bit one. The shader rows keep their psnr-c in 8 bits (Catmull-Rom 53.38 → 53.32) and
  lose about a decibel of psnr-rgb (50.30 → 49.31), and about a decibel of both in 10 bits.
  The filter's build is not what moved them: the released 1.9.1 filter, built on the other
  machine, gives the same 32 rows as the one built here, to 0.001. Which of the card, its
  driver and the desktop being in HDR does it was not separated. What it is was found on 26
  December: this card's processor puts the chroma beside its place (`vp444_probe --place`).
- **4 in "the DLSS passes against the harness".** The Optical Flow engine does not answer the
  same on the two cards — on the first "zoom 3 %" frame it finds a global motion of
  (-1.59, -2.44) there and (-1.16, -1.28) here — so everything that follows from its vectors
  is another figure. Three of the rows are the table of GPU times and of blocks keeping
  their own vector. The fourth is worth knowing: on this card's vectors one block value of
  70 983, in a second "zoom 3 %" frame, lands one refinement step (0.125) from the CPU
  reference, where the other card's had none apart. The suite passes it, and it is the same
  block whichever machine built the tools.
- **2 in "the pipeline"**, which prints its times bare.

Seven rows are new: the Settings page prints a third list.

The tools are not what moved anything either. The battery run on this card with the tools as
the other machine had built them gives the same 2474 rows to 0.001, six apart, all six of
them times.

## From 12 to 13 October 2026

The report of the day before, at `658071e`, is in the history. Between the two the schedule
learnt to leave a sample out before it is drawn, DLSS 5 NR was reworked, and the step called
"the DLSS page" took the name of what it does, "DLSS through the filter, five graphs", with
the page's DLSS 5 NR section as a step of its own: so the comparison of the two reports says
`the DLSS page MISSING from the new report`, once, and that is why. Of the 2553 rows they
share, 2 moved, both the pipeline's bare times; none is gone; 46 are new, the two steps'.

The filter's settings are read from the registry of whoever runs the battery, and the
presentation steps follow them: this report was taken with *Swap effect* on Flip, the one
before with Discard, and the steps that present gave the same rows both ways.

## 13 October 2026, later: the processor after DLSS 5 NR

The report of that morning, at `565855d`, is in the history. Since then the video processor
resizes what DLSS 5 NR leaves, and the battery has four more steps:

- "what the Settings page greys", the page's rule with each DLSS box ticked;
- "the processor enlarging after DLSS 5 NR" and "the processor after DLSS 5 NR, PQ picture":
  a real film, paused at the same place under each way of enlarging and read off the desktop.
  They are the only steps that bring the hardware processor in on a decoder's pictures after
  the network -- the bench's own film is RGB and never does;
- "every step ran", which counts the steps in the report against those `run_all.cmd` names.

Of the 2599 rows the two reports share, 7 moved, none of them a measurement of the code: five
are the *On screen* lines' counts of late pictures, two the pipeline's bare times. None is
gone; 16 are new, the two film steps'.

The last of the four steps is there because of what the first run of the afternoon did. It
passed every step it ran, and it had not run "chroma through the filter, 8-bit": `run_all.cmd`
had Unix line endings, and with the three steps added cmd.exe no longer found the label of
one `CALL`: it looks for a label 512 bytes at a time in such a file, and misses one that the
edge of a read cuts in two. One line on stderr, which the script that ran the battery that
day was filtering out, and no verdict. The comparison is what said so -- the step `MISSING
from the new report`, sixteen rows gone -- and that report was not kept. The file has
Windows line endings since (`569600f`), and the report in this folder is from after.

The same evening the swap chain of an SDR picture went from two buffers to three (`c6b2a87`),
which every step that plays through the filter goes through, and the reference was taken
again at `c9da620`. Of the 2615 rows it shares with the one at `569600f`, 10 moved: five
counts of late pictures in the *On screen* lines (all of 4 or less, both ways), the three rows
of GPU times in "the DLSS passes against the harness", two of the pipeline's bare times. None
is gone, none new.

That report is the second of two. The first had six *On screen* lines of "the upscalers
through the filter" counting 11 to 14 late pictures, one configuration after another, where
this one counts none and one of 2. It was not the third buffer: the same step run alone three
times counted between none and 6 with two buffers and with three alike. Another session was
running its own tests on the machine during that minute. A battery wants the machine to
itself, and a run that did not have it is not a reference.

## What the first run here found

The sharpening suite died part of the way through, of `bad_alloc`, and the summary said
nothing: a program that dies leaves no verdict, and `run_all.cmd` only looked for exit codes
above zero. Direct3D destroys a released object at the next `Flush`, the suites make their
textures afresh for every picture, and on this card nothing was flushing them — 24 GB of
memory and 7 GB of the card's when it gave up. `ReadRgbaHalf`, which every suite reads back
through, flushes now (4.3 GB and 370 MB at the peak), and `run_all.cmd` writes any exit code
that is not zero. The report in this folder is from **after** both.

## When something moved

A drift beyond about 0.1 dB wants a reason, and there usually is one: upstream changed a
conversion, a shader was regenerated, a reference picture changed. Find it before you accept
it. The four `port` suites are the ones to trust most — they run the filter's own code and
the harness's on the same picture and demand the same result to the last half float, so they
cannot drift for an innocent reason.

## The stabilizer's port check, from 15 October 2026

The step "the DLSS passes against the harness" named three suites, `--tport --tstabport
--tsrport`, and the harness runs one a call: the first its chain finds, DLSS SR's. So this
report, and every one before it, has DLSS SR's port check in that step and nothing of the
stabilizer's or of the shader detector's. The detector has since left the filter, and
`run_all.cmd` gives the stabilizer a step of its own, "the stabilizer against the harness"
(`--tstabport` on the film frame: the wallpapers it used by default are not on this machine).
The harness now refuses two suites in one call, with a failure in the report.

Compared with this report, a battery run with that step shows its 31 rows as new, not as a
failure, and the "every step ran" row with one step more; "the DLSS passes against the
harness" keeps its 51 rows, as they were. Measured on the two steps alone in the working copy,
both at 0 failures: the stabilizer's class against the reference passes on five sequences,
every redraw identical. The battery itself has not been run with it yet; the report that
replaces this one will hold the step.

## 17 October 2026: the statistics laid out as the pipeline

The report of 13 October, at `c9da620`, is in the history. Since then DLSS SR's global motion
is refined and its history dropped at a cut, the stabilizer's port check has its own step
(above), the settings page and the manual say what each option does, and the statistics are
laid out as the pipeline, each step with its time. `playback_test` reads those steps by name
and puts its report's old rows back together from them.

It was taken with the filter's settings of the day: Upscaling FSRCNNX 16 AR, Adaptive-Sharpen
at 4, the DLSS 5 NR style cinematic. The presentation steps' times follow them -- "DLSS off"
in the two playback steps reads ready in 17.6 and 19.0 ms where the report before read 6.3
and 6.2 -- and those rows are times, which the comparison leaves out.

Of the 2615 rows the two reports share, 12 moved by more than 0.1, none of them a measurement
of the code:

- three *On screen* lines' counts of late pictures, as in the comparisons above;
- three rows of "the DLSS passes against the harness", its table of GPU times, printed bare,
  and of blocks keeping their own vector, one point fewer since the refined global motion
  (`f9ed450`): 1.23 ms and 11 % to 1.12 ms and 10 % for "pan 3.5 x 1.5". The run of 16 October,
  at `f9ed450`, already had the 10 %;
- two of "the pipeline", its times printed bare. The battery's run of the step had DLSS SR at
  12.5 ms of GPU, the step run alone twice afterwards at 8.8, against 9.3 on 16 October;
- four `processor` rows of the two chroma steps, whose shape changed: the conversion is now
  read from the statistics' steps, and the chroma replacement's step says
  "4:2:0 -> 4:4:4", whose digits count as numbers. The same wording makes eight rows of those
  steps new; the measured rows beside them are the same to 0.01.

The other 31 new rows are the stabilizer's step. None is gone.

## 25 October 2026: after a review of the whole filter

The report of 17 October, at `4a348c2`, is in the history. Since then eight commits
(`24ef5f3` to `6c936d1`) made passes cheaper, had DLSS 5 NR and the renderer wait for each
other on the GPU instead of the CPU, and moved this fork's own functions out of
`DX11VideoProcessor.cpp` into files of their own. The battery has one step more, "the
upscalers through the filter, with bars": the picture kept in its shape between bars, which
the first step after the scaling now reads where it lies instead of copying it there
(`d0dce3e`).

It was taken with the settings of the report before: Upscaling FSRCNNX 16 AR,
Adaptive-Sharpen at 4, the DLSS 5 NR style cinematic, with Jinc chroma upsampling and
*Swap effect* on Flip.

Of the 2654 rows the two reports share, 3 moved by more than 0.1, none of them a measurement
of the code:

- two of "the pipeline", its "frame, upload to done" printed bare as mean / 95th percentile /
  maximum: with DLSS SR alone 13.83 / 24.11 / 25.79 ms then, 9.45 / 10.54 / 17.49 now, and
  with Catmull-Rom alone 0.84 / 5.68 / 10.84 then, 0.39 / 0.42 / 0.48 now. The first run of
  the 25th, on the code of 17 October, already read 9.42 / 10.51 / 16.44 and 0.41 / 0.47 /
  0.57: it was the run of the 17th that was slow. The 95th percentile with DLSS SR alone goes
  from 10.5 to 16.9 and back from one run to the next whatever the code, over the nine runs
  of the 25th;
- one *On screen* count of late pictures, Jinc2m in "the upscalers through the filter": 10
  on the 17th, none in any run of the 25th.

None is gone; the 15 new rows are the new step's.

## 26 October 2026: upstream 0.10.9, RTX Video HDR on a small picture, and a new driver

The report of 25 October, at `6c936d1`, is in the history. Since then upstream's 0.10.9 was
merged (`1cb2a27`), and seven commits followed (`a622873` to `6e6ceb5`): the bench reads an
HDR desktop in half floats; a 10-bit DIB no longer overruns its allocation; Super Resolution
on an 8-bit picture writes eight bits on an HDR desktop; the chroma replacement waits for a
picture really interlaced; the statistics say when the driver leaves RTX Video HDR out, and a
small picture the shaders enlarge is first enlarged past 640x360 for it.

It was taken with the settings of the report before: Upscaling FSRCNNX 16 AR,
Adaptive-Sharpen at 4, the DLSS 5 NR style cinematic, Jinc chroma upsampling and *Swap
effect* on Flip.

**The NVIDIA driver changed under it.** 32.0.16.1742 was installed at 06:32 on the 26th, in
place of 32.0.16.1656, by an update and not by this work. Three batteries were run against the report of the 25th,
and of the 2669 rows each shares with it, none is gone and none is new:

- at `1cb2a27`, the merge, on 1656 the evening before: 3 moved -- the table of GPU times in
  "the DLSS passes against the harness" ("zoom 3 %", 1.87 to 2.00 ms), the pipeline's "frame,
  upload to done" printed bare, and one picture shown late with bars (FSRCNNX 16 AR);
- at `597334f`, on 1742: 2 moved -- the same pipeline row, and ArtCNN with bars dropping one
  picture and showing one late;
- at `6e6ceb5`, this report, on 1742: 1 moved -- the same pipeline row, its 95th percentile
  10.54 to 16.02 ms, the flip between about 10.5 and 16.5 noted on the 25th.

So neither the merge, nor the fixes, nor the driver moved a measurement. The steps the fixes
change -- a picture under 640x360 pixels with RTX Video HDR, Super Resolution with RTX Video
HDR off -- are in no step of the battery; `playback_test --vpturns` is how they were measured.

**What the new driver adds to the report.** Its NGX runtime checks the signature of every
snippet in the folder it is given for DLSS SR, and logs that `nvngx_dlssnr.dll`'s does not
match the file (`nvLoadSignedLibraryW() failed ... missing or corrupted`, `NGXLoadFromPath
failed ... 0xBAD00000`): eleven such lines, absent from every report before, each ending in a
stray carriage return. The filter loads that DLL itself and calls it through its shim, never
through NGX's loader, and DLSS 5 NR ran as before: its rows are unchanged, and the steps that
fail when it does not run passed.

**The screen watch reads half floats now.** `DuplicateOutput1` had answered
`DXGI_ERROR_UNSUPPORTED` in every run before `a622873`, and the stills came from the old
duplication instead. The two steps that compare stills, "the processor enlarging after DLSS 5
NR" and its PQ twin, give the same rows read either way.

## 30 October 2026: upstream 0.11.1, OSD Plus, and the presentation put in order

The report of 26 October, at `6e6ceb5`, is in the history. Since then upstream's 0.11.1 was
merged (`00d7d36`) and eight commits followed (`6ba93c0` to `223984b`): the HDR tab shows
0.11's settings; RTX Video HDR runs again on an 8-bit picture when the player gives its
window after connecting the filter (`8277455`); rampageX's OSD Plus came in (`ca90f5d`,
`a12c199`); HDR output turned off while an HDR film plays gives an SDR swap chain; and the
presentation was put in order, with `cadence_watch` and the manual. The battery has one step
more, "the audio input the statistics follow" (`osd_audio_test`, OSD Plus's own test):
eighteen checks that answer ok or not, so it adds a verdict and no row.

It was taken with the settings in the registry at the time: Upscaling FSRCNNX 16 AR,
Adaptive-Sharpen at 4, the DLSS 5 NR style cinematic, Jinc chroma upsampling, *Swap effect*
on Flip, render ahead on, and the video processor resizing with Super Resolution at 4.

Of the 2669 rows the two reports share, 2 moved, none is gone and none is new. Both are the
pipeline's "frame, upload to done", printed bare as mean / 95th percentile / maximum:

- with DLSS SR alone, 9.53 / 16.02 / 16.70 ms then, 9.69 / 11.02 / 16.07 now: the flip of the
  95th percentile between about 10.5 and 16.5 noted on the 25th;
- with Catmull-Rom alone, a maximum of 0.57 ms then, 0.78 now.

Three batteries ran on the way, in a worktree of its own, `MPCVR-0.11`:

- at `00d7d36`, the merge: 5 moved. Two were the chroma suite's pictures with RTX Video HDR
  on, 30.00 and 30.03 dB (the second with the 4:4:4 pre-pass) read 46.82 and 52.72: the
  picture without RTX Video HDR. Upstream's fix for #293 had left the bench's processor
  writing eight bits, as the bench gives its window after connecting the filter, and RTX
  Video HDR then did nothing. `8277455` fixes it, and the two rows came back to the
  hundredth. The other three were the pipeline row and two *On screen* counts, one and two
  pictures more;
- at `d6f602a`, and with the presentation's changes before they were committed: 2 moved each
  time, the two rows above.

Each of those three counted 26 rows new, none of them a measurement: the report prints the
paths of the DLLs and the pictures it loads, and the comparison reads the `0.11` of the
worktree's name in them as a number. This report, run in the main folder, has none. NGX's
lines about `nvngx_dlssnr.dll`'s signature are the eleven of the report before.
