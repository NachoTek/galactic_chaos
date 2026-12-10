# Use a Plasma wallpaper plugin

The wallpaper should be a native KDE Plasma 6 wallpaper plugin rather than a standalone full-screen app. The plugin integrates with the desktop, multi-monitor setup, login, and power management. A standalone app would behave like a screensaver and compete with the desktop.

Status: accepted

## Amendment — 2026-12-10 (power management is not implemented)

The decision above is unchanged; one of its stated benefits overstates the
implementation.

- "Desktop, multi-monitor setup and login" hold: the package is a KPackage that
  Plasma loads per containment, and it is instantiated inside a (nested) Plasma
  session with one view per output.
- **"Power management" does not hold.** There is no suspend/resume or pause path
  anywhere in the tree (`grep` finds none), and `WallpaperItem`'s reviewed
  contract documents no suspend signal. Plasma's own compositor may of course
  stop presenting frames while suspended, but the simulation keeps its own
  service lifetime and is not told about it. Pause/suspend is an unmet #22
  requirement (see `docs/qa/2026-12-10-compliance-matrix.md`, A-22.2) and remains
  open work, not a property of this decision.
