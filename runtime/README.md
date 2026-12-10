# runtime/ — disposable nested-Plasma verification lane

This directory holds the harness that proves the wallpaper package actually
loads and renders **inside a real `plasmashell`**, without touching the live
desktop session.

## The rule

Verification runs only inside:

```
dbus-run-session -- bash -lc '...'
```

with a private `XDG_RUNTIME_DIR` (mode 0700), `XDG_CONFIG_HOME`,
`XDG_DATA_HOME`, `XDG_CACHE_HOME` and `HOME`, a nested
`kwin_wayland --virtual --socket <private>` and
`plasmashell --no-respawn` started inside that private bus and display.

Never, in any environment:

- `plasmashell --replace`;
- killing/restarting the user's plasma/kwin processes or user units;
- writing to the real `~/.config`, `~/.local/share` or `/run/user/<uid>`;
- `systemctl --user` against the live session;
- any system install.

`nested-plasma-check.sh` enforces this: it re-execs itself under
`dbus-run-session`, overrides every XDG directory with a throwaway tree, gives
KWin its own Wayland socket, and wraps each nested process in `timeout 60s`.

## Run it

```bash
# build + install into repo stage/, then the full check on two outputs
runtime/nested-plasma-check.sh --outputs 2

# re-use an existing build (still reinstalls into stage/)
runtime/nested-plasma-check.sh --outputs 2 --no-build

# a different virtual geometry / HiDPI attempt
runtime/nested-plasma-check.sh --width 1920 --height 1080 --scale 2
```

Exit status is 0 only when every check passed. Evidence lands in
`runtime/evidence/<UTC timestamp>/` (git-ignored):

| file | contents |
| --- | --- |
| `configure.log`, `build.log`, `install.log` | private-prefix build/install |
| `kwin.log` | nested compositor |
| `output-probe.log`, `outputs.txt`, `views.txt` | screens Qt saw, with logical size, DPR and origin |
| `topology.json` | exactly those rectangles, fed to the WorldService |
| `worldservice.log` | service banner (`topology=`, `seed=`, `speed=`) |
| `dbus-monitor.log` | every `World1` method call (Snapshot, QueryDelta, SetSpeed) |
| `plasmashell.log` | nested shell stderr / QML warnings |
| `kpackagetool-list.log` | `kpackagetool6 --type=Plasma/Wallpaper --list` in the isolated data dir |
| `containment-<screen>.png` | one image per containment, grabbed by Plasma itself |
| `settings-probe.log` | the settings-page test run |

## What each check means

- **package recognised** — `kpackagetool6 --list` against the isolated
  `XDG_DATA_HOME` lists `org.nachotek.galactic-chaos`.
- **selected** — Plasma's own `org.kde.PlasmaShell.wallpaper` reports the
  package as the current wallpaper plugin for the containment.
- **instantiated + QML module imported** — the wallpaper root's
  `WorldServiceClient` issues `Snapshot()` on the private bus. That call can
  only happen if the package QML was instantiated *and* the
  `org.nachotek.galacticchaos` C++ module was imported and ran; a QML import
  failure would produce no call and an error in `plasmashell.log`.
- **no QML/module errors** — `plasmashell.log` has no import/type errors.
- **containment image** — Plasma renders the containment to a PNG at the
  output's logical size (`grabContainmentImage`).
- **settings → service → pace** — `settings-probe.qml` loads the real
  `package/contents/ui/configGeneral.qml`, moves its config value, and the
  harness observes the service's `speed` property and the measured
  simulated-seconds-per-wall-second before and after.

## Probes

- `output-probe.qml` — QtTest case reporting every screen name, logical size,
  DPR and origin visible from inside the nested session.
- `settings-probe.qml` — QtTest case that instantiates the settings page and
  asserts the multiplier reaches the running WorldService.
- `image-overlap.py` — diagnostic that reports how much of two containment
  images is shared (used to show whether per-view projection is actually
  slicing the World).

See `docs/runtime-verification.md` for the recorded results and the exact list
of what is and is not proven.
