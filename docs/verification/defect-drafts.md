# Defect drafts from the December 25 baseline

Reproduced on Forgejo `main` at `4bddb89cb249ae04e850f8951c92a3970fcc6af3`.
The [baseline](baseline-2026-12-25.md) contains the environment and evidence
locations. Forgejo open and closed issues were searched for matches.

## Viewer layouts round large seeds

V2 · Viewer Arrangement · A saved layout should reopen the same seeded World.
The Viewer accepts an unsigned 64-bit CLI seed. Layout save and load currently
convert it through a double. Seed `9007199254740993` is saved as
`9007199254740992`. The integration tests cover the layout schema and normal
seed values. No matching Forgejo issue was found.

| ID | Starting state and input | Expected result | Required targets | Required evidence |
|---|---|---|---|---|
| SEED-01 | Run `bash runtime/verify-outcomes.sh seed-roundtrip` with fresh XDG state | The exact input seed survives saving and reopening in a new Viewer process | Qt 6 on Linux | Input, saved value, reopened value and exit code |
| SEED-02 | Reopen a representative existing v1 layout and repeat save/load with a normal seed | Layout, seed and speed retain their values | Qt 6 on Linux | Existing Arrangement integration results and persisted readback |

## Nested Plasma log check flags a loaded module as a load error

V2 · Runtime verification · The staged wallpaper root loads, requests
`Snapshot()` and renders both screens. The harness still reports that the
Plasma log contains a QML/module error. The matching line is Qt 6.12's warning
that a package-relative module lacks a module identifier directive. The
harness pattern matches the package name `org.nachotek` in the warning.
Closed issue [#30](https://code.nachotek.com/NachoTek/galactic-chaos/issues/30)
addressed failure to import the plugin, a different symptom.

| ID | Starting state and input | Expected result | Required targets | Required evidence |
|---|---|---|---|---|
| LOG-01 | Run the nested lane with the staged plugin present and the Qt 6.12 warning in the shell log | A successful import clears the module-load check | Plasma 6.8.4 / Qt 6.12 | Shell log, matched line and Snapshot trace |
| LOG-02 | Run a disposable staged negative control with the bundled plugin unavailable | The startup/import check fails and names the relevant QML error | Same nested target | Negative-control log and nonzero result |

## Dense wallpaper motion probe rejects frames with visible motion

V2 · Runtime verification · The motion comparison was designed to reject
pixel flicker in the earlier scene. The dense survey has prominent persistent
lit regions. The current 10% displacement threshold, applied to all lit
content in both directions, fails even where galaxy structure visibly moves
between captures. At 2×1080p both outputs failed the threshold. At 2×1280×800
only Virtual-0 failed. Related visual and pacing work is tracked in
[#41](https://code.nachotek.com/NachoTek/galactic-chaos/issues/41),
[#42](https://code.nachotek.com/NachoTek/galactic-chaos/issues/42) and
[#43](https://code.nachotek.com/NachoTek/galactic-chaos/issues/43).

| ID | Starting state and input | Expected result | Required targets | Required evidence |
|---|---|---|---|---|
| MOTION-01 | Run from the staged package at seed 24301, 1× speed and the normal 5 s capture window | Detect actual displacement in a moving object or rendered structure on each output | Plasma Wayland, 1× and 2×1080p | Timestamped captures paired with a measured object displacement or replay trace |
| MOTION-02 | Repeat the same capture with the documented frozen control and an identical-frame fixture | Both controls fail the motion assertion | Same target and local image probe | Frame comparisons, threshold values and exit codes |

## Settings updates the multiplier while measured simulation pace stays low

Observed in the dense two-output nested session. Configured speed started at
4×, and the settings page changed the service property to 20×. The inherited
harness expects more than a 2× increase in elapsed simulation seconds per
wall second. The 1280×800 run measured 3.46 → 3.57. Diagnose with existing
settings and dense pacing issues
[#22](https://code.nachotek.com/NachoTek/galactic-chaos/issues/22) and
[#42](https://code.nachotek.com/NachoTek/galactic-chaos/issues/42).
A short nested run cannot distinguish a simulation throughput limit from
the effects of the measurement window or host load.

| ID | Starting state and input | Expected result | Required targets | Required evidence |
|---|---|---|---|---|
| PACE-01 | Run a fixed seed and topology, warm up at 4×, set 20× through the real settings page and sample multiple equal windows | Property changes to 20× and elapsed simulation advances at the expected rate for the agreed workload | Staged Plasma Wayland, one and two outputs, baseline and dense workloads | Speed and elapsed readbacks, wall clock, CPU and publication timing with repeat counts |

## The synthetic seam fixture assumes 1280-pixel output widths

V2 · Runtime verification · The harness accepts arbitrary output widths. At
dual 1280×800 the slicing fixture passed all 11 assertions. At dual 1920×1080
the checker expects a right probe at World x=1900 to appear in the right view
whose origin is 1920. It also expects the seam marker at the 1920 boundary,
while the service fixture places it at x=1280. The failure does not establish
a bug in the live compositor's slice. Existing multi-output work lives in
[#14](https://code.nachotek.com/NachoTek/galactic-chaos/issues/14) and
[#41](https://code.nachotek.com/NachoTek/galactic-chaos/issues/41).

| ID | Starting state and input | Expected result | Required targets | Required evidence |
|---|---|---|---|---|
| SLICE-01 | Run the staged two-output probe at 1280×800 and 1920×1080 per output | Place fixture objects relative to each reported view and the actual seam. Both runs find their local probes and both halves of the same seam marker. | Nested Plasma, both dimensions | Authoritative geometry, known body World positions, containment PNGs and checker output |
