"""What a pacing trace says: did every picture get a refresh of its own, and which.

The renderer writes one line a picture when MPCVR_PACING_TRACE names a file (see
CPacingTrace in Source/DLSS/DlssTiming.h). This reads it and answers the questions
the statistics on the picture cannot: which refresh each picture reached the screen
on, how long after its own time, and whether the one before it had left.

    python pacing_report.py trace.csv [--skip 3] [--rows N] [--plot]
    python pacing_report.py trace.csv --dlss
    python pacing_report.py trace.csv --cuts [--near N]
    python pacing_report.py trace.csv --peak [--floor 640]

--dlss says instead what the DLSS passes did: for every stretch between two notes,
how many of its pictures DLSS 5 NR and DLSS Super Resolution really ran on, and how
many the video processor enlarged after DLSS 5 NR.

--cuts lists the pictures DLSS SR's cut detection (cs_dlss_scene_cut.hlsl) called a
cut, at its time in the stream (from the last seek), with its four measures, and the N
pictures (10) that came closest to one without being called: closeness is how near its
measures came to the detector's limits, 1 being a cut.

--peak follows the HDR peak measurement (cs_hdr_resolve.hlsl) across the scene cuts the
cadence slips' own detector found (CSceneCut, a detector apart from the measurement's): for each
cut, the scene's own peak (the mean of its pictures' peaks over its first three seconds, never
under the floor), how many pictures the peak the curve was given took to come within 10 % of it
and stay there, and whether the measurement's window started over at the cut. Window restarts
that fell on no cut are counted too: a flash taken for one.

DXGI numbers every Present call and says, of the last picture shown, which call it
was and on which refresh. Read before and after every Present, that gives the
refresh of nearly every picture; the refresh times themselves come from the pairs
(refresh, performance counter) DXGI samples, fitted to a line -- which also measures
the screen's real period rather than the one it announces.

--skip leaves out the first seconds of each stretch, while the film settles.

A film at 23.976 on a screen at 60 Hz is counted as a 3:2 cadence: its slips, two pictures in a
row held alike, with when each came, marked c when it was taken on a scene cut and f when it was
forced for want of one (the Cadence slips setting). The pictures made for a forced slip are
counted apart and left out of the steps.
"""

import io
import math
import sys

COLUMNS = ("n rtStart rtClockAtCall rtClockAtReturn tickSample tickDrawn tickAfterVBlank tickPresentCall "
           "tickPresentReturn tickTarget renderAhead flags "
           "last0 count0 refresh0 sync0 qpc0 last1 count1 refresh1 sync1 qpc1").split()
# What the trace gained later; a file written before has none of them, and reads as zeros,
# or for the cut measures as -1, not measured.
MORE = ("nrWaitUs nrRecordUs nrGpuUs cutHist cutRatio cutResid cutCorr tickGpuDone tickStamp tickDue gpuVpUs gpuAllUs "
        "hdrPeak hdrUsed hdrFrames").split()
UNMEASURED = dict(cutHist=-1, cutRatio=-1, cutResid=-1, cutCorr=-1, gpuVpUs=-1, gpuAllUs=-1,
                  hdrPeak=-1, hdrUsed=-1, hdrFrames=-1)

HELD, VBLANK, FIELD2, NOT_PRESENTED, VP, RTX_HDR, HDR, EXCLUSIVE, SCHEDULED, REPEATED, DROPPED = (
    1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024)
DLSS_NR, NR_FLOW, NR_DETECTOR, NR_VECTORS, DLSS_SR, SKIPPED = 2048, 4096, 8192, 16384, 32768, 65536
VP_AFTER_NR, SCENE_CUT = 131072, 262144
# How the last picture shown went on the screen, as DXGI said.
COMPOSED, OVERLAY, DIRECT_FLIP = 524288, 1048576, 2097152
# The cadence slips (CPresentSchedule::SetCadenceSlips): a picture made between two for the
# refresh a forced slip adds, a slip taken on a cut, one forced for want of a cut, and a
# picture the slips' own detector called a cut.
GENERATED, SLIP_ON_CUT, SLIP_FORCED, CADENCE_CUT = 4194304, 16777216, 33554432, 67108864

# The detector's limits (Source/DLSS/DlssStabilizer.cpp, kCut...), and the units the trace
# writes its measures in.
HIST, RESID, LIGHT_HIST, LIGHT_RATIO, CORR, RATIO = 0.20, 0.001, 0.25, 30.0, 0.25, 3.0
CUT_UNITS = dict(cutHist=1000.0, cutRatio=10.0, cutResid=1e6, cutCorr=1000.0)


def read(path):
    """Stretches of pictures, each under the notes that came before it."""
    qpf, stretches, notes, rows = 10000000.0, [], [], []
    for line in io.open(path, encoding="utf-8", errors="replace"):
        line = line.strip()
        if not line:
            continue
        if line.startswith("#"):
            text = line[1:].strip()
            if "ticks per second" in text:
                qpf = float(text.split(",")[-1].split()[0])
            elif text.startswith("n,"):
                pass
            elif text.startswith("DXGI's ") or text.startswith("cadence slips:"):
                # Said while the film plays, of the film as it plays: not a stretch of its own.
                notes.append(text)
            else:
                if rows:
                    stretches.append((notes, rows))
                    notes, rows = [], []
                notes.append(text)
            continue
        values = line.split(",")
        if not len(COLUMNS) <= len(values) <= len(COLUMNS) + len(MORE):
            continue
        row = dict.fromkeys(MORE, 0)
        row.update(UNMEASURED)
        row.update(zip(COLUMNS + MORE, (int(v) for v in values)))
        rows.append(row)
    if rows:
        stretches.append((notes, rows))
    return qpf, stretches


def fit_line(xs, ys):
    """Least squares y = a + b x, robust to nothing: the caller filters."""
    n = len(xs)
    mx, my = sum(xs) / n, sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    if sxx == 0:
        return my, 0.0
    b = sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sxx
    return my - b * mx, b


def stats(values):
    if not values:
        return "none"
    v = sorted(values)
    mean = sum(v) / len(v)
    return "min %+7.2f  median %+7.2f  mean %+7.2f  max %+7.2f" % (v[0], v[len(v) // 2], mean, v[-1])


def unwrap32(values):
    """DXGI's counters are 32 bits and a film is short, but be safe."""
    out, base, last = [], 0, None
    for v in values:
        if last is not None and v < last - (1 << 31):
            base += 1 << 32
        last = v
        out.append(v + base)
    return out


def report(qpf, notes, rows, skip_s, max_rows, plot):
    for note in notes:
        print("  " + note)
    ms = 1000.0 / qpf
    presented = [r for r in rows if not r["flags"] & NOT_PRESENTED and r["tickPresentCall"]]
    if len(presented) < 20:
        print("  %d picture(s), too few to say anything\n" % len(presented))
        return
    t0 = presented[0]["tickPresentCall"]
    presented = [r for r in presented if (r["tickPresentCall"] - t0) / qpf >= skip_s]
    left_out = sum(1 for r in rows if r["flags"] & NOT_PRESENTED)
    if len(presented) < 20:
        print("  nothing left after the first %.0f s\n" % skip_s)
        return

    # The screen's refreshes: every (refresh, counter) pair DXGI gave, on a line.
    pairs = {}
    for r in rows:
        for s in ("0", "1"):
            if r["qpc" + s]:
                pairs[r["sync" + s]] = r["qpc" + s]
    if len(pairs) < 10:
        print("  DXGI gave no refresh times: nothing can be said about the screen\n")
        return
    xs = sorted(pairs)
    ys = [pairs[x] for x in xs]
    a, period = fit_line(xs, ys)
    # Throw out what is more than a quarter of a period off the line, and fit again:
    # a mode change leaves a few samples from the old one.
    keep = [(x, y) for x, y in zip(xs, ys) if abs(y - (a + period * x)) < 0.25 * period]
    if len(keep) >= 10:
        a, period = fit_line([k[0] for k in keep], [k[1] for k in keep])
    residual = [abs(y - (a + period * x)) * ms for x, y in keep] or [0.0]
    hz = qpf / period if period else 0.0

    # Which Present call reached the screen on which refresh.
    shown = {}
    for r in rows:
        for s in ("0", "1"):
            if r["qpc" + s] and r["count" + s] not in shown:
                shown[r["count" + s]] = r["refresh" + s]

    def refresh_time(index):
        return a + period * index

    def refresh_at(tick):
        return (tick - a) / period

    # From every picture that came, shown or not: a film that loses one picture in two
    # is not a film at half the rate.
    frame = [(rows[i + 1]["rtStart"] - rows[i]["rtStart"]) / 10000.0 for i in range(len(rows) - 1)]
    frame_ms = sorted(frame)[len(frame) // 2]
    seconds = (presented[-1]["tickPresentCall"] - presented[0]["tickPresentCall"]) / qpf

    # The reference clock against the performance counter, and so against the screen.
    cx = [r["tickPresentCall"] for r in presented if r["rtClockAtCall"]]
    cy = [r["rtClockAtCall"] for r in presented if r["rtClockAtCall"]]
    clock_rate = 1.0
    if len(cx) > 10:
        _, slope = fit_line(cx, cy)
        clock_rate = slope * qpf / 1e7
    film_period_ticks = frame_ms / 1000.0 * qpf / clock_rate if clock_rate else 0.0

    dropped = [r for r in rows if r["flags"] & DROPPED]
    skipped = [r for r in rows if r["flags"] & SKIPPED]
    repeated = [r for r in rows if r["flags"] & REPEATED]
    print("  %d pictures presented in %.1f s, %d left out to catch up; the schedule dropped %d, left %d out undrawn and repeated %d"
          % (len(presented), seconds, left_out, len(dropped), len(skipped), len(repeated)))
    first = rows[0]["tickSample"]
    for what, which in (("left out", [r for r in rows if r["flags"] & NOT_PRESENTED]), ("dropped", dropped),
                        ("left out undrawn", skipped), ("repeated", repeated)):
        if which:
            when = [(r["tickSample"] - first) / qpf for r in which]
            print("     %s at (s from the stretch's first picture): %s%s"
                  % (what, " ".join("%.1f" % w for w in when[:40]), " ..." if len(when) > 40 else ""))
    print("  film %.4f ms a frame (%.4f fps); screen %.4f ms a refresh (%.4f Hz), DXGI's times within %.3f ms of that line"
          % (frame_ms, 1000.0 / frame_ms if frame_ms else 0, period * ms, hz, max(residual)))
    print("  reference clock runs at %.6f of the performance counter (%+.1f ppm)" % (clock_rate, (clock_rate - 1) * 1e6))
    if period and film_period_ticks:
        beat = (film_period_ticks - period) / period   # refreshes gained per frame
        if abs(beat) > 1e-9 and expected_step(frame_ms, period * ms) == 1:
            print("  one frame is %+.4f ms longer than one refresh: the film slides a whole refresh every %.0f s"
                  % ((film_period_ticks - period) * ms, abs(1.0 / beat) * frame_ms / 1000.0))

    flags = presented[len(presented) // 2]["flags"]
    print("  how: %s%s%s%s%s%s" % (
        "video processor" if flags & VP else "shaders",
        ", RTX Video HDR" if flags & RTX_HDR else "",
        ", HDR output" if flags & HDR else ", SDR output",
        ", exclusive" if flags & EXCLUSIVE else "",
        ", wait for vblank" if flags & VBLANK else "",
        ", held by render ahead" if flags & HELD else (", scheduled" if flags & SCHEDULED else "")))
    print("  on the screen: " + modes(presented, qpf))

    sync, onscreen, latency, phase, draw, vwait, block, lead, wait = [], [], [], [], [], [], [], [], []
    refreshes, unknown = [], 0
    timeline = []
    for r in presented:
        call = r["tickPresentCall"]
        sync.append((r["rtClockAtReturn"] - r["rtStart"]) / 10000.0)
        draw.append((r["tickDrawn"] - r["tickSample"]) * ms)
        block.append((r["tickPresentReturn"] - call) * ms)
        if r["tickAfterVBlank"]:
            vwait.append((r["tickAfterVBlank"] - r["tickDrawn"]) * ms)
        at = refresh_at(call)
        phase.append((at - math.floor(at)) * period * ms)
        # How long before its own time the sample was taken.
        if r["rtClockAtCall"]:
            clock_at_sample = r["rtClockAtCall"] - (call - r["tickSample"]) / qpf * 1e7 * clock_rate
            lead.append((r["rtStart"] - clock_at_sample) / 10000.0)
        index = shown.get(r["last1"])
        if index is None:
            unknown += 1
            refreshes.append(None)
            timeline.append((r, None, None, None))
            continue
        refreshes.append(index)
        lat = index - math.floor(at)
        latency.append(lat)
        wait.append((refresh_time(index) - call) * ms)
        on = None
        if r["rtClockAtCall"]:
            clock_then = r["rtClockAtCall"] + (refresh_time(index) - call) / qpf * 1e7 * clock_rate
            on = (clock_then - r["rtStart"]) / 10000.0
            onscreen.append(on)
        timeline.append((r, index, lat, on))

    # The cadence: one refresh more than the picture before, or not. A picture made for the
    # refresh a cadence slip adds takes a refresh of its own between two drawn ones; the
    # steps are those of the drawn pictures, and the made ones are counted apart.
    made = [t for t in timeline if t[0]["flags"] & GENERATED]
    timeline = [t for t in timeline if not t[0]["flags"] & GENERATED]
    steps = {}
    repeats = drops = 0
    last = None
    pending = 0   # pictures since the last one whose refresh is known
    events = []
    for (r, index, lat, on) in timeline:
        if index is None:
            pending += 1
            continue
        if last is not None:
            step = index - last
            per = step / float(pending + 1)
            steps[step if pending == 0 else "%d over %d" % (step, pending + 1)] = steps.get(
                step if pending == 0 else "%d over %d" % (step, pending + 1), 0) + 1
            # Only a film with a whole number of refreshes per frame has a step to miss.
            if pending == 0 and expected_step(frame_ms, period * ms) and step != expected_step(frame_ms, period * ms):
                events.append(((r["tickPresentCall"] - presented[0]["tickPresentCall"]) / qpf, step))
        last, pending = index, 0
    one = expected_step(frame_ms, period * ms)
    for when, step in events:
        if step > one:
            repeats += 1
        else:
            drops += 1

    print("  refresh each picture was shown on, against the one before: %s"
          % ", ".join("%s: %d" % (k, v) for k, v in sorted(steps.items(), key=lambda kv: str(kv[0]))))
    if one:
        print("  -> a picture every %d refresh(es) expected: %d shown a refresh too long, %d a refresh too short or not at all, %d unknown"
              % (one, repeats, drops, unknown))
    if events:
        print("     at (s): " + " ".join("%.1f%s" % (w, "+" if s > one else "-") for w, s in events[:40])
              + (" ..." if len(events) > 40 else ""))
    # A 3:2 cadence (2.5 refreshes a frame, give or take a little): its slips are two
    # pictures in a row held alike, 2,2 or 3,3, and anything outside 2 and 3 is a fault.
    # From the mean frame: Matroska's stamps are rounded to the millisecond, and their
    # median is 42 ms for a film at 23.976.
    drawn = [r for r in rows if not r["flags"] & GENERATED]
    mean_frame_ms = (drawn[-1]["rtStart"] - drawn[0]["rtStart"]) / 10000.0 / (len(drawn) - 1) if len(drawn) > 1 else frame_ms
    ratio = mean_frame_ms / (period * ms) if period else 0
    if abs(ratio / 2.5 - 1.0) < 0.004:
        known = [(r, index) for (r, index, lat, on) in timeline if index is not None]
        gaps = [(b[0], b[1] - a[1]) for a, b in zip(known, known[1:])]
        slips, faults = [], []
        for (r0, g0), (r1, g1) in zip(gaps, gaps[1:]):
            when = (r1["tickPresentCall"] - presented[0]["tickPresentCall"]) / qpf
            if g1 not in (2, 3):
                faults.append((when, g1))
            elif g0 == g1:
                slips.append((when, g1, r1["flags"]))
        span = seconds / len(slips) if slips else 0
        print("  3:2 cadence: %d slip(s) (two pictures in a row held alike), one every %.1f s; %d other step(s) outside 2 and 3"
              % (len(slips), span, len(faults)))
        if slips:
            print("     at (s): " + " ".join("%.1f%s" % (w, "/%d%s" % (g, "c" if f & SLIP_ON_CUT else "f" if f & SLIP_FORCED else ""))
                                         for w, g, f in slips[:40]) + (" ..." if len(slips) > 40 else ""))
    on_cut = sum(1 for (r, index, lat, on) in timeline if r["flags"] & SLIP_ON_CUT)
    forced = sum(1 for (r, index, lat, on) in timeline if r["flags"] & SLIP_FORCED)
    called = sum(1 for (r, index, lat, on) in timeline if r["flags"] & CADENCE_CUT)
    if on_cut or forced or made or called:
        print("  cadence slips placed: %d on a cut, %d forced, %d covered by a made picture; %d picture(s) called a cut by their detector"
              % (on_cut, forced, len(made), called))
    print("  Sync offset (clock when Present returns, less the picture's time), ms : " + stats(sync))
    print("  on the screen (its refresh, less the picture's time), ms             : " + stats(onscreen))
    if latency:
        counts = {}
        for l in latency:
            counts[l] = counts.get(l, 0) + 1
        print("  refreshes between the Present call and the screen                   : "
              + ", ".join("%d: %d" % (k, v) for k, v in sorted(counts.items())))
    print("  from the Present call to the screen, ms                              : " + stats(wait))
    print("  Present called this long after a refresh, ms                         : " + stats(phase))
    # Against where the schedule puts the call: a third of a refresh after a blank, 15 ms at most
    # (CPresentSchedule::kCallPhase), for the pictures the GPU was done with by then.
    ideal = min(period * ms / 3.0, 15.0)
    late = [p - ideal for r, p in zip(presented, phase)
            if r["flags"] & SCHEDULED and r["tickGpuDone"] and (r["tickPresentCall"] - r["tickGpuDone"]) * ms > 1.0]
    if late:
        print("  and past the moment chosen for it, the GPU done, ms                  : " + stats(late)
              + ", over 2 ms: %d of %d" % (sum(1 for v in late if v > 2.0), len(late)))
    if unknown:
        print("  presented and never seen on the screen: %d" % unknown)
    print("  sample taken this long before its time, ms                           : " + stats(lead))
    print("  drawing, ms                                                          : " + stats(draw))
    if vwait:
        print("  waiting for the vertical blank, ms                                   : " + stats(vwait))
    print("  inside Present, ms                                                   : " + stats(block))

    if max_rows:
        print("\n      t(s)   sync  screen  refreshes  after-vblank  in-Present  queue  flags")
        stride = max(1, len(timeline) // max_rows)
        for i in range(0, len(timeline), stride):
            r, index, lat, on = timeline[i]
            at = refresh_at(r["tickPresentCall"])
            print("  %8.2f %+6.1f %7s %10s %13.1f %11.1f %6d  %s" % (
                (r["tickPresentCall"] - presented[0]["tickPresentCall"]) / qpf,
                (r["rtClockAtReturn"] - r["rtStart"]) / 10000.0,
                "%+.1f" % on if on is not None else "?",
                "%d" % lat if lat is not None else "?",
                (at - math.floor(at)) * period * ms,
                (r["tickPresentReturn"] - r["tickPresentCall"]) * ms,
                r["last1"] - r["count1"], r["flags"]))
    if plot:
        text_plot(timeline, presented, qpf)
    print()


def modes(rows, qpf):
    """The pictures by how the system put them on the screen, and each time that changed."""
    names = ((COMPOSED, "composed with the desktop"), (OVERLAY, "on a plane of its own"), (DIRECT_FLIP, "flipped"))
    counts, changes, last = {}, [], None
    for r in rows:
        mode = next((n for f, n in names if r["flags"] & f), "not said")
        counts[mode] = counts.get(mode, 0) + 1
        if last is not None and mode != last:
            changes.append("%.1f s %s" % ((r["tickPresentCall"] - rows[0]["tickPresentCall"]) / qpf, mode))
        last = mode
    text = ", ".join("%s %d" % (m, c) for m, c in sorted(counts.items(), key=lambda v: -v[1]))
    if changes:
        text += "; %d change(s): " % len(changes) + ", ".join(changes[:8]) + (" ..." if len(changes) > 8 else "")
    return text


def expected_step(frame_ms, period_ms):
    """Refreshes a frame lasts, when that is a whole number; 0 when it is not."""
    if not period_ms:
        return 0
    ratio = frame_ms / period_ms
    whole = round(ratio)
    return int(whole) if whole >= 1 and abs(ratio - whole) < 0.02 else 0


def text_plot(timeline, presented, qpf):
    """The on-screen offset over time, a column a second, for a terminal."""
    buckets = {}
    for r, index, lat, on in timeline:
        if on is None:
            continue
        s = int((r["tickPresentCall"] - presented[0]["tickPresentCall"]) / qpf)
        buckets.setdefault(s, []).append(on)
    if not buckets:
        return
    print("\n  on the screen, ms, second by second (lowest .. highest):")
    for s in sorted(buckets):
        v = buckets[s]
        print("  %4d s  %+7.1f .. %+7.1f" % (s, min(v), max(v)))


def dlss_timeline(qpf, stretches):
    """What the DLSS passes did, stretch by stretch: a line for what was said, a line
    for the pictures under it. A session that stops by itself shows as pictures that
    DLSS no longer ran on under a note that still asks for it."""
    first = None
    total = on_nr = on_sr = 0
    for notes, rows in stretches:
        for note in notes:
            print("  # " + note)
        ticks = [r["tickPresentCall"] or r["tickDrawn"] for r in rows]
        if first is None:
            first = ticks[0]
        nr = sum(1 for r in rows if r["flags"] & DLSS_NR)
        flow = sum(1 for r in rows if r["flags"] & NR_FLOW)
        detector = sum(1 for r in rows if r["flags"] & NR_DETECTOR)
        vectors = sum(1 for r in rows if r["flags"] & NR_VECTORS)
        sr = sum(1 for r in rows if r["flags"] & DLSS_SR)
        vp = sum(1 for r in rows if r["flags"] & VP_AFTER_NR)
        lost = sum(1 for r in rows if r["flags"] & (NOT_PRESENTED | DROPPED | SKIPPED))
        gaps = [(b - a) * 1000.0 / qpf for a, b in zip(ticks, ticks[1:])]
        total += len(rows)
        on_nr += nr
        on_sr += sr
        print("  %7.1f s to %7.1f s, film at %8.1f s: %5d picture(s), NR on %5d (flow %d, detector %d, vectors %d), "
              "SR on %5d, enlarged by the processor %5d, not shown %d, longest wait %.0f ms" % (
                  (ticks[0] - first) / qpf, (ticks[-1] - first) / qpf, rows[0]["rtStart"] / 1e7,
                  len(rows), nr, flow, detector, vectors, sr, vp, lost, max(gaps) if gaps else 0.0))
        draws = sorted((r["tickDrawn"] - r["tickSample"]) * 1000.0 / qpf for r in rows if not r["flags"] & SKIPPED) or [0.0]
        line = "            drawing %.1f ms (median), %.1f at most" % (draws[len(draws) // 2], draws[-1])
        # Since the two devices wait for each other on the GPU, the render thread waits
        # only for the network of the picture before (nrWaitUs), and nrGpuUs is the
        # network's own time on its queue. A trace from before that holds the render
        # thread's waits for the input and for the GPU in the first and the last.
        timed = [r for r in rows if r["flags"] & DLSS_NR and r["nrGpuUs"]]
        if timed:
            def median(key):
                return sorted(r[key] for r in timed)[len(timed) // 2] / 1000.0
            line += "; of which DLSS 5 NR waited %.1f ms for the picture before, recorded for %.1f, and ran %.1f on the GPU" % (
                median("nrWaitUs"), median("nrRecordUs"), median("nrGpuUs"))
        print(line)
    print("%d picture(s) in %d stretch(es): DLSS 5 NR ran on %d, DLSS SR on %d" % (total, len(stretches), on_nr, on_sr))


def cut_measures(row):
    return {k: row[k] / CUT_UNITS[k] for k in CUT_UNITS}


def closeness(row):
    m = cut_measures(row)
    light = min(m["cutHist"] / LIGHT_HIST, m["cutRatio"] / LIGHT_RATIO)
    picture = min(m["cutRatio"] / RATIO, (1.0 - m["cutCorr"]) / (1.0 - CORR))
    return min(m["cutHist"] / HIST, m["cutResid"] / RESID, max(light, picture))


def cut_report(stretches, near):
    """The cuts DLSS SR's detector called, and what came closest otherwise."""
    measured = cuts = 0
    others = []
    for notes, rows in stretches:
        for r in rows:
            if r["cutHist"] < 0:
                continue
            measured += 1
            m = cut_measures(r)
            text = "%9.3f s  picture %6d  correlation %5.2f  histogram %.3f  ratio x%.1f  residual %.5f" % (
                r["rtStart"] / 1e7, r["n"], m["cutCorr"], m["cutHist"], m["cutRatio"], m["cutResid"])
            if r["flags"] & SCENE_CUT:
                cuts += 1
                print("  cut   " + text)
            else:
                others.append((closeness(r), text))
    if not measured:
        print("no cut measures in this trace: DLSS SR did not run, or the trace is older than them")
        return 1
    others.sort(reverse=True)
    print("%d picture(s) measured, %d called a cut. Closest otherwise:" % (measured, cuts))
    for c, text in others[:near]:
        print("  %.2f  %s" % (c, text))
    return 0


def peak_report(stretches, floor):
    """How the measured peak the HDR curve is given followed each scene cut."""
    measured = 0
    for notes, rows in stretches:
        rows = [r for r in rows if r["hdrPeak"] >= 0]
        if len(rows) < 2:
            continue
        measured += len(rows)
        frame = (rows[-1]["rtStart"] - rows[0]["rtStart"]) / max(len(rows) - 1, 1)
        three = max(int(round(3e7 / frame)), 1) if frame > 0 else 72
        cuts = [i for i, r in enumerate(rows) if r["flags"] & CADENCE_CUT]
        restarts = [i for i in range(1, len(rows)) if rows[i]["hdrFrames"] < rows[i - 1]["hdrFrames"]]
        print("%d pictures measured, %d cuts found by the cadence detector, %d window restarts" % (
            len(rows), len(cuts), len(restarts)))
        print("  %9s  %7s  %7s  %7s  %9s  %s" % ("time", "before", "scene", "peak", "settles", "restart"))
        settles = []
        for c, i in enumerate(cuts):
            end = cuts[c + 1] if c + 1 < len(cuts) else len(rows)
            scene = rows[i:min(end, i + three)]
            if len(scene) < 6:
                continue
            target = max(sum(r["hdrPeak"] for r in scene) / len(scene), floor)
            before = rows[i - 1]["hdrUsed"] if i > 0 else -1
            settle = None
            for k in range(len(scene)):
                if all(abs(r["hdrUsed"] - target) <= 0.10 * target for r in scene[k:]):
                    settle = k
                    break
            restart = [j - i for j in restarts if i - 1 <= j <= i + 3]
            settles.append((abs(before - target) > 0.10 * target, settle))
            print("  %8.2fs  %7d  %7d  %7d  %9s  %s" % (
                rows[i]["rtStart"] / 1e7, before, target, rows[i]["hdrUsed"],
                "never" if settle is None else "%d" % settle,
                ("at +%d" % restart[0]) if restart else "-"))
        stray = [j for j in restarts if not any(i - 1 <= j <= i + 3 for i in cuts)]
        moved = [s for m, s in settles if m]
        if moved:
            done = sorted(s for s in moved if s is not None)
            print("  cuts where the peak had to move by more than 10 %%: %d; settled in a median of %s pictures, "
                  "%d never within the scene's first three seconds" % (
                      len(moved), done[len(done) // 2] if done else "-", len(moved) - len(done)))
        print("  window restarts on no cut: %d%s" % (len(stray), (" (at %s)" % ", ".join(
            "%.2fs" % (rows[j]["rtStart"] / 1e7) for j in stray[:10])) if stray else ""))
    if not measured:
        print("no HDR peak measurement in this trace: no measured peak was in use, or the trace is older than it")
        return 1
    return 0


def main():
    args = sys.argv[1:]
    skip, max_rows, plot = 3.0, 0, False
    if "--peak" in args:
        args.remove("--peak")
        floor = 640
        if "--floor" in args:
            at = args.index("--floor")
            floor = int(args[at + 1])
            del args[at:at + 2]
        if len(args) != 1:
            print(__doc__)
            return 2
        qpf, stretches = read(args[0])
        if not stretches:
            print("no picture in " + args[0])
            return 1
        return peak_report(stretches, floor)
    if "--cuts" in args:
        args.remove("--cuts")
        near = 10
        if "--near" in args:
            at = args.index("--near")
            near = int(args[at + 1])
            del args[at:at + 2]
        if len(args) != 1:
            print(__doc__)
            return 2
        qpf, stretches = read(args[0])
        if not stretches:
            print("no picture in " + args[0])
            return 1
        return cut_report(stretches, near)
    if "--dlss" in args:
        args.remove("--dlss")
        if len(args) != 1:
            print(__doc__)
            return 2
        qpf, stretches = read(args[0])
        if not stretches:
            print("no picture in " + args[0])
            return 1
        dlss_timeline(qpf, stretches)
        return 0
    if "--skip" in args:
        at = args.index("--skip")
        skip = float(args[at + 1])
        del args[at:at + 2]
    if "--rows" in args:
        at = args.index("--rows")
        max_rows = int(args[at + 1])
        del args[at:at + 2]
    if "--plot" in args:
        plot = True
        args.remove("--plot")
    if len(args) != 1:
        print(__doc__)
        return 2
    qpf, stretches = read(args[0])
    if not stretches:
        print("no picture in " + args[0])
        return 1
    for i, (notes, rows) in enumerate(stretches):
        print("stretch %d of %d, %d line(s)" % (i + 1, len(stretches), len(rows)))
        report(qpf, notes, rows, skip, max_rows, plot)
    return 0


sys.exit(main())
