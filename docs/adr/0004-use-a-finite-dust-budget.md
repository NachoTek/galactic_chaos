# Use a finite dust budget with a black-hole endgame

The simulation starts with a finite dust reservoir. Star formation consumes dust, and supernovae do not refill it. Black holes grow when feeding and shrink when idle; when dust is depleted and black holes dominate, the remaining structures collapse and the simulation restarts with a new dust-filled universe. This gives the scene a one-way arc instead of an endless recycle.

Status: accepted

## Amendment — 2026-12-10 (DK decision open)

**Status: the endgame condition as written is not reachable at default tuning.**
The decision text above is unchanged. The shipped default dust reservoir floors at
about 6 % of its initial value, so the "dust is depleted" trigger (1 % of
initial) never fires; the 3600 s cycle horizon is what actually ends the arc, and
the 45 s collapse follows it (see #26, open, and the #25 five-seed run: dust
0.060 at 3600 s).

Consequence: the one-way arc described above is real, but it is **horizon-driven,
not condition-driven** in the shipped configuration. Whether to lower the dust
floor, raise the endgame threshold, or restate this ADR as a time-based arc is a
**product decision for DK and is still open**; no code or tuning change was made
under the documentation pass that recorded this. Nothing here supersedes the
decision itself.
