# Live-session verification — DK's real Plasma session (#16, #19, #22)

Status: **not executed.** Everything in this document is a runbook for checks
that need DK's real GPU, real outputs, real HiDPI/DPR and real hotplug event.
No live-session command has been run by an agent, and none may be run without
DK's explicit approval. The disposable nested lane
(`runtime/nested-plasma-check.sh`, `runtime/measure-paced-frames.sh`) remains
the default for anything that restarts a shell.

What this lane is for: the nested lane proves load, slicing, activation and
topology math, but it is `kwin_wayland --virtual`, headless, DPR 1 only, and
cannot add/remove outputs. The open questions are real presented-frame pacing
on the actual GPU, rasterisation at DPR > 1 / mixed DPR, and what a runtime
hotplug does to a running service. Suspend/resume has a deterministic proof in
`docs/runtime-verification.md`; the live run below is an observation, not the
proof.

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
cd /home/terminalsausage/repos/gc-wt-resume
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

Evidence goes in a timestamped directory outside the repo (or a git-ignored
one), e.g. `/tmp/gc-live-<UTC>/`. Every harness/probe invocation redirects to
a log file; never pipe through `tail`.

## Check 1 — real-GPU presented-frame p95

The probe measures the shipped `ComposedRenderer.qml` on real
`QQuickWindow::frameSwapped` timestamps. It uses the real 69-star fixture and
scales it to the output's logical geometry.

**Warning:** the probe calls `showFullScreen()`: one output is covered by a
black render window for `warmup + duration + ~2 s` (about 35 s with the
defaults). This is expected and harmless, but DK must be willing to lose that
output for the duration. `--outputs 2` covers two outputs.

```bash
TS=$(date -u +%Y%m%dT%H%M%SZ)
EV=/tmp/gc-live-$TS
mkdir -p "$EV"
runtime/live-build/galactic-chaos-frame-probe \
  --qml package/contents/ui/components/ComposedRenderer.qml \
  --fixture runtime/fixtures/scene-69.json \
  --capture-width 3840 --capture-height 1080 \
  --outputs 1 --quality 0 --warmup 3 --duration 30 \
  --label "live-$(hostname)-p95" --raw-dir "$EV/raw" \
  > "$EV/frameprobe.log" 2>&1
echo "probe exit=$?"
```

Interpretation:

- Quote the `RESULT {...}` JSON line: `p50_ms`, `p95_ms`, `p99_ms`, `max_ms`,
  `over20ms`, `frames`, `fps_from_p95`, and each view's `screen`,
  `logical_width/height`, `dpr`.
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
`logical_width/height` must be the logical size from `kscreen-doctor`.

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

1. Find the service and record two properties (the service must already own
   `org.nachotek.GalacticChaos.WorldService`):

```bash
busctl --user get-property org.nachotek.GalacticChaos.WorldService \
  /org/nachotek/GalacticChaos/World org.nachotek.GalacticChaos.World1 tick
busctl --user get-property org.nachotek.GalacticChaos.WorldService \
  /org/nachotek/GalacticChaos/World org.nachotek.GalacticChaos.World1 elapsedUsec
```

2. DK suspends the machine (`systemctl suspend`), waits, and resumes.
3. Immediately after resume, read both properties again, then once more about
   a second later.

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

DK physically plugs or unplugs an output (no command from the agent). Observe:

```bash
journalctl --user -b -u plasma-plasmashell --no-pager -n 200 > /tmp/gc-live-hotplug.txt 2>&1
grep -E "TOPOLOGY|output" /tmp/gc-live-hotplug.txt
busctl --user get-property org.nachotek.GalacticChaos.WorldService \
  /org/nachotek/GalacticChaos/World org.nachotek.GalacticChaos.World1 topologyConfigured
```

What the code currently predicts (to be confirmed, not claimed):

- `ScreenTopologySource` refreshes its in-process screen list; a new output's
  wallpaper root logs `TOPOLOGY root ... matched` or `has no matching output`.
- The client publishes topology with `SetTopology` only at a service owner
  epoch (first start / service restart), and the service is first-writer-wins.
  An already-configured World is therefore **not** resized by a hotplug; the
  new output may draw nothing (no matching view) until the service is
  restarted.
- Removing an output can leave the World with the old union; observe, don't
  assume.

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
