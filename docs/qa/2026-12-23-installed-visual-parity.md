> **Historical record (pre-v4).** Captured with physics version 3 and the
> retired scripted Passage and Merger presets. Those presets are no longer
> accepted by the Viewer, WorldService or FrameProbe, so the original
> reproduce commands below are historical only. Keep the measurements and
> archives as the original QA record. Ordinary seeded Survey references and
> matched-capture status are tracked in
> [seeded encounter references](../verification/seeded-encounter-references.md)
> and [Viewer visual references](../visual-baseline/README.md).

# Installed Plasma visual parity (#43)

The staged wallpaper showed the Big Bang on first World creation and after
collapse. A second View attached to the running World at its current age.
The installed survey, passage and merger reproduced the main features of the
[accepted Viewer captures](../visual-baseline/README.md) at the same seed and
simulation ticks.

The captures used the native Star batch and shared View at seed 24301 and
density 1200×. KWin 6.8.4 provided one or two virtual Wayland outputs at
1920×1080 and DPR 1. The outputs in the two-View session began at (0, 0) and
(1920, 0). Plasma 6.8.4 ran on CachyOS Linux 7.4.0 with Qt 6.12.1, a Ryzen
5 3600X and an RTX 3070 using NVIDIA 620.85.02 and OpenGL ES 3.2. The Viewer
references use Q0 and the installed comparisons painted at Q1 with Plasma’s
half-resolution diffuse buffer. Deep-field phase varies with real time.

## Opening, late join and restart

- The first survey World shows a compact dust-filled opening at tick 120
  (age 1.0 s). By tick 720 (age 6.0 s), the gas has spread and the five
  seeded Galaxies are visible.
- The two-output lifecycle session selected the installed wallpaper in
  Virtual-0 first and in Virtual-1 after tick 520. Both outputs were present
  in the authoritative topology from the start. Virtual-1 first painted
  tick 570 of Cycle 0, with the opening already complete. Both Views showed
  developed swarms in the late-join captures.
- The lifecycle run used an explicit visual survey density with a reduced
  dust reservoir, faster Star formation and an eight-second collapse. The
  first sampled Cycle 1 Frame was tick 1480, at age 0.033 s. Both Views show
  the compact new Nebula at ages 0.15–0.20 s, partly expanded gas at ages
  0.97–1.20 s, and developed Galaxies and gas by ages 2.92–3.10 s. The
  authority tick continued to increase across the restart.

## Matched milestones

| Scene | Held ticks | Installed observations |
| --- | --- | --- |
| Survey | 120, 720 | The spiral’s dark central mass stands out against its warm rim. The barred spiral has a luminous dense core. Mottling, dust lanes and coloured gas fronts remain visible at Q1. |
| Passage | 120, 772, 1440 | Two swarms approach, stretch into arcs during overlap and separate with two surviving centres. The cyan front and pink shell remain visible through the encounter. |
| Merger | 120, 2400, 2440, 2480, 2640 | Two centres are visible through overlap. The overlapping swarms become one core between ticks 2440 and 2480, with asymmetric rings and tails remaining at 2640. All five captured Frames contain 42,000 Stars. |
| Dual passage | 720, 780, 840 | The same held tick was painted on both Views for each image pair. Stars, diffuse starlight and textured gas span the seam as the swarms move. The pair at tick 780 matches the Viewer’s passage at the same tick after translating the World origin by 1920 logical pixels. |

The [installed merger sequence](2026-12-23-installed-merger-coalescence.webp)
shows one 1080p View at Q1 over ticks 2438–2446, downsampled to 960×540
and played at four images/s for inspection. Each image advances the
simulation by 8.33 ms. The capture summary requires the complete sequence
on each View, exact paint-tick attribution, a single two-to-one transition
and 42,000 Stars throughout.

The December 24 captures show the cores becoming one at tick 2442, with
42,000 Stars throughout. Diffuse-light samples now follow their Stars as
the swarms combine. The mean absolute RGB change on a 0–255 scale at
coalescence lies within 0.004 of the neighboring range on every View.

| Configuration | View | Change at tick 2442 | Other consecutive changes |
| --- | --- | ---: | ---: |
| One output | Virtual-0 | 0.378 | 0.369–0.376 |
| Two outputs | Virtual-0 | 0.474 | 0.463–0.471 |
| Two outputs | Virtual-1 | 0.260 | 0.262–0.269 |

The December 23 comparison against the earlier Viewer reference images measured downsampled RGB correlation of 0.935–0.998
for the single-output captures and 0.997 for the dual passage at tick 780.
The comparison reduced each View to 240×135 and excluded the Viewer output
outlines. The opening was most sensitive to background phase because its
foreground was faint. The captures show composition over time. The separate
[pacing report](2026-12-23-dense-plasma-pacing.md) remains the evidence for
paint cadence, which fell short of the visual update’s release criterion.

Over 13.2 real seconds between the dual passage captures at ticks 720 and 840,
the decorative faint-Star pattern shifted by approximately (+17, −6) pixels
on the left and (+16, −6) on the right. A distant-Galaxy patch shifted by
(+6, +2) and (+5, +2), respectively. These are integer-pixel correlation peaks
in dark areas on both sides. The repeating field features line up after
offsetting the right View by 128 pixels in local coordinates, as expected
from the 2048-pixel tile and the 1920-pixel View width. The
`render-backgroundlayer` test separately verifies both phases over signed
origins and different playback speeds.

## Reproduce

```sh
cmake --build build
for run in survey-1 survey-2 passage-1 passage-2 merger-1 merger-2; do
    runtime/measure-dense-plasma.sh build "runtime/evidence/parity/$run" \
        "${run%-*}" "${run#*-}" --visual-parity
done
bash runtime/installed-plasma-smoke.sh build runtime/evidence/parity-smoke
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure --timeout 300 -j2
```

The comparison lane enables the installed service's capture control on its
isolated session bus. The fixed-step simulation stops advancing at each
requested tick. Time spent waiting for or grabbing a containment does not
accumulate toward the next Frame. The runner checks that every selected View
has completed the held paint before grabbing it. The two-output merger run
added a 1.2-second delay before each containment grab. Its consecutive grab
calls took 1.30–1.40 seconds each and retained the requested tick on both
Views. Late-join and restart captures stay live and report the completed
paint ticks around each grab.

The Release build passed **43/43 CTest cases**. The staged Plasma smoke passed
the native Star and texture checks and the mixed-DPR seam, gap and
negative-coordinate pixel checks.

The [evidence archive](2026-12-23-installed-visual-parity-evidence.tar.gz)
contains full-resolution containment PNGs, capture call timestamps, World
publication and Cycle traces, per-View paint traces, comparison results and
test logs.

The archive's `merger-1/parity` and `merger-2/parity` directories contain the
December 24 reruns. Run the checked-in summarizer against each directory to
check the full 2438–2446 sequence, its publication and paint attribution,
and the two-to-one transition.

```sh
for outputs in 1 2; do
    python3 runtime/summarize-visual-parity.py "merger-$outputs/parity" merger "$outputs" \
        | diff - "merger-$outputs/parity/summary.csv"
done
```
