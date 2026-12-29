# Model stellar exchange during planar Galaxy encounters

Status: accepted for the Viewer prototype

Galactic Chaos aims for the look of Hubble imagery in motion. A close passage
should visibly distort both swarms. Some Stars escape and some settle into orbit
around the other Galaxy. A merger leaves a single reshaped swarm.

Use planar physics with position-dependent tidal pull and transfer Stars between
surviving Galaxies when their new orbits are more strongly bound. Keep the
appearance of inclination in the shared view model and ease it out near an
encounter so transferred Stars can cross between swarms continuously. Full 3D
would change the conditions for capture and merger. Planar encounters preserve
the toy simulation's close-passage behaviour.

Increase the simulated population and use diffuse starlight to fill the space
between individual Stars. The glow follows the simulated swarm into tails and
mergers. Tune both costs against 30 scene updates per second at wallpaper scale,
including an encounter across an output seam.

Use the Antennae as a reference for tidal tails and the Crab Nebula for a fading,
filamented remnant. A Big Bang opens each fresh World. Starbursts are a follow-up
to the encounter prototype and draw from the existing finite dust budget.

[Hubble galaxy details and mergers](https://science.nasa.gov/mission/hubble/science/science-highlights/galaxy-details-and-mergers/) · [Hubble observations of stellar death](https://science.nasa.gov/mission/hubble/science/science-highlights/the-death-throes-of-stars/)

## Dense Viewer revision

The desktop is meant to be viewed as a scene. Nebulae can fill large parts of an
output with bright colour. At 1080p the initial population is about 42,000 Stars,
100 times the previous Viewer prototype. The Viewer batches their points in
the scene graph.

Use softened Newtonian gravity from each central mass and a smooth extended
stellar mass field. A bound pair loses orbital energy through an approximation
of dynamical friction inside the shared halo. Its two cores remain visible
until they are nearly coincident and moving slowly relative to each other.
Coalescence keeps each Star's position and world velocity, combines the two
central masses and retains both stellar populations. The final total mass
includes both centres and all remaining Stars. The smooth field approximates
self-gravity without an all-pairs stellar calculation.

## Supernova shock contact

A Supernova's Shock front measures contact in projected World coordinates so
a Star reacts when the shared visible front reaches it, including in an
inclined Galaxy. The kick uses the outward direction at that projected
contact and adds it to the Star's planar velocity. Gravity, orbital binding,
stellar exchange, and merger criteria continue to use planar positions.
