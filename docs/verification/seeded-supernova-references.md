# Ordinary Survey Supernova references (#90)

These Runs use the same Survey generator as the Viewer and wallpaper. The
World is 1920×1080, density is 1200, quality is Q0, and physics version is 8.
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
hole threshold of 18 solar masses, and a 30-second diffuse-remnant lifetime.
The reference impulse is 10 World units/s and the blast radius factor is 0.125. The stock collapse stays local: its shock reach is about 11 World units and its peak impulse about 12 World units/s, touching only a small fraction of the host Galaxy.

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

At ordinary Survey settings the rendered collapse ring follows the physical
front's 0.8 s expansion, fades from 0.48 s, and finishes as a same-identity
visual-only tail at about 1.2 s; the tail never sweeps or kicks Stars. The
physical blast and optical tail stay anchored at the collapse origin. The
diffuse remnant inherits the progenitor's actual physical position and
velocity at collapse and shares the swarm gravity fields, integrator and
World-to-display StarProjection; it never follows the neutron-Star identity.
Its seeded procedural texture renders draped smoky filaments, a translucent
mottled interior and broken irregular shells (no isolated discs or uniform
concentric glows), staying legible through the 30 s fade and reaching exact
zero at its end.

For seed 24301, the first remnant (id 41485) is anchored at projected
(738.123840, 236.503409) at Tick 1875. Its projected center curves along the
orbit:

| Tick | Age (s) | Projected center (x, y) |
|---:|---:|---|
| 1875 | 0 | (738.123840, 236.503409) |
| 1995 | 1 | (742.456911, 233.775718) |
| 2475 | 5 | (765.352381, 232.492940) |
| 3315 | 12 | (808.693354, 266.407439) |
| 4035 | 18 | (826.405849, 313.569380) |
| 4755 | 24 | (818.521552, 353.406173) |
| 5355 | 29 | (797.206277, 370.368942) |
| 5475 | 30 | (792.024854, 371.615202) |

The shock front remains centered at (738.12, 236.50) while the remnant moves
away. `core-supernovae` pins these projected coordinates, the fixed shock
origin, the no-compact-remnant and compact-capture cases, and Galaxy-merge
remnant velocity transfer.

`core-tidal-survey` steps two ordinary dense Worlds through the first collapse
and checks the exact first Supernova Tick, ordered events and state digest.
`core-supernovae` covers progenitor removal, individual age, a massive birth
at age zero, kick and ejecta differences, compact and diffuse-only outcomes,
and the unchanged finite dust budget. `viewer-object-inspector` follows a
seeded neutron star through motion and horizon capture using the ordinary
Survey Frame and inspector.

For a shared seam, use seed 7476 with the stock settings and two adjacent
1920×1080 Views at x=0 and x=1920 in the resulting 3840×1080 World.
Progenitor 75563 collapses at Tick 1353 near (1921.15, 834.96). Front
82967 reaches the seam at Tick 1363. At Tick 1390 its radius is 4.482
World units, and both Views show the same arc. Its visual-only tail keeps the
same id and frozen reach across the seam until about 1.2 s after collapse. A
second collapse occurs at Tick 1987 near (1764.99, 741.09).
