# Seeded encounter references

These references use ordinary Viewer Runs under physics version 8. Use a
1920 × 1080 World, density 1200, and the default effective physics settings.
Start in Single-window mode with one of the commands below. Press `G` to seek
to a Tick, `T` to inspect the event Timeline, and `F12` to capture the paused
Frame. In the Timeline, use the event's location to center the View if the
encounter is outside the current framing. Routine individual Star formation,
capture, fling and consumption (`star-formed`, `star-captured`, `star-flung`,
`star-consumed`) are not recorded by default to reduce Viewer load; add
`--record-routine-star-events` to retain them in the JSONL event log and the
Timeline, where they are shown by default and can still be hidden with the
`Show routine Star events` toggle. Without the flag the Timeline shows the
retained major, tidal and Cycle events; physics, statistics and orbits are the
same either way.

```sh
./build/galactic-chaos-viewer --single-window --seed 8 --density 1200 --quality 0
./build/galactic-chaos-viewer --single-window --seed 126 --density 1200 --quality 0
./build/galactic-chaos-viewer --single-window --seed 897 --density 1200 --quality 0
# Include routine Star life-cycle records (for close-passage inspection):
./build/galactic-chaos-viewer --single-window --seed 8 --density 1200 --quality 0 \
    --record-routine-star-events
```

| Scenario | Seed | Tick or range | Expected result |
| --- | --- | --- | --- |
| Close passage | 8 | 3200–3865 | Galaxy encounters begin at 3333, a second contact at 3387 triggers the Starburst and captures a Star, and another contact begins at 3425. With `--record-routine-star-events`, the Star captured at 3387 and a Star flung at 3865 appear in the Timeline; without the flag those routine records are omitted. |
| Starburst | 8 | 3387–4108 | The encounter at 3387 activates Nebula 41483 and forms Stars 41485, 41486, 41487 and 41488 at 3387, 3568, 3748 and 3928; the burst clears at 4108. Star 41488 is a same-Tick transient (see below), while Star 41487 remains displayed at 3928 and 4108. |
| Merger | 897 | 12871–13111 | The Timeline records a Galaxy merger at 12991 when the central black holes coalesce: the Galaxy pair mass is 20355.353315 and the merged central black-hole mass is 16023.902694. Tick 12990 still shows two cores; tick 12991 shows the merged core. |
| Dust-poor encounter | 126 | 1230–1952 | An encounter begins within Nebula 41485 at 1231, with about 345 dust units available there. The Nebula stays below the 400-unit trigger and the encounter produces no Starburst; a Star is captured at 1550 and no new Star forms through tick 3000. |

A Starburst birth event and the post-Tick displayed membership are distinct.
With `--record-routine-star-events`, seed 8 records Star 41488 formed and
consumed at the same Tick 3928, so the Timeline shows both events while the
Star never appears in the displayed membership after that Tick. Stars 41485
and 41486 are consumed at Ticks 3466 and 3879, leaving Star 41487 displayed
at 3928 and 4108.

The dust-rich and dust-poor cases use the same total initial dust at this
World size. Seed 8 divides it between two Nebulae. Seed 126 divides it between
three. The Tick tables are specific to this 1920 × 1080 World: another World
size changes the seeded Star and dust budgets, Galaxies and event Ticks. The
640 + 1280 seam layout keeps the same 1920 × 1080 World and covered area. When
the physics version changes, locate the events again and verify the surrounding
Frames before updating the reference Ticks.
