# Composed-renderer frame pacing — 2026-12-10 re-measurement (#16)

Auditable artefact for issue #16. It re-runs the committed pacing harness on
commit `4782ca0` (branch `gc/docs-reconcile`) and keeps the raw output in the
repository, closing the "perf evidence is missing" gap: the earlier table in
`docs/render-performance.md` cited `runtime/evidence/perf-20261210T171236Z/`,
which lived in a lane worktree and no longer exists anywhere.

This document is evidence of a headless nested-compositor measurement, **not** a
60 fps claim for a live Plasma session (no real GPU, no scanout, no real
wallpaper containment).

## Command, host, and load

```bash
# run 1 — full suite (three configurations), default --warmup 3 --duration 30
runtime/measure-paced-frames.sh

# run 2 — repeat of the single-output configuration on an already-busy host
runtime/measure-paced-frames.sh --only 1x1280x800 --no-build
```

Both runs were executed from the worktree root, unmodified, exactly as above.
The harness re-execs under `dbus-run-session`, builds into
`runtime/measure-build`, starts a private `kwin_wayland --virtual`, and tears
down only its own process groups.

| Item | Value |
|---|---|
| Commit | `4782ca0` |
| Host kernel | `Linux 7.3.8-1-cachyos x86_64` |
| CPU threads | 12 |
| Plasma / KWin | 6.8.4 / 6.8.4 |
| Qt | 6.12.1 |
| Outputs | `kwin_wayland --virtual`, dpr 1, private socket per run |
| Load average, run 1 | `4.62 4.64 5.44` before, `4.58 5.73 5.83` after |
| Load average, run 2 | `8.87 6.70 6.17` before, `8.64 7.44 6.50` after |

Load is reported because this host was busy: a `ctest` run overlapped the
beginning of run 1, and run 2 was started deliberately at ~2× that load to see
whether the single-output number is load-sensitive. It is.

Method (unchanged from `docs/render-performance.md`): intervals are
`QQuickWindow::frameSwapped` deltas from `runtime/frameprobe.cpp` over the real
`ComposedRenderer.qml`, 3 s warm-up discarded, 30 s window, p50/p95/p99/max by
nearest rank, `>20 ms` counted. Fixture `runtime/fixtures/scene-69.json` — the
real captured 81-object scene (69 stars, 3 clouds, 9 central masses), scaled to
each configuration's World.

## Results — run 1 (full suite, load ≈ 4.6)

| Configuration | Variant | objects | p50 (ms) | p95 (ms) | p99 (ms) | max (ms) | >20 ms | frames | quality |
|---|---|---|---|---|---|---|---|---|---|
| 1 × 1280×800 | real scene, q0 | 81 | 16.67 | **17.21** | 17.68 | 20.44 | 2 | 1799 | 0 |
| 1 × 1280×800 | 4×, q0 | 324 | 17.24 | 60.62 | 78.52 | 115.09 | 370 | 1230 | 0 |
| 1 × 1280×800 | 4×, auto | 324 | 16.67 | 18.36 | 19.21 | 37.87 | 8 | 1794 | 0 (trace `[0]`) |
| 2 × 1280×800 | real scene, q0 | 81 | 16.68 | **18.10** | 19.74 | 31.30 | 32 | 3599 | 0 |
| 2 × 1280×800 | 4×, q0 | 324 | 16.90 | 20.78 | 23.45 | 32.82 | 328 | 3547 | 0 |
| 1 × 2560×1600 | real scene, q0 | 81 | 16.81 | **18.59** | 21.07 | 36.49 | 29 | 1768 | 0 |
| 1 × 2560×1600 | 4×, q0 | 324 | 30.24 | 37.76 | 40.15 | 44.53 | 769 | 1065 | 0 |

## Results — run 2 (single output repeated, load ≈ 8.9)

| Configuration | Variant | objects | p50 (ms) | p95 (ms) | p99 (ms) | max (ms) | >20 ms | frames | quality |
|---|---|---|---|---|---|---|---|---|---|
| 1 × 1280×800 | real scene, q0 | 81 | 16.71 | **21.66** | 30.69 | 50.62 | 136 | 1717 | 0 |
| 1 × 1280×800 | 4×, q0 | 324 | 16.88 | 28.39 | 50.41 | 73.72 | 204 | 1621 | 0 |
| 1 × 1280×800 | 4×, auto | 324 | 16.66 | 18.01 | 19.07 | 26.18 | 5 | 1776 | 2 (trace `[0,2]`) |

## What the numbers say

- **Real-scene single output (the headline config)** is p95 **17.21 ms**
  (≈58 fps by p95) on a moderately loaded host, and p95 **21.66 ms** with the
  load average near 9. Both are below the 25 ms "busy host" line; the second
  shows the measurement is host-sensitive, not a fixed property of the
  renderer. Neither is a live-session claim.
- **Two outputs** p95 18.10 ms; **2560×1600 logical** p95 18.59 ms — both still
  under the 19 ms `FrameMeter` degrade threshold on the quiet run.
- **4× forced load is unstable across runs and hosts**: p95 18.53 ms on
  `9caf526` (earlier lane), 60.62 ms in run 1, 28.39 ms in run 2. Run 1's
  1230 frames in 30 s (mean 24.4 ms) is a genuine stall episode, not a
  percentile artefact. This is reported as-is: the 4× scene is not proven to
  hold ~60 Hz on any host, and the variance shows the probe measures the host
  as much as the renderer at that load.
- **Fallback engaged** in both runs: run 1's auto trace stayed at `[0]` (no
  threshold breach), run 2's degraded to level 2 (`[0,2]`) and settled at p95
  18.01 ms. It is reactive hysteresis, as documented.
- **Shipped cadence is not 60 Hz.** The wallpaper's layers repaint on the ~30 Hz
  publish tick; the probe force-drives one full composition repaint per
  presented frame (`driveFrames`). So these numbers bound renderer cost and
  prove ~60 Hz *frame pacing* is achievable, not that visible motion updates at
  60 Hz. Issue #16's "60 fps" wording is addressed in `docs/render-performance.md`.

Comparison with the earlier (now unverifiable) lane table on `9caf526`:
single-output p95 17.24 ms then vs 17.21 ms now — consistent; two-output 18.61
vs 18.10 ms; 2560×1600 17.69 vs 18.59 ms. The `9caf526` row's raw per-frame
data no longer exists, so it is quoted only as context.

## Raw data in this repository

Everything below is committed (not git-ignored):

```
docs/perf/raw/perf-20261210T175022Z/summary.txt          # run 1 table (harness-generated)
docs/perf/raw/perf-20261210T175022Z/results.jsonl        # one RESULT JSON line per run
docs/perf/raw/perf-20261210T175022Z/intervals/*.txt      # per-frame presented intervals (ms), one per line
docs/perf/raw/perf-20261210T175022Z/driver.log           # full harness stdout for run 1
docs/perf/raw/perf-20261210T175831Z/summary.txt          # run 2 table
docs/perf/raw/perf-20261210T175831Z/results.jsonl
docs/perf/raw/perf-20261210T175831Z/intervals/*.txt
docs/perf/raw/perf-20261210T175831Z/driver.log
```

`results.jsonl` is the authoritative aggregate (the table above is generated
from it); `intervals/*.txt` lets any percentile be recomputed independently,
e.g.:

```bash
python3 - <<'PY'
import statistics
v=sorted(float(x) for x in open('docs/perf/raw/perf-20261210T175022Z/intervals/1x1280x800-baseline-view0.txt'))
print(len(v), statistics.median(v), v[int(0.95*(len(v)-1))])
PY
```
