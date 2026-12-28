# Trigger black hole formation through local collapse

Status: accepted

Black hole formation follows the mass and history of the collapsing body. The
previous design used a cycle clock to open stellar mergers and a run clock to
release roaming black holes from eligible galaxy centers. Those clocks gave the
scene a predictable timetable, but kept otherwise eligible collisions from
forming holes and let galaxy centers release holes without gaining mass. A
cycle can reach its dust-triggered end with zero new black holes. See
[ADR 0004](0004-use-a-finite-dust-budget.md) for the dust rule.

## Stellar mergers and collapse

Two stars that are bound to each other can merge on contact, even when they
belong to different galaxies. Their combined mass determines the outcome.
Below the stellar collapse threshold, the result is a heavier star that can
merge again. At or above the threshold, the merger forms a black hole
immediately. In either case the resulting body carries the full combined mass
and starts at the pair's center of mass. A merged star carries over the
mass-weighted fraction of its progenitors' lifetimes already spent, applied
to its new lifespan. If the progenitors belonged to different galaxies, the
merged star joins the galaxy it is more strongly bound to. If it is bound to
neither, it flies away as an ejected star.

An individual star can form a black hole at its position when it reaches the
end of its life and meets the stellar collapse threshold. This route keeps the
separate rule for how much mass the black hole retains after a supernova.

## Central masses

A galaxy merger combines the two central masses while retaining the stellar
swarm, as described in [ADR 0006](0006-model-stellar-exchange-during-encounters.md).
If both central masses are dense cores, compare the combined mass to a separate,
tunable core collapse threshold above the freshly seeded dense core mass range.
A core below the threshold remains a dense core and can merge again. A core at
or above it becomes a black hole at the merger location and continues to anchor
the galaxy with the full combined mass.

A black hole can already occupy a galaxy center at the start of a cycle. If
either merging galaxy already has a central black hole, the result is one
central black hole with the full combined central mass regardless of which
galaxy survives. Record the merger. Reserve black hole formation events for
new births through collapse.

## Scene and capacity rules

Survey uses these formation rules in the wallpaper and Viewer. The controlled
demo presets suppress new black hole births. They can still display central
black holes that were already present at the start.

Keep the existing default limit of 64 roaming black holes as a runtime
safeguard. Resolve simultaneous stellar mergers in deterministic order.
If a merger would form a roaming black hole and the limit is already reached,
leave both stars intact. They may merge later if they still qualify and
capacity becomes available. A dense core that collapses in place continues
to occupy its galaxy's existing central position.

## Event horizons

Every central and roaming black hole has an event horizon sized from its mass
in World units. The same radius determines where the renderer draws the edge
and where the simulation consumes crossing bodies. A moving body that enters
and exits the horizon within one step still crosses it. Light and glow around
the horizon are visual effects outside that boundary.

Use a horizon radius proportional to black hole mass and calibrate the
coefficient against the scene's stellar and galaxy scales. A compact
horizon can have a visible glow outside its edge.

Consume stars and dense cores individually as they cross the horizon.
Black holes merge when their horizons touch. A galaxy's stellar swarm
survives the loss of its core, and an extended dust cloud loses only the
material that crosses the horizon.

## Tidal stripping

A close pass outside the horizon can pull away some of a body's outer
material and leave a survivor. Subtract this material from the surviving
body and show it as a debris stream. Some debris can fall inward and some
can escape. The black hole gains mass from debris that crosses its horizon.
The debris stays outside the cycle's star-forming dust budget.

During infall, render stars, dense cores, and their debris visibly stretching
toward the black hole and narrowing across that direction as the tidal pull
strengthens. The visible distortion develops outside the horizon and follows
the simulated trajectory. A bound orbit can spiral inward as it decays, and
a direct plunge can stretch and fall straight in. Consume matter when it
crosses the horizon. Any exterior glow or debris can persist and fade.
Black hole pairs follow the horizon-contact merger rule.

Determine stripping from the tidal pull relative to the body's self-binding
and the time the tides act. The black hole's mass and closest approach set
the strength of the encounter, while the passing body's size and density
set how easily it sheds material. A fast graze can leave the body intact
or strip a small amount. A closer or longer encounter can strip more, and
strong enough tides can fully disrupt the body outside the event horizon.
Tune the response against seeded examples of all three outcomes.
