# Use one continuous world across all monitors

The wallpaper should simulate one world whose size scales with total screen area, keeping galaxy and star density constant. Each monitor shows a section of the same world, and objects can move across display boundaries. Separate per-monitor scenes would break the sense of one space and prevent objects from crossing between displays.

Status: accepted

## Amendment — 2026-12-10 (topology authority)

The decision above is unchanged; this records how its implementation departed
from the path the spec first chose.

- **Topology authority is `QGuiApplication::screens()`, inside `plasmashell`.**
  The Ticket 2 verdict named KWin's `KWin::Output` as the preferred provider and
  explicitly rejected Qt `QScreen`. `KWin::Output` turned out not to be
  injectable into wallpaper QML (no supported hook; see the Ticket 2 bridge
  verdict), so the shipped provider is `ScreenTopologySource` over Qt's own
  screen model in the shell process — the QML-only fallback the same Ticket 2
  section already described. #19 was closed on it. The rejection was never
  re-approved as a reversal; `docs/spec.md` carries the dated supersession note.
- **Consequence:** the topology is what the shell process can see, cross-checked
  per root against `Screen.name`. It has been proven in a nested Plasma session
  with two virtual outputs (51/51 checks, both roots matching their view,
  `TOPOLOGY MISMATCH` never logged) and for gap/negative-origin/mixed-DPR
  arithmetic in unit tests. Runtime output hotplug and DPR > 1 rendering are
  still unproven.

## Amendment — 2026-12-10 (ownership: broker, not per-engine)

The implementation keeps this ADR's product requirement — one World, not
per-monitor scenes — but does not use the per-engine, ref-counted `QObject`
design that the spec's "Shared-World ownership/lifecycle" section proposed.

- **What shipped is a brokered `WorldService`:** one process owns the
  authoritative World and publishes `Snapshot`/`Delta` over the session bus;
  every wallpaper root is a client that clips its own view. Single-owner
  registration means a second service exits rather than competing.
- There is still no process-global singleton and no filesystem or shared-memory
  state between processes; the bus is the only shared channel.
- **Scope:** continuity is one login session (one session bus). Multiple Plasma
  processes on the same bus share the World; a different bus cannot, and that is
  explicitly **out of scope** per the spec, #19 and #20 — not an unverified gap.
- `docs/spec.md`'s per-engine ownership paragraph is annotated as the rejected
  alternative.
