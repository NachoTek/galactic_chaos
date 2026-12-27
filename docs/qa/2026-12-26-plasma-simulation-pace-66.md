# Installed Plasma simulation pace diagnosis (#66)

Tested implementation commit
`e7bb9d67037e48f27bcc0ec5616a42ed63405a6c`
(`fix/66-plasma-simulation-pace`; the next documentation commit records this
report). The previous inherited pace check on
`039fa997cd065272ff6d8cc75f65271ae152497b` failed only its speed assertion
(run `20261226T221347Z`, 61 passed / 1 failed): the real settings page changed
WorldService `speed` from 4x to 20x while the published `elapsedUsec` pace
barely moved.

## Diagnosis

The fixed 1/120 s World step is CPU-bound on the dense reference workload.
The inherited harness sampled published `elapsedUsec` once for ~2 s at each
speed, so it could not distinguish a pacing change from live step throughput,
publication lag or sampling noise.

This revision measures causality directly. Off-by-default debug category
`galacticchaos.pacing.advance` instruments `SimulationHost::advanceTo` with
Linux `CLOCK_MONOTONIC` wall time, `CLOCK_THREAD_CPUTIME_ID` simulation-thread
CPU, steps taken and simulated backlog discarded by the existing 0.25 s
bounded catch-up. The world/publication traces, pace monitor and window
endpoints use the same `CLOCK_MONOTONIC` timeline. Production pacing, fixed
steps, bounded catch-up and World1 wire semantics are unchanged.

Final matrix measurements on the same compiled tree, seed `24301`, survey,
one/two 1920x1080 virtual outputs, persisted 4x warmup then real
`configGeneral.qml` 20x, repeated 2 s windows:

| Workload / outputs | Density | Requested | Live World pace (sim-s/wall-s) | Published pace | Pub/live aggregate | Simulation-thread cores | Measured step CPU (us) | Capacity (sim-s/wall-s) | Discarded backlog (sim-s) | Process cores | Pub rate Hz | Max pub commit lag (sim-s) |
| --- | ---: | ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| baseline / 1x1080p | 0 | 4x | 4.001 (3.999-4.004) | 4.011 | 1.003 | 0.0012 | 2.49 | 3348.7 | 0.0 | 0.020 | 27.52 | 0.0 |
| baseline / 1x1080p | 0 | 20x | 20.002 (20.001-20.005) | 20.005 | 1.000 | 0.0024 | 1.00 | 8358.2 | 0.0 | 0.022 | 27.86 | 0.0 |
| baseline / 2x1080p | 0 | 4x | 4.000 (4.000-4.001) | 4.001 | 1.000 | 0.0021 | 4.45 | 1873.5 | 0.0 | 0.031 | 27.68 | 0.0 |
| baseline / 2x1080p | 0 | 20x | 20.000 (19.997-20.003) | 20.026 | 1.001 | 0.0048 | 2.01 | 4148.7 | 0.0 | 0.034 | 27.53 | 0.0 |
| dense / 1x1080p | 1200 | 4x | 3.570 (3.223-3.750) | 3.557 | 0.996 | 0.930 | 2169.8 | 3.841 | 2.42 | 1.894 | 2.653 | 1.492 |
| dense / 1x1080p | 1200 | 20x | 2.407 (2.276-2.486) | 2.453 | 1.019 | 0.936 | 3239.4 | 2.573 | 105.32 | 1.848 | 2.653 | 1.000 |
| dense / 2x1080p | 1200 | 4x | 1.276 (1.260-1.288) | 1.319 | 1.033 | 0.932 | 6085.4 | 1.369 | 16.39 | 1.850 | 1.326 | 1.000 |
| dense / 2x1080p | 1200 | 20x | 1.057 (1.015-1.125) | 1.140 | 1.078 | 0.933 | 7353.1 | 1.133 | 113.25 | 1.878 | 1.327 | 0.967 |

Interpretation:

- Sparse baseline is not capacity-limited (simulation thread uses ≤0.005
  core); live pace tracks 4x and 20x within 0.02 % with a 4.9996 ratio at both
  topologies, and publication tracks it (aggregate ratios 1.000-1.003).
- Dense is simulation-thread capacity-limited: the advance thread spends
  0.93 core stepping, the measured step cost gives a single-core capacity of
  2.57 sim-s/s (1 output) and 1.13 sim-s/s (2 outputs) at 20x, close to the
  measured live 2.407 and 1.057 sim-s/s. The paced target is far above that
  capacity (20x = 20 sim-s/s), and the bounded catch-up drops 105.3 and
  113.2 simulated seconds of excess backlog instead of replaying it.
- Aggregate process CPU is ~1.85-1.89 cores because encoder/D-Bus threads are
  busy; it is recorded but is **not** used as capacity proof. Capacity is
  established by the simulation thread's measured advance cost/utilisation
  plus bounded live progress and publication tracking.
- Publication lag/cadence is a smaller secondary effect, not the cause of the
  flat reading: dense commits arrive at ~1.3-2.7 Hz with at most ~1.5 sim-s
  commit lag, yet published progress still tracks live World (aggregate
  ratios 0.996-1.078 across repeated windows). The inherited one-window
  sampling method also conflated capture lag with pace.
- Dense workload evolution matters when interpreting sequential 4x→20x
  windows: the step cost and capacity change as the survey advances
  (per-window dense-1 step CPU 2.08-2.39 ms at 4x versus 3.13-3.43 ms at 20x;
  nested audit run step CPU 5.21 ms → 3.25 ms). Sequential windows are not
  identical World states, so a dense 20x/4x ratio can be below or above 1
  (final matrix 0.674 and 0.829; nested audit 1.594) while the simulation
  thread stays saturated. The criterion therefore treats dense as
  capacity-limited unless the 20x reading actually reaches ≥85% of the 20x
  target, and requires only bounded non-collapse (≥0.5x) on the dense branch.

Earlier prose in this report was wrong in two places and is corrected here:
dense-1 4x was not below 3.6 sim-s/s (the previous run measured 3.777, and
the final run 3.570 while dense-2 was 1.276), and step CPU is no longer
"unmeasured" — it is directly measured from `advanceTo` thread CPU. The old
nested gate `a < 3.6` rejected the recorded 3.777→2.553 dense-1 data even
though the matrix accepted it; both lanes now share one classifier driven by
the 20x target fraction, measured simulation capacity, bounded progress and
publication tracking.

## Implementation

- `org.nachotek.GalacticChaos.World1` retains the additive read-only
  diagnostics `worldTick` and `worldElapsedUsec` (live World progress,
  independent of published `tick`/`elapsedUsec`). Frozen v1 methods, signals
  and semantics are unchanged.
- Optional debug categories `galacticchaos.pacing.world` (~100 ms live and
  published sample), `galacticchaos.pacing.publication` (each commit time and
  live World progress) and `galacticchaos.pacing.advance` (per `advanceTo`
  monotonic timestamp, thread CPU, steps, discarded simulated backlog, world
  progress and per-call fields) are off by default and mutate no state.
  `world`/`publication` traces now log `CLOCK_MONOTONIC` nanoseconds.
- `runtime/plasma_pace_monitor.py` samples process CPU from `/proc/<pid>/stat`
  (which includes exited threads) and public `Properties.GetAll` on explicit
  `CLOCK_MONOTONIC`.
- `runtime/plasma_pace_analysis.py` is the shared analyzer/classifier used by
  both `runtime/analyze-plasma-pace.py` (matrix) and
  `runtime/nested-plasma-check.sh` (nested lane). It rejects missing or
  malformed proof, requires finite equal-duration ordered non-overlapping
  windows bracketed by the traces, interpolates cumulative traces at the
  exact window endpoints for progress, CPU and publication rate, and applies
  the criteria below.
- `runtime/measure-plasma-pace.sh` validates case inventories
  (empty/empty-entry/duplicate/unrecognised rejected), refuses unsafe or
  non-empty reused evidence directories and never deletes a caller-provided
  case directory. Its scoped teardown excludes the BASHPID command-substitution
  scanner, harness ancestors and the private session daemon, always writes
  `teardown.txt` with explicit process/socket PASS/FAIL and a final RESULT,
  propagates teardown failure to the exit status, and the outer runner rejects
  missing/incomplete/failed proof and aborts further cases if cleanup fails
  (preserving the private root). `runtime/nested-plasma-check.sh` applies the
  same scanner exclusion and uses the shared analyzer.
- `runtime/plasma-pace-negative-control.py` provides repeatable synthetic
  controls on the same monotonic timeline: a flat/slow dense run with high
  process CPU (2.0 cores) but 0.10 simulation-thread core fails; the former
  nested 0.01→0.01 pass fails; a publication-stalled baseline fails; missing
  advance proof is rejected; and a saturated dense positive control passes.

## Final matrix, negative control, CTest and audit

- Full matrix: `runtime/evidence/pace-20261226T234354Z-b14iW8/` —
  `matrix.tsv`, `host.txt`, per-case `meta.json`, `analysis.json`/`.txt`,
  `windows.tsv`, `monitor.jsonl`, `service.log`, `teardown.txt`.
  All 4 cases PASS, all four teardown proofs PASS (no private processes,
  socket released).
- Negative control: `.verification/final-negative-control-e7bb9d6.log` —
  all three negative controls rejected, missing-proof control rejected,
  positive saturated dense control passed.
- Native CTest: `.verification/final-ctest-e7bb9d6.log` — 47/47 passed
  (42.93 s).
- Full `verify.py audit --project .`: `.verification/final-audit-e7bb9d6.log`
  — AUDIT PASSED 10/11 passed, 0 skipped (the non-required
  `viewer-seed-roundtrip` remains the known inherited diagnostic defect; no
  new failure). Nested Plasma dual-1080p lane evidence
  `runtime/evidence/20261226T234808Z/summary.txt`: PASS 63/63, live World
  1.475→2.352, published 1.656→1.866, simulation-thread cores 0.922→0.916,
  step CPU 5213→3249 us, capacity 1.598→2.565 sim-s/s, teardown 101 s.
- `verify.py validate-report --project .`:
  `.verification/final-validate-report-e7bb9d6.log` — VALID on commit
  `e7bb9d67`.

## Proposed #64 gating criterion

Treat the sparse baseline as the speed-scaling gate and the dense scene as a
capacity-limited workload (do not require >2x on dense while its simulation
thread is saturated):

1. **Settings seam (all workloads/outputs):** real installed
   `configGeneral.qml` changes the live service `speed` from persisted 4x
   startup to 20x; every equal measurement window reports requested speed
   within 0.05x; public `worldTick`/`worldElapsedUsec` diagnostics are
   coherent with `elapsed = tick / 120` and live progress never lags published
   progress.
2. **Baseline workload (`--density 0`, one and two 1080p outputs):** live World
   pace matches 4x and 20x within ±20%, 20x/4x is ≥2x (measured 4.9996), and
   aggregate published progress is ≥75% of live World progress (measured
   ≥0.996). Advance trace/fixed-step progression must be finite and coherent.
3. **Dense workload (`--density 1200`, one and two 1080p outputs):** if the
   measured 20x live pace reaches ≥85% of the requested 20x target, require
   the same >2x scaling as baseline. Otherwise require causal capacity
   evidence from the simulation thread itself: mean simulation-thread core
   utilisation ≥0.75 and measured `advanceTo` step cost/capacity below the
   requested 20x target; live 4x and 20x pace ≥0.2 sim-s/s; 20x pace ≥0.5×
   the 4x pace (no collapse; dense World evolution observed 0.674-1.594
   across runs); aggregate published progress ≥75% of live progress
   (measured ≥0.793); coherent advance trace/fixed-step progression. Record
   world elapsed ticks/times, step CPU/capacity, discarded backlog,
   publication rate and lag alongside the result. Aggregate process CPU alone
   must never establish capacity.
4. **Shared nested/matrix rule:** the nested dual-1080p dense lane and the
   pace matrix run the same classifier; the inherited >2x assertion is
   replaced on the dense nested lane, while the sparse matrix and
   `worldservice-speed` keep the >2x speed-control contract. Rendered cadence
   stays under #42 and is not conflated with simulation pace.

## Reproduce and evidence

```sh
# full staged matrix (4 cases; ~2.5 min)
bash runtime/measure-plasma-pace.sh

# single case / custom windows
bash runtime/measure-plasma-pace.sh --cases dense-2 --window-seconds 2 --windows 3

# repeatable negative controls
python3 runtime/plasma-pace-negative-control.py

# full native CTest (47 tests)
ctest --test-dir runtime/build --output-on-failure --timeout 300

# staged dual-1080p nested verification (shared pace classifier)
bash runtime/verify-outcomes.sh nested 2

# full audit and report validation
python3 ~/repos/home-repo/verification/scripts/verify.py audit --project .
python3 ~/repos/home-repo/verification/scripts/verify.py validate-report --project .
```

Evidence binding (SHA-256 of retained final artifacts on tested implementation
commit `e7bb9d67037e48f27bcc0ec5616a42ed63405a6c`):

| Artifact | SHA-256 |
| --- | --- |
| `runtime/evidence/pace-20261226T234354Z-b14iW8/matrix.tsv` | `cc92e0e365bcb7015680bfeac0fd928dcb26f395bfd27f58a483099a129d0ce5` |
| `runtime/evidence/pace-20261226T234354Z-b14iW8/baseline-1/analysis.json` | `252b06a01c87c40632e7572fd64d50fa5fe70205ae8cb68a17dd7447eb00189e` |
| `runtime/evidence/pace-20261226T234354Z-b14iW8/baseline-2/analysis.json` | `5114ee11c53c3953e0044505b0515f79d0364da6b1c8b9c1e157d15dfe18b1c3` |
| `runtime/evidence/pace-20261226T234354Z-b14iW8/dense-1/analysis.json` | `5551b0941c0a3f880b71adff304ef058c6921a9692ef5108735dadcb54af79c4` |
| `runtime/evidence/pace-20261226T234354Z-b14iW8/dense-2/analysis.json` | `76a644437155a67b8d0f4483c00b8466a1d730e212303a31e981143cd235fee2` |
| `.verification/final-matrix-e7bb9d6.log` | `4280c761fea0d458b3abe8c99951b343a97e6feea4dda000f66747a40dc7181f` |
| `.verification/final-negative-control-e7bb9d6.log` | `c829dda9a4f7a93449b0c952467a675e75a7f755b2664245acc6618901dcfe21` |
| `.verification/final-ctest-e7bb9d6.log` | `a6de256fff2115852b47b574000842f580b21cfd16a05717f8404cd653ba1edc` |
| `runtime/evidence/20261226T234808Z/summary.txt` | `752aa3424ff4e60c65747257a49ffff5fd29cfe8555d72fb041c8e645d270c82` |
| `runtime/evidence/20261226T234808Z/pace/analysis.json` | `cea6498ce8a93749df8f1ddba26661aaed36dbc52cb0b1f50ba40fae83864a16` |
| `.verification/final-audit-e7bb9d6.log` | `1230fa710da469315071af81ad1f9a2f73e3b5855cd95a655518b921657de459` |
| `.verification/final-validate-report-e7bb9d6.log` | `b85420fa2b7d021e8a6cc5f4e3c20ddd1f224ebd8833e43dc290c081fa5072c2` |
| `.verification/reports/report-20261226T234949Z-e7bb9d67.json` | `0bf0fd11c02c00e28d287dceb38c6a777d7d1897a6166f2b2d54c35dcb75a6b3` |

Raw runs stay git-ignored under `.verification/` and `runtime/evidence/`.
The earlier inherited failure remains at
`runtime/evidence/20261226T221347Z/summary.txt` (61/62; published pace
1.47→1.48).

## Limits

Virtual Wayland outputs measure installed simulation/publication behavior, not
physical scanout; dense capacity and evolution are host/workload-specific.
Dense sequential 4x/20x windows are not identical World states. Raising dense
20x would require reducing per-step cost or parallel stepping, which is outside
this measurement fix; the fixed 1/120 s step, bounded 0.25 s stall clamp and
World1 v1 compatibility are preserved.
