# Ordinary Survey Supernova references (#90)

These Runs use the same Survey generator as the Viewer and wallpaper. The
World is 1920×1080, density is 1200, quality is Q0, and physics version is 6.
The initial population has 41,472 Stars in five Galaxies. Playback at 1×
targets 120 physics Ticks per second. The times below follow simulation time.

| Seed | Observed Ticks | Supernova Ticks and 1× simulation times |
|---|---|---|
| 24301 | 0–4800 | 1875 (15.625 s), 4156 (34.633 s), 4344 (36.200 s) |
| 19 | 0–7200 | 3714 (30.950 s), 7061 (58.842 s) |
| 8 | 0–7200 | 5100 (42.500 s) |

Seed 24301 opens with more than 15 quiet seconds and leaves almost 19 seconds
between the first two events. The second and third follow 1.57 seconds apart.
Seeds 8 and 19 show longer opening quiet intervals.

Use the default Survey settings. The key collapse inputs are a progenitor
threshold of 8 solar masses, a lifespan of 900 seconds at that mass, a black
hole threshold of 18 solar masses, and an 18-second diffuse-remnant lifetime.
The reference impulse is 120 World units/s and the blast radius factor is 0.55.

```sh
./build/galactic-chaos-viewer --single-window --seed 24301 --density 1200 --quality 0
```

Use `G` to seek to Tick 1874 for the Frame immediately before collapse, then
to 1875 for the opening flash around projected World position (738.12, 236.50). Star
16822 disappears at Tick 1875. Diffuse remnant 41485 enters the Frame with
peak brightness and about 8.58 solar masses of ejecta recorded in the Timeline
event. Tick 1995 shows the expansion one second later. The new neutron star
retains the progenitor's velocity and starts at age zero. Use `I` to inspect
a compact body's class, mass, cooling stage, radius, and motion.

`core-tidal-survey` steps two ordinary dense Worlds through the first collapse
and checks the exact first Supernova Tick, ordered events and state digest.
`core-supernovae` covers progenitor removal, individual age, a massive birth
at age zero, kick and ejecta differences, compact and diffuse-only outcomes,
and the unchanged finite dust budget. `viewer-object-inspector` follows a
seeded neutron star through motion and horizon capture using the ordinary
Survey Frame and inspector.

For a shared seam, use seed 145 with the stock settings and two adjacent
1920×1080 Views at x=0 and x=1920. Progenitor 69077 collapses at Tick 1377
near (1884.793, 887.713). Front 82966 reaches the seam at Tick 1442. At
Tick 1458 its radius is 44.316 World units, and both Views show the same arc.
The second collapse, from Galaxy 9 at Tick 1735, reaches Star 70361 in
Galaxy 15 at Tick 1751. The neutron stars that replace both progenitors
are still orbiting at Tick 2200.
