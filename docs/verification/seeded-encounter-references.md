# Seeded encounter references

These references use ordinary Viewer Runs under physics version 4. Use a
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
./build/galactic-chaos-viewer --single-window --seed 19 --density 1200 --quality 0
# Include routine Star life-cycle records (for close-passage inspection):
./build/galactic-chaos-viewer --single-window --seed 8 --density 1200 --quality 0 \
    --record-routine-star-events
```

| Scenario | Seed | Tick or range | Expected result |
| --- | --- | --- | --- |
| Close passage | 8 | 1200–1522 | A Galaxy encounter begins at 1317. With `--record-routine-star-events`, a Star is captured at 1393 and a Star is flung at 1522 and both appear in the Timeline; without the flag those two routine records are omitted. |
| Starburst | 8 | 1317–1500 | The encounter activates a nearby Nebula at 1317. Inspect its active Starburst state and the young Stars around it. |
| Merger | 8 | 7860–8027 | The Timeline records a Galaxy merger at 7907. Compare the cores before and after. |
| Dust-poor encounter | 19 | 3261–3981 | An encounter begins within a Nebula at 3261, with about 346 dust units available there. The Nebula stays below the 400-unit trigger and the encounter produces no Starburst. |

The dust-rich and dust-poor cases use the same total initial dust at this
World size. Seed 8 divides it between two Nebulae. Seed 19 divides it between
three. When the physics version changes, locate the events again and verify
the surrounding Frames before updating the reference Ticks.
