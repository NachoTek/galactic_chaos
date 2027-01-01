# Galactic Chaos verification

Use the NachoTek outcome standard in
`~/repos/home-repo/verification/STANDARD.md`. A packaged wallpaper or Viewer
workflow change is normally V3. Use V1 for a text-only change and V2 for a
localized fix. Apply the universal criteria alongside desktop, CLI,
visual-design and animation checks. The [initial baseline](docs/verification/baseline-2026-12-25.md)
records the inherited behavior and links to open work.
The [full audit gate rollout](docs/verification/full-audit-gate.md) describes
the runner and publishing boundary for PRs targeting `main`.

## Run the checks

Run from the Galactic Chaos checkout. Install the [build prerequisites](README.md#requirements)
plus Python 3 with NumPy, D-Bus and GNU coreutils. Window smoke needs Xvfb, xauth and
xdotool. The native pixel and Arrangement drag render tests use Xvfb, the Qt xcb
plugin and OpenGL software rendering. The installed session needs KWin Wayland, Plasma Shell,
kpackagetool6, qdbus, gdbus, FFmpeg (ffmpeg and ffprobe), Python D-Bus and
GObject bindings, and the Plasma QML modules. The native tests
currently use `/usr/lib/qt6/bin/qmltestrunner`.

```sh
tool=~/repos/home-repo/verification/scripts/verify.py
python3 "$tool" doctor --project .
python3 "$tool" audit --project .
python3 "$tool" validate-report --project .
```

Run an individual lane with `bash runtime/verify-outcomes.sh <lane>`, or
pass `--profile desktop`, `cli`, `visual-design` or `animation` to the audit
for diagnosis. The native lanes build in `.verification/build` with temporary
XDG storage. The nested lane builds and installs under `runtime/build` and
`runtime/stage`, starts a private compositor and session bus, then checks
teardown. The wrapper also reaps bus-activated helpers in its private process
group and keeps the transcript under `.verification/`. Run lanes serially within a checkout because each build directory is
shared. Use a clean worktree for clean-head evidence. Run the core-only lane
separately using the [headless engine commands](README.md#headless-engine) with
`.verification/core-build` as the build directory.

| Check ID | Lane and target | Input and expected outcome | Evidence |
|---|---|---|---|
| `native-suite` | `native`, Linux/Qt 6 offscreen | Run all registered CTests. Engine lifecycle, dust/cycle, topology, bridge, client recovery, Viewer startup chooser, controls, playback, exact seeking/Bookmark recall, per-run event logging, event timeline filtering/seeking, object inspection, counters, capture and Arrangement persistence must pass. Tidal deformation coverage includes seeded direct plunge, bound approach, near miss, dense-core/debris shapes, shared transport resets and exact Single-window replay; see the [tidal deformation replay record](docs/verification/tidal-deformation-replay.md). Seeded Nebula count, procedural appearance and entrance timing plus procedural texture generation and QML caching are covered by `core-nebula-appearance`, `render-nebula-texture` and `render-nebula-procedural`. Expect 75 tests on the reference Plasma host and 73 under the current Plasma-free Ubuntu CI image. | CTest transcript, `.verification/build/Testing/Temporary/` |
| `viewer-windows` | `viewer`, Xvfb at 1600×1000 | Launch the built Viewer in both modes at baseline density. Each must show one window. Single-window must start at 1280×800 and accept a resize to 1000×700. Also run the native Viewer with seed 8, density 64, tick 5000 and check default/opt-in JSONL recording (4 retained of 114; `--record-routine-star-events` yields 114) with identical non-routine order. | Window count, geometry and recording-policy transcript |
| `viewer-cli` | `cli`, Qt offscreen | Check help, mode conflict, malformed layout at a path with spaces, invalid seed, out-of-range density and rejection of the retired scripted scenes. Compare diagnostic and exit status. | Process transcript |
| `viewer-seed-roundtrip` | `seed-roundtrip`, Qt offscreen | Start with fresh XDG state and seed `9007199254740993` or `18446744073709551615`, save a layout and reopen it in a fresh Viewer process. Also load and resave an existing numeric-seed version-1 layout. Saved, reopened and resaved seeds, Arrangement and speed must match the input exactly. | Expected and actual file values |
| `render-contracts` | `visual`, Qt offscreen | Assert installed assets/imports, renderer composition, procedural Nebula texture provider/QML reuse, deterministic dense publisher parity, shared View pixel alignment at zoom and standalone seam continuity, including rotated/scaled tidal deformation sprites for Stars/debris and dense cores. | CTest transcript |
| `nested-plasma-dual-1080p` | `nested`, Plasma Wayland, 2×1920×1080 at 1× | Load the staged wallpaper through Plasma, start the service by activation, verify output slices and motion, change speed in settings, restart, and check teardown. Review individual results and skips. | `runtime/evidence/<UTC-run>/summary.txt`, bus and QML logs, containment captures, painted ticks and matched World features |

The tidal deformation reference inputs and exact replay ticks are recorded in
[docs/verification/tidal-deformation-replay.md](docs/verification/tidal-deformation-replay.md).
Ordinary seeded Survey references for encounters, Starbursts, mergers and the
dust-poor case are recorded in
[docs/verification/seeded-encounter-references.md](docs/verification/seeded-encounter-references.md).

## Target matrix and additional acceptance

| Target | Required demonstration when affected |
|---|---|
| Ubuntu 24.04 Forgejo runner | The existing PR workflow must pass its inventory, install-scope and native checks on the reviewed head. |
| Plasma 6.8.4 / Qt 6.12 reference environment | Run the nested two-output check. Also run one output for launch, settings, restart and motion changes. Use `bash runtime/verify-outcomes.sh nested 1` from a disposable checkout. For slicing changes also run `bash runtime/verify-outcomes.sh nested 2 --width 1280 --height 800 --slice-only` and the mispositioned-probe control. For motion-check changes, repeat with the documented frozen control in [runtime/README.md](runtime/README.md). |
| Plasma 6.0 wallpaper QML contract floor | Build and launch the installed package on a floor-version environment for compatibility claims. Record the exact Qt and Plasma versions. |
| Native Viewer window manager | Launch both modes. In Arrangement, exercise snap, cancel, portrait/DPR changes, save/relaunch/load and invalid layouts. In Single-window, replay pan, pointer-anchored wheel zoom, reset, native maximize/restore and output moves. Check that the View changes while the World keeps running. Capture a recording and state readback. |
| Physical Wayland outputs and GPU | On an authorized test session, exercise 1×/2×, mixed DPR, negative origin, gaps, output hotplug, sleep/resume and fresh login. Capture exact output rectangles/raster sizes and a real body crossing. For performance, measure distinct rendered updates and pacing on one and two 1080p outputs with fixed seed, scene, quality and warmup. See [runtime measurements](runtime/README.md) and [performance notes](docs/render-performance.md). |
| Seeded visual and lifecycle acceptance | Compare installed ordinary seeded Survey Runs at matched seed/tick to the [Viewer visual references](docs/visual-baseline/README.md), including the [seeded encounter references](docs/verification/seeded-encounter-references.md) (seed 8 passage and Starburst, seed 897 merger, and seed 126 dust-poor three-Nebula sharing). Retired scripted Passage/Merger/Starburst captures are historical only; record any pending matched ordinary captures. Record Big Bang opening/restart, late join, seam motion and quality degradation/recovery. Pause or reduced-motion behavior needs a product decision before it can be used as an acceptance criterion. |

The test owner checks expected against actual for each applicable criterion.
For a nested run, read the per-output logs and images. A skipped live seam
observation leaves that criterion open. Run the same affected checks on the
final build. Use fresh profiles and private buses for recovery and reruns.
Stop and inspect teardown evidence before retrying a session that did not
clean up. Use authorized disposable environments for package installation and
hardware runs.

## PR evidence

Keep raw runs in `.verification/` and `runtime/evidence/` and retain dated
baseline summaries. Validate the checkout-bound report after the final run.
Follow `~/repos/home-repo/verification/integrations/nextcloud.md` for the
access test, packaging commands and merge comment. Use the trusted
`~/repos/home-repo/verification/scripts/evidence.py` outside PR jobs.
Keep Homecloud credentials out of builds and CI.

1. The implementation agent inspects each applicable result and stages a
   sanitized report with criterion IDs, inputs, expected and actual values,
   tested head and environment. Include relevant Viewer recordings, matched
   frames, nested Plasma summaries, per-output captures and state readbacks.
   Preserve skips and failures. Exclude build trees and raw session exports.
   Anyone with the link can download all runs. Check every file for public
   disclosure before upload, including reruns.
   Stage a sanitized `preview.png` at the archive root. For wallpaper and
   Viewer changes, one scaled side-by-side screenshot labeled **Before**
   and **After** is sufficient. Match the seed, tick, camera, output layout
   and scale. Keep full-size frames and any required motion recordings.
   For CLI or documentation changes capture actual output or rendered text.
2. On CachyAI run the trusted publisher with the actual Forgejo PR URL,
   full tested head and inspected staging directory. It creates the archive,
   waits for sync, resolves the public read-only PR folder link without a
   GUI, and verifies a signed-out download. For an existing ZIP add
   `--archive "$zip"`. Retry unchanged inputs with the original `--run` ID.

   ```sh
   python3 ~/repos/home-repo/verification/scripts/publish_evidence.py \
     --pr "$pr_url" --head "$tested_sha" --staged "$staged" --json
   ```

   The destination under `~/Documents/homecloud/` is
   `PR Evidence/code.nachotek.com/NachoTek/galactic-chaos/PR-<number>/<full-head-sha>/<UTC>-<run-id>/evidence.zip`.
3. On success put `url` and `archive` from the JSON in the Forgejo description.
   Confirm only the intended PR folder is visible. Preserve the local file
   named by `checksum` for the merger. Reviewers inspect the contents.
   Post `screenshot_comment` in the PR conversation before review, explaining
   the change. Require at least one legible inline screenshot for the tested
   head. Check it renders and use a Forgejo attachment if necessary. Record
   the comment permalink and refresh stale captures. Block merge if missing.
4. Immediately before squash merge, confirm the tested head and download
   each cited ZIP signed out through the public link. Run `--check` with its original
   handoff. Post a new PR comment with UTC time, PR, tested head, folder link,
   and one full SHA-256 line per archive labeled by run path. Read back the
   comment and recheck the head before merging. Never regenerate a missing
   reference or repackage a download. A new head requires fresh verification.

The maintainer owns access, retention and cleanup. Retain cited archives
through review and the project retention period. Record expiry in the PR.
Until Homecloud access and recovery are confirmed, keep evidence locally,
report the publication gap and leave the PR unmerged.
