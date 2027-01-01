# Viewer visual references

This page identifies the physics version for each ordinary seeded Survey
reference and preserves earlier scripted-preset captures. See the
[seeded encounter references](../verification/seeded-encounter-references.md)
for the verified ordinary Viewer Runs and the exact-Tick Timeline workflow.

## Ordinary Survey references

Ordinary Viewer Runs are seeded Survey Runs with default effective settings.
For a 1080p reference use a 1920×1080 World, density 1200×, quality Q0, DPR 1×
and 1× playback. Single-window mode shows the same World at 1× zoom. Capture a
paused Frame with `F12` after seeking with `G` or Timeline seek to the exact
Tick.

| Scenario | Seed | World / effective settings | Physics version | Tick or range | Expected event or visual feature | Matched exact capture |
| --- | ---: | --- | ---: | --- | --- | --- |
| Close passage | 8 | 1920×1080, density 1200, Q0 | 8 | 3200–3865 | Galaxy encounters begin at 3333, a Star is captured and a Starburst starts at 3387, and a Star is flung at 3865 | `survey-{3200,3333,3387,3568,3865}.png` |
| Starburst | 8 | 1920×1080, density 1200, Q0 | 8 | 3333–4108 | Nebula 41483 activates at 3387 and forms Stars at 3387, 3568, 3748 and 3928; the burst clears at 4108 | `survey-{3387,3568,3748,3928,4108}.png` |
| Merger | 897 | 1920×1080, density 1200, Q0 | 8 | 12871–13111 | Two central black holes merge into one core at 12991; 12990 still shows both cores | `survey-{12871,12990,12991,13111}.png` |
| Dust-poor encounter | 126 | 1920×1080, density 1200, Q0 | 8 | 1230–1952 | Encounter begins inside Nebula 41485 at 1231 with 345.023 dust remaining (1037 shared by three Nebulae), below the 400-unit trigger, and produces no Starburst | `survey-{1230,1231,1550,1952}.png` |
| Passage across a seam | 8 | Same World and settings, with Views split at x = 640 | 8 | 3200–3568 | Encounters begin at 3333; the 3387 contact and Starburst are near the View seam at x = 640 | `survey-dual-{3200,3333,3387,3568}.png` |
| Tidal deformation replay | 24301 | 1920×1080, density 1200, Q0 | 8 | 7900, 7908, 7910, 7911, 8000 | First tidal strip at 6848, first tidal disruption at 6850, star 30420 disrupted at 7911, and live debris at 8000 | Automated tests `core-tidal-survey`, `core-tidal-deformation`, `viewer-deformation-replay` |
| Central black-hole coalescence | 24301 | 1920×1080, density 0 (standard configuration) | 8 | 425578, 425579 | Two central horizons before contact; one combined horizon at contact | Automated test `viewer-single-window-seek` |
| Supernova remnant orbit | 24301 | 1920×1080, density 1200, Q0 | 8 | 1875, 1995, 2475, 3315, 4035, 4755, 5355, 5475 | The shock stays centered at the collapse point while the diffuse remnant inherits the progenitor orbit and follows the StarProjection curve | Automated test `core-supernovae`; matched Viewer captures |

The capture host writes the named PNGs to its working directory. Use a separate
directory per seed to keep the frames and their settings together.

## Historical scripted-preset captures (retired)

The files under [`frames/`](frames/) are historical captures from December 2026
on physics version 3 with the retired scripted Passage, Merger, Starburst and
Starburst-poor presets and the earlier static Nebula textures. The scripted
preset options are no longer accepted by the Viewer, WorldService or FrameProbe.
The original QA records refer to these images.

| Historical scene | Key frames | Observations |
| --- | --- | --- |
| Survey, one output | [Opening, 120](frames/survey-120.png) · [Developed, 720](frames/survey-720.png) | Pre-v4 Survey opening and developed field with 41,472 Stars and five Galaxy profiles; the Nebula rendering predates the procedural seeded appearances. |
| Passage, one output (retired preset) | [Approach, 120](frames/passage-120.png) · [Close pass, 772](frames/passage-772.png) · [Separation, 1440](frames/passage-1440.png) | Scripted 42,000-Star passage with two surviving cores and textured gas. |
| Merger, one output (retired preset) | [Approach, 120](frames/merger-120.png) · [Close pair, 2400](frames/merger-2400.png) · [Single core, 2640](frames/merger-2640.png) | Scripted pair overlap and coalescence into one core with asymmetric rings and tails. |
| Passage, two outputs (retired preset) | [Signed seam, 780](frames/passage-dual-780.png) | Scripted shared swarms and gas crossing x = 0 between two signed Virtual outputs. |
| Starburst vs Starburst-poor (retired presets) | [Dust-rich, 960](frames/starburst-960.png) · [Dust-poor, 960](frames/starburst-poor-960.png) | Historical dust-rich and dust-poor scripted passage captures. The dust-rich World formed 174 Stars by tick 960; the dust-poor World formed zero. |

The historical encounter and survey capture windows did not contain a
Supernova. The shared Nebula layer includes the procedural filament renderer,
and `core-supernovae` covers remnant creation, expiry and the render-frame
data.

## Deep-field continuity

`DeepField.qml` translates the two tiles using a real-time sample shared by the Views and their signed World origins. The distant-galaxy layer moves by (0.42, 0.16) logical pixels per second and the faint-Star layer by (1.26, −0.48), for speeds of about 0.45 and 1.35. The Viewer's playback multiplier advances only the World, so switching between the 1× and 3× Arrangements leaves those background rates unchanged.

The data-driven case in `render-backgroundlayer` starts two Views at different times with origins −1920 and 0. It measures the real ViewerWorld tick rate and both axes of each layer’s wall-clock drift at 1× and again at 3×. It checks the shared phase before and after the speed change and throughout the two observations. The capture host freezes the decorative background at phase zero for repeatable reference PNGs. Both layers still drift in the interactive Viewer.

## Reproduce a Survey reference capture

Build on a host with the repository's Qt and KDE dependencies, then run the
capture host over Xvfb. `Capture.qml` hosts the normal Viewer Virtual output at
1:1 scale and grabs the composed scene, including the native Star geometry. The
Viewer also opens these layouts interactively if you omit `--qml`. The capture
host uses the reference Ticks above for seeds 8, 126 and 897 and captures Ticks
120 and 720 for other seeds. It waits for every View to finish painting the
exact milestone Frame tick before grabbing. It runs the World at 1×, so late
references take several minutes under software rendering; the command allows
900 seconds. Use the interactive Single-window Viewer with `G` and `F12` to
capture other Ticks.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
repo="$PWD"
mkdir -p build/baseline-captures
(
    cd build/baseline-captures
    xvfb-run -a -s '-screen 0 4096x1200x24' env \
        QT_QPA_PLATFORM=xcb QSG_RHI_BACKEND=opengl \
        LIBGL_ALWAYS_SOFTWARE=1 QT_SCALE_FACTOR=1 \
        timeout 900 "$repo/build/galactic-chaos-viewer" \
            --qml "$repo/docs/visual-baseline/Capture.qml" \
            --layout "$repo/runtime/viewer/layouts/baseline-1080p.json" \
            --scene survey --seed 24301 --density 1200 --quality 0
)
```

Use seed `8`, `126` or `897` in the command for the corresponding
single-output reference. For the seam reference, use seed `8` and a version-1
layout with these outputs. They preserve the same 1920×1080 World while moving
the View boundary to x = 640, near the encounter.

```json
{
  "version": 1,
  "seed": 8,
  "speed": 1,
  "outputs": [
    { "id": "V1", "x": 0, "y": 0, "width": 640, "height": 1080, "dpr": 1 },
    { "id": "V2", "x": 640, "y": 0, "width": 1280, "height": 1080, "dpr": 1 }
  ]
}
```

Each split Virtual output draws its own 1px Viewer frame and BackgroundLayer
sky gradient and vignette, so a split capture is not byte-identical to the
single-output frame; World objects and the deep field align across x = 640.

The historical captures used Qt 6.12.1, Xvfb with no compositor, and OpenGL on
Mesa llvmpipe 27.0.0-devel (LLVM 23.1.5) on an AMD Ryzen 5 3600X. They record
composition and encounter milestones on physics version 3. The ordinary Survey
references above were regenerated on physics version 8. Native Plasma parity
and pacing belong to the verification lanes; see [`VERIFICATION.md`](../../VERIFICATION.md).

The packaged Galaxy and legacy fallback Nebula textures can be checked without
overwriting the working tree. Production Nebula appearances and Supernova
remnant diffuse bodies are generated procedurally by the shared QML image
provider (`src/render/nebulatexture.cpp`).

```sh
(
    set -eu
    scratch=$(mktemp -d)
    trap 'rm -rf "$scratch"' EXIT
    mkdir -p "$scratch/runtime"
    cp runtime/generate-nebula-textures.py runtime/generate-deep-field.py "$scratch/runtime/"
    (cd "$scratch" && python3 runtime/generate-nebula-textures.py && python3 runtime/generate-deep-field.py)
    for family in galaxies nebulae deep-field; do
        diff -qr "package/contents/ui/components/$family" "$scratch/package/contents/ui/components/$family"
    done
)
```
