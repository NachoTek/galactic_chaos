# Seed Nebula count and appearance by Cycle

In a dust-bearing World, draw one, two, or three Nebulae
with equal probability from the current Cycle seed. Share that count across
all Views and divide the existing area-based dust budget among the Nebulae.

Generate each Nebula's appearance procedurally once per Cycle and reuse it
throughout that Cycle. Derive its appearance and entrance timing from the
Cycle seed and its identity, independently of the physics random stream. Every Nebula type
is eligible on each draw, so types can repeat or be absent. Nebulae emerge at
their seeded positions at the start of every Cycle. The first begins at the
opening Tick, others follow within about 0.35 simulated seconds, and all reach
their developed appearance by about 2.8 simulated seconds. Appearance stays
coherent as the dust reservoir depletes.

The Viewer keeps its fixed default seed. A fresh wallpaper Run without an
explicit seed chooses one at launch. Subsequent Cycles derive their seeds from
the Run as before, so supplying the same initial seed and Run inputs reproduces
the sequence.

Changing the count can change which Nebulae have enough initial dust to form a
Galaxy. Advance the physics version when the new count takes effect and check
continuous playback against replay across a Cycle boundary. See
[the replay decision](0008-reproduce-runs-across-supported-machines.md).

Retire the scripted Passage, Merger, Starburst, and Starburst-poor scenes once
regular Viewer Runs reproduce the scenarios those presets exercise.
Record the seed, World dimensions, effective settings, physics version, and
Tick or Tick range for each reference, along with the expected event or visual
feature. This exercises the same World generation used by the wallpaper.
