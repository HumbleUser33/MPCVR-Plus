# Frame generation: the bench, November 2026

Frame generation starts again on `best-of` from nothing, measured before anything goes into the
filter. This is what `dlssnr_harness --tfgmotion` and `--tfggen` measured on the RTX 4060 (driver
621.40), and what it says about where each piece belongs.

## How it is measured

- **The film:** an interlaced film deinterlaced a picture a field, 50 pictures a second, eight
  stretches of 26 pictures spread over it (`upscale_refs\fg_truth`, not in git): fast pans,
  slow ones, a near still one, and two cuts. Taken one picture in two (or four) as the renderer
  would play it; the pictures between are the truth. 95 pairs at x2, 47 at x4; a pair a cut lies
  between is counted apart.
- **The synthetic scenes** (`--tfgmotion`): a 4K film frame, a window moving over it by known
  amounts: still, pans from a third of a pixel to 120 pixels, an object over a still picture,
  fine bars panning by less than their period. Endpoint error of the vectors against the exact
  truth: where the truth is known, where there is detail, along the picture's edges (what was in
  the picture before), what an object uncovers.
- **PSNR** of the colour channels of the picture made against the one truly there, over the
  whole picture, along its edges (64 px at 1080p, 128 at 4K) and inside them. HDR: the same
  film as PQ BT.2020 (its white at 203 nits), PSNR of the 10-bit codes.
- **GPU time** a picture made, the generator's own: D3D timestamps, CUDA events for VFG. FRUC
  and ANR work outside the queue the bench times (CUDA, Vulkan): their time is the wait for
  them, an upper bound.

## 1. The motion

### The sources, against the exact truth (1080p SDR, over the scenes that move)

| Source | Mean error (px) | Where detail | Along the edges | GPU |
|---|---|---|---|---|
| Optical Flow raw | 0.327 | 0.346 | 0.312 | 0.91 ms |
| Optical Flow cleaned as DLSS SR has it | **0.183** | **0.251** | 0.101 | 1.30 ms |
| Optical Flow cleaned as DLSS 5 NR has it (2/3) | 0.202 | 0.298 | **0.076** | 1.73 ms |
| EchoStorm + FlowFix | 2.066 | 0.931 | 2.193 | 1.25 ms |
| Combined (OF cleaned / EchoStorm / none) | 0.413 | 0.659 | 0.132 | +0.32 ms |
| OF raw + Veyra's FlowRefine/FlowFill | 0.318 | 0.365 | 0.264 | +1.41 ms |
| OF SR + FlowRefine/FlowFill | 0.196 | 0.274 | 0.105 | +1.41 ms |
| EchoStorm + FlowRefine/FlowFill | 1.862 | 0.919 | 2.042 | +1.51 ms, EchoStorm backward besides |

- PQ HDR10 measures the same (OF SR 0.180, EchoStorm 1.942): the luma convention does not matter.
- EchoStorm's mean is its coarse guess in flat sky on big pans; where there is detail it is near
  the others. In the fine bars it is lost (16 px; Optical Flow 1.2).
- FlowFill does what it is for -- what the object uncovers, 3.26 px to 1.94 on raw Optical Flow --
  and nothing else for our vectors: Veyra's edge gain came from its own vectors, which it zeroed
  along the edges.
- EchoStorm + R/F read 8.240 px here, and 34.84 dB on the film, until 2 December 2026: EchoStorm's
  backward field was measured without the pyramid of the picture it starts from, so it was zero,
  and the check threw out every vector that moved. Measured as the filter does it, it is the row
  above, and 38.12 dB (*What Veyra calls Edge Aegis*).

### Measured before the enlargement or after

At 4K, over the scenes that move:

| Source | Measured on the 4K picture | Measured at 1080p, scaled x2 |
|---|---|---|
| OF raw | 0.437 px, 1.13 ms | 0.432 px, 0.91 ms |
| OF cleaned (SR) | 0.244 px, 1.70 ms | **0.217 px, 1.30 ms** |
| OF cleaned (NR 2/3) | 0.209 px, 5.25 ms | 0.231 px, 1.74 ms |
| EchoStorm | 5.076 px, 1.59 ms | 5.018 px, 1.18 ms |

**Measured before the enlargement, the motion is as good and cheaper.**

### What the vectors are worth to a picture made (EchoFG on the film, x2, 1080p)

| Source | Whole | Edges | Inside | Across a cut |
|---|---|---|---|---|
| OF raw | **38.33** | **38.91** | **38.52** | 16.73 |
| Combined | 38.21 | 38.84 | 38.37 | 17.09 |
| EchoStorm | 38.18 | 38.79 | 38.36 | 17.13 |
| OF raw + R/F | 38.19 | 38.86 | 38.35 | 16.67 |
| EchoStorm on the pair + R/F | 38.12 | 38.77 | 38.26 | 17.83 |
| OF SR + R/F | 37.58 | 38.39 | 37.70 | 19.98 |
| OF cleaned (NR) | 37.49 | 38.38 | 37.56 | 19.96 |
| OF cleaned (SR) | 37.42 | 38.36 | 37.49 | **19.98** |
| none | 33.27 | 34.53 | 33.21 | 19.98 |
| plain blend | 33.52 | 34.75 | 33.45 | 18.21 |

- **The DLSS SR cleaning costs a picture made 0.9 dB.** It draws blocks to the global motion and
  steadies moving subjects, which is what DLSS SR needs to stay calm, and not what a picture
  half way needs. On the synthetic scenes, all made of one motion, it wins; on a film it loses.
- Its cut test is worth having: across a cut it sends the vectors out of the picture, and the
  picture made is the new shot (20 dB against 17).
- At x4 the Combined is best (34.83 / 33.56 / 35.04 at 1/4, 2/4, 3/4); at 4K x2 EchoStorm and the
  Combined (38.35, 38.33) lead the cleaned vectors (37.11).

### Optical Flow run otherwise (`--tfgmotion --fgvariants`, 30 November 2026)

Before the filter's motion got settings of its own: Optical Flow raw at other sizes, a vector every
2 pixels or every pixel instead of every 4, NVIDIA's slow preset, its frame blurred as DLSS SR has
it, without the last picture's flow to start from, and the Combined built on the raw vectors too.
EchoFG on the film, PSNR of the whole picture; endpoint error over the synthetic scenes that move,
1080p; GPU a picture:

| Source | 1080p x2 | 1080p x4, at 2/4 | 4K x2 | error, 1080p | GPU 1080p | GPU 4K |
|---|---|---|---|---|---|---|
| OF raw, Auto (1/2 at 1080p, 1/4 at 4K) | 38.33 | **33.77** | 38.63 | 0.327 | 1.16 ms | 1.43 ms |
| OF raw, 1/1 | 38.40 | 33.76 | 38.67 | **0.140** | 2.70 ms | 8.63 ms |
| OF raw, 2/3 | 38.39 | 33.70 | 38.69 | 0.319 | 1.34 ms | 4.29 ms |
| OF raw, 1/3 | 38.24 | 33.65 | 38.65 | 0.508 | 0.68 ms | 1.78 ms |
| OF raw, grid 2 | **38.43** | 33.76 | 38.71 | 0.357 | 2.35 ms | 2.84 ms |
| OF raw, grid 1 | 38.42 | 33.72 | **38.72** | 0.603 | 6.28 ms | 6.79 ms |
| OF raw, slow | 38.41 | 33.74 | 38.70 | 0.782 | 1.65 ms | 1.91 ms |
| OF raw, frame blurred (DLSS SR's) | 38.35 | 33.77 | 38.64 | 0.320 | 1.16 ms | 1.57 ms |
| OF raw, no temporal hints | 38.37 | 33.75 | 38.65 | 0.308 | 0.91 ms | 1.43 ms |
| OF cleaned, SR | 37.42 | 33.07 | 37.13 | 0.183 | 1.56 ms | 1.96 ms |
| EchoStorm | 38.18 | 33.40 | 38.44 | 2.066 | 1.40 ms | 1.98 ms |
| Combined on OF raw | 38.26 | 33.61 | 38.53 | 0.544 | +0.25 ms | +1.31 ms |
| Combined on OF SR (above) | 38.21 | 33.56 | 38.41 | 0.413 | +0.25 ms | +1.29 ms |

- On a film nothing beats Optical Flow raw at Auto by more than 0.1 dB, for up to six times its cost;
  at x4 nothing beats it at all. On the synthetic scenes, measuring the whole picture halves the error
  and follows the fine bars (0.020 px against 5.93), where the finer grids and the slow preset do
  worse than the default (the slow preset 2.18 px along the edges against 0.31).
- The Combined stays below Optical Flow raw at every size: it was better than the cleaned vectors it
  was built on, which is what the frame generation branch measured it against.
- The blur DLSS SR's flow frame takes moves a picture made by 0.02 dB at most: the measurement
  shared with DLSS SR keeps it.

### The camera model's vectors, and Edge Aegis on them (`--tfgmotion --fgcamera`, 5 December 2026)

The DLAA Picture cleaner's vectors (December 2026): Optical Flow cleaned with the global motion
found on blurred frames as a camera moves -- a translation, a zoom and a rotation -- the lists'
*camera model*, and with each kept vector proved against it besides, which the cleaner runs on.
Against them, the proved field through Edge Aegis's passes (R/F, its backward field measured the
other way), and given back the raw vectors or EchoStorm's a pixel at a time where they match the
picture before better (the Combine pass, the proved field first). EchoFG on the film in the
filter's cells, PSNR of the whole picture; then the film grained as the DLAA bench grains its own
(`AddFilmGrain`, a new grain each picture: deviation 0.012 at 0.8 px, heavy 0.018 at 1.1 px), the
sources and EchoFG given the grained pictures, what EchoFG makes measured against the picture
truly between before the grain:

| Source | 1080p x2 | 1080p x4, at 2/4 | 4K x2 | grain, 1080p x2 | heavy grain, 1080p x2 | heavy grain, 4K x2 |
|---|---|---|---|---|---|---|
| OF raw | **38.33** | **33.77** | **38.63** | **36.19** | **34.57** | **34.82** |
| OF raw + R/F | 38.19 | 33.66 | 38.56 | 36.13 | **34.57** | **34.82** |
| OF cleaned (SR) | 37.42 | 33.07 | 37.13 | 35.50 | 34.06 | 33.92 |
| OF cleaned, camera model | 37.42 | 33.07 | 37.13 | 35.49 | 34.06 | 33.91 |
| OF camera model, proved | 37.38 | 33.05 | 37.11 | 35.46 | 34.03 | 33.90 |
| proved + R/F | 37.58 | 33.15 | 37.20 | 35.59 | 34.13 | 33.95 |
| proved, raw where it matches better | 38.13 | 33.61 | 38.34 | 36.01 | 34.45 | 34.63 |
| the same + R/F | 38.16 | 33.63 | 38.45 | 36.10 | **34.57** | 34.74 |
| proved, EchoStorm where it matches better | 38.19 | 33.56 | 38.41 | 36.05 | 34.46 | 34.64 |
| EchoStorm on the pair | 38.18 | 33.40 | 38.44 | 36.00 | 34.43 | 34.62 |
| EchoStorm on the pair + Edge Aegis | 38.12 | 33.35 | 38.28 | 35.94 | 34.37 | 34.45 |
| plain blend | 33.52 | 29.55 | 33.75 | 32.04 | 31.10 | 31.22 |

- **The camera model changes nothing to a picture made** (0.01 dB against the translation), and
  proving the kept vectors costs it 0.01 to 0.04 more: both draw a subject that moves on its own to
  the motion of the whole, which is what DLSS needs to stay calm and not what a picture half way
  needs. The grain does not change that: under heavy grain the cleaning still costs 0.5 dB at 1080p
  and 0.9 at 4K.
- **Edge Aegis gives back 0.05 to 0.2 dB of it.** Its passes choose among the vectors of the block
  and its neighbours, and the proved field has lost the subject's own motion before they run.
- **Given the raw measure back where it matches better**, the proved field comes within 0.1 to 0.3
  dB of Optical Flow raw on the clean film, and with Edge Aegis level with it under heavy grain at
  1080p (34.57), 0.08 below at 4K. Along the picture's edges under heavy grain it is the best of
  all, 34.24 and 34.47 dB against raw's 33.80 and 34.30, in the band a pan brings new content
  into; over the whole picture it never passes raw.
- **EchoFG's Auto keeps Optical Flow raw**, which nothing beats on the whole picture, clean or
  grained. What the DLAA cleaner gains from the camera model it gains through its history: a
  vector 0.15 to 0.26 px off on a slow pan (`--tdlaa`), picture after picture, blurs what it keeps,
  where a picture made between two uses each vector once. The raw vectors given back and Edge Aegis
  went into the filter as a choice of their own, on the camera field: next section.

### Camera + raw, Edge Aegis, and the filter's (`--tfgmotion --fgcombine`, 5 December 2026)

The rows above that gave the proved field the raw vectors back, given the camera model's field in
its place, and the filter's own: its motion stage measuring Optical Flow once, both ways, with the
camera model's settings and the flow frame unblurred, as the renderer measures for EchoFG alone;
the three fields it draws from that (camera, raw, raw backward); and `CEdgeAegis::RunMerged` on
them, the Merge pass then Edge Aegis, at the picture's size and at half of it. The filter's merge
and Edge Aegis are checked against this file's Combine and R/F passes on the same three fields:
the same to the bit on every picture, 96 of 96 at each size. EchoFG on the film one picture in two,
PSNR of the whole picture and of the band along its edges (64 px at 1080p, 128 at 4K):

| Source | 1080p | edges | heavy grain, 1080p | edges | heavy grain, 4K | edges |
|---|---|---|---|---|---|---|
| OF raw | **38.33** | **38.91** | 34.57 | 33.80 | **34.82** | 34.30 |
| OF cleaned, camera model | 37.42 | 38.37 | 34.06 | 33.84 | 33.91 | 33.90 |
| OF camera model, proved | 37.38 | 38.34 | 34.03 | 33.83 | 33.90 | 33.89 |
| proved, raw where it matches better | 38.13 | 38.81 | 34.45 | 34.15 | 34.63 | 34.41 |
| the same + R/F | 38.16 | 38.83 | 34.57 | 34.24 | 34.74 | 34.47 |
| the same + R/F, no backward field | 38.17 | 38.86 | 34.46 | 34.15 | 34.63 | 34.40 |
| camera model, raw where it matches better | 38.15 | 38.83 | 34.46 | 34.16 | 34.63 | 34.42 |
| the same + R/F | 38.16 | 38.83 | **34.58** | 34.24 | 34.74 | **34.48** |
| the filter's Camera + raw, Edge Aegis | 38.15 | 38.84 | 34.57 | 34.21 | 34.74 | 34.47 |
| the same, Edge Aegis at half resolution | 38.12 | 38.82 | 34.54 | **34.25** | 34.74 | 34.47 |
| zero | 33.27 | 34.53 | 30.94 | 31.01 | 31.06 | 31.13 |
| plain blend | 33.52 | 34.75 | 31.10 | 31.15 | 31.22 | 31.27 |

GPU a picture of the film, the filter's Camera + raw (Optical Flow both ways, the camera field,
the three fields drawn, the merge and Edge Aegis), against Optical Flow raw alone:

| | 1080p | heavy grain, 1080p | heavy grain, 4K |
|---|---|---|---|
| Camera + raw, Edge Aegis | 3.05 ms | 3.63 ms | 9.86 ms |
| of which the merge and Edge Aegis | 1.57 ms | 1.76 ms | 7.23 ms |
| Camera + raw, Edge Aegis at half resolution | 2.63 ms | 2.69 ms | 6.46 ms |
| of which the merge and Edge Aegis | 0.80 ms | 0.85 ms | 3.46 ms |
| OF raw alone | 0.93 ms | 0.91 ms | 1.18 ms |

- **Proved or camera, it is the same once the raw vectors are given back**: 38.16, 34.57 and
  34.74 against 38.16, 34.58 and 34.74. The proof only takes from a block what the raw measure
  then gives back, so the filter's mode stands on the camera field, cleaned once, and DLSS SR,
  when it runs beside it, keeps its own vectors.
- **The backward field is worth 0.11 dB under heavy grain** (34.57 against 34.46 at 1080p, 34.74
  against 34.63 at 4K) and nothing on clean film; the filter's mode measures Optical Flow both ways
  for it.
- **The filter's row is within 0.03 dB of the bench's** on the whole picture: its fields come from
  its own stage, one Optical Flow both ways, where the bench's come from separate stabilizers.
  Across a cut it does better (17.15 against 16.81 at 1080p), the stage leaving the picture there.
- **Against Optical Flow raw**: level over the whole picture under heavy grain at 1080p, 0.08 dB
  below at 4K, 0.18 below on the clean film; along the edges under heavy grain better by 0.41 and
  0.17 dB. It is offered as *Camera + raw, Edge Aegis*, for grained film; *Auto* keeps raw.
- **Edge Aegis at half resolution at 4K** makes the same picture for half the time of its passes
  (3.46 against 7.23 ms), which the filter does by default above 2560 pixels; at 1080p the filter
  keeps the picture's size.

What the filter kept of it (7 December 2026): the Motion vectors group has a list for each step,
and *For EchoFG* offers *Auto (Raw)*, *Camera + raw, Edge Aegis*, *EchoStorm* and *EchoStorm, Edge
Aegis*. Optical Flow cleaned or as the camera model has it, alone, left the list: neither passes
raw anywhere above. The cleaned field of *Camera + raw* is the camera model's, or the DLAA's strict
one where that is the only one measured, the two the same pictures within 0.01 dB once the raw
vectors are given back.

## 2. The generators

### x2, the film at 1080p and at 4K, Optical Flow raw for those that take vectors

| Generator | 1080p | GPU | 4K | GPU | Zero vectors (1080p) | Across a cut |
|---|---|---|---|---|---|---|
| NVIDIA VFG, high | 38.93 | 31.6 ms | | | (its own motion) | |
| **NVIDIA VFG, medium** | **38.85** | 4.4 ms | 39.14 | 5.6 ms | (its own motion) | 16.1 |
| NVIDIA VFG, low | 38.44 | 1.1 ms | | | (its own motion) | |
| RIFE 4.26 (DirectML, fp32) | 38.86 | 64.1 ms | 19.33 | (out) | (its own motion) | 17.3 |
| RIFE 4.25 (DirectML, fp32) | 38.84 | 64.9 ms | | | (its own motion) | 15.9 |
| RIFE 4.26, the filter's (DirectML, fp16, flow) | 38.84 | 46.7 ms | **39.21** | 48.3 ms | (its own motion) | 17.3 |
| DLSS FG (NGX, 310.9.16) | 38.44 | 2.7 ms | 38.73 | 6.1 ms | **38.36** | 15.4 |
| ANR FG V.B20 | 38.39 | (Vulkan) | 38.73 | (Vulkan) | 33.50 | 15.4 |
| EchoFG (the filter's) | 38.33 | **0.9 ms** | 38.60 | 3.7 ms | 33.27 | 16.7 |
| FSR 3.1 FG (4.0.2) | 37.68 | 2.5 ms | 37.95 | 9.3 ms | 33.57 | **28.3** |
| NVIDIA FRUC (OF SDK 5) | 36.59 | 12.1 ms | | | (its own motion) | 12.4 |
| plain blend | 33.52 | | 33.75 | | | 18.2 |

- **VFG makes the best pictures**, +0.5 dB over the others at 1080p and at 4K, along the edges
  most; its medium model is the one worth its cost.
- **DLSS FG runs its own optical flow**: with zero vectors it loses 0.08 dB. ANR, FSR and EchoFG
  stand on the vectors they are given.
- **FSR is the only one that knows a cut**: it shows the new shot (28 dB).
- FRUC is the weakest and among the slowest, in 8 bits only: out.

### VFG's own motion, at other sizes (30 November 2026)

VFG measures its motion on 540 lines. Two variables of the environment its library reads, which
its documentation does not name, change that: `FGX_FLOW_RESOLUTION` for the low model,
`FGX_LARGE_FLOW_RESOLUTION` for the medium one (the other one changes nothing of it), so many
lines, the picture's at most. The high model takes neither. The film one picture in two, PSNR of
the whole picture and GPU a picture (`--tfggen --fggens vfg`, the variable set):

| Lines | Low, 1080p | Medium, 1080p | Low, 4K | Medium, 4K |
|---|---|---|---|---|
| 270 | 37.93, 0.8 ms | 38.33, 1.9 ms | 38.21, 2.3 ms | 38.62, 3.4 ms |
| 360 | 38.11, 0.9 ms | 38.63, 2.4 ms | 38.38, 2.6 ms | 38.93, 4.0 ms |
| 540, its own | 38.44, 1.2 ms | 38.85, 4.5 ms | 38.71, 2.7 ms | 39.14, 6.0 ms |
| 720 | 38.54, 1.8 ms | 38.90, 7.1 ms | 38.81, 3.2 ms | 39.19, 8.6 ms |
| 1080 | 38.59, 3.5 ms | 38.92, 14.4 ms | 38.87, 4.8 ms | 39.18, 16.0 ms |

They are read as the model is loaded and again as each picture is made: set only while it loads,
the low model made pictures of nothing like the film (13.9 dB). `--tfgport` has the filter's own
code change the number in one process, both ways, and finds its own again to the bit.

### x4 (1080p, the film one picture in four, Combined vectors)

| Generator | at 1/4 | at 2/4 | at 3/4 |
|---|---|---|---|
| **NVIDIA VFG, medium** | **35.50** | **34.29** | **35.80** |
| RIFE 4.26 | 35.37 | 34.18 | 35.66 |
| RIFE 4.25 | 35.38 | 34.16 | 35.56 |
| ANR FG | 34.91 | 33.46 | 34.83 |
| EchoFG | 34.83 | 33.56 | 35.04 |
| plain blend | 31.20 | 29.55 | 31.13 |

DLSS FG makes one picture between two on the 4060; FSR and FRUC one as well; VFG takes any
instant (a multiplier and an index, or a time step), as EchoFG does.

### A pair's pictures, and VFG's copies (2 December 2026)

At 120Hz a 24 fps film wants four pictures of each pair. Asked for them as the indices of a
multiplier of 5 instead of as instants, VFG makes the same pictures to the bit and costs as much
for each, the first or the fourth (`--tfgport`, 3840x1600 10-bit: low 2.0 ms, medium 6.3 to 6.6, a
picture whatever the way): it keeps nothing between the pictures of a pair either way, and the
filter keeps asking for instants. What the copies cost beside the effect: the pair's two pictures
into its buffers and the picture made back out, 0.5 ms with the first picture of a pair and 0.2
with each other. A pair after the last one has that one's picture now for its picture before,
in the effect's buffer already: only the new one is copied, 0.4 ms in place of 0.5, the same
picture to the bit. Composing from the effect's own buffer would spare the 0.2 ms of each picture
made, the renderer then reading a CUDA buffer where it reads a texture: not done.

### VFG's models mixed, as Veyra has them (1 December 2026)

Veyra offers *high+medium*, *high+low* and *medium+low*: the picture nearest half way by the first
model, those nearer the two drawn ones by the second, both loaded. It is an allocation, not a
model of its own (its report of 11 October 2026, with a 5070). What each model makes at each
instant (`--tfggen --fggens vfg --fgstep 4 --fgvfgmode 0|1|2`, 1080p) and what it costs a 24 fps
film at 3840x1600, its motion on its own 540 lines:

| Model | at 1/4 | at 2/4 | at 3/4 | a picture | at 60 Hz, two of them | at 120 Hz, four |
|---|---|---|---|---|---|---|
| high | 35.61 | 34.36 | 35.84 | 44.9 ms | 89.8 ms | 179.6 ms |
| medium | 35.50 | 34.29 | 35.80 | 6.5 ms | 13.0 ms | 26.0 ms |
| low | 34.90 | 33.81 | 35.36 | 2.0 ms | 4.0 ms | 8.0 ms |
| high + medium | 35.50 | 34.36 | 35.80 | | 51.4 ms | 64.4 ms |
| high + low | 34.90 | 34.36 | 35.36 | | 46.9 ms | 50.9 ms |
| medium + low | 34.90 | 34.29 | 35.36 | | 8.5 ms | 12.5 ms |

- **High brings 0.04 to 0.11 dB** for seven times the cost, and half way, where a mix would use it,
  0.07: neither mix with it fits 41.7 ms with the picture to draw besides, and neither would show.
- **Medium + low** gives up the 0.4 to 0.6 dB of the pictures it makes low, and has two qualities
  alternating. The medium model on 360 lines costs 4.0 ms at 4K and gives up 0.2 dB, the same for
  every picture. Not taken into the filter.

### What Veyra calls Edge Aegis

The vectors refined along the edges by matching the pictures again, then checked against those of
the other direction and filled from their neighbours where they disagree: FlowRefine and FlowFill,
the *R/F* rows above. It is for generators that are given vectors, and Veyra leaves it out of VFG,
which measures its own; Veyra runs it on optical flow only. EchoFG on Optical Flow raw loses 0.14 dB
by it (38.33 to 38.19) for 1.41 ms, and what an object uncovers is all it makes better.

It went into the filter on 2 December 2026 at the maintainer's word, on EchoStorm's vectors, as the
frame maker measures them -- from nothing on each pair, and backward too (`Shaders/d3d11/
cs_motion_edge.hlsl`, which fg_motion_passes.hlsl includes; `CEdgeAegis` gives the bench's passes'
vectors to the bit). Its luma is read once a picture: computed for each of the 90 samples a pixel
compares, an HDR picture's two passes took 5.97 ms at 1080p against 1.42 for an SDR one, and take
1.54 now.

| EchoStorm on the pair | Error, 1080p scenes | Film 1080p x2 | at 1/4, 2/4, 3/4 (x4) | Film 4K x2 | GPU a pair 1080p | 4K |
|---|---|---|---|---|---|---|
| as it comes | 2.066 px | **38.18** | **34.70 / 33.40 / 34.89** | **38.35** | 1.31 ms | 1.84 ms |
| with Edge Aegis | **1.862 px** | 38.12 | 34.66 / 33.35 / 34.85 | 38.20 | 3.51 ms | 7.75 ms |

Nearer the truth where the motion is one piece, a shade worse on a film, for some 2 ms at 1080p
and 6 at 4K: offered, off by default.

At half resolution on a 4K picture -- the pictures and the fields brought to half their size each
way, the passes run there, the vectors brought back -- it does better than at the picture's size,
and as well as none on the film (`--tfgmotion --fgea`): 38.36 dB, the edges 39.04, against 38.20 and
38.89 at the picture's size and 38.35 and 38.99 without it; the vectors' error on the scenes at 4K
4.410 px against 4.745 and 5.076; 2.1 ms for the passes against 6.1. On by default with it, the
filter's "Edge Aegis at half resolution on 4K sources".

The box that turned it on became an entry of *For EchoFG* on 7 December 2026, *EchoStorm, Edge
Aegis*, beside *Camera + raw, Edge Aegis*; a setting saved with the box ticked is read as that
entry. The filter's path is unchanged.

### EchoStorm's size on the pair (2 December 2026)

EchoStorm analyses a picture at its size, at half of it or at a quarter; the filter took half above
2560 pixels wide, as MPC-NeuralRenderer does, and the picture's size below. Measured at each, the
pair from nothing as the frame maker measures it (`--tfgmotion --fgechoscale` for the film, one
picture in two, EchoFG in the filter's cells: 2 pixels at 1080p, 4 at 4K; the scenes for the error
and the cost):

| EchoStorm on the pair | Film 1080p x2 | Film 4K x2 | Error, 1080p scenes | 4K scenes | GPU a pair 1080p | 4K |
|---|---|---|---|---|---|---|
| the picture's size | **38.18** | 38.41 | 2.066 px | 5.644 px | 1.32 ms | 4.61 ms |
| half | 38.16 | **38.44** | **1.667 px** | **5.076 px** | 0.77 ms | 1.81 ms |
| a quarter | 38.09 | 38.43 | 2.654 px | 5.288 px | 0.48 ms | 1.31 ms |

Within 0.1 dB on the film at every size; at 4K the picture's size costs 2.5 times half of it for
nothing. The filter's Motion vectors resolution now sets it, the size that has at least the lines
asked for, and keeps that rule at Auto.

### HDR (PQ, 1080p x2, PSNR of the 10-bit codes)

| Generator | Whole | GPU |
|---|---|---|
| NVIDIA VFG, medium | **41.77** | 4.3 ms |
| ANR FG | 41.41 | (Vulkan) |
| EchoFG | 41.33 | 1.5 ms |
| FSR 3.1 FG | 40.73 | 2.4 ms |
| plain blend | 36.65 | |

The order holds in HDR. FRUC has no HDR. DLSS FG refused every HDR picture in the bench
(0xBAD00005, the same refusal it gives an SDR one now and then, which a second feature does
not cure); the frame generation branch ran it in HDR10 in the filter, so this is the bench's, to
be looked at when DLSS FG goes into the filter.

### Made at 1080p and enlarged, or made at 4K

The same 4K truth; at 1080p the generator and its motion work on the film's own size and the
picture made is enlarged by the scaler that made the truth.

| Generator | Made at 4K | Made at 1080p, enlarged | Motion at 1080p, made at 4K |
|---|---|---|---|
| EchoFG | 38.60, 3.7 ms | **38.65, 0.9 ms** | 38.58 |
| NVIDIA VFG, medium | 39.14, 5.6 ms | **39.18, 4.3 ms** | (its own motion) |
| DLSS FG | 38.73, 6.1 ms | **38.76, 2.6 ms** | 38.70 |
| ANR FG | 38.73 | **38.70** | 38.71 |
| FSR 3.1 FG | 37.95, 9.3 ms | **37.99, 2.4 ms** | 37.94 |

**A picture made at the film's size and enlarged is as good as one made at 4K, for a quarter of
the cost or less.** That holds where nothing temporal comes after the generator. Where DLSS SR or
DLSS 5 NR follows (they cannot be given made pictures), the generator works at the end, on the
motion measured before the enlargement and scaled up: the last column, which loses nothing
(0.01 to 0.03 dB). **One motion, measured before the enlargement, serves both places.**

### OccFG: the occlusions taken from one frame (`--tfggen --fggens occ`, 8 December 2026)

**What OccFG is.** It is EchoFG's analysis as it is, with a drawing pass of its own
(`Source/FrameGen/occ/OccSynth11.cpp`, `Shaders/d3d11/cs_occ_synth.hlsl`), written from the
Enhanced FG of ConsoleEnhancer (IanRog29/ConsoleEnhancer, GPL-3.0). Its idea is to take a point
one picture does not show from the picture that does: what is uncovered from the picture now, what
is covered from the picture before. EchoFG blends the two along the vector instead, and leans to
the plain mix where the motion is doubtful.

**The rule.** For each vector, OccFG weighs two costs:

- seen from both pictures: the two samples' disagreement, plus `κ` times how far each picture's own
  motion at its sample is from the vector;
- seen from one picture: a price `τ`, plus `κ` times that distance for the picture whose motion
  agrees better.

The cheaper cost wins. A sample outside its picture is taken from the other one. The motion the
other way round is the source's own (Optical Flow's raw field measured backwards, EchoStorm's on
the pair backwards, the stage's `RawBack`), or else what EchoFG's splats onto the picture before
say.

**The checks.** The checks pass on every run:

- with no flag, OccFG is EchoFG's picture to the byte;
- a picture made from the pair's kept passes is the same to the bit as one made from nothing.

**The rules, 1080p x2, Optical Flow raw.** OccFG's rows read as follows:

- `f` is the flags: 1 is a sample outside taken from the other picture, 2 the rule, 4 the field
  measured the other way round, 16 more candidates, 32 the other picture than the rule takes (a
  check);
- `τ` and `κ` are in EchoFG's units: the sum of the three channels' differences, 0 to 765;
- the cap is the most of one picture taken where both have the point;
- the occlusions column covers the pixels where Optical Flow's two fields disagree by 2 px or more,
  widened 4 px. That is 19 % of the pictures, all the pairs' together.

| | Whole | Edges | Inside | Occlusions | GPU |
|---|---|---|---|---|---|
| EchoFG | 38.33 | 38.91 | 38.52 | 31.91 | 0.84 ms |
| OccFG f0 (EchoFG's picture) | 38.33 | 38.91 | 38.52 | 31.91 | 0.87 ms |
| OccFG f1: outside only | 38.33 | 38.93 | 38.52 | 31.85 | 0.89 ms |
| OccFG f7, τ 60, κ 2: the picture whole | 37.45 | 38.24 | 37.63 | 30.44 | 1.00 ms |
| OccFG f7, τ 200, κ 2 | 38.07 | 38.72 | 38.26 | 31.32 | 1.01 ms |
| OccFG f7, τ 400, κ 2 | 38.33 | 38.92 | 38.52 | 31.83 | 1.01 ms |
| OccFG f7, τ 200, κ 2, a quarter at most | 38.32 | 38.92 | 38.50 | 31.83 | 1.00 ms |
| OccFG f3, τ 60, κ 8: the field from the splats | 37.30 | 38.04 | 37.52 | 29.97 | 1.04 ms |
| OccFG f23, τ 60, κ 8: more candidates | 37.64 | 38.38 | 37.83 | 30.67 | 1.20 ms |
| OccFG f39, τ 60, κ 2: the other picture (check) | 37.16 | 37.58 | 37.52 | 29.81 | 1.00 ms |
| NVIDIA VFG, medium | **38.85** | **39.66** | **38.91** | **32.64** | 4.47 ms |

**Each source, with and without Edge Aegis.** The whole picture at 1080p x2, unless the row says
otherwise:

| Source | EchoFG | OccFG τ 200, a quarter | OccFG τ 60, whole |
|---|---|---|---|
| Optical Flow raw | 38.33 | 38.32 | 37.45 |
| EchoStorm | 38.18 | 38.21 | 38.02 |
| EchoStorm, Edge Aegis | 38.12 | 38.14 | 37.54 |
| Camera + raw, Edge Aegis | 38.15 | 38.17 | 37.28 |
| Optical Flow raw, heavy film grain | 34.57 | 34.50 | 33.96 |
| EchoStorm, Edge Aegis, heavy film grain | 34.37 | 34.37 | 33.94 |
| Camera + raw, Edge Aegis, heavy film grain | 34.57 | 34.56 | 34.07 |
| Optical Flow raw, HDR (10-bit codes) | 41.33 | 41.34 | 40.62 |
| Optical Flow raw, 4K, cells of 4 | 38.63 | 38.62 | 37.72 |
| Camera + raw, Edge Aegis at half, 4K, cells of 4 | 38.41 | 38.42 | 37.47 |
| Optical Flow raw, x4, at 2/4 | 33.77 | 33.76 | 33.06 |
| Camera + raw, Edge Aegis, x4, at 2/4 | 33.61 | 33.60 | 32.82 |

What these numbers say:

- **On film, the rule does not know which picture to take.** Inside the picture, taking the other
  picture than the one it chooses loses only 0.11 dB (37.52 against 37.63). Where something covers
  or uncovers, neither Optical Flow's two fields nor EchoStorm's know any better what moves.
  - A picture taken whole is worth more than the blend only if it is the right one three times in
    four. Taking it whole loses 0.2 to 0.9 dB, and up to 1.8 at the first quarter of x4.
  - Leaning a quarter toward it comes back to EchoFG within 0.03 dB either way, on every source,
    HDR, 4K and x4. Under heavy grain with Optical Flow raw, it is 0.07 below.
- **Edge Aegis changes nothing to that.** With its two entries, OccFG is EchoFG within 0.02 dB,
  and the picture taken whole loses as much.
- **The rule for a sample outside the picture is worth 0.02 dB along the edges.** What EchoFG
  loses along them to VFG (0.75 dB) is not samples outside, and what it loses where the fields
  disagree (0.73 dB) is not the side taken either.
- **Only across a cut is a picture taken whole better** (EchoStorm, Edge Aegis: 17.83, 18.05 with a
  quarter, 19.81 whole). There is one such pair, and the filter has its scene-cut box for them.
- **The rule costs 0.16 ms a picture at 1080p and 0.6 ms at 4K** (3.11 ms against 2.52).

OccFG stayed on the bench at first. It was then in the filter's list for a while (*Pictures made
by*, `OccFG`, builds that never went out), to be judged by eye, and left it when the eye found it
poor; it is the bench's alone again. It had the rule as the Enhanced FG has it: τ 60, the picture
taken whole, κ 2 against the field measured the other way and κ 8 against the splats' where the
source has none.

**What the kept passes are worth** (OccFG f0, EchoFG's picture, x4). The passes that depend on the
pair alone are made once for its three pictures. That gives **0.68 ms a picture where EchoFG takes
0.84**. By these two numbers and the 0.87 of x2, a picture after the first of its pair costs about
0.59 ms instead of 0.87. EchoFG keeps them since: the next section.

### OccFG and the pictures either side of the pair (`--fgoccmodes 71,327,391,455`, 8 December 2026)

**The question.** Judged by eye in the player, OccFG's worst fault is behind a subject that moves
sideways: the background it uncovers comes out wrong. Could the picture after the pair tell what
was hidden in the picture before?

**What the bench says it is.** OccFG already takes an uncovered point from the picture now. What
goes wrong is where in that picture it takes it from:

- An uncovered point is in the picture now and not in the picture before, so the pair has no
  motion for it.
- The field there is what its neighbours lent it, mostly the subject's own.
- So the background comes from the wrong place, and the two fields of the pair cannot tell the
  two vectors apart.

The picture after the pair shows the point again. Its motion to that picture, the other way round,
is the point's own, as long as the point goes on as it went. The picture before the pair does the
same for what the subject covers.

**The flags.** Three flags of `cs_occ_synth.hlsl` try it:

- **64, kNext**: a point of the picture now that its own field does not bring back from the picture
  before is confirmed against its motion to the picture after. That motion is also two more
  candidates.
- **128, kPrev**: the same for the picture before, with its motion since the picture before it.
- **256, kSideCheck**: only where the picture either side shows the point too. That picture's own
  field, measured the other way round, has to bring the point back, inside the frame.

On the bench the four fields are Optical Flow's, measured from nothing on the film's pictures
either side of the pair, where no cut lies between. The occlusions column is now split:

- **uncovered**: the points of the picture now that the fields do not bring back;
- **covered**: those of the picture before.

The whole picture and the uncovered column, 1080p x2, OccFG at τ 60, κ 2, the picture taken whole:

| Source | EchoFG | OccFG f7 (the filter's) | f71: after | f327: after, checked | f391: before, checked | f455: both, checked |
|---|---|---|---|---|---|---|
| EchoStorm, Edge Aegis | **38.12** / **31.34** | 37.54 / 30.07 | 37.59 / 30.35 | 37.61 / 30.23 | 37.63 / 30.17 | 37.69 / 30.35 |
| Optical Flow raw | **38.33** / **31.89** | 37.45 / 30.35 | 37.36 / 30.07 | 37.45 / 30.31 | 37.58 / 30.49 | 37.54 / 30.39 |
| Camera + raw, Edge Aegis | **38.15** / **31.52** | 37.28 / 29.79 | 37.36 / 29.98 | 37.38 / 29.98 | 37.37 / 29.91 | 37.44 / 30.07 |

At x4, Optical Flow raw, at 1/4, 2/4 and 3/4:

- EchoFG: 35.06, 33.77, 35.36;
- OccFG f7: 33.24, 33.06, 34.97;
- f455: 33.62, 33.09, 34.73.

κ 8 is below κ 2 in every row. OccFG's f7 rows, and EchoFG's, are the same to the last digit as
before the flags.

What these numbers say:

- **The pictures either side are worth 0.1 to 0.2 dB to OccFG** (f455 against f7), and 0.4 at the
  first quarter of x4. They do not bring it to EchoFG: it stays 0.4 to 0.8 dB below.
- **The uncovered column is not the subjects' edges alone.** It is 19 % of the pictures, and up to
  59 % on some pairs: most of it is where the motion is unsure, under grain and blur.
- **Pair by pair, the two pictures help more often than they hurt.** In the uncovered column, f455
  is better than f7 on 60 pairs and worse on 27.
  - The best pair is a head moving sideways: 26.03 → 28.39 dB, where EchoFG has 27.80. Seen on the
    pictures, the bright band along the head's trailing edge is gone.
  - On a walker in front of a railing, the band behind the legs is thinner than OccFG's, about
    EchoFG's.
- **Unchecked, the picture after can be badly wrong** (pair 69, a head at the frame's edge: 25.68
  against 31.72). There the point leaves the frame, or something comes in front of it, in the
  picture after. The check brings that pair to 30.36, still below f7.
- **What still shows in OccFG is its own way of drawing**, with or without the two pictures. It
  takes a point whole from one picture, cell by cell, where EchoFG blends: blocks along the hair
  of a moving head, where EchoFG is soft.
- **It costs 0.25 ms a picture at 1080p** (1.55 against 1.30 ms, the four fields given).

**What the filter would need.** In the filter, the pictures between two pictures are made and
presented as soon as the second is drawn (`FgPresentFrames`). The picture after is not there yet.
The previous pair's fields cost nothing to keep, so kPrev alone needs no change of the schedule;
but kPrev is the covered side, not the uncovered one the eye found. kNext needs the presentation
one film picture further behind the drawing:

- each sample taken a film picture earlier (`CadenceUpdateAhead`), and three pictures kept;
- the interval before the picture drawn presented, with the pair after it measured;
- the start, a seek, pause and frame step, the end of the film, cuts and the hiccups all reworked
  around that.

Nothing of it is built. The flags stay off in the filter (`OccRule`, flags 7).

### OccFG and a layer of background over the trail (`--fgoccmodes 775,1543,2567,8199,8647`, 8 December 2026)

**The question.** Instead of a motion, could the background a subject hides be taken whole, as a
layer, and laid softly over the band OccFG gets wrong, patch by patch?

**What others do.** There are two families of answers:

- **Television sets.** Motion-compensated interpolation there calls it halo reduction:
  - each point of the picture between is classed as covered or uncovered and given the
    background's vector;
  - it is then taken from the one frame that shows it: what is uncovered from the frame after,
    what is covered from the frame before (US 8,289,444, US 8,259,225, US 8,373,796,
    EP 2 224 738);
  - one of them also measures the motion forward to the frame after the pair, to have a motion
    for what is uncovered (US 9,148,622). That frame costs a frame of delay.
- **Learned interpolation** (Super SloMo, DAIN, FILM, and those the AceVFI survey of 2025
  reviews). It predicts occlusion masks, and a synthesis or inpainting network fills what neither
  warped frame gives. For view synthesis, infilling vectors copy a disoccluded point from the
  background nearby (Kanchana et al., WACV 2022).

Neither takes new pixels from a third frame. At the time between two frames, any point that shows
is shown by one of the two, as long as the motion between them is straight. The third frame is used
for its motion only.

**The flags.**

- **512, kLayer**: the layer, laid softly over the picture where two things hold:
  - no candidate is seen with its own motion in either frame (`OccSeenBy`);
  - the frame now's sample, along the background's motion, is a point its own field does not
    bring back from the frame before.

  The background's motion is the picture after's (kLayer alone, with kNext's field), or:
  - **1024, kLayerCam**: the camera's. On the bench, the pair's median vector everywhere;
  - **2048, kLayerFar**: that of the background beyond the trail in the frame now, found by
    walking away from the subject along its vector.
- **4096, kShow**: a look, not a rule. It shows the decisions as colours: red the frame now alone,
  green the frame before alone, blue the layer. Its numbers mean nothing.
- **8192, kSure**: one frame alone only where the picture either side says the point is hidden in
  the other frame:
  - the frame now alone where the pair's field does not bring the point back from the frame
    before, and the picture after's field does;
  - the frame before alone the same way, with the picture before;
  - everywhere else, the blend. Without kNext and kPrev, never one frame alone.

With `--fgsave N --fgsavefields`, the bench also writes the pair, the picture after and the four
fields as raw floats, to follow a row of pixels through a fault.

**The layer, 1080p x2.** Each cell gives the whole picture / the uncovered column:

| Source | EchoFG | OccFG f7 | f455 | f775: the layer, the picture after's motion | f1543: the camera's | f2567: beyond the trail | f967: f455 and the layer |
|---|---|---|---|---|---|---|---|
| EchoStorm, Edge Aegis | **38.12** / **31.34** | 37.54 / 30.07 | 37.69 / 30.35 | 37.20 / 29.51 | 36.27 / 28.08 | 37.06 / 29.36 | 37.28 / 29.66 |
| Optical Flow raw | **38.33** / **31.89** | 37.45 / 30.35 | 37.54 / 30.39 | 37.27 / 29.78 | 36.39 / 27.96 | 37.26 / 30.04 | 37.35 / 29.83 |
| Camera + raw, Edge Aegis | **38.15** / **31.52** | 37.28 / 29.79 | 37.44 / 30.07 | 37.12 / 29.37 | 36.25 / 27.67 | 37.15 / 29.66 | 37.23 / 29.55 |

At x4, Optical Flow raw, at 1/4, 2/4 and 3/4:

- f775: 32.85, 32.84, 34.82;
- f1543: 31.49, 31.93, 34.15;
- f2567: 32.94, 32.90, 34.87;
- f7, for comparison: 33.24, 33.06, 34.97.

Every layer loses, in every row:

- Pair by pair in the uncovered column, f775 is better than f7 on 20 pairs, worse on 59 and the
  same on 16.
- The layer costs 0.1 to 0.4 ms a picture at 1080p. On EchoStorm with Edge Aegis: f7 1.30 ms,
  f775 1.42, f1543 1.43, f2567 1.67.

**What a row of pixels says.** Followed with `--fgsavefields` on the walker in front of a railing
(pair 13). The fault there is not behind the walker but along the front edge of the walker's
trousers, which are dark and flat:

- **The fields are wrong on the trousers.**
  - The pair's field in the frame now says they do not move: 0 px, and its round trip misses by 22
    to 35 px.
  - The field the other way round gives the trousers' edge motion, about 20 px, to the textured
    bushes beside them in the frame before.
  - The picture after's field misses the trousers as well: (0, 7) px, from a camera whose motion
    changes from one pair to the next.
- **OccFG's rule then commits to the frame now.** Its field agrees with a vector of 0, so the
  trousers are cheap from that frame alone. OccFG draws them where they are in that frame: 9 px too
  far, a solid band with ragged edges. EchoFG blends there instead: a half-transparent ghost.
- **The layer misses that band.** Its test rests on the same fields. It fires instead on the coat
  beside, the arm and the background (the kShow picture), and puts dark dots on the skin of the arm.

The background was there all along: what the band should show, at the time between, is in the frame
before. What is missing is where the subject is at that time, and the fields do not know it on a
flat subject.

**Taking one frame only where a picture either side says so, 1080p x2.** Whole / uncovered:

| Source | EchoFG | f7 | f455 | f471: f455, more candidates | f8199: never one frame | f8647: f455, sure | f8663: f471, sure |
|---|---|---|---|---|---|---|---|
| EchoStorm, Edge Aegis | **38.12** / **31.34** | 37.54 / 30.07 | 37.69 / 30.35 | 37.86 / 30.69 | 37.96 / 31.16 | 37.76 / 30.70 | 37.86 / 30.85 |
| Optical Flow raw | **38.33** / **31.89** | 37.45 / 30.35 | 37.54 / 30.39 | 37.66 / 30.72 | 38.13 / 31.63 | 37.68 / 30.49 | 37.73 / 30.80 |
| Camera + raw, Edge Aegis | **38.15** / **31.52** | 37.28 / 29.79 | 37.44 / 30.07 | 37.58 / 30.41 | 37.98 / 31.32 | 37.60 / 30.40 | 37.68 / 30.70 |

At x4, Optical Flow raw, at 1/4, 2/4 and 3/4:

- f8199: 34.83, 33.49, 35.13;
- f8647: 34.27, 33.22, 34.50;
- f8663: 34.35, 33.26, 34.60;
- EchoFG, for comparison: 35.06, 33.77, 35.36.

On the walker's box (x 960-1200, y 560-860, pair 13): EchoFG 32.85 dB, f7 30.42, f455 31.38,
f8647 32.85. The band becomes EchoFG's ghost.

What these numbers say:

- **Confirmation helps, but never taking one frame helps more.** Confirmed by a picture either
  side, taking one frame beats taking it unconfirmed: f8647 is 0.07 to 0.16 dB above f455. But it
  is below never taking one (f8199), in every row and in the uncovered column too.
- **f8199 is the closest to EchoFG.** It is OccFG with its own choice of vector, always blended.
  - Inside the picture it is equal or better: 38.28, 38.52, 38.33 against 38.26, 38.52, 38.30.
  - At the edges it is 0.46 to 0.54 dB below.
- **More candidates are worth 0.12 to 0.17 dB** (f471 over f455), for 0.4 to 0.6 ms more.

**Where it leaves OccFG.** On this bench, a point taken whole from one frame costs more than it
gains. That holds even where a picture either side confirms the point is hidden in the other frame.
The fields that decide it are wrong exactly where the decision matters: on flat subjects and at
their edges. What would decide it is where the subject is at the time between. The fields do not
give that on a flat subject; a learned interpolator learns it from pictures, at another cost. The
filter keeps OccFG at flags 7.

### RIFE, a learned interpolator (`--fggens rife,rifelite,rife426`, 8 December 2026)

**Why.** The OccFG experiments ended on what the fields cannot know: where a flat subject is at the
time between. A learned interpolator learns that from pictures. VFG is one already, NVIDIA's own
and closed. RIFE (Practical-RIFE, MIT) is the open one that players and video tools use most.

**How it runs on the bench.**

- **The models** are the ones vs-mlrt converts to ONNX: AmusementClub/vs-mlrt, release
  `external-models`, the archives `rife_v4.25.7z`, `rife_v4.25_lite.7z` and `rife_v4.26.7z`. The
  files of their `rife` folder go in `models\rife`, not in git. They are fp32.
- **The input** is one tensor of eleven planes:
  - the picture before and the picture now, RGB from 0 to 1;
  - the instant;
  - the grid the network samples with: x and y from -1 to 1, then the step between two pixels.
- **The size** has to be a multiple of 32 (64 for 4.26, 128 for the lite model). The pictures are
  carried to it by repeating their last row, 1088 rows (1152 for the lite model), and the picture
  made is cropped back.
- **ONNX Runtime 1.24.4 with DirectML 1.15.4**, on the 4060.
- **Two ways to run it**, which give the same pictures to the last digit of every column:
  - *through the CPU* (`rife`...): the time is the run's as the CPU sees it, the pair's upload and
    the picture's read back included;
  - *on the GPU* (`rifegpu`...): DirectML on a Direct3D 12 device of the harness's own, the input
    and the output in its buffers. The time is the GPU's between a mark before the network and one
    after it, over three runs one after the other. A run takes 1.55 to 1.93 ms of the CPU to record.

**1080p x2.** EchoFG on Optical Flow raw. RIFE's GPU time is the network's own, on the GPU:

| | Whole | Edges | Inside | Across a cut | Occlusions | Uncovered | Covered | GPU |
|---|---|---|---|---|---|---|---|---|
| EchoFG | 38.33 | 38.91 | 38.52 | 16.73 | 31.91 | 31.89 | 31.82 | **0.85 ms** |
| NVIDIA VFG, medium | 38.85 | 39.66 | **38.91** | 12.41 | 32.64 | 32.62 | 32.58 | 4.49 ms |
| RIFE 4.25 | 38.84 | 39.63 | 38.88 | 15.87 | **32.82** | 32.82 | **32.81** | 64.86 ms |
| RIFE 4.25 lite | 38.65 | 39.39 | 38.72 | **18.93** | 32.52 | 32.58 | 32.48 | 56.13 ms |
| RIFE 4.26 | **38.86** | **39.67** | 38.90 | 17.32 | 32.81 | **32.83** | 32.80 | 64.13 ms |

Through the CPU, RIFE 4.25 took 97 ms a picture.

**x4**, the whole picture at 1/4, 2/4 and 3/4, then the uncovered column:

| | 1/4 | 2/4 | 3/4 | Uncovered | Across a cut |
|---|---|---|---|---|---|
| EchoFG | 35.06 | 33.77 | 35.36 | 27.55 | 19.64 |
| NVIDIA VFG, medium | **35.50** | **34.29** | **35.80** | **28.01** | **30.36** |
| RIFE 4.25 | 35.38 | 34.16 | 35.56 | 27.94 | 22.75 |
| RIFE 4.26 | 35.37 | 34.18 | 35.66 | 27.98 | 22.36 |

**Three pairs looked at**, x2, the box where the generators go most wrong, then the whole picture:

| Pair | EchoFG | OccFG f7 | NVIDIA VFG | RIFE 4.26 |
|---|---|---|---|---|
| The walker in front of a railing (13), x 960-1200, y 560-860 | 33.77 | 32.00 | 34.20 | **36.27** |
| A head moving sideways (52), x 1200-1440, y 660-900 | 34.98 | 33.36 | 34.93 | **35.57** |
| A head at the frame's right edge (69), x 1680-1920, y 640-880 | 24.39 | 25.94 | **35.37** | 34.35 |
| The whole picture: 13, 52, 69 | 39.57, 46.92, 36.30 | 38.68, 46.00, 36.07 | 40.27, 46.92, 40.07 | **40.53**, **47.25**, **40.17** |

On the pictures:

- **The walker.** RIFE draws the trousers whole, their edge sharp: no ghost, no dots. VFG is close
  to it, a little softer. EchoFG leaves a ghost, OccFG dots along the edge.
- **The head at the frame's edge.** EchoFG and OccFG draw blocks. VFG and RIFE both draw the
  head's edge.

**4K** does not work as the models are. Through the CPU, RIFE 4.26 made pictures at 19.33 dB,
below the plain blend's 33.75, at 384 ms each. On the GPU, the work did not finish within the
harness's 10 s. vs-mlrt allows no other scale than 1 for RIFE 4.7 and later, though its own advice
for 4K is a scale of 0.5.

What these numbers say:

- **RIFE makes VFG's pictures**: equal on the whole picture at x2, ahead where something is
  uncovered (0.2 dB) and on the walker (2 dB in the box), 0.1 to 0.25 dB behind at x4.
- **It knows no cut.** It blends across one, where VFG's own test shows the new shot at x4.
- **It costs fourteen times VFG's time**: 64 ms a picture at 1080p, against 4.5 for VFG and 0.85
  for EchoFG. At 60 Hz a refresh lasts 16.7 ms. The lite model is hardly faster (56 ms), its
  size a multiple of 128 adding 64 rows.
- **What would make it faster** is outside the bench as it stands:
  - half floats, which DirectML runs on the tensor cores, need the model converted;
  - TensorRT is NVIDIA's, where VFG already gives the same pictures at 4.5 ms.

RIFE stays on the bench as the open measure of a learned interpolator. Nothing of it went into the
filter until the maintainer asked for it to be tried on GPUs well above the 4060 (*RIFE in half
floats, and as the filter runs it*, below).

### EchoFG keeps the pair's passes (`--tfggen --fggens echo,echofresh`, 8 December 2026)

EchoFG's passes are of two kinds:

- **the pair's**: the grain's floor (with grain matching on), the match errors, the vectors splatted
  onto the picture before and their errors. They depend on the two pictures and the motion alone.
- **the picture's**: the splats to its time, the two hypotheses, the holes, the drawing. They depend
  on its time as well.

The pair's passes leave five buffers that no pass of a picture writes, and they read neither the
time nor the grain's seed. So the filter runs them for the first picture of a pair and keeps them
for the next. `CEchoSynth11::Make` takes a `pairKey` for this, and the frame maker gives it one. The
key is new at every pair, at every motion measured or made one, and whenever the stage's vectors
change.

**The checks.** Every run below passes them:

- `echo` makes every picture as the filter now does, and a twin makes each from nothing. The two
  pictures are the same to the byte: 144 of 144 at x4, among them the 96 that come after the first
  of their pair.
- `echofresh` makes them all from nothing, as EchoFG did before. Its PSNR is the same as `echo`'s
  to the last digit, in every column.
- `--tcadencemade` makes four pictures of one pair, straight and through the frame maker. Halfway
  through, the vectors change under a new name. Every picture is the one made from nothing, and
  kept under the old name the changed ones come out otherwise: the check can fail.

**The GPU a picture.** The film is taken one picture in four, so three are made a pair. The motion is
Optical Flow raw, on the RTX 4060:

| | The first of a pair | Each after it | Every pass (before) |
|---|---|---|---|
| 1080p SDR, grain matching (the filter's) | 1.20 ms | 0.54 ms | 1.20 ms |
| 1080p SDR, no grain matching | 0.85 ms | 0.53 ms | 0.84 ms |
| 1080p HDR (no grain matching) | 1.60 ms | 1.17 ms | 1.50 ms |
| 4K SDR, grain matching, cells of 4 | 3.51 ms | 1.53 ms | 3.40 ms |
| 4K HDR, cells of 4 | 4.79 ms | 3.73 ms | 4.74 ms |

- **The grain's floor is a pair pass, and the costliest one.** So an SDR picture after the first
  takes less than half of what the first does.
- **At x2, with one picture a pair, nothing changes:** 1.20 ms against 1.19.
- **The sources make no difference** (x4, 1080p, grain matching). EchoStorm gives 0.79 against
  1.20, EchoStorm with Edge Aegis 0.77 against 1.18, and Camera + raw 0.77 against 1.19. These are
  the means of the three pictures.
- **Where it counts.** At 24 fps on 60Hz the frame generation makes two pictures a pair; at 120Hz it
  makes four or five.
- **The renderer still times the first picture of a pair**, and counts that time for each picture:
  its schedule plans the later ones at the first one's cost.

### OccFGv2 (`--tfggen --fggens echo,occ2`, 23 December 2026)

(In the filter from 3.6 to 3.8.1. OccFGv3, below, has replaced it, and it left the filter and this bench on 31
December 2026: its code, the judge's training and the switches named here are in the revision before,
`git show e67417bc`.)

**What was wrong, and had not been seen.** The bench's film shows little of it. A tracking shot of
another one does: 25 pictures a second, 1080p, HEVC at 2.8 Mb/s, the camera drawing back from two
people standing before a window while others sit at tables in front of them, a channel's logo in a corner
(`--fgfilm`, 160 pictures, one in two hidden). On it EchoFG was 1.2 dB behind VFG and RIFE, 2 to 3 dB where
something covers or uncovers, and three faults were most of it:

- a hand raised fast was drawn twice, a ghost where it had been and pieces of it where it was going. The
  vectors were right on half of it, and the field the other way round was right on the other half;
- the logo was dragged along by what moved behind it;
- along the side the camera uncovers, where one frame has nothing to show, the picture was torn.

**What a perfect choice would give**, on the vectors EchoFG has: the frame that shows each point chosen by the
truth, 39.0 dB on the shot; the vector as well, among those of the cells round it, 41.8. So the vectors were
there. What was missing is the decision, which no rule had made well: OccFG's lost 0.2 to 0.9 dB (above).

**What OccFGv2 does about it** (`Shaders/d3d11/cs_echo_judge.hlsl`, between EchoStorm's own passes,
which are EchoFG):

- **The vectors are put right on the pair.** Each cell compares its vector with those of cells 16, 8, 4, 2 and
  1 away, over 13 points of the half-size pictures, and takes one that fits better by enough: a right vector
  spreads over the thing it belongs to. Both ways round, the field the other way beginning from Optical Flow's
  where it was measured, from this one turned round where not (0.09 dB less on the shot, nothing on the film).
- **Each point of both pictures is asked its own motion**, and how well that finds it again.
- **A small network judges.** Up to nine motions could bring something to a point of the picture made; four points
  in five have one, on which the pictures agree, and are drawn at once. For the others it is told, for each
  motion and from each frame's side, how well the two samples agree, near and round them, whether the point
  moves that way itself, how sure it is of that, whether it is inside the frame. It gives the motion a score
  and the frame a share, and the picture is all of them weighed. 450 weights, learned on 24 stretches of
  films other than the two it is judged on, half of one set with a mark laid still over the moving picture
  (`echo_judge\judge.cpp`; `--fgfeatures` writes what it learns from).

PSNR of the whole picture, and of what covers and uncovers; Optical Flow raw unless said:

| | EchoFG | OccFGv2 | VFG, medium | RIFE, the filter's |
|---|---|---|---|---|
| the tracking shot, 1080p | 36.55 / 30.86 | **37.78 / 32.70** | 37.70 / 32.83 | 37.81 / 33.88 |
| along its edges | 36.82 | 38.89 | 39.06 | 38.63 |
| the film above, 1080p | 38.37 / 31.96 | **38.64 / 32.33** | 38.85 / 32.64 | 38.84 |
| the shot in HDR (10-bit codes) | 39.95 / 34.40 | **41.17 / 36.23** | | |
| the film in HDR | 41.37 / 35.50 | **41.61 / 35.86** | | |
| 4K, two stretches of each | 38.07 / 34.81 | **39.07 / 36.33** | 39.29 / 36.72 | |
| the shot, one picture in four, at 1/4, 2/4, 3/4 | 33.01, 31.33, 32.55 | **33.91, 32.30, 33.51** | | |
| the film, the same | 35.10, 33.81, 35.39 | **35.30, 34.02, 35.56** | | |
| the shot, EchoStorm's vectors | 36.72 / 31.58 | **37.54 / 32.49** | | |
| the shot, EchoStorm and Edge Aegis | 36.44 / 30.79 | **37.63 / 32.45** | | |
| the shot, Camera + raw, Edge Aegis | 36.27 / 30.29 | **37.81 / 32.76** | | |
| the film, EchoStorm's vectors | 38.18 / 31.46 | **38.52 / 31.80** | | |
| the film, Camera + raw, Edge Aegis | 38.15 / 31.55 | **38.64 / 32.35** | | |

It costs 2.9 ms of GPU for the first picture of a pair at 1080p where EchoFG takes 0.5, and VFG's medium
model 4.6 on the same shot (its low 1.3, its high 33; at 4K 6.2 and 2.9, measured on 28 December 2026). With three pictures to make between two that are four apart, more of them uncovered,
3.8 ms for the first and 2.6 for each after it (0.5 and 0.35). On a 4K picture the cells are of 8 pixels, the judge
works a point in four and keeps the two best motions: 5.0 ms on the stretches above against 2.3. A picture that only
pans costs less, few of its points being judged (`--tcadencemade`: 2.0 ms at 1080p and 3.3 at 4K, 1.0 and 1.4 for
each after the first). Where a GPU has no time for it the filter goes on without (`CFrameMaker::StepDownOcc`).

**What still shows.** Where a thing moves faster than Optical Flow follows, as the hand in one pair of it, pieces
are still missing: RIFE, whose network finds its own motion, is 1.2 dB better on what covers and uncovers there.
Across a cut it is worse than EchoFG (12.7 dB against 14.4 on the shot's one cut): the renderer makes nothing
across one.

**Tried and left out**: a search round each vector, a quarter of a pixel to four (nothing); two rounds of
the propagation (nothing); wider steps, 32 cells (0.1 dB less); a rule in the network's place, a point given to the
frame whose own motion explains it (0.3 to 0.7 dB less than the blend); the best motion alone (0.15 dB less) or
the best two (0.05 less, what a 4K picture is given); 32 hidden features for 16 (0.05 dB less on the
films it never saw).

### RIFE in half floats, and as the filter runs it (`--fggens echo,riferender`, 9 December 2026)

**Why.** The maintainer means to try RIFE on GPUs well above the RTX 4060, an RTX 4080 and an
RTX 5090, and it went into the filter for that (*Pictures made by*: *RIFE*).
The models it could take were measured first, one a run, alone with EchoFG on the card: nine
generators at once had its 8 GB full and paging.

**The models** `rife_convert.py` makes from vs-mlrt's RIFE 4.26:

- *its size known*: the input's and the output's height and width named, so that DirectML builds
  the whole network for the size as the session is made;
- *fp16*: the weights and the work in half floats, the input and the output too, where the tensor
  cores take them;
- *fp16, the grids in 32-bit floats*: the grids the five warps sample with kept in 32-bit floats,
  a coordinate from -1 to 1 in a half float being to half a pixel near the edges at 1920 wide;
- *scale 0.5*: Practical-RIFE's scale for 4K, the flow found on the pictures reduced by two;
- *flow*, the filter's: the end cut off. The network gives the flow it found to each picture and
  the mask that blends them, and the filter's own pass makes the picture from them as that end did,
  at the pictures' size and in 32-bit floats (`Shaders/d3d12/cs_rife_unpack.hlsl`). Above 2560x1440
  the network works at half the pictures' size, the flow and the mask carried back to it.

The filter's is run by `riferender`, which is the filter's own code (`CRifeGenerator`): its Direct3D
12 device, its passes and its session. Its time is the filter's, from the pair's packing to the
picture made.

**1080p x2**, EchoFG on Optical Flow raw:

| | Whole | Edges | Inside | Across a cut | Occlusions | Uncovered | Covered | GPU |
|---|---|---|---|---|---|---|---|---|
| EchoFG | 38.33 | 38.91 | 38.52 | 16.73 | 31.91 | 31.89 | 31.82 | **0.83 ms** |
| RIFE 4.26, vs-mlrt's | **38.86** | **39.67** | **38.90** | 17.32 | 32.81 | **32.83** | **32.80** | 62.24 ms |
| its size known | **38.86** | **39.67** | **38.90** | 17.32 | 32.81 | **32.83** | **32.80** | 58.65 ms |
| fp16 | 38.71 | 39.48 | 38.75 | 17.31 | 32.80 | 32.82 | 32.79 | 47.73 ms |
| **the filter's**: flow, fp16 | 38.84 | 39.62 | 38.88 | 17.31 | 32.81 | 32.82 | 32.79 | 46.71 ms |

- **Half floats** take 19 % off the time of the model whose size is known, 47.7 ms against 58.7, and
  0.15 dB off the whole picture. Most of the network's operations are not convolutions (157
  additions, multiplications and activations against 59 convolutions), and tensor cores speed up
  only those.
- **The grids in 32-bit floats** gave pictures at 11.17 dB, nothing like RIFE's, and the filter's
  code, run on that model, the same to the last digit: DirectML does not take the model so made.
  It was left there.
- **The last warp in 32-bit floats** gives back what half floats took: 38.84 against 38.86, for less
  time than half floats throughout. 46.81 ms as its session was warmed up.

**1080p x4**, the whole picture at 1/4, 2/4 and 3/4, then the uncovered column: the filter's makes
the 32-bit model's within 0.01 dB.

| | 1/4 | 2/4 | 3/4 | Uncovered | Across a cut | GPU |
|---|---|---|---|---|---|---|
| EchoFG | 35.06 | 33.77 | 35.36 | 27.55 | 19.64 | 0.64 ms |
| RIFE 4.26, vs-mlrt's (8 December) | 35.37 | 34.18 | 35.66 | 27.98 | 22.36 | |
| the filter's: flow, fp16 | 35.36 | 34.18 | 35.65 | 27.98 | 22.36 | 47.09 ms |

**4K** does not work with RIFE's models as they are: at its scale 0.5, in 32-bit floats as in half
ones, the whole picture was at 19.06 dB, below the plain blend's 33.75, for 171 ms a picture in half
floats. The filter's network works at half the size there, 1920x1088: the same work as at 1080p,
and pictures warped at 4K. **4K x2**:

| | Whole | Edges | Inside | Across a cut | Occlusions | Uncovered | Covered | GPU |
|---|---|---|---|---|---|---|---|---|
| EchoFG | 38.60 | 39.22 | 38.79 | 16.69 | 32.48 | 32.47 | 32.45 | **3.75 ms** |
| NVIDIA VFG, medium | 39.14 | 39.97 | 39.21 | 12.43 | 33.06 | 33.05 | 33.02 | 5.90 ms |
| **the filter's RIFE** | **39.21** | **40.01** | **39.27** | **17.10** | **33.22** | **33.24** | **33.22** | 48.26 ms |

**4K x4**:

| | 1/4 | 2/4 | 3/4 | Uncovered | Across a cut | GPU |
|---|---|---|---|---|---|---|
| EchoFG | 35.20 | 33.88 | 35.51 | 28.03 | 19.57 | **2.90 ms** |
| NVIDIA VFG, medium | **35.70** | 34.25 | **35.99** | 28.26 | **30.61** | 6.12 ms |
| the filter's RIFE | 35.61 | **34.37** | 35.89 | **28.41** | 22.26 | 49.23 ms |

What these numbers say:

- **At 4K the filter's RIFE makes the best pictures** at x2, 0.07 dB above VFG over the whole picture
  and 0.19 where something is uncovered, and at x4 VFG's within 0.12 dB either way.
- **It costs eight times VFG's time at 4K**, 48 ms a picture against 5.9, and the same at 1080p as at
  4K. A 24 fps film at 60Hz wants two pictures made every 41.7 ms: on the 4060 RIFE can make fewer
  than one in two, the rest EchoFG's.
- **It knows no cut**, where VFG's own test shows the new shot at x4; the filter makes nothing across
  one whoever makes the pictures (the manual's *Across a cut nothing is made*).
- **What would make it faster** is TensorRT, NVIDIA's own runtime, not built yet.

### OccFGv2 with RIFE's motion (`--fggens occ2,occrife`, 24 December 2026)

(In the filter from 3.7 to 3.8.1, and gone with OccFGv2: OccFGv3 with RIFE's motion, below, is what stands in its place.)

**Why RIFE is slow.** Not for its products. Its lite model does half of them (20 thousand million a 1080p picture against
43) and is 12 % faster, 56 ms against 64 in 32-bit floats: what it moves is nearly the same, 3.1 thousand million values
against 3.7, over half of it between the network's five blocks, where the flow is enlarged and the pictures warped at
their full size each time. Eight-bit weights, or two in four at nothing, act on the products alone, and TensorRT-RTX
takes neither a warp nor a resize in eight bits. What helps is a smaller picture.

**RIFE at half size**, by DirectML, whole picture, occlusions, GPU:

| | film, 1080p | the tracking shot | GPU |
|---|---|---|---|
| RIFE at the picture's size | 38.84 / 32.81 | 37.81 / 33.88 | 46.9 ms |
| at half of it | 38.68 / 32.41 | 37.01 / 33.17 | 10.8 ms |
| OccFGv2 | 38.64 / 32.33 | 37.78 / 32.70 | 2.9 ms |

At 4K, a quarter of the size for the half the filter's RIFE takes: 38.93 dB and 11.2 ms, against 39.21 and 48.3.

**The two together.** Of the pictures OccFGv2 and half-size RIFE make of the shot, the better of the two chosen by the truth
in blocks of 8 is at 38.97 dB, 1.2 above OccFGv2; their mean at 37.96. So RIFE's motion goes among those OccFGv2's
judge weighs (`cs_echo_judge.hlsl`, LEARNED), one as each frame sees it, since a flow is no good on the side that is hidden.
The judge is told, for each motion and from each frame's side, how far it is from RIFE's there, and the share RIFE gives
that frame: 29 facts for 25, 514 weights for 450, learned on the same 24 stretches in ten seconds
(`judge.cpp` with `/DLEARNED`; five times as long did 0.1 dB worse on the films it never saw).

| | OccFGv2 | OccFGv2 + RIFE | VFG, medium | RIFE at full size |
|---|---|---|---|---|
| the tracking shot, 1080p | 37.78 / 32.70 | **38.12 / 33.75** | 37.70 / 32.83 | 37.81 / 33.88 |
| the film, 1080p | 38.64 / 32.33 | **38.98 / 32.62** | 38.85 / 32.64 | 38.84 / 32.81 |
| the shot in HDR | 41.17 / 36.23 | **41.55 / 37.46** | | |
| the shot, 4K, two stretches | 39.07 / 36.33 | **39.26 / 36.80** | | |
| GPU a picture, 1080p, 4K | 2.9, 4.9 ms | 14.6, 17.4 ms | 5.3 ms | 46.9, 48.3 ms |

Along the picture's edges at 4K it is 0.2 dB behind OccFGv2 alone. Of its time, 10.8 ms are RIFE's, on a queue of its own
as the picture is drawn, and 3.8 the synthesis, which is all there is to do when the refresh comes.

### OccFGv3 (`--tfggen --fggens echo,occ3`, 29 and 30 December 2026)

**What was wrong.** On a flight over a city, façades came out torn: seams along the edges of patches a hundred to two hundred
pixels wide, moving from one picture to the next. Optical Flow takes a façade of windows all alike one storey off there, in those
patches, both ways round, and its cost says nothing of it; at the film's own rate as at half of it. EchoFG and OccFGv2 stand on
those vectors: 28.91 and 30.26 dB on the shot (48 pairs, 1080p, one picture in two hidden), where VFG makes 38.34 and RIFE 37.60.
OccFGv2's own repair, a neighbour's vector where it fits better, finds nothing: under the wrong storey the two pictures agree
nearly as well, and within a patch every neighbour is as wrong.

**The contest** (`Shaders/d3d11/cs_occ3_motion.hlsl`). Each block of 32 pixels of the picture made tries fourteen motions: the middle
one of Optical Flow's vectors there, those of blocks 32, 64 and 128 pixels away, and none at all. Each is first moved to where the two
pictures agree best near it, on 16 points strewn over the block and round it: on a façade seen from the side the motion found 128 pixels away
is off by two pixels, and loses to the wrong storey for that. Then the blocks settle with their four neighbours on motions that go together (min-sum,
twelve rounds), and blocks of 16 do it again among theirs (two rounds). It is held once a pair, half way between the two, and its motions
carried to the moment of each picture made: as good as held again at a quarter and three quarters, and each picture after the first a third cheaper. Nothing but this, the two pictures averaged along the motions
found, makes 37.93 dB on the façades. Twelve rounds and not six: 0.12 dB there, 0.38 in what covers and uncovers; two for the small
blocks do as well as six.

**The network** (`cs_occ3_net.hlsl`, `occ_flow/network.py`, 136 thousand weights). On an ordinary shot one motion a block is not
enough: at the edge of a person there are two, and each point of the picture has to be given one of them, and the frame that shows it. For each cell of 8
pixels 26 motions are weighed -- the contest's there and round it, Optical Flow's both ways round, there, where they say the cell came
from and beside it, none at all -- by one small rule, the same for all of them, told how far apart the two pictures are under each, whether what is there in
either picture moves that way itself, and what a network of convolutions sees round the cell. The two that count go on to one point in
four, which weighs those of the four cells round it, their mean, and standing still. A motion that takes a point out of one of the pictures is
neither held against it nor for it, and the points beside have their say in the verdict: 0.07 dB on the façades and 0.04 on the shot for that
alone, without learning anything again.

PSNR of the whole picture, and of what covers and uncovers; Optical Flow raw:

| | EchoFG | OccFGv2 | OccFGv3 | VFG, medium | RIFE at full size |
|---|---|---|---|---|---|
| the façades, 1080p | 28.91 / 23.35 | 30.26 / 24.96 | **38.49 / 35.87** | 38.34 / 35.91 | 37.60 / 32.19 |
| the tracking shot, 1080p | 36.55 / 30.86 | 37.78 / 32.70 | **37.89 / 32.86** | 37.70 / 32.83 | 37.81 / 33.88 |
| the bench's film, 1080p | 38.37 / 31.96 | 38.64 / 32.33 | **38.63 / 32.31** | 38.85 / 32.64 | 38.84 / 32.81 |
| the façades, 4K, two stretches | 33.49 / 28.87 | 34.89 / 30.95 | **40.88 / 40.87** | 40.42 / 40.38 | |
| the tracking shot, 4K, two stretches | 36.14 / 33.29 | 38.39 / 36.23 | **38.56 / 36.47** | 38.30 / 36.22 | |
| the tracking shot in HDR (10-bit codes) | 39.95 / 34.40 | 41.17 / 36.23 | **41.27 / 36.43** | 41.23 / 36.71 | |
| the tracking shot, one picture in four, at 1/4, 2/4, 3/4 | 33.01, 31.33, 32.55 | 33.91, 32.30, 33.51 | **33.92, 32.33, 33.68** | 33.86, 32.35, 33.59 | |

(4K: the same shots enlarged by a Lanczos filter.)

GPU a picture, RTX 4060, on the tracking shot: 3.5 ms at 1080p, 4.1 at 4K, against 2.8 and 5.3 for OccFGv2 in the same runs, 4.5 and 6.2 for VFG;
with three to make between two, 3.9 for the first and 2.2 for each after it, OccFGv2 3.8 and 2.6. On EchoStorm's vectors, 37.81 / 32.67 on the shot, OccFGv2 37.54 / 32.49. `--fgpasses`
says what each pass takes; at 1080p: the contest 0.84 ms (trying 0.41, settling 0.37), the network 1.17 (its convolutions 0.92), the points 0.42 and their smoothing 0.20, the drawing 0.20, the pictures reduced and the vectors 0.2.

**What it learned from** (`occ_flow/windows.py`, `scenes.py`, `train.py`). 10,500 moments of 175 films, five pictures in a row of 768 x 768
pixels, half of them where it moves most and a quarter against an edge of the film, with the vectors the filter would have; and 1,600 scenes made up of
façades, bricks, blinds, railings, pieces of film and titles, each moving by a known amount. The three films above are not among them. Nearly half of
the films' moments are left out: the picture hidden is not where its time says, a film that holds a picture twice or a camera that starts, and
teaches that a motion is not what it is. An extract counts by what the contest alone leaves to do: with every one counted alike the few hopeless ones drowned the
rest, and ordinary film came out worse than before learning.

**What did not help.** A network of seven times the size; a stage of convolutions at 4 pixels (0.02 dB or less); two hidden
layers in each rule; counting what covers and uncovers four times as much, or large errors by their square; asking each picture its own motion over a larger
window, with the colours for guide; Optical Flow on pictures eight times smaller, or every motion of a grid tried on them, offered to the contest: what
they find that is wrong costs more than what they find. Told the truth, the best of the motions already weighed would make 41.9 / 37.7 on the
tracking shot: they are there, and it is the choice between them, where nothing can be matched, that is left to gain. RIFE makes it better, by
forty times the work.

### OccFGv3 with RIFE's motion (`--fggens occ3,occ3rife`, 31 December 2026)

**What there was to gain.** Half-size RIFE's own picture against OccFGv3's, then the better of the two by the truth in blocks of 8,
and their mean, whole picture and occlusions (the network's own run, all pairs):

| | OccFGv3 | RIFE at half size | their mean | the better of the two |
|---|---|---|---|---|
| the façades | 38.70 / 35.93 | 33.12 / 30.69 | 36.48 / 34.28 | 39.58 / 37.42 |
| the tracking shot | 37.91 / 32.85 | 37.02 / 32.99 | 38.01 / 33.73 | 39.04 / 34.91 |
| the bench's film | 38.66 / 32.29 | 38.68 / 32.41 | 38.99 / 32.79 | 39.57 / 33.56 |

**How.** RIFE's motion is found at half the size of a 1080p picture, a quarter of a 4K one, which is the lattice OccFGv3 weighs its points
on. A cell weighs 28 motions for 26, RIFE's as each picture sees it; a point 13 for 10, those two and RIFE's pair as it is. Every motion is told
four things more: how far it is from RIFE's on each side, which picture RIFE would take, and whether it is RIFE's. The two rules alone are trained
again, 32 facts each for 28, from where OccFGv3's stand, 5,000 steps, on RIFE's motion for two of the ways to hide a picture in each of the windows
(`windows.py rife`: 45 GB). Nothing in the contest changes: it is held as the picture is drawn, while RIFE is still at work.

| | OccFGv3 | OccFGv2 + RIFE | OccFGv3 + RIFE |
|---|---|---|---|
| the façades, 1080p | 38.49 / 35.87 | 32.72 / 28.62 | **38.81 / 36.59** |
| the tracking shot, 1080p | 37.89 / 32.86 | 38.12 / 33.75 | **38.25 / 33.81** |
| the bench's film, 1080p | 38.63 / 32.31 | **38.98 / 32.62** | 38.94 / 32.61 |
| the façades, 4K, two stretches | 40.88 / 40.87 | 35.92 / 32.68 | **40.90 / 41.23** |
| the tracking shot, 4K, two stretches | 38.56 / 36.47 | 38.41 / 36.46 | **38.86 / 36.96** |
| the tracking shot in HDR (10-bit codes) | 41.27 / 36.43 | 41.55 / 37.46 | **41.67 / 37.55** |
| the tracking shot, one picture in four, at 1/4, 2/4, 3/4 | 33.92, 32.33, 33.68 | 34.20, 32.78, 33.78 | **34.41, 32.79, 33.92** |
| GPU a picture, 1080p, 4K | 3.5, 4.1 ms | 14.5, 18.1 ms | 14.4, 15.4 ms |

(OccFGv2 + RIFE at 4K is on two stretches of 27 pictures here, not December's.) On the bench's film the two are level, 0.04 dB apart. Of the 14.4 ms at 1080p, 10.7 are RIFE's on its own queue, and 3.7 all there is to do when
the refresh comes; 2.7 for a second picture of the pair. RIFE nearly agrees with the motion all round most points, and those are left as OccFGv3 leaves
them: 1.5 pixels of leeway costs 0.01 dB and saves 0.6 ms.

**What did not help.** Training the whole network again with RIFE's motion before its eyes, 3,000 steps: 0.04 dB at the most, for a second set of layers in
the filter. Rules of a third to three quarters more units: 0.01 dB.

Seen: a hand that sweeps a table, torn by OccFGv3, comes out whole; what a leg uncovers has less of a ghost. Where RIFE drops a thin moving thing, a
foot behind the other, the frame has it fainter than OccFGv3's now and then.

## 3. What each needs, and what may be shipped

| Generator | API | Its runtime | Ships with the filter? |
|---|---|---|---|
| EchoFG | Direct3D 11 (the filter's) | ours (EchoStorm, MIT) | yes |
| NVIDIA VFG | CUDA (D3D11 or D3D12 by interop) | nvidia-vfx (NVIDIA licence, Ada and Blackwell) | no: beside the filter, as nvngx |
| RIFE | Direct3D 12 (DirectML, through ONNX Runtime) | vs-mlrt's ONNX of Practical-RIFE (MIT), ONNX Runtime (MIT), DirectML (Microsoft's terms, redistributable) | its own zip, a folder beside the 64-bit filter: 47 ms a picture at 1080p on the 4060 |
| DLSS FG | Direct3D 12 | nvngx_dlssg.dll (NVIDIA) | no: beside the filter |
| ANR FG | Direct3D 12 (Vulkan inside) | Apex Compute, no licence published | no: bench only |
| FSR 3.1 FG | Direct3D 12 | AMD signed DLLs (MIT SDK) | yes, the signed DLLs |
| XeSS-FG | Direct3D 12, presents itself | Intel signed DLLs | no: left out (below) |
| FRUC | Direct3D 11 + CUDA, 8-bit | Optical Flow SDK | out |

**XeSS-FG was left out**, at the maintainer's word (2 December 2026). It presents through a swap
chain of its own and hands no picture back, so that the bench has nothing to measure; it makes
the same number of pictures between every two (`xefgSwapChainSetNumInterpolatedFrames`), and the
RTX 4060 takes one; and on the frame generation branch, where it was built in as the last step,
its pacer left out one picture of each pair on NVIDIA, which one depending on the phase.

**The hiccups' interpolated frame** (*Otherwise, an interpolated frame (VFG, else OccFGv3)*, the
Presentation tab) has been NVIDIA VFG's since 7 December 2026, with the frame generation off as
well, and where VFG cannot run or has no time for a refresh EchoFG's, OccFGv2's from 3.6 and OccFGv3's
since 3.9, EchoFG's still where that has none; the manual's *NVIDIA VFG's,
since December 2026* says how that is decided before the first hiccup, and what it measured.

## Not measured yet

- **AMD's FidelityFX optical flow** as a source: it needs the FidelityFX SDK 1.1.4 (471 MB) built.
- **DLSS FG in HDR**, refused in the bench (above).
