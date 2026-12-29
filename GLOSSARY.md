# Galactic Chaos

A physics-based KDE Plasma wallpaper: colliding galaxy swarms fling their stars across the desktop, with black holes and supernovae reshaping the scene.

## Language

**Galaxy**:
A swarm of stars held together by gravity. The stars are the units of the scene; the galaxy is not a single mass.
_Avoid_: Galaxy body, monolith

**Star**:
One small luminous body in a galaxy swarm. Stars are the units that move and scatter in the scene.
_Avoid_: Particle, sprite

**Stellar merger**:
The coalescence of two **Stars** into one body. The resulting body is a heavier **Star** or a **Black hole**.

**Galaxy encounter**:
A close passage in which two **Galaxies** disturb each other's **Stars**. Stars may be flung away or captured by the other **Galaxy**.

**Galaxy merger**:
A **Galaxy encounter** that leaves a single **Galaxy** formed from the two swarms.

**Starburst**:
A brief, local increase in **Star** formation that a **Galaxy encounter** can trigger where **Cosmic dust** is available.

**Supernova**:
The explosive end of a massive star, driven by its age and size. Only the most massive stars go supernova.
_Avoid_: Nova, explosion

**Supernova remnant**:
The expanding gas and dust left behind by a **Supernova**. It inherits the
progenitor's physical orbit and outlives any compact core; it is not tethered
to a neutron star's identity. The blast shock stays anchored at the collapse
origin.

**Cosmic dust**:
The solid grains in a nebula that star formation consumes. It is the reservoir that limits how many stars a cloud can make.
_Avoid_: Gas, debris

**Central mass**:
The massive body at a **Galaxy**'s center that keeps its star swarm bound. A **Dense core** or a **Black hole** can occupy this role.
_Avoid_: Halo, bulge

**Dense core**:
A concentration of matter that acts as a **Galaxy**'s **Central mass** and can build mass through mergers.

**Nebula**:
A cloud of gas and dust that forms new stars and can lead to new galaxies. It depletes and fades over a long arc.
_Avoid_: Cloud, dust cloud

**Nebula type**:
A family of **Nebula** appearances defined by the structure of its gas and dust. The types are emission front, reflection sheet, and bipolar shell.

**Black hole**:
A compact body that consumes matter crossing its **Event horizon**. It can be a **Central mass** or roam through the **World**.
_Avoid_: Singularity, vortex

**Black hole formation**:
The birth of a **Black hole** at the location of a collapsing **Star** or **Dense core**, or at the center of mass of a collapsing stellar merger.

**Event horizon**:
The boundary around a **Black hole** where crossing bodies are consumed. Its visible edge marks that boundary in the **World**.

**Tidal stripping**:
The loss of outer material from a body when a nearby **Black hole** pulls that material away while the body survives.

**Spaghettification**:
The stretching and narrowing of matter as a **Black hole** pulls more strongly on its nearer side.

**Cycle**:
One full arc of the scene, from the **Big Bang** and dust-filled opening through **Star** and **Galaxy** formation to the final collapse.
_Avoid_: Loop, reset

**Big Bang**:
The opening event of a **Cycle**, when the new **World** begins in a dust-filled state.

**World**:
One simulated space with a defined size. A **View** shows a region of the **World**, and objects can move between adjacent **Views**. The wallpaper shares one **World** across its displays.
_Avoid_: Desktop, wallpaper canvas

**Run**:
One evolution of a **World** from its initial seed, dimensions, and effective physics settings under a particular physics version. A **Run** can span multiple **Cycles**.

**Simulation time**:
Elapsed time in a **Run**, continuing across **Cycles** and independent of playback speed.

**Tick**:
The numbered physics step that identifies an exact instant in a **Run**. Tick zero is the starting state.

### Viewing

**View**:
The rectangle of the **World** shown by a display or by the **Viewer** in **Single-window mode**, including every body whose drawn extent intersects it. A body straddling the seam between two **Views** belongs to both.
_Avoid_: Viewport, slice, region, screen

**Frame**:
The **World** as it stands at one moment of the simulation, whole: every **Star**, **Central mass**, **Black hole** and **Nebula** with its position, size and colour.
_Avoid_: Snapshot, tick, update

**Frame source**:
The publisher of **Frames**: what a **View** takes its **Frames** from.
_Avoid_: Feed, provider, stream

**Viewer**:
The development tool that shows the **World** exactly as the wallpaper would render it, in a standard window without a Plasma session.
_Avoid_: Preview, probe, harness

**Single-window mode**:
A **Viewer** mode in which the window shows one **View** of the running **World** directly. Resizing the window changes how much of the **World** is visible at the current zoom.

**Timeline**:
The on-demand Single-window list of recorded events from a run's event file, filterable by event kind, with actions to seek to an event or shortly before it and to center the **View** on a recorded event location.

**Virtual output**:
A simulated monitor inside the **Viewer** that hosts exactly one **View** of the **World**.
_Avoid_: Fake screen, mock display, dummy monitor

**Arrangement**:
The settled positions and sizes of the **Viewer**’s **Virtual outputs**, which together define the extent of the **World** on display. **Virtual outputs** may touch or have gaps between them and may overlap only while being dragged.
_Avoid_: Layout, screen setup, grid

**Orientation**:
A **Virtual output**'s portrait or landscape shape, expressed as a swap of its resolution's width and height — never a rotation of rendered content.
_Avoid_: Rotation, tilt, transform
