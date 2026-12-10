# #28 — density-invariant arc length: measurement and fix

Worktree `gc-wt-pacing`, branch `gc/pacing`, based on `ce9b1d7`.
Probe: `tests/core/test_dust_pacing.cpp` (CTest target `core-dust-pacing`).
Shipped defaults, five seeds `{0x5EED, 104729, 20261210, 8675309, 424242}`,
topologies one/two/three 1920×1080 outputs and one 640×480 output.

## Root cause

Two dust sinks exist, and only one is proportional to the budget:

* **Star formation** (`World::tryFormStar`, `world.cpp`) spends the absolute
  `starFormationDustCost` (50 units, last star lighter) per attempt, and the
  attempt is a per-step probability `dt / starFormationMeanIntervalSeconds`
  (85 s) — a **global, absolute rate** independent of how much dust was seeded.
* **Galaxy condensation** (`World::spawnGalaxyFromNebula`) spends the absolute
  `galaxyFormationDustCost` (40 units) per nebula, but it is gated by the same
  global attempt rate and the number of eligible nebulae scales with area, so
  its total is roughly area-proportional.

The dust budget, however, is `coveredArea × dustPerLogicalPixelSquared`
(`World::placeNebulae`). Budget ∝ area and consumption ≈ constant ⇒ drain time
∝ area. That is the #28 bug: the display area set the arc.

Fix: normalize the **consumption rate** with the budget. The attempt interval is
scaled by `starFormationReferenceArea / coveredArea` (`DustConfig::
starFormationReferenceArea`, reference = the two-output default, 2×1920×1080).
The budget, `endgameDustFraction`, the collapse trigger and the watchdog are
untouched. The two-output default is the reference, so its numbers are
byte-identical before and after.

## Before (absolute consumption)

| layout | initial dust | mean end (s) | min–max (s) | bias vs 2× |
| --- | --- | --- | --- | --- |
| 1×1920×1080 | 1037 | 1841.9 | 1474.3–2052.1 | **50.5 %** |
| 2×1920×1080 (default) | 2074 | 3723.6 | 2636.4–4313.0 | — |
| 3×1920×1080 | 3110 | 5406.0 | 4250.4–5970.7 | **45.2 %** |
| 640×480 | 154 | 342.8 | 172.7–460.0 | — |

Per-run end times (s), seed order:

* 1×: 1706.5, 2020.6, 1474.3, 1956.3, 2052.1
* 2×: 3625.4, 4257.8, 2636.4, 3785.5, 4313.0
* 3×: 5392.0, 5970.7, 4250.4, 5505.9, 5911.0
* 640×480: 248.6, 427.0, 460.0, 172.7, 405.5

All runs ended `endCause = dust`.

## After (rate normalized to the budget)

| layout | initial dust | mean end (s) | min–max (s) | bias vs 2× |
| --- | --- | --- | --- | --- |
| 1×1920×1080 | 1037 | 3542.9 | 2797.2–4498.8 | **4.9 %** |
| 2×1920×1080 (default) | 2074 | 3723.6 | 2636.4–4313.0 | — |
| 3×1920×1080 | 3110 | 3893.0 | 3402.2–4728.7 | **4.6 %** |
| 640×480 | 154 | 4043.7 | 2800.4–4691.4 | — |

Per-run end times (s), seed order:

* 1×: 2982.8, 4498.8, 2797.2, 3789.0, 3646.6
* 2×: 3625.4, 4257.8, 2636.4, 3785.5, 4313.0
* 3×: 3621.6, 3950.0, 3402.2, 3762.7, 4728.7
* 640×480: 4691.4, 4501.9, 2800.4, 4645.3, 3579.4

All 20 runs ended `endCause = dust`, dust fraction ≤ 1 %, zero `stalled`, zero
safety-horizon collapses. Same seed + topology reproduced end time and
`stateDigest` exactly (checked for seed `0x5EED` on every topology). The tiny
layout reaches the threshold at 4043.7 s, well inside 2 × mean(2×) = 7447.2 s.

## Other gates

* `worldservice-benchmark-3600`: objects=81, steps=3600, **43.93 µs/step**,
  78.00 objects/delta, 850 published ticks, payload ~145.8 kB/s.
* `ctest`: **39/39** passed (38 prior tests + `core-dust-pacing`).
* `runtime/nested-plasma-check.sh --outputs 2`: **RESULT: PASS 55/55**, 0 skipped,
  0 failed; real seam crossing found at tick 16253 (star `22` straddles x=1280).
  Evidence: `runtime/evidence/20261210T205532Z/` (git-ignored).
