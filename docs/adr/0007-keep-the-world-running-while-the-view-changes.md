# Keep the World running while the View changes

The Viewer's Arrangement generates a fresh World when its Virtual output geometry changes, which lets it model a wallpaper session starting with that geometry. In Single-window mode, resizing, maximizing, restoring, and zooming change the View of the same running World. This lets a viewer follow a Galaxy encounter through a window resize or a closer look without restarting the simulation.

Single-window mode generates the World once at launch using the existing 1920 × 1080 reference area so seeded scenes start consistently across displays. The View can extend beyond that area and show the surrounding starfield and bodies that travel there.
