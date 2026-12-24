# Dense wallpaper verification for #41

The staged smoke activated the installed WorldService with its default survey
and seed 24301. The installed WallpaperItem continued repainting after its
initial Render Snapshot. The probe observed textured draws on the shared Canvas
and compared the View with its native Star batch visible and hidden. This ran at
quality 0 on one 800×600 View under disposable KWin Wayland 6.8.4 and Qt 6.12.1.

In a separate phase, the installed wallpaper ran inside Plasma 6.8.4 with the
native renderer and a deterministic publisher. The publisher held each
RenderFrame while Plasma captured all three containments. Each capture was
checked for the native magenta point and the green diffuse halo at their
projected positions.

| View | Effective World rectangle (x, y, w, h) | Qt DPR |
| --- | --- | --- |
| Virtual-0 | (0, 0, 800, 600) | 1 |
| Virtual-1 | (800, 0, 533, 400) | 2 |
| Virtual-2 | (1480, 120, 800, 600) | 1 |

KScreen reported an output scale of 1.5 for Virtual-1. Qt reported DPR 2 and
Plasma captured 800×600 pixels per containment. The pixel checker maps the
effective logical rectangle to the actual image dimensions.

| Capture | World position | Native Star | Diffuse halo |
| --- | --- | --- | --- |
| Negative x | (−4, 160) | Clipped | Visible and clipped at Virtual-0's left edge |
| Before | (748, 160) | Virtual-0 | Virtual-0 |
| During | (802, 160) | Virtual-1 | Virtual-0 and Virtual-1 |
| After | (852, 160) | Virtual-1 | Virtual-1 |
| Gap | (1404, 160) | Clipped | Clipped |

The negative-x result covers clipping of signed object coordinates in Plasma.
KWin's output-management API rejected negative output positions. Loading a
signed layout from a disposable KWin config produced negative coordinates in
KScreen, while Qt exposed the same layout rebased to nonnegative origins. The
activation test separately verifies that WorldService preserves negative View
origins supplied via D-Bus. The December 24 staged-package probe
exercises the other end of that path with the installed `WorldView` and
native Star type. It supplies an effective View origin of x = −160, checks
that a point at x = −150 reaches local x = 10 and a point at x = −164 is
clipped, and checks that the green halo at x = −155 extends to the View
edge. This test supplies the signed origin directly to the shared renderer
because Qt rebases the containment geometry on this compositor. The
registered Plasma-free smoke also instantiates both renderer components and
requires a completed paint. The accelerated installed smoke requires the
signed-origin pixel assertions to pass.

[Evidence archive](2026-12-23-dense-wallpaper-evidence.tar.gz) contains the
original containment PNGs, held frame positions and ticks, effective View
rectangles and pixel report. The `repair-45/` directory adds the December 24 live and signed-origin smoke logs.

Reproduce with a built tree on a Plasma 6 host with KWin virtual outputs,
Qt Quick Test, and Python dbus, GObject and Pillow.

```sh
bash runtime/installed-plasma-smoke.sh build runtime/evidence/issue41
```

At the #41 handoff, the dense service targeted 5 publications/s. The
[#42 pacing report](2026-12-23-dense-plasma-pacing.md) records the tuned
path and its one- and two-output 1080p measurements.
