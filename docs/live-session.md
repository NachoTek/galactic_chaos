# Live-session verification — DK's real Plasma session (#16, #19, #22)

Status: **partially executed (Check 1 only, 2026-12-10).** On 2026-12-10 the
real-GPU presented-frame probe (Check 1) was run on DK's live session at
`00743c9` with explicit approval; Checks 2–4 remain unexecuted. At that
baseline Galactic Chaos was **not installed or selected** as the live wallpaper
on this machine (no package, no bus owner) and both connected outputs ran at
scale 1. Later dated install and packaging work did not apply or select it on
the live session; see "Status update — 2026-12-11 to 2026-12-13 (#30 / #22)"
below. "Results — 2026-12-10" below is preserved as recorded. Everything in the
rest of this document is a runbook for checks that need DK's real GPU, real
outputs, real HiDPI/DPR and real hotplug event. Before 2026-12-10 no live-session
command had been run by an agent; the probe below ran with DK's explicit
approval. Any further live-session command still requires DK's explicit
approval. The disposable nested lane (`runtime/nested-plasma-check.sh`,
`runtime/measure-paced-frames.sh`) remains the default for anything that
restarts a shell.

What this lane is for: the disposable nested lane proves load, slicing,
activation and logical topology behavior in a headless `kwin_wayland --virtual`
session; it is not DK's live desktop or physical hardware. Private-session
baseline `f48e0fe`, tested runtime topology/scaling result and old-service
compatibility are recorded once in [Private nested topology session](runtime-verification.md#private-nested-topology-session-tested-result).
The remaining live questions are real-GPU presented-frame pacing, physical
mixed-DPR rasterisation on DK's outputs, and physical runtime hotplug.
Suspend/resume has a deterministic proof in `docs/runtime-verification.md`; the
live run below is an observation, not the proof.

## Hard safety rules

These are absolute. A violation damages DK's desktop, not a throwaway tree.

- **Never** run `plasmashell --replace`.
- **Never** send a signal (`kill`, `killall`, `pkill`) to `plasmashell`,
  `kwin_wayland`, `kwin_x11`, `plasma_session` or any live user unit.
- **Never** `systemctl --user restart|stop plasma*`, `kquitapp6 plasmashell`,
  `qdbus org.kde.plasmashell ... quit`, or anything else that restarts the
  shell. If a check needs a shell restart, it belongs in the disposable nested
  lane.
- **Never** write to the real `~/.config`, `~/.local/share`, `~/.cache` or
  `/run/user/<uid>` as part of verification. Read them only.
- The probe opens its own window(s); it does not attach to or control
  plasmashell. Stop it with a signal to **its own PID only**, never by name.
- `systemctl suspend` and physical monitor plug/unplug are **DK's actions**.
  The agent may read state before/after; it must not suspend the machine.
- If DK has not given the approval sentence below, stop. Do not improvise a
  "safe" live test.

## The approval DK must give

DK replies with this sentence (fill in the output name and time window):

> I approve running the Galactic Chaos live-session probe on my current Plasma
> session: a full-screen probe window on `<output>`, read-only journal and
> D-Bus property reads, and the suspend/hotplug observations in
> `docs/live-session.md`. I will run any suspend or cable change myself, and I
> can stop the probe at any time.

Record the approval, the commit SHA and the timestamp with the evidence.

## Preconditions and evidence to capture

```bash
git rev-parse HEAD
date -Is
kscreen-doctor -o          # read-only output list: name, geometry, scale
```

Build the probe in an isolated directory; never a system install:

```bash
cmake -S . -B runtime/live-build -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DKDE_INSTALL_QMLDIR=lib/qml -DKDE_INSTALL_DATADIR=share \
      -DKDE_INSTALL_BINDIR=bin > /tmp/gc-live-configure.log 2>&1
cmake --build runtime/live-build -j"$(nproc)" \
      --target galactic-chaos-frame-probe > /tmp/gc-live-build.log 2>&1
```

The offscreen frame-probe CLI suite command and required binary are in
[runtime verification](runtime-verification.md#frame-probe-cli-regression-suite).

Evidence goes in a timestamped directory outside the repo (or a git-ignored
one), e.g. `/tmp/gc-live-<UTC>/`. Every harness/probe invocation redirects to
a log file; never pipe through `tail`.

## Check 1 — real-GPU presented-frame p95

The probe measures the shipped `ComposedRenderer.qml` on real
`QQuickWindow::frameSwapped` timestamps. It uses the real 69-star fixture and
scales it to the output's logical geometry.

**Warning:** the probe calls `showFullScreen()`: the selected output is covered
by a black render window for `warmup + duration + ~2 s` (about 35 s with the
defaults). This is expected and harmless, but DK must be willing to lose that
named output for the duration. Use `--screen NAME` with the exact, unique Qt
`QScreen` name named in DK's approval: it is single-output only, fails closed
before any window is shown on an empty, unknown or ambiguous name, or when
combined with `--outputs` other than 1, and aborts without a result if the
selected screen disappears. The unknown-name error lists the Qt-visible screen
names. The legacy `--outputs 1` default still selects the leftmost sorted screen
for compatibility and must not substitute for a named-output approval.
`--outputs 2` covers two outputs and requires explicit approval naming both,
not the single-output sentence below.

```bash
# Set output to the exact Qt QScreen name named in DK's approval. It is
# intentionally empty here so an unedited command fails closed (no window).
output=
TS=$(date -u +%Y%m%dT%H%M%SZ)
EV=/tmp/gc-live-$TS
mkdir -p "$EV"
runtime/live-build/galactic-chaos-frame-probe \
  --qml package/contents/ui/components/ComposedRenderer.qml \
  --fixture runtime/fixtures/scene-69.json \
  --capture-width 3840 --capture-height 1080 \
  --screen "$output" --quality 0 --warmup 3 --duration 30 \
  --label "live-$(hostname)-p95" --raw-dir "$EV/raw" \
  > "$EV/frameprobe.log" 2>&1
echo "probe exit=$?"
```

Interpretation:

- Quote the `RESULT {...}` JSON line: `p50_ms`, `p95_ms`, `p99_ms`, `max_ms`,
  `over20ms`, `frames`, `fps_from_p95`, and each view's `screen`,
  `logical_width/height`, `dpr`. Confirm `views[0].screen` is the approved
  output name; do not accept a run on a different or unnamed screen.
- The project's decision threshold is p95 > 19 ms sustained
  (`docs/render-performance.md`); 16.7 ms is one 60 Hz interval.
- Nested-lane reference (not a live claim): one 1280×800 output p95 17.21 ms,
  two outputs 18.10 ms.
- This measures the composition in the probe's own window, **not** inside
  DK's plasmashell containment. It is a real-GPU renderer bound, not a
  containment-level frame-rate proof.

Record wall clock, driver/GPU (`lspci -nnk | grep -A3 -i vga`, read-only) and
whether any other GPU work was running.

## Check 2 — DPR > 1 and mixed DPR

Run Check 1 on the HiDPI output and read `views[].dpr` from the `RESULT` JSON;
it must report the output's actual `devicePixelRatio` (not 1.0) and the
`logical_width/height` must be the logical size from `kscreen-doctor`. The
[tested private nested session](runtime-verification.md#private-nested-topology-session-tested-result)
covers mixed virtual scaling, but it does not substitute for this live
physical-output check.

Then confirm the wallpaper's per-view cross-check in the live shell log
(read-only):

```bash
journalctl --user -b -u plasma-plasmashell --no-pager -n 300 > /tmp/gc-live-journal.txt 2>&1
grep -E "TOPOLOGY (root|MISMATCH)" /tmp/gc-live-journal.txt
```

Expected healthy line for each root:

```
TOPOLOGY root screen='<name>' view=<name> rect=<x>,<y> <w>x<h> dpr=<dpr> matched
```

Any `TOPOLOGY MISMATCH ... dpr ...` or repeated `has no matching output` is
the finding; save the exact line. Mixed DPR means at least one output at
dpr > 1 next to one at dpr 1, with both roots logging `matched`. Do not claim
mixed-DPR correctness from the probe alone: the cross-check only proves the
QML view selection agrees with Qt's screen list; visual sharpness at the seam
needs a screenshot DK takes.

## Check 3 — suspend/resume observation

The deterministic proof is the CTest `worldservice-resume`; this live check
only confirms the deployed service sees the same clock.

1. Find the service and record two properties. The service must already own
   `org.nachotek.GalacticChaos.WorldService`. Do **not** read properties via
   the well-known name: even `busctl --auto-start=no get-property` activated an
   installed service in an isolated test. Resolve `GetNameOwner` from the bus
   driver first; if it is absent, stop and record no owner. Read properties only
   through the returned unique `:1.xx` name and compare owners before/after:

```bash
world_owner() {
  busctl --user --no-pager call org.freedesktop.DBus /org/freedesktop/DBus \
    org.freedesktop.DBus GetNameOwner s org.nachotek.GalacticChaos.WorldService \
    2>/dev/null | sed -n 's/^s "\(.*\)"$/\1/p'
}
owner_before=$(world_owner)
if [ -z "$owner_before" ]; then
  echo "WorldService has no owner; stop, record it and do not activate" >&2
else
  busctl --user --no-pager get-property "$owner_before" \
    /org/nachotek/GalacticChaos/World org.nachotek.GalacticChaos.World1 tick
  busctl --user --no-pager get-property "$owner_before" \
    /org/nachotek/GalacticChaos/World org.nachotek.GalacticChaos.World1 elapsedUsec
fi
```

2. DK suspends the machine, waits, and resumes (DK's action only).
3. Immediately after resume, re-resolve the owner and stop if it is empty or
   differs from `owner_before` (the service changed). Read both properties
   through `$owner_after`, then once more about a second later, checking the
   owner still matches:

```bash
owner_after=$(world_owner)
if [ -z "$owner_after" ] || [ "$owner_after" != "$owner_before" ]; then
  echo "WorldService owner missing or changed; stop and record it" >&2
else
  busctl --user --no-pager get-property "$owner_after" \
    /org/nachotek/GalacticChaos/World org.nachotek.GalacticChaos.World1 tick
  busctl --user --no-pager get-property "$owner_after" \
    /org/nachotek/GalacticChaos/World org.nachotek.GalacticChaos.World1 elapsedUsec
fi
```

Expected: the World/cycle clock (`elapsedUsec`, microseconds) advanced by
roughly the *awake* wall time — no jump of the suspend duration. A suspended
minute must not appear as 60 simulated seconds. If the process was instead
frozen in a way that produced a large delta, the backlog clamp still bounds
the advance to ~0.25 s of simulation (30 fixed steps); the `tick` delta must
not scale with the suspend duration. Record both timestamps and values; if the
delta tracks the suspend wall time, that is a finding, not a pass.

The service exposes no `Paused` property and no suspend signal. Do not look
for one: none exists (see `docs/runtime-verification.md`).

## Check 4 — output hotplug add/remove

The approval sentence above covers read-only journal and D-Bus **property**
reads. `Snapshot()` is a D-Bus **method** call, not a property read: call it only
if DK gives explicit additional approval naming this read-only `Snapshot()`
observation. If that additional approval is not given, leave the stale-Snapshot
gap unverified. Do not call the well-known service name or any method that can
activate a service.

Before DK changes any cable, observe (reusing the `world_owner()` helper from
Check 3):

```bash
owner_before=$(world_owner)
kscreen-doctor -o > /tmp/gc-live-kscreen-before.txt
if [ -n "$owner_before" ]; then
  busctl --user --no-pager get-property "$owner_before" \
    /org/nachotek/GalacticChaos/World org.nachotek.GalacticChaos.World1 topologyConfigured
else
  echo "WorldService has no owner; stop and do not activate" >&2
fi
```

DK physically plugs or unplugs an output (no command from the agent).

After the cable change, observe:

```bash
journalctl --user -b -u plasma-plasmashell --no-pager -n 200 > /tmp/gc-live-hotplug.txt 2>&1
grep -E "TOPOLOGY|output" /tmp/gc-live-hotplug.txt
kscreen-doctor -o > /tmp/gc-live-kscreen-after.txt
owner_after=$(world_owner)
if [ -z "$owner_after" ] || [ "$owner_after" != "$owner_before" ]; then
  echo "WorldService owner missing or changed; record it" >&2
else
  busctl --user --no-pager get-property "$owner_after" \
    /org/nachotek/GalacticChaos/World org.nachotek.GalacticChaos.World1 topologyConfigured
fi
```

Only with DK's explicit additional approval for the read-only `Snapshot()`
method call, use this helper (it resolves the unique owner via Python D-Bus and
prints only sorted `views` fields `id,x,y,w,h,dpr`, plus `seedText,tick`):

```bash
snapshot_readonly() {
  python3 - "$1" <<'PY'
import sys
import dbus

EXPECTED_OWNER = sys.argv[1]
SERVICE = "org.nachotek.GalacticChaos.WorldService"
PATH = "/org/nachotek/GalacticChaos/World"
IFACE = "org.nachotek.GalacticChaos.World1"

bus = dbus.SessionBus()
try:
    owner = str(bus.call_blocking(
        "org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", "GetNameOwner", "s", (SERVICE,)))
except dbus.DBusException as exc:
    print(f"no owner: {exc}", file=sys.stderr)
    sys.exit(1)
if owner != EXPECTED_OWNER:
    print(f"owner changed: {owner} != {EXPECTED_OWNER}", file=sys.stderr)
    sys.exit(1)
snapshot = bus.call_blocking(owner, PATH, IFACE, "Snapshot", "", ())
views = []
for raw in snapshot["views"]:
    views.append({
        "id": str(raw["id"]),
        "x": raw["x"],
        "y": raw["y"],
        "w": raw["w"],
        "h": raw["h"],
        "dpr": raw["dpr"],
    })
for view in sorted(views, key=lambda v: v["id"]):
    print("view id={id} x={x} y={y} w={w} h={h} dpr={dpr}".format(**view))
print("seedText={} tick={}".format(snapshot["seedText"], snapshot["tick"]))
PY
}
snapshot_readonly "$owner_before" > /tmp/gc-live-snapshot-before.txt
# after the cable change:
snapshot_readonly "$owner_after" > /tmp/gc-live-snapshot-after.txt
```

`topologyConfigured` alone cannot detect stale `Snapshot()` views. Compare both
Snapshot outputs' sorted `views` and `seedText,tick` with the matching
`kscreen-doctor` files and Qt/`TOPOLOGY` screen lines before and after the cable
change; if Snapshot approval was not given, record that gap as untested.

What the code does (observe, do not assume):

- `ScreenTopologySource` refreshes its in-process screen list; each wallpaper
  root logs `TOPOLOGY root ... matched` or `has no matching output`.
- The service accepts additive `RefreshTopology` only from the unique bus
  sender of the successful initial `SetTopology`; it updates runtime views and
  bounds without changing service identity or seed and without regeneration.
  Authority is not transferred on client reconnect, explicit CLI topology is
  immutable, and an older service without `RefreshTopology` keeps its original
  views while simulation continues.
- Private logical scaling/disable-enable is covered by the
  [tested private nested session](runtime-verification.md#private-nested-topology-session-tested-result);
  physical hotplug remains untested.

Record: the pre/post `kscreen-doctor -o`, journal lines, whether the new output
drew anything (DK's screenshot), and whether the service restarted (check the
process start time, read-only). This is an observation to file as evidence;
fixing hotplug is not part of this runbook.

## Cleanup

- Stop the probe with `kill -TERM <probe pid>` (the PID printed by the shell's
  `$!`, or found with `pgrep -af runtime/live-build/galactic-chaos-frame-probe`
  and matched by the full path). Never signal by generic name.
- No shells, compositors or services were started by this runbook except the
  probe process, so nothing else needs stopping.
- Keep `/tmp/gc-live-<UTC>/` (or the git-ignored evidence directory) and record
  its path with the results. Do not commit raw logs unless asked.

## Results template

```
commit:
date / host / GPU / driver:
approved by DK (sentence + time):
output(s), logical size, dpr:
frameprobe RESULT:
journal TOPOLOGY lines:
suspend: before tick/elapsedUsec, after, wall gap:
hotplug: before/after outputs, journal, visible result:
findings / open questions:
```

## Results — 2026-12-10 (Check 1 only)

**Authorization.** DK approved the live run in-session on 2026-12-10 21:32 EST
("now", answering a direct question about running the live-session test). The
sentence form above was **not** used; that is recorded rather than glossed. No
install, wallpaper selection, display-config change or suspend was performed.

**Preconditions (read-only; captured in `/tmp/gc-live-20261211T023442Z/` and
copied to the vault):**

- host `cachyai`, commit `00743c9`, GPU NVIDIA RTX 3070 (driver `nvidia`),
  session Wayland (`wayland-1`), `plasmashell` PID **2114**, `kwin_wayland` PID
  **2101** — both alive before and after, same PIDs.
- outputs: DP-3 1920×1080@100 Hz and DP-2 1920×1080@240 Hz, both **scale 1**.
- GC package: **not installed** (`kpackagetool6 -t Plasma/Wallpaper`); service
  bus name: **no owner**; no `TOPOLOGY` lines in the journal.
- config baseline: `~/.config/plasma-org.kde.plasma.desktop-appletsrc`
  sha256 `76989f0b…e6818` (69,019 bytes), unchanged after both probes.

**Check 1 — real-GPU presented-frame pacing** (`runtime/live-build/…-frame-probe`,
shipped `ComposedRenderer.qml`, `scene-69.json`, quality 0, 3 s warm-up, 30 s):

| run | scene | frames | p50 | p95 | p99 | max | >20 ms |
|---|---|---|---|---|---|---|---|
| 1 output (DP-3) | 1920×1080 | 2600 | 10.52 ms | **17.51 ms** | 20.64 | 36.18 | 42 (1.6 %) |
| 2 outputs | 3840×2112 | 3612 | 16.40 ms | **28.71 ms** | 34.08 | 59.21 | 893 (24.7 %) |
| — DP-3 view | 1920×1080 | 1976 | 15.43 | 26.30 | 30.32 | 42.32 | 365 (18.5 %) |
| — DP-1 view | 1920×1080 | 1636 | 17.38 | 30.82 | 35.41 | 59.21 | 528 (32.3 %) |

**Verdicts.** Single output: p95 17.51 ms is inside the project's 19 ms decision
bound (16.7 ms = one 60 Hz interval), ~57 fps at p95. **Two 1080p outputs: p95
28.71 ms, ~35 fps — outside the bound**; this is the first real-GPU evidence at
two 1920×1080 outputs. The nested two-output figure (18.10 ms p95) was measured
at 2×1280×800, 2.02× fewer pixels, and does not transfer. This is a finding, not
a pass: either the renderer needs work at 1080p×2 or the criterion needs an
explicit 1080p×2 carve-out, and that choice belongs to DK.

**Observation for Check 2.** The probe reports the second view's Qt screen as
`DP-1` while `kscreen-doctor` lists `DP-2`; the wallpaper matches outputs by
name, so this must be confirmed against the `TOPOLOGY` journal lines when the
wallpaper actually runs. Do not conclude a mapping bug from the probe alone.

**Not tested / blocked.**

- **Mixed DPR (Check 2): SKIP** — both connected outputs are scale 1. Changing
  display scaling is not sanctioned and needs a HiDPI panel or DK's own change.
- **Suspend/resume observation (Check 3): SKIP** — no service is running to
  read `tick`/`elapsedUsec`, and suspending is DK's action. The deterministic
  proof (`worldservice-resume`: 6 h gap → 29 steps / 0.2417 s) stands.
- **Hotplug (Check 4): BLOCKED** — it needs GC selected and the service owning
  the bus; neither is true, and this runbook contains no selection step. A
  software output-disable was deliberately not substituted.

**Restoration.** Probe exited 0 on both runs; config hash identical; live PIDs
unchanged; no nested compositors or stray probe processes. Evidence:
`/tmp/gc-live-20261211T023442Z/` (copy in
`2-Life/Projects/galactic_chaos/state/gc-live-20261211T023442Z/`).

## Status update — 2026-12-11 to 2026-12-13 (#30 / #22)

The 2026-12-10 results, approval record, verdicts and skips above are historical
and unchanged. Later #22/#30 history updates the blockers, not that run:

- **2026-12-11 — live install, not applied.** A rootless install ran at
  `64969a4` into `$HOME/.local` (15/15 manifest files, no shell/config change,
  selection unchanged). `kpackagetool6` listed the package and the activation
  file used an absolute path, but the running shell could not import the QML
  module from `~/.local/lib/qml` and the already-started session bus had not
  discovered the service file. Status recorded on #22: installed and
  registered, **not applied**, not usable by the running shell; filed as #30.
- **2026-12-13 — #30 packaging fix, live apply still not recorded.** #30 closed
  on `main` at `90e7324` (merge of `gc/bundle-qml-module`), which bundles the
  QML module inside the wallpaper package. Verification there was 39/39 CTest
  and 66/66 nested Plasma checks with no `QML_IMPORT_PATH`/`QML2_IMPORT_PATH`,
  plus a missing-plugin negative control. The closing record explicitly left
  the live reinstall-and-apply residual with #22; no reinstall, re-login,
  wallpaper selection or live containment evidence is recorded for DK's
  desktop. #22 therefore remains open for live applied/rendering evidence,
  mixed-display (DPR ≠ 1) validation and runtime hotplug; on the 2026-12-10
  record both connected outputs are scale 1. DK ruled no pause UI: pause/suspend
  is system-state only and is covered by the deterministic `worldservice-resume`
  test, not by a live suspend observation.
- **Consequence for this runbook.** The installed user-prefix activation file
  means reading through the well-known name could auto-start the service; an
  isolated test confirmed even `--auto-start=no get-property` did so. Property
  reads above therefore resolve `GetNameOwner` first, stop when absent, read via
  the unique owner name and compare owners before/after. The live wallpaper must
  still be selected and the service observed owning the bus before Checks 3–4;
  no new live-session approval has been recorded since 2026-12-10.

