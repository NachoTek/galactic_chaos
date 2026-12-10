# QA compliance matrix — Galactic Chaos epic (#1), main @ `9caf526`

Independent QA pass, 2026-12-10, read-only worktree `/home/terminalsausage/repos/gc-wt-qa`
(detached `9caf526`). Nothing was fixed, committed or pushed; the live session was never
touched.

## What was actually executed

- `cmake -S . -B /tmp/qa-build -DCMAKE_BUILD_TYPE=RelWithDebInfo && cmake --build /tmp/qa-build -j`
- `ctest --test-dir /tmp/qa-build --timeout 300` → **33/33 passed**, 11.36 s
  (33 includes ECM's `appstreamtest` and the host-only `render-mainload`; CI registers 31).
- `runtime/nested-plasma-check.sh --outputs 2` (one disposable run) → **51/51 checks, 0 failed**,
  `passed: 51  failed: 0`, teardown 51 s, activation bounds `0 0 2560 800`,
  real-phase World-space overlap **0.0 %**, seam probe **10413 white px on both sides**,
  probe coverage left `{red:4093, green:0}` / right `{red:0, green:4048}`.
  Evidence: `runtime/evidence/20261210T173907Z/` (this worktree).
- Forgejo API: issue #1 body + all issues #2–#26 and their comments; CI run 2581
  `success` on `9caf526`.
- Re-ran the service benchmark at both 1200 and 3600 ticks to compare with `docs/spec.md`.

## Matrix

| ID | Criterion (source) | Verdict | Evidence | Gap |
|---|---|---|---|---|
| S-01 | KPackage `Plasma/Wallpaper`, id `org.nachotek.galactic-chaos`, `WallpaperItem` root (spec L15) | met | `package/metadata.json`; `package/contents/ui/main.qml:1-57`; `kpackagetool6 --list` PASS in `runtime/evidence/20261210T173907Z/kpackagetool-list.log` | — |
| S-02 | Project C++ QML module registers its own URI, installed under QML dir (spec L31, L125) | met | `src/qmlbridge/qmldir`, `src/qmlbridge/CMakeLists.txt`; `worldservice-qml-bridge` imports it; nested run shows module executed | No `.qmltypes` generated (#19 residual, qmllint warnings) |
| S-03 | CMake install prefix defaults to `/usr/local`, overridable (spec L17) | not met | `CMakeCache.txt`: `CMAKE_INSTALL_PREFIX:PATH=/usr`; no prefix set in `CMakeLists.txt` | Documented default is wrong; a plain `cmake --install` targets `/usr` |
| S-04 | Signed logical World coords, half-open rects, negative origins, DPR only rasterises (spec L66-68) | met | `qmlbridge-topology` (negative origin, mixed DPR, half-open seam); `world-coordinate`; `tests/tst_topology.cpp:38-73` | DPR≠1 is unit-math only, never rendered |
| S-05 | World bounds = union, gaps preserved, objects traverse gaps, no clamp/wrap (spec L69) | met | `tests/core/test_world_sizing.cpp:101-180`; `tests/tst_topology.cpp:63-73`; `worldservice-seam` | Gap traversal is model-level; no runtime observation |
| S-06 | Topology changes atomic, positions/velocities preserved on change (spec L69) | met | `qmlbridge-topology` atomic hotplug case; `tests/qml-bridge-integration.qml:118` (`test_06_hotplugIsAtomic`) | Runtime hotplug after first publish not exercised (spec L266, #19 residual) |
| S-07 | One object state evaluated once and clipped per view; matching positions at shared seam (spec L70) | partially met | `worldservice-seam`; nested probe: seam object 10413 px both sides at y=299.5; real containments 0.0 % World overlap | Seam proof uses synthetic probe bodies, not simulation objects; real-phase images contain only ~350 bright px each, so the "real" disjointness check is nearly vacuous |
| S-08 | World ownership: no process-global singleton, ref-counted per-engine service (spec L74) | partially met | Implemented as session-bus service (`src/worldservice/`), single-owner registration (`main.cpp:418`, `:450`); broker path chosen in Ticket 2 ranking | The spec's per-engine ref-counted QObject design is not what shipped; section not revised to match the broker. Single-owner rejection path has no test |
| S-09 | Frozen v1 bus/object/interface/method signatures unchanged (spec L110) | met | `src/worldservice/service.cpp`; `worldservice-clients-cpp`; `tests/run-worldservice-clients.sh` | "Frozen" is misleading: `SetSpeed`, `SetTopology`, `views`, `topologyConfigured` were added without a v2 |
| S-10 | Additive v1.1 tombstones (`removed`), kind strings, Snapshot complete (spec L188-205) | met | `worldservice-lifecycle`; `worldservice-lifecycle-live` (ghost/bigbang scenarios) | Client removal latency = one publish (~33 ms), documented |
| S-11 | Additive `SetTopology(av)->b`, first-writer-wins, `topologyConfigured`, 10 s defer/exit 7 (spec L116) | met | `worldservice-topology-defer`; `worldservice-activation`; nested activation phase (pid 331628, no topology injection) | — |
| S-12 | Additive `SetSpeed(d)->b`, 0.01–1000x bounds, timestep unchanged (spec L159-161) | met | `core-speed-control`; `worldservice-speed`; settings page → 4.01→19.73 sim-s/wall-s in nested run | — |
| S-13 | `ScreenTopologySource` in-process provider over `QGuiApplication::screens()` (spec L129) | met | `qmlbridge-screentopology`; nested `TOPOLOGY root ... matched` for both outputs | Contradicts Ticket 2's explicit rejection of Qt `QScreen` as authority (see Contradictions) |
| S-14 | `main.qml` draws service objects through `TopologyModel`, clips per view, placeholder until Ready, no World-origin fallback (spec L131) | met | `package/contents/ui/main.qml:89-200`; `render-mainload`; nested logs show matched views and no fallback | — |
| S-15 | Runtime proof in a disposable real `plasmashell` (spec L135, #14) | met | Independent run: 51/51, activation bounds equal union, 0.0 % overlap, 2 containment PNGs | Numbers in `docs/runtime-verification.md` are stale (see Contradictions) |
| S-16 | ~60 fps on the reference machine (issue #16, US-28) | partially met | `runtime/evidence/perf-*` absent; docs table p95 16.66–17.69 ms at real-scene sizes | No real GPU/scanout; shipped wallpaper repaints on the ~30 Hz publish tick, so visible motion is ~30 Hz even if compositor frames are 60 Hz |
| S-17 | Quality fallback reduces detail before dropping frames (issue #16, US-29) | partially met | `FrameMeter.qml`; `render-framemeter`; auto run degraded 0→1→2 and p95 35.72 ms | Fallback is reactive (after sustained p95 miss); the anomalous auto run never recovered; in the shipped 30 Hz-repaint wallpaper `FrameAnimation` mostly samples idle compositor frames |
| S-18 | Native monitor resolution (US-30, #14) | partially met | `Canvas` at logical size, Qt rasterises at window DPR (`docs/runtime-verification.md:176-195`) | DPR>1 and mixed DPR never rendered; `kwin_wayland --virtual --scale` only enlarges logical size |
| S-19 | CI build + non-shrinking test inventory (issue #17) | met | `.forgejo/workflows/ci.yml`; run 2581 `success` on `9caf526`; guard lists 31 tests | CI has no Plasma, so `render-mainload` is excluded permanently; no oldest-supported-Plasma job |
| S-20 | Documented benchmark payload/CPU sanity (spec L147-151) | partially met | `worldservice-benchmark` passes; my 3600-tick run: 81 objects, 850 publishes, 28.33 Delta/s, 78.0 obj/Delta, 45.4 µs/step, 192.4 µs/publish, ~146 KB/s | Spec quotes 78 objects, 69.0 obj/Delta, 25.9 µs/step, 109.8 µs/publish, ~129 KB/s; registered ctest runs `--benchmark 1200` (10 s), not the documented 3600 |
| S-21 | Validate the declared Plasma 6.0 compatibility floor in CI (spec L27) | not met | Only host Plasma 6.8.4 and Plasma-free CI | No oldest-runtime job; floor is policy only |
| S-22 | Multi-process World continuity beyond one session bus (spec L74, L155) | not verifiable in this environment | Explicitly out of scope in spec and #19/#20 | Needs a second shell/process and a cross-process proof |
| US-01 | Ambient wallpaper animates by itself (issue #1 story 1) | met | Nested run: package instantiated, Snapshot issued, objects drawn | Live user session never used (policy) |
| US-02 | One continuous space across all monitors; objects drift between displays | partially met | Broker one World; per-view half-open clips; 0.0 % World overlap; synthetic seam body on both sides | Real simulation bodies never observed crossing the seam; single-process/session only |
| US-03 | World scales with total screen area at constant density | met | `core-world-sizing`; `#23` fix (covered area); gap-equivalence test `test_world_sizing.cpp:158-180` | — |
| US-04 | Opens with a dusty mist across the screen | partially met | `BackgroundLayer` dust band + initial nebulae (`world.cpp:444-503`) | No full-screen mist/dust rendering; the "mist" is a static gradient plus faint clouds |
| US-05 | Stars **and galaxies** form from dust over time | met | Stars: `core-dust-cycle`, `StarFormed`; galaxies: `core-dust-endgame` galaxy-condensation case, `GalaxyFormed` (#27) | Condensation galaxies are seeded only from large nebulae; mechanism is emergent, not authored |
| US-06 | Star formation rare and dust-gated | met | `core-dust-cycle` (zero dust ⇒ zero formation forever); `world.cpp:510-567` | — |
| US-07 | Stars carry mass and age | met | `core-supernovae`; `src/core/galaxy.h` | — |
| US-08 | Only the most massive stars go supernova | met | `core-supernovae` | — |
| US-09 | Supernovae triggered by age and size | met | `core-supernovae`; `world.cpp` stellar evolution | — |
| US-10 | Supernova produces a visual dust cloud, never refills the budget | met | `worldservice-lifecycle` (remnant at star position); clouds published; `world.cpp:600` "never add dust back" | Visual cloud subtlety is #15 |
| US-11 | Nebulae are finite dust reservoirs that deplete and fade | met | `core-dust-cycle` drains to exactly zero (partial final star, galaxy sink); `DustDepleted`; five-seed probe dust 0.000 at end | Visual fade depth is #15 |
| US-12 | Galaxies are star swarms with central masses | met | `core-galaxy-swarm` | — |
| US-13 | Central masses vary in type | met | `src/core/galaxy_catalog.cpp`; `core-black-holes` | — |
| US-14 | Real galaxy shapes, types and centres where possible | partially met | `galaxy_catalog.cpp` archetypes; morphology drives star distribution/colour (`world.cpp:131-160,416-418`) | No real shapes/textures; sky positions/orientations deliberately not preserved (issue body) |
| US-15 | Famous anchors plus procedural fillers | met | `core-galaxy-anchors` (Andromeda, Triangulum, LMC/SMC, Sombrero, Whirlpool) | — |
| US-16 | Stars flung during galaxy collisions | met | `core-galaxy-collisions` | — |
| US-17 | Stars captured by black holes | met | `core-black-holes` | — |
| US-18 | Stars blown away by supernovae | met | `core-supernovae` | — |
| US-19 | Black holes form inside galaxies | met | `core-black-holes` | — |
| US-20 | Black holes consume, grow, shrink, drift | met | `core-black-hole-growth` | — |
| US-21 | Black holes collide with and consume galaxies | met | `core-black-hole-growth`; `GalaxyMerged` events in #25 evidence | — |
| US-22 | Growth scaled and capped | met | `core-black-hole-growth` | — |
| US-23 | Default cycle about one hour | met | `core-dust-pacing` four topologies × five seeds: means 3543 / 3724 / 3893 / 4044 s, range 2636–4729 s, density bias ≤ 20% (#28); `core-dust-endgame` default-topology dust end + 45 s collapse | Ends earlier/later than 3600 s depending on seed; 3600 s is a calibration target |
| US-24 | Cycle ends when dust is depleted **and** black holes dominate, last structure collapses | met | `core-dust-endgame` (all five seeds end on the dust threshold, not the safety horizon); `core-cycle-phases` (clock above threshold does not collapse) | Dominance is reported as a desired consequence, not a gate (#26 ruling) |
| US-25 | Big bang restarts with a fresh dust-filled universe | met | `core-cycle-restart`; `worldservice-lifecycle-live` bigbang scenario | — |
| US-26 | Fresh universe at each Plasma login | met | No persistence; `World::generate` per service lifetime (`spec L181`); `core-cycle-restart` fresh-World case | Actual logout/login not exercised; a still-running service survives a plasmashell restart (same login) |
| US-27 | Debug speed control at runtime | met | `core-speed-control`; `worldservice-speed`; `configGeneral.qml`; nested settings probe | — |
| US-28 | Roughly 60 fps on this machine | partially met | doc table p95 17.24 ms (1×1280×800 real scene), 18.61 ms (2 outputs) | Headless nested lane only; no GPU/scanout; scene repaint is 30 Hz |
| US-29 | Quality fallback reduces detail before dropping frames | partially met | `render-framemeter`; auto trace `[0,1,2]`; pinned q1/q2 p95 17.87/17.36 ms | Documented anomalous run p95 35.72 ms; 4× at 2560×1600 p95 37.63 ms; no proof for live session |
| US-30 | Render at native monitor resolution | partially met | Logical-size Canvas + DPR rasterisation path; grabs are exact logical size | No DPR>1 / mixed-DPR rendering evidence |
| US-31 | Stylized but physically grounded render that reads well at wallpaper scale | partially met | Four layers (`ComposedRenderer`); `render-composedrenderer`; containment PNGs | No recorded visual judgement in the repo; evidence images are gitignored; real-phase grabs are very dark |
| US-32 | Headless, reusable engine | met | `galactic-core` links only the C++ stdlib (`CMakeLists.txt:87-101`); `src/core` Qt-free | — |
| US-33 | Deterministic fixed timestep | met | `core-speed-control` (same digest at 0.25/1/8/60x); `core-cycle-restart` identical event sequence | — |
| US-34 | Plugin is a thin adapter over the engine | met | `simhost` adapter; QML bridge; `src/core` unmodified | Adapter is a separate service process + QML client, not "thin" in the deployment sense |
| US-35 | Engine exposes state and events cleanly | met | `Snapshot`/`Delta`/`QueryDelta`; `RenderFrame`; event kinds in `src/core/events.h` | — |
| A-14.1 | Plugin renders the continuous World across all monitors as viewports | partially met | Nested 2-output run: each containment matched its view, disjoint World slices | Synthetic seam only; no real-body crossing; no >2 outputs in runtime |
| A-14.2 | Rendering uses each monitor's native resolution | partially met | Exact logical-size grabs; DPR path documented | DPR>1 untested |
| A-14.3 | Debug speed control wired to the engine | met | settings probe 4.01→19.73 sim-s/wall-s; `SetSpeed` in dbus monitor | — |
| A-14.4 | Plugin verified running in a Plasma desktop | partially met | Nested `plasmashell --no-respawn`, package selected, wallpaper instantiated | Not the user's live desktop (policy), and nested outputs are virtual |
| A-15.1 | Galaxies/stars/nebulae/black holes use glowing particles and soft nebulae | met | `StarLayer`, `NebulaLayer`, `CentralMassLayer`; `render-*` tests | Black-hole/nebula visual quality is subjective |
| A-15.2 | Sample frames read well at wallpaper scale | not verifiable in this environment | Containment PNGs exist | No reviewer/visual record; 1280×800 only; images near-black |
| A-15.3 | Visual verification recorded with screenshots | partially met | `runtime/evidence/20261210T173907Z/containment-*.png` | Evidence dirs are gitignored; no screenshot committed or linked from #15 |
| A-16.1 | Holds roughly 60 fps with the default scene | partially met | p95 17.24/18.61/17.69 ms in nested lane | No real GPU; shipped repaint 30 Hz |
| A-16.2 | Under load, fallback reduces scale/detail before dropping frames | partially met | `FrameMeter` hysteresis; pinned q1/q2 cheaper | Auto run failed to restore; threshold is post-hoc |
| A-16.3 | Profiling and fallback scenario documented | met | `docs/render-performance.md` | Raw perf evidence directory is missing |
| A-22.1 | Wallpaper settings page with debug speed | met | `configGeneral.qml`; nested settings probe | Only `Speed` is exposed |
| A-22.2 | Pause/suspend behaviour | not met | No pause/suspend code or control (`grep` finds none) | #22 closed without delivering or listing it as residual |
| A-22.3 | Mixed-display validation | not met | Docs explicitly say DPR>1/mixed DPR unproven | No validation performed |
| A-22.4 | Packaging/install/uninstall guidance | not met | Root `README.md` is 17 bytes; no package README/docs | #17/#22 closed without install/uninstall docs |
| A-22.5 | Bounded CPU/GPU use | partially met | CPU: benchmark + speed invariant; 2-output 45 µs/step | No GPU bound or live CPU measurement; no pause path |
| A-25 | Default-cycle pacing measured against the one-hour spec | met | #25 comment: five seeds, 3645 s, full phase timeline | Notes the dust floor but does not fix it |
| A-26 | Endgame dust condition reachable at default tuning | met | `core-dust-endgame`: five seeds, all reach 1 % and fire EndgameReached on the condition; dust ends at 0.0000 | Resolved by draining the sub-cost residue and adding the galaxy sink; see ADR 0004 amendment |

## 1. Contradictions and stale claims

1. **Spec contradicts itself on the Plasma loader.** `docs/spec.md:56` says `loadWallpaper`
   constructs a `SharedQmlEngine(containment)`; `docs/spec.md:52` and `:86` say current
   upstream does **not** and uses `PlasmaQuick::globalEngine()`. The whole Ticket 2 verdict
   appears twice (headings at L46 and L80) in two versions.
2. **Spec rejects Qt `QScreen` as topology authority, then ships it.** L50/L62 say
   `QScreen::geometry()`/`devicePixelRatio()` are "not selected"; L129 and Slice 2 adopt
   `ScreenTopologySource`/`QGuiApplication::screens()` as the "practical authority" and #19
   closed on it. The verdict was never revised or re-approved.
3. **Benchmark numbers in the spec are stale.** `docs/spec.md:147-149`: 78 objects,
   69.0 obj/Delta, 25.9 µs/step, 109.8 µs/publish, ~129 KB/s for "3600 fixed ticks".
   Actual at `9caf526` (my run): **81 objects, 78.0 obj/Delta, 45.4 µs/step,
   192.4 µs/publish, ~146 KB/s**. The registered CTest passes `--benchmark 1200`
   (`CMakeLists.txt:110`), i.e. 10 s, not the documented 30 s.
4. **Runtime doc cites a non-existent evidence directory.** `docs/runtime-verification.md:58`
   names `runtime/evidence/20261210T163613Z`; the tree contains `160007Z`, `164505Z`,
   `172439Z`, `173050Z`, `173907Z`. The quoted coverage (`1232`/`5652` white px, L126-138)
   does not match the retained `173050Z/slicing.log` (4093/4048/18351, seam 10413).
5. **Runtime doc contradicts itself on the check count and duration.**
   `docs/runtime-verification.md:4` and spec L135 say 37 checks; L226 says 51 checks / 87 s.
   Independent run at `9caf526`: **51 checks, 51 s**.
6. **Perf evidence is missing.** `docs/render-performance.md:116` cites
   `runtime/evidence/perf-20261210T171236Z/`; no `perf-*` directory exists anywhere under
   `repos/`. The #16 table cannot be re-derived from retained raw data.
7. **Perf doc says "ctest (31 tests)" (L213); runtime doc says "23/23" (L105).** Host today:
   33 registered, 33 passed; CI: 31.
8. **Host Plasma version is wrong in the spec.** L27/L37 say 6.8.3; `plasmashell`/`kwin` are
   **6.8.4**, and the other two docs say 6.8.4.
9. **Spec still says runtime loading was impossible.** L37: "a disposable runtime load test
   still could not be performed … Do not claim runtime proof", while L135 and L250 claim a
   37-check nested runtime proof.
10. **Install paths contradict.** Spec L17 says the prefix defaults to `/usr/local`; the
    generated cache says `/usr`. Spec L108 says the service goes to
    `~/.local/share/dbus-1/services/`; `CMakeLists.txt:17` installs to
    `${CMAKE_INSTALL_DATADIR}/dbus-1/services` (i.e. `/usr/share/...` with the default
    prefix), and the `.service` `Exec=` is absolute-prefix based.
11. **"Frozen v1" protocol grew methods.** L110 freezes bus/object/interface and signatures,
    yet `SetSpeed` and `SetTopology` were added to the same interface; the doc calls this
    additive v1.1 but the wire contract is no longer frozen.
12. **One-hour/endgame story contradicts the measured default.** ADR 0004 and US-24 require
    dust depletion; #26 (open) proves a 6 % dust floor and a horizon-triggered endgame, while
    spec L167-169 still describes a condition-triggered endgame and #25 closed as "matches
    the one-hour spec".
13. **"60 fps" vs 30 Hz repaint.** Issue #16 asks for ~60 fps; `main.qml` repaints only on
    `onObjectsChanged`/`onTickChanged` (~30 Hz publish). Docs admit the probe force-drives
    frames, so the measured 60 Hz is not the shipped visual cadence.
14. **#22 scope silently dropped.** The issue body requires pause/suspend, mixed-display
    validation and packaging/install/uninstall guidance; the close comment reports only speed
    and one ordering residual. No pause/suspend code exists; README is a stub.
15. **ADR 0001 claims power-management integration** ("login and power management"), but no
    suspend/resume path exists anywhere.
16. **`docs/proposed-tickets.md` contradicts the tracker**: it still says #19–#22 are open /
    `needs-triage`, while all are closed.
17. **Metadata version drift:** project `VERSION 0.1.0`, `package/metadata.json` `0.2.0`.

## 2. What a fresh reader would interpret differently

- **"60 fps"** reads as visible motion; the code delivers 60 Hz compositor frames with a
  30 Hz scene update. Only the probe's `driveFrames` produces 60 Hz repaints.
- **"Continuous World across monitors"** reads as one QML scene; it is a broker-owned World
  with independent roots/contexts. Two Plasma processes would show two different Worlds.
- **"Native resolution"** reads as a native-pixel render target; it is a logical-size Canvas
  relying on Qt's DPR rasterisation, unproven for DPR>1.
- **"Dust depleted"** reads as zero (or 1 %); the default floor is 6 % and the event is
  effectively horizon-driven.
- **"Fresh universe each login"** reads as every session; it is every *service lifetime*, and
  the service can outlive a plasmashell restart within the same login.
- **"Frozen protocol"** reads as wire-stable; two methods and several dict keys were added.
- **"Verified in a Plasma desktop"** reads as the user's desktop; the proof is a nested
  virtual compositor with `--no-respawn`.
- **"Quality fallback before dropping frames"** reads as feed-forward; the implementation is
  reactive hysteresis after sustained p95 misses.
- **"Endgame condition"** reads as reachable; `endgameDustFraction=0.01` is dead at defaults.
- **Test counts**: "33 tests" (host), "31 tests" (CI), "23/23" and "31 tests" in docs all
  refer to different inventories; a reader cannot tell which is canonical.

## 3. Residual / unproven (honest separation)

- Real-GPU, real-scanout 60 fps; the perf lane is a headless virtual compositor and its raw
  evidence directory is missing.
- Visible-motion cadence: the wallpaper repaints at the ~30 Hz publish rate, so the 60 fps
  frame-swap numbers do not describe the shipped scene.
- Mixed DPR and any DPR>1 rasterisation; all runtime runs are `dpr=1`.
- Runtime output hotplug (add/remove); `kwin_wayland --virtual --output-count` is fixed.
- Service/view geometry divergence after a hotplug following the first publish (#19 residual).
- Preview creation/teardown semantics, duplicate wallpaper instances, engine recreation.
- Real simulation bodies crossing a live seam; the seam proof uses synthetic probe objects and
  the "real" containment images contain only ~350 bright pixels each.
- Suspend/resume and pause behaviour (also an unmet #22 requirement).
- Multi-process continuity beyond one session bus (explicitly out of scope).
- Single-owner rejection (second service exits) — code exists, no test.
- Cross-client speed ordering when several clients replay cached speeds (#22 residual).
- Long-run stability/soak and memory growth; longest measured run is 30 s.
- Aesthetic judgement ("reads well at wallpaper scale") and committed visual evidence.
- Endgame at default tuning — blocked by open #26.
- Oldest-supported Plasma (6.0 floor) validation in CI.
- A real logout/login to confirm "fresh universe per login".

## 4. Verdict

The epic cannot be closed truthfully today. What is genuinely solid: the headless core and
its determinism (13 core/service suites), the packaging and QML module, the brokered World
protocol including lifecycle/activation/speed, and a reproducible nested-Plasma proof
(51/51) that the package loads, slices per output and applies persisted speed. That is a
real, working wallpaper engine in a disposable shell.

What is missing for an honest close:

1. Resolve open #26 and make US-24/ADR 0004's endgame condition reachable (or explicitly
   amend the spec/ADR to a time-based arc and rewrite the story).
2. Decide and state what "60 fps" means; either publish/repaint at 60 Hz or reword #16 and
   US-28 to "60 Hz frame pacing, 30 Hz scene update" with evidence.
3. Deliver or explicitly de-scope #22's pause/suspend, mixed-display validation and
   packaging/install/uninstall guidance; fix the default install prefix (`/usr`, not
   `/usr/local`) and the service install path.
4. Prove seam continuity with real simulation bodies (not only synthetic probes), and
   DPR>1/mixed-DPR rendering on a real or virtual HiDPI output.
5. Either prove runtime hotplug or keep it a documented non-goal; same for preview teardown
   and multi-process continuity.
6. Reconcile the documentation with the code/evidence: delete the duplicated Ticket 2
   section, fix the QScreen verdict, refresh benchmark numbers, correct evidence paths and
   check counts, and retire `docs/proposed-tickets.md` or mark it historical.
7. Retain the perf evidence (or re-run and commit/summarise it) so #16 is auditable.

Until 1–4 are addressed, the truthful status is "engine and nested-Plasma integration
complete; product acceptance criteria partly met, with an open endgame defect and no
live-session/real-GPU proof".
