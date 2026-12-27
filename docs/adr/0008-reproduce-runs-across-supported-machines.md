# Reproduce Runs across supported machines

The physics engine must reproduce the same Run at any Tick when the seed, World dimensions, effective physics settings, and physics version match. This gives a bug report a precise point in the simulation that another machine can recreate. Playback speed, View framing, and rendering quality may vary during the Run.

Record an explicit physics version alongside the Git revision in event logs and capture metadata. Advance the physics version when a change can alter the state or ordered events for an existing Run's inputs. This includes changes to how a scene preset resolves those inputs.

Start verification with independently built headless engines on the Ubuntu 24.04 Forgejo runner and the CachyOS reference workstation. Run matched inputs through an encounter and a Cycle boundary. Compare ordered events and physics state that affects future ticks, including random generator and Cycle state. Continue stepping the Runs and report the first differing Tick and state field, or the first differing event. Use those results to choose any changes to build settings or engine math. Claim cross-machine replay only for environments that pass the comparison. The current tests establish replay within one build.

When retesting on a newer physics version, start at the previous Tick and use the new Timeline to locate the event if its timing changed.
