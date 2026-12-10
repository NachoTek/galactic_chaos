# Use a finite dust budget with a black-hole endgame

The simulation starts with a finite dust reservoir. Star formation consumes dust, and supernovae do not refill it. Black holes grow when feeding and shrink when idle; when dust is depleted and black holes dominate, the remaining structures collapse and the simulation restarts with a new dust-filled universe. This gives the scene a one-way arc instead of an endless recycle.

Status: accepted

## Amendment — 2026-12-10 (#26 resolved by DK ruling)

The decision text above is unchanged. DK ruled that the arc is **triggered by the
dust quantity**, which is a tunable parameter, and that a run may take a
different amount of time depending solely on its seeded randomness. The original
"and black holes dominate" clause is now a **desired consequence reported in the
status**, not a gate (implemented in `cycle.cpp` / `cycle.h`).

The ~6 % dust floor recorded during the earlier documentation pass was a bug, not
tuning. Star formation refused to spend a nebula's sub-cost residue, stranding up
to `nebulae * starFormationDustCost` forever. Formation now spends
`min(cost, remaining)` (the last star is lighter) and a dust-rich nebula can
condense into a new galaxy, so the reservoir drains to zero and the 1 %-of-initial
threshold is reachable at defaults. Five default seeds end by the dust condition
at 2636–4313 s (`core-dust-endgame`), not on a clock. The nominal 3600 s remains a
calibration target and the basis for the visual phase timeline;
`endgameSafetyHorizonSeconds` is a safety fallback for a World that cannot
deplete, never the normal trigger.

## Amendment — 2026-12-10 (#28: density-invariant consumption)

The budget scales with the covered display area
(`initialDust = coveredArea x dustPerLogicalPixelSquared`, `world.cpp`), but
star formation attempted once per fixed `starFormationMeanIntervalSeconds`
regardless of area. Its consumption rate was therefore absolute while the
budget was not: a one-output scene drained in about half the time, and three
outputs took about 1.5x as long as the two-output default.

The consumption rate is now normalized to the budget. The attempt interval is
scaled by `starFormationReferenceArea / coveredArea`, with the reference set to
the two-output default (2 x 1920 x 1080). The seeded budget, the
`endgameDustFraction` threshold and the collapse trigger are unchanged; only
the pacing scales, so the dust quantity stays the sole trigger. `core-dust-pacing`
measures four topologies x five seeds on shipped defaults:

| layout | initial dust | mean end (s) | min-max (s) |
| --- | --- | --- | --- |
| 1 x 1920x1080 | 1037 | 3542.9 | 2797-4499 |
| 2 x 1920x1080 (default / reference) | 2074 | 3723.6 | 2636-4313 |
| 3 x 1920x1080 | 3110 | 3893.0 | 3402-4729 |
| 640x480 | 154 | 4043.7 | 2800-4691 |

Systematic bias `|mean(1x) - mean(2x)| / mean(2x) = 4.9%` and for 3x `4.6%`,
inside the 20% tolerance; overlapping seed bands alone would have hidden the old
~50% one-monitor bias. Every run across all four topologies ends on the dust
condition: no `stalled`, no safety-horizon collapse. The default topology is the
normalization reference, so its numbers are unchanged (2636-4313 s). The 3600 s
`cycleDurationSeconds` remains a calibration target, never a deadline.
