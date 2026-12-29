# Tidal deformation replay (#82)

This note records the exact inputs for the visible spaghettification change
(`stretch` toward a black hole, `narrow` across that axis). The rendering
projects the same tidal field used by #81. The reference uses physics version
8, with the stellar population, core collapse, and advancing Shock fronts from #87.

## Production Viewer and installed Survey replay

| Input | Value |
|---|---|
| Seed | `24301` |
| Scene | `survey` (Survey) |
| Density | `1200` |
| View / World | one 1920×1080 output, 1× zoom (`WorldGeometry::rectangle(1920, 1080)`) |
| Quality | `0` |
| Physics version | `8` |

The same inputs run in the Single-window Viewer and in the installed Survey
wallpaper (both take the shared core Frame through the dense Frame path). Exact
reference ticks:

| Trajectory | Object / attractor | Approach frames | Strongest pre-crossing frame | Horizon crossing / loss |
|---|---|---|---|---|
| Direct plunge | Star `32375` into central black hole `10` | tick `0` | tick `10` | tick `11`, Star absent from the Frame |
| Bound approach | Star `38721` around central black hole `10` | tick `176` (`stretch=2.313`, `narrow=0.659`), tick `201` (`stretch=3.163`, `narrow=0.438`) | tick `205` (`stretch=3.200`, `narrow=0.428`) | tick `206`, Star absent from the Frame |
| Tidal stream / disruption (#81) | Star `30420` by central black hole `2` | tick `7900` (`stretch=2.801`, `narrow=0.532`), tick `7908` (`stretch=3.086`, `narrow=0.458`) | tick `7910` (`stretch=3.251`, `narrow=0.415`) | tick `7911`, Star disrupted outside the horizon |

In every row the long axis is `atan2(hole.y - body.y, hole.x - body.x)`.
Stretch increases and the body narrows as it approaches. The captured Stars
remain outside the published horizon in their last visible Frame. The first
tidal strip occurs at tick `6848`, the first disruption at tick `6850`, and
the live debris stream is still visible at tick `8000`. Fewer than 10% of
the objects in the pre-disruption Frame show deformation.

Replay in the production Viewer:

```sh
./build/galactic-chaos-viewer --single-window --seed 24301 --scene survey \
  --density 1200 --quality 0
```

Use `G` (seek) to land paused on the exact ticks above. The automated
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
