# Runtime verification — nested Plasma lane (#14, #22)

Status: harness committed and executed on this host (Plasma 6.8.4 / KWin 6.8.4 /
Qt 6.12.1). All checks green on two virtual outputs. The live desktop session
was never touched: no `plasmashell --replace`, no signals to the user's plasma
or kwin processes, no writes to the real `~/.config`, `~/.local/share` or
`/run/user/<uid>`.

## How it runs

`runtime/nested-plasma-check.sh` re-execs itself under `dbus-run-session`, then:

1. `cmake -S . -B build -DCMAKE_INSTALL_PREFIX="$PWD/stage"`, build, install
   (package → `stage/share/plasma/wallpapers/org.nachotek.galactic-chaos`,
   module → `stage/lib/qml`, service → `stage/bin`).
2. Private environment: `XDG_RUNTIME_DIR` (0700), `XDG_CONFIG_HOME`,
   `XDG_DATA_HOME`, `XDG_CACHE_HOME`, `HOME` all under a fresh `mktemp -d`;
   `WAYLAND_DISPLAY=gc-nested-runtime`; `XDG_CURRENT_DESKTOP=KDE`.
3. `timeout 60s kwin_wayland --virtual --socket gc-nested-runtime
   --no-lockscreen --no-global-shortcuts --no-kactivities
   --width 1280 --height 800 --output-count N`
4. `qmltestrunner -platform wayland runtime/output-probe.qml` → screen names,
   logical sizes, DPR and origins; those rectangles become the service topology.
5. `timeout 60s stage/bin/galactic-chaos-worldservice --topology <json>
   --seed 24301 --speed 1` — the same binary the D-Bus activation file starts.
6. `timeout 60s plasmashell --no-respawn` inside the private bus/display.
7. Wallpaper selection via Plasma's own scripting API
   (`org.kde.PlasmaShell.evaluateScript`:
   `desktops().forEach(d => d.wallpaperPlugin = "org.nachotek.galactic-chaos")`).
8. Evidence capture, then teardown of only the harness's own children.

Exact commands used for the recorded runs:

```bash
runtime/nested-plasma-check.sh --outputs 2          # 17/17 checks pass
runtime/nested-plasma-check.sh --scale 2 --no-build # 13/13 checks pass
```

## Recorded results

Two outputs, `1280x800` each, `--output-count 2`
(evidence `runtime/evidence/20261210T155238Z`, git-ignored):

```
PASS  cmake configure
PASS  cmake build
PASS  cmake install into private prefix
PASS  nested kwin_wayland --virtual started (socket gc-nested-runtime, 2 output(s))
PASS  output probe: 2 output(s) reported by Qt
      PROBE screen=Virtual-0 logical=1280x800 dpr=1 origin=0,0
      PROBE screen=Virtual-1 logical=1280x800 dpr=1 origin=1280,0
PASS  WorldService owns org.nachotek.GalacticChaos.WorldService on the private bus
PASS  nested plasmashell started on the private bus
PASS  plasmashell created 2 desktop containment(s) for 2 output(s)
PASS  kpackagetool6 --type=Plasma/Wallpaper --list recognises the package (isolated data dir)
PASS  Plasma reports org.nachotek.galactic-chaos as the selected wallpaper
PASS  wallpaper root issued Snapshot() from the nested plasmashell (sender :1.17)
PASS  no QML/module errors in the plasmashell log
PASS  containment image for Virtual-0: PNG image data, 1280 x 800, 8-bit/color RGBA
PASS  containment image for Virtual-1: PNG image data, 1280 x 800, 8-bit/color RGBA
      per-view content overlap (Virtual-0 vs Virtual-1): both=147 onlyA=50 onlyB=52 overlap=59.0%
      service speed before settings: 1.0x; measured pace 1.01 sim-s per wall-s
PASS  settings page (configGeneral.qml) drives SetSpeed on the live service
      service speed after settings: 20.0x; measured pace 20.10 sim-s per wall-s
PASS  service reports the settings-page multiplier (20.0x, was 1.0x)
PASS  simulation pace changed with the setting (1.01 -> 20.10 sim-s per wall-s)
passed: 17  failed: 0
```

`--scale 2` (evidence `runtime/evidence/20261210T155255Z`): the virtual output
becomes `2560x1600` **logical with `dpr=1`**, the containment image is grabbed
at `2560 x 1600`, and all other checks stay green — see the DPR section below.

`ctest --test-dir build`: **20/20 pass** with these changes.

## #14 — what the nested run proves, and what it does not

Proven:

- **Load.** `kpackagetool6 --type=Plasma/Wallpaper --list` against the isolated
  `XDG_DATA_HOME` lists `org.nachotek.galactic-chaos`; Plasma's
  `org.kde.PlasmaShell.wallpaper(0)` reports `wallpaperPlugin =
  org.nachotek.galactic-chaos` for the containment (previously `org.kde.image`).
- **Instantiation + QML module import.** The wallpaper root's
  `WorldServiceClient` issues `Snapshot()` on the private bus (recorded in
  `dbus-monitor.log` from plasmashell's own connection, sender `:1.17`). A QML
  import or type error would have produced no call and an error line in
  `plasmashell.log`; neither happened (`no QML/module errors`). The captured
  containment PNG shows the live simulation objects (galaxy central masses with
  orbiting stars) — not the static placeholder path — so the client reached
  `Ready` and `main.qml`'s live branch executed.
- **Per-containment instantiation matches outputs.** Two virtual outputs → two
  desktop containments (`desktops()` → screen indices `0,1`), each holding a
  wallpaper instance and each producing its own containment image.
- **Geometry available to the shell.** Qt inside the nested session reports the
  output rectangles (`Virtual-0 @ 0,0 1280x800`; `Virtual-1 @ 1280,0
  1280x800`), and those exact rectangles were fed to the service as its
  topology.

Not proven:

- **Per-view projection slicing the World.** Both containment images show the
  same World region (measured 59 % bright-pixel overlap, i.e. the same content
  with slightly different object positions/timing). `main.qml` builds a
  `JsonTopologySource` but nothing feeds it, so `topology.viewForScreen(...)`
  finds no view and every root draws World origin `(0,0)`. The transform/clip
  math itself is proven by `qmlbridge-topology`, and the correct source data is
  already in `Snapshot().views`; connecting them is a `main.qml` change, which
  this lane is not allowed to make (parallel clouds edit). This is the remaining
  wiring for the #14 "viewports into one world" criterion.
- **Hotplug / preview / teardown semantics** in a real session.
- **Physical appearance on real hardware** (color, glow, blend) — screenshots
  from the nested compositor are the closest proxy.

## Native resolution / DPR path

Where physical pixel sizing comes from in `package/contents/ui/main.qml`:

- The root is `WallpaperItem`; Plasma seeds its `width`/`height` from the
  containment item, i.e. the output's **logical** size. Nothing in `main.qml`
  computes or pins a resolution.
- The only drawing item is `Canvas { anchors.fill: parent }`. Canvas 2D paints
  in logical coordinates; the Qt Quick scene graph rasterizes the canvas at the
  window's `devicePixelRatio`, so the physical framebuffer is
  `logical × DPR`. There is no fixed logical backbuffer and no manual
  `width * dpr` scaling to get wrong.
- `Screen` is used only for `Screen.name` (view selection), not for sizing.
  `Screen.devicePixelRatio` exists but is not needed with the anchor-fill
  canvas; a future DPR-aware rasterisation (e.g. a fixed-size
  `Canvas`/`ShaderEffect` backbuffer) would have to multiply by it explicitly.

Verified headlessly: the containment size per view (1280x800 logical, and
2560x1600 at `--scale 2`) and that Plasma renders the containment at exactly
that size (`grabContainmentImage` output dimensions match).

Not verifiable here: **DPR > 1**. KWin's `--virtual` backend applies `--scale`
by enlarging the logical output (`2560x1600`, `dpr=1`) instead of reporting a
scaled surface, so per-DPR rasterisation and mixed-DPR seams cannot be exercised
by this lane on this host. Those remain visual/manual checks on real HiDPI
outputs.

## #22 — settings and the debug speed control

Added (settings files only; `main.qml` untouched):

- `package/contents/config/main.xml` — `General/Speed` (`Double`, default `1`,
  min `0.25`, max `60`).
- `package/contents/ui/configGeneral.qml` — Plasma's wallpaper config page
  (`cfg_speed` config contract), a logarithmic slider over the full 0.25x–60x
  range, and a small "Service: Nx" readout. It owns a `WorldServiceClient` and
  pushes every change with `setSpeed()`; opening the page also applies the
  persisted value.
- `src/qmlbridge/worldserviceclient.{h,cpp}` — additive `speed` property,
  `setSpeed(double)` and `refreshSpeed()` over the existing service
  `SetSpeed`/`speed` property. No protocol or `src/core` change.
- `metadata.json` — version bump plus `X-KDE-ParentApp`;
  config-page discovery stays on the KPackage convention
  (`contents/config/main.xml` + `contents/ui/configGeneral.qml`).

Proven in the nested session: driving the real `configGeneral.qml`
(`runtime/settings-probe.qml` sets `cfg_speed`) changes the service's `speed`
property from `1.0x` to `20.0x`, and the measured simulation pace goes from
`1.01` to `20.10` simulated seconds per wall second. The logical step sequence is
unchanged (that invariant is covered by `core-speed-control`,
`worldservice-speed`).

Not done:

- The persisted value is applied when the settings page runs, not on shell
  startup: `main.qml` would need `world.setSpeed(configuration.speed)` at load.
  Left for the `main.qml` owner (frozen in this lane).
- No quality/density control: no consumer exists in `main.qml`, so the control
  would be inert UI. Speed is the only setting shipped.

## Residual limits

- `kwin_wayland --virtual` is headless: DPR > 1, mixed-DPR, and real GPU
  behaviour are unverified.
- The wallpaper root's own `width`/`height`/`Screen.*` values cannot be read
  without instrumenting `main.qml`; geometry is inferred from Qt's screen
  report and the containment grab size.
- Renders are a single frame each, not a frame-rate claim (#16).
