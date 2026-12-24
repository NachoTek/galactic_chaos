# Accepted Viewer visual baseline

This records the accepted Viewer prototype for [ticket #40](https://code.nachotek.com/NachoTek/galactic-chaos/issues/40), part of the [Plasma visual update](https://code.nachotek.com/NachoTek/galactic-chaos/issues/39). The captures use the Viewer's native Qt Quick Star batch and the shared View, including textured Nebulae, unresolved Galaxy light and both deep-field layers.

## Frames

All runs use seed **24301**, density **1200×**, full quality **Q0**, and DPR **1×**. The single-output Arrangement covers `(0, 0)` to `(1920, 1080)` at **1×** playback. The dual Arrangement places two 1920×1080 Virtual outputs at `(-1920, 0)` and `(0, 0)` at **3×** playback. All nine reference PNGs were regenerated on December 24, 2026 with the exact-tick capture host. Each filename identifies the Frame held until every View’s Canvas painted and the composed image, including the native Star batch, was saved. There are 120 simulation ticks per simulated second.

| Scene | Key frames | Observations |
| --- | --- | --- |
| Survey, one output | [Opening, 120](frames/survey-120.png) · [Developed, 720](frames/survey-720.png) | The opening expands and brightens into a field with 41,472 Stars and five distinct Galaxy profiles. At tick 720, the spiral is at upper left, the bar is upper middle, and the warmer elliptical is upper right. The irregular swarm is lower left and partly obscured by bright gas. The inclined lenticular is lower middle. Smooth bulges sit beneath resolved Stars, with dark lanes and mottling visible in the disks. |
| Passage, one output | [Approach, 120](frames/passage-120.png) · [Close pass, 772](frames/passage-772.png) · [Separation, 1440](frames/passage-1440.png) | At 42,000 Stars the regular optical structure fades through overlap. The swarms stretch into arcs and scattered Stars while the pair retains two cores. The cyan and red clouds and the pink shell remain visible through the encounter. |
| Merger, one output | [Approach, 120](frames/merger-120.png) · [Close pair, 2400](frames/merger-2400.png) · [Single core, 2640](frames/merger-2640.png) | The pair overlaps before coalescing. The settled frame has one core with asymmetric rings and tails. The seeded core regression verifies that coalescence preserves all 42,000 Stars and total mass. |
| Passage, two outputs | [Signed seam, 780](frames/passage-dual-780.png) | The shared swarms and gas cross x = 0, the middle of the image. The thin vertical line is the Viewer output outline. |

The encounter and survey capture windows did not contain a Supernova. The shared Nebula layer includes the procedural filament renderer, and `core-supernovae` covers remnant creation, expiry and the render-frame data.

## Deep-field continuity

`DeepField.qml` translates the two tiles using a real-time sample shared by the Views and their signed World origins. The distant-galaxy layer moves by (0.42, 0.16) logical pixels per second and the faint-Star layer by (1.26, −0.48), for speeds of about 0.45 and 1.35. The Viewer's playback multiplier advances only the World, so switching between the 1× and 3× Arrangements leaves those background rates unchanged.

The data-driven case in `render-backgroundlayer` starts two Views at different times with origins −1920 and 0. It measures the real ViewerWorld tick rate and both axes of each layer’s wall-clock drift at 1× and again at 3×. It checks the shared phase before and after the speed change and throughout the two observations. The capture host freezes the decorative background at phase zero for repeatable reference PNGs. Both layers still drift in the interactive Viewer. Two independent survey captures at ticks 120 and 720 returned byte-identical PNGs with the fixed phase.

## Reproduce

Build on a host with the repository's Qt and KDE dependencies, then run the capture host over Xvfb. `Capture.qml` hosts the normal Viewer Virtual output at 1:1 scale and grabs the composed scene, including the native Star geometry. The Viewer also opens these layouts interactively if you omit `--qml`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
repo="$PWD"
mkdir -p build/baseline-captures
(
    cd build/baseline-captures
    xvfb-run -a -s '-screen 0 4096x1200x24' env \
        QT_QPA_PLATFORM=xcb QSG_RHI_BACKEND=opengl \
        LIBGL_ALWAYS_SOFTWARE=1 QT_SCALE_FACTOR=1 sh -eu -c '
        capture() {
            timeout 120 "$1/build/galactic-chaos-viewer" \
                --qml "$1/docs/visual-baseline/Capture.qml" \
                --layout "$1/runtime/viewer/layouts/$2.json" \
                --scene "$3" --seed 24301 --density 1200 --quality 0
        }
        for scene in survey passage merger starburst starburst-poor; do
            capture "$1" baseline-1080p "$scene"
        done
        capture "$1" baseline-dual-1080p passage
    ' sh "$repo"
)
```

The reference captures used Qt 6.12.1, Xvfb with no compositor, and OpenGL on Mesa llvmpipe 27.0.0-devel (LLVM 23.1.5) on an AMD Ryzen 5 3600X. They record composition and encounter milestones. Native Plasma parity and pacing belong to later tickets.

Regenerate and compare the ten assets without overwriting the working tree. The reference comparison used Python 3.14.10 and Pillow 13.0.0.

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

All ten textures matched byte for byte. A staged install put the WorldService and all three texture families under the requested prefix. The full host suite passed **42/42** with `QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure --timeout 300 -j2`.
