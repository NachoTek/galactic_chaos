> **Historical record (pre-v4).** Captured with physics version 3 and the
> retired scripted Passage and Merger presets. Those presets are no longer
> accepted by the Viewer, WorldService or FrameProbe, so the original
> reproduce commands below are historical only. Keep the measurements and
> archives as the original QA record. Ordinary seeded Survey references and
> matched-capture status are tracked in
> [seeded encounter references](../verification/seeded-encounter-references.md)
> and [Viewer visual references](../visual-baseline/README.md).

# Installed dense Plasma pacing (#42)

The measurement uses the installed WallpaperItem in disposable Plasma
containments. The service runs at 1× playback with seed 24301 and the default
density multiplier of 1200. The two-output layout places adjacent 1920×1080
Views at (0, 0) and (1920, 0), with DPR 1 on both. The one-output layout uses
the same first View. The host was a Ryzen 5 3600X with a GeForce RTX 3070
(NVIDIA 620.85.02), CachyOS Linux 7.4.0, Qt 6.12.1 with OpenGL ES, and
Plasma/KWin 6.8.4 under KWin’s virtual Wayland backend. These are native
wallpaper paints on virtual outputs driven by the GPU.

The dense renderer targets 36 publications/s from the core projection
to leave room for coalescing at the View. It shares the native Star bytes
in an immutable anonymous file and sends the Canvas scene as JSON. The
bridge can paint the newest complete Frame when it wakes to several
publications. The dense World1 compatibility publication defaults
to 5 Hz and retains Snapshot, QueryDelta, Delta and the inline dense signals
on the same authoritative World. An explicit `--publish-hz` still sets both
cadences. The compatibility encoder can prepare the next Frame while the
previous Frame's D-Bus signals are sent. Publication commits stay in order.

The wallpaper uses a half-resolution buffer for the diffuse composition.
The native Star batch and deep field use the full output size. Adaptive
quality can fall back from Q0 to Q1, which keeps the diffuse starlight,
unresolved Galaxy light and textured Nebulae. Each timed run is followed
by a fresh Plasma session with the same service settings and View geometry.
The timed trace selects capture targets inside the measured windows. The
replay captures passage overlap, merger overlap, and the single core just
after coalescence. The capture summary ties each PNG to its timed window
and records the View's paint ticks and quality around the capture call.
Encounter images are accepted when those paints are at Q1 with the measured
Star count and the expected encounter phase.

The service trace counts each distinct native tick it publishes.
The wallpaper records the tick and quality of completed shared Canvas
paints via `Canvas.painted`. It counts each tick once per View and uses the
same wall-time window as the service trace. A native Star batch is active
throughout those runs. These timestamps measure scene paint completion.
Physical scanout timing is outside the virtual-output setup.

## Results

Rate is updates per second. Intervals are p50/p95/p99/max in milliseconds.
On a separate seven-second session-bus probe of the dense passage, received
signals averaged 36.05 Hz for `RenderFrameFd`, 4.93 Hz for inline
`RenderFrame`, and 3.92 Hz for `Delta`. The longest observed Delta gap
was 290 ms.

| Scene | Outputs | World ticks | Stars | Publication rate / intervals | View paint rate / intervals | Quality |
| --- | ---: | --- | ---: | --- | --- | --- |
| Survey | 1 | `[240, 1200)` | 41,472 | 35.98 / 28/37/48/50 | Virtual-0 24.24 / 31/108/130/191 | Virtual-0 Q1 |
| Survey | 2 | `[241, 1202)` | 82,944 | 18.66 / 47/110/112/114 | Virtual-0 14.43 / 55/182/235/252<br>Virtual-1 14.43 / 56/182/215/231 | Virtual-0 Q0/Q1<br>Virtual-1 Q0/Q1 |
| Passage | 1 | `[240, 1680)` | 42,000 | 36.01 / 28/37/47/51 | Virtual-0 25.26 / 33/106/115/177 | Virtual-0 Q1 |
| Passage | 2 | `[240, 1680)` | 42,000 | 36.01 / 28/40/51/58 | Virtual-0 21.17 / 35/117/136/175<br>Virtual-1 21.25 / 37/107/120/175 | Virtual-0 Q1<br>Virtual-1 Q1 |
| Merger | 1 | `[1800, 3840)` | 42,000 | 36.00 / 28/39/48/52 | Virtual-0 24.94 / 33/107/119/131 | Virtual-0 Q1 |
| Merger | 2 | `[1800, 3840)` | 42,000 | 36.00 / 28/38/46/58 | Virtual-0 23.70 / 33/104/119/124<br>Virtual-1 23.65 / 33/100/111/122 | Virtual-0 Q1<br>Virtual-1 Q1 |

| Encounter phase | Outputs | World ticks | Publication rate / intervals | View paint rate / intervals |
| --- | ---: | --- | --- | --- |
| Passage overlap | 1 | `[336, 1210)` | 35.98 / 28/41/49/50 | Virtual-0 25.13 / 33/104/112/117 |
| Passage overlap | 2 | `[336, 1210)` | 35.98 / 28/40/52/57 | Virtual-0 21.29 / 35/119/136/175<br>Virtual-1 21.29 / 37/107/129/175 |
| Merger overlap | 1 | `[1013, 2443)` | 35.99 / 28/37/49/52 | Virtual-0 25.42 / 33/103/112/131 |
| Merger coalescence ±2 s | 1 | `[2203, 2683)` | 36.01 / 28/44/48/51 | Virtual-0 25.26 / 33/106/111/113 |
| Merger overlap | 2 | `[1013, 2443)` | 36.00 / 28/40/53/58 | Virtual-0 23.66 / 33/103/115/120<br>Virtual-1 23.75 / 33/103/117/120 |
| Merger coalescence ±2 s | 2 | `[2203, 2683)` | 35.99 / 28/39/46/46 | Virtual-0 23.49 / 34/103/119/119<br>Virtual-1 23.49 / 35/96/117/117 |

The encounter runs held all 42,000 Stars at Q1. The two-output passage
overlap painted about 21 updates/s per View. The two-output merger overlap
painted about 24 updates/s per View, with about 23.5 on each View near
coalescence. With World1 compatibility set to its prior 5 Hz target, these
runs fell short of the approximately 30 paints/s per View release criterion.

The replay captures show the resolved swarms, diffuse colour and textured
Nebulae against the deep field during passage and merger overlap. The
coalescence captures show the scene immediately after the cores become one.

The Release build passed all 43 CTest cases. The staged Plasma smoke
also passed the live Star and texture checks and the mixed-DPR seam, gap
and negative-coordinate pixel checks.

## Reproduce

```sh
cmake --build build
for scene in survey passage merger; do
    for n in 1 2; do
        runtime/measure-dense-plasma.sh build "runtime/evidence/dense-$scene-$n" "$scene" "$n"
    done
done
```

[Evidence archive](2026-12-23-dense-plasma-pacing-evidence.tar.gz) contains
the traces, output geometry, per-run summaries and containment PNGs.
Each `timing/` directory includes the capture plan derived from its trace.
Each `captures/` directory includes the replay trace, the capture call
timestamps in `calls.tsv`, and the image-to-window mapping in `summary.txt`.
The isolated signal trace is in `world1-bus.tsv`.


## December 24 repair measurements (#45)

The staged rerun used the same host, seed, density, virtual output geometry,
and 1× playback described above. All timed Views painted at Q1. Capture
replays retained the full resolved Star population and the textured diffuse
composition. The bridge now coalesces queued native Frames without an
additional timed delay. World1 commits can queue for ordered compatibility
delivery while a prior send completes.

Rates are distinct updates per second. Intervals are p50/p95/p99/max in
milliseconds. Full timing windows and the encounter subwindows are listed
separately.

| Scene or phase | Outputs | World ticks | Stars | Publications / intervals | View paints / intervals |
| --- | ---: | --- | ---: | --- | --- |
| Survey | 1 | `[240, 1200)` | 41472 | 35.99 / 28/32/40/41 | Virtual-0 26.12 / 26/117/125/244 |
| Survey | 2 | `[240, 1202)` | 82944 | 24.04 / 38/74/85/86 | Virtual-0 15.82 / 52/159/188/215<br>Virtual-1 15.70 / 54/141/174/195 |
| Passage | 1 | `[240, 1680)` | 42000 | 36.01 / 28/31/39/47 | Virtual-0 27.00 / 27/114/125/181 |
| Passage overlap | 1 | `[337, 1210)` | 42000 | 36.00 / 28/31/41/47 | Virtual-0 26.66 / 27/114/130/181 |
| Passage | 2 | `[240, 1680)` | 42000 | 35.99 / 28/33/40/47 | Virtual-0 25.16 / 28/117/131/181<br>Virtual-1 25.16 / 30/102/116/180 |
| Passage overlap | 2 | `[337, 1207)` | 42000 | 36.00 / 28/34/41/47 | Virtual-0 24.82 / 28/119/147/181<br>Virtual-1 24.82 / 30/107/122/180 |
| Merger | 1 | `[1800, 3840)` | 42000 | 36.00 / 28/32/37/41 | Virtual-0 26.94 / 30/112/122/134 |
| Merger overlap | 1 | `[1013, 2443)` | 42000 | 35.99 / 28/32/38/40 | Virtual-0 26.59 / 29/119/128/142 |
| Merger coalescence ±2 s | 1 | `[2203, 2683)` | 42000 | 36.00 / 28/32/37/41 | Virtual-0 26.25 / 30/109/123/127 |
| Merger | 2 | `[1800, 3840)` | 42000 | 36.00 / 28/32/38/42 | Virtual-0 24.11 / 33/100/121/142<br>Virtual-1 24.29 / 34/93/108/125 |
| Merger overlap | 2 | `[1013, 2443)` | 42000 | 36.01 / 27/33/38/43 | Virtual-0 25.10 / 32/100/128/142<br>Virtual-1 24.93 / 34/84/106/118 |
| Merger coalescence ±2 s | 2 | `[2203, 2683)` | 42000 | 36.01 / 28/32/38/38 | Virtual-0 23.76 / 32/102/117/117<br>Virtual-1 23.76 / 33/103/108/108 |

The dual-output passage reached 24.82 paints/s per View in overlap. Dual
merger reached 23.76 on each View at coalescence. The dual-output survey
published 24.04 Frames/s, and the Views painted 15.70–15.82/s. The
approximately 30 distinct paints/s release criterion for #39 remains open
under #42.

A separate matched 12-second session-bus profile compared the pre-repair and
repaired binaries using the two-output built-in topology, passage scene,
seed 24301, full density, and the default cadence settings. Both profiles
used `dbus-monitor --session --profile` with the World1 signal match.

| Delivered signal | Pre-repair Hz / median/max gap (ms) | Repair Hz / median/max gap (ms) |
| --- | --- | --- |
| RenderFrameFd | 36.04 / 0/241 | 36.03 / 0/240 |
| DenseFrame | 3.70 / 268/454 | 3.85 / 256/450 |
| Delta | 3.76 / 269/297 | 3.92 / 255/303 |

The profile timestamps include batching at the bus observer. The repaired
run delivered more compatibility messages over the measured interval.
Delivery remains below the nominal 5 Hz target. The
[evidence archive](2026-12-23-dense-plasma-pacing-evidence.tar.gz) includes all
six installed runs and the matched bus profiles under `repair-45/`.
