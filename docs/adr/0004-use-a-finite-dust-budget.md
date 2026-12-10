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
