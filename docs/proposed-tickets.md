# Proposed ticket breakdown (historical draft — do not use as tracker state)

> **Historical document, 2026-12-10.** This was the pre-filing draft of the
> ticket breakdown. Every ticket in it was filed as Forgejo #17–#22 and **all of
> them are now closed**; this file is kept only to show how the epic was
> decomposed. It is not a status report and must not be read as one:
> - The tracker (`NachoTek/galactic-chaos`) is the only source of ticket state.
> - The paragraph below still says #19 is open `ready-for-agent` and #20–#22 are
>   open `needs-triage`; that was true at filing time and is now stale.
> - Current deliverable state and open items: `docs/qa/2026-12-10-compliance-matrix.md`
>   and `docs/perf/2026-12-10-paced-frames.md`.

Tracker: `NachoTek/galactic-chaos` on code.nachotek.com. #17 (packaging/API) and #18 (coordinate model) filed closed-done; #19 (shared WorldService) open `ready-for-agent` (slice 1 done, bridge/polish remains); #20–#22 open `needs-triage`.

1. **Resolve Plasma wallpaper packaging/runtime API and establish CI build** — document supported Plasma 6 baseline, headers/registration ABI and package install paths; build and load a package in disposable Plasma session. Blocks 2–4.
2. **Define World/display coordinate model** — determine output geometry, scale and topology source; specify transforms and behavior for gaps, negative origins, hotplug and mixed DPR; prove cross-display object continuity with a test harness. Blocks 3–5.
3. **Build shared simulation service with per-output render views** — lifecycle-safe common World state and independently clipped output views; verify instance coordination and output changes. Blocks 4–5.
4. **Render minimal animated World** — replace static placeholder with basic deterministic star field/object movement and verify movement across display seam. Blocks 5–6.
5. **Implement simulation lifecycle and finite cosmic-dust cycle** — model galaxy, Star, Supernova, Nebula, central mass, Black hole and Cycle per glossary/ADR 0004; deterministic tests for budget/endgame/restart.
6. **Add settings, performance and Plasma session verification** — user controls, bounded CPU/GPU use, pause/suspend behavior, mixed-display validation, packaging/install/uninstall guidance.

Ticket ordering is provisional: ticket 2 may establish a need for a supported shell API/extension before ticket 3; do not create tracker issues until spec/API verdict is approved.
