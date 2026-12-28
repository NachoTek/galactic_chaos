# Tidal deformation replay (#82)

This note records the exact inputs for the visible spaghettification change
(`stretch` toward a black hole, `narrow` across that axis). The deformation is
a render-only projection of the same tidal field used by #81: the World state,
ordered events, horizon capture, and black-hole coalescence behavior are
unchanged. `kPhysicsVersion` was `3` when these inputs were recorded; it is
`4` after the seeded Nebula count and appearance decision (ADR-0010), and the
replay below still reproduces unchanged on `4`.

## Production Viewer and installed Survey replay

| Input | Value |
|---|---|
| Seed | `24301` |
| Scene | `survey` (Survey) |
| Density | `1200` |
| View / World | one 1920×1080 output, 1× zoom (`WorldGeometry::rectangle(1920, 1080)`) |
| Quality | `0` |
| Physics version | `3` (recorded baseline; `4` current) |

The same inputs run in the Single-window Viewer and in the installed Survey
wallpaper (both take the shared core Frame through the dense Frame path). Exact
reference ticks:

| Trajectory | Object / attractor | Approach frames | Strongest pre-crossing frame | Horizon crossing / loss |
|---|---|---|---|---|
| Direct plunge | Star `32375` into central black hole `10` | tick `0` (`stretch=2.264`, `narrow=0.671`) | tick `10` (`stretch=2.519`, `narrow=0.605`, distance decreasing) | tick `11`, Star absent from the Frame |
| Bound approach | Star `21659` around central black hole `6` | tick `500` (`stretch=1.435`, `narrow=0.887`, distance `7.123`) | tick `525` (`stretch=3.079`, `narrow=0.460`, distance `2.927`) and tick `529` (`stretch=3.192`, `narrow=0.430`, distance `2.598`) | tick `530`, Star absent from the Frame |
| Tidal stream / disruption (#81) | Star `12643` by roaming hole `41485` | tick `2340` (`stretch=2.399`, `narrow=0.636`), tick `2345` (`stretch=2.918`, `narrow=0.501`) | tick `2349` (`stretch=3.410`, `narrow=0.373`) | star disrupted at tick `2350` outside the horizon; deformed live debris at tick `3000` |

In every row the long axis is `atan2(hole.y - body.y, hole.x - body.x)` and
the measured stretch increases while narrow decreases as the body approaches.
The last visible frame in each trajectory remains outside the published horizon
radius: the direct plunge at tick `10` is `5.445` from hole `10` (radius
`5.403`), and the bound approach at tick `529` is `2.598` from hole `6`
(radius `2.595`). Capture uses the same final published radius at the end of
the tick, and the galaxy projection never pulls a Star inside a horizon before
that capture; both bodies are absent on ticks `11` and `530`.
The #81 reference `TidalStripped` events remain at tick `2347` and
`TidalDisrupted` at tick `2350`; at tick `3000` the Survey Frame still carries
the live debris stream. Deformation remains confined to a small fraction
(well under 10%) of the ~40k normal-density objects.

Replay in the production Viewer:

```sh
./build/galactic-chaos-viewer --single-window --seed 24301 --scene survey \
  --density 1200 --quality 0
```

Use `G` (seek) to land paused on the exact ticks above: `0`, `10`, `11`, `500`,
`525`, `529`, `530`, `2340`, `2345`, `2349`, `2350`, `3000`. The automated
equivalents are `viewer-deformation-replay`,
`worldservice-deformation-transport`, and `core-tidal-deformation`.

## Controlled core regression inputs

The controlled tests use one 1920×1080 display, controlled density
`starsPerLogicalPixelSquared = galaxiesPerLogicalPixelSquared =
1 / (1920 × 1080)` with `minStarsPerGalaxy = 1` (one galaxy, one Star), a
roaming black hole of mass `1000` at `(960, 540)` (horizon `0.5` with the
default `blackHoleHorizonScale = 0.0005`), and a mass-`2` Star. Stripping is
disabled for the trajectory-shape cases so the crossing itself is isolated.

| Case | Test seed | Star start / velocity | Expected result |
|---|---|---|---|
| Direct plunge | `820` | `(980, 540)`, `(0, 0)` | straight line; deformation grows to horizon crossing at tick `379`; `StarConsumed` event on horizon `0.5` |
| Bound approach | `821` | `(980, 540)`, `(0, 1.0)` | curved infall (sweeps > 0.5 rad); deformation grows with the curved trajectory; crossing at tick `385` on horizon `0.5` |
| Near miss | `822` | `(960, 540)`, hole passes at impact `2` at speed `120` | maximum `stretch > 1.5`, `narrow < 0.85`; Star survives, deformation returns to `1/1`, no merge or debris |
| Dense core | `823` | core mass `3000` at `(961.5, 540)` | `CentralMass` Frame object stretches toward the hole while the core remains outside the horizon |
| Debris | `824` | stripping flyby (Star `(960, 540)`, hole `(940, 542)` at `120`) | live `Debris` objects stretch toward the hole and carry the same angle convention |

These assertions live in `tests/core/test_tidal_deformation.cpp`.

## Automated checks

- `core-tidal-deformation`: rendered Frames and trajectories for direct
  plunge, bound approach, near miss, dense core, debris, and the seeded Survey
  replay above.
- `worldservice-deformation-transport`: shared `RenderObject` → wire map →
  dense Frame split, with explicit `stretch=1`, `narrow=1`, `stretchAngle=0`
  reset maps when a body returns to round, and native-point exclusion for
  deformed Stars.
- `viewer-deformation-replay`: exact Single-window `ViewerWorld` replay of the
  Survey seed/tick table above.
- `render-starlayer` and `render-centralmasslayer`: rotated/scaled sprite
  geometry and seam clip extent for deformed Stars/debris and central cores
  (black holes keep their unrotated horizon treatment).

Run them with:

```sh
ctest --test-dir .verification/build --output-on-failure \
  -R '^(core-tidal-deformation|worldservice-deformation-transport|viewer-deformation-replay|render-starlayer|render-centralmasslayer)$'
```

The full native suite and non-destructive visual lane remain the release gate;
installed Plasma desktop captures are coordinated separately and must use the
same seed `24301`, 1920×1080 output, density `1200`, and ticks listed above.
