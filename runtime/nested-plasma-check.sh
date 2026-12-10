#!/usr/bin/env bash
# runtime/nested-plasma-check.sh — disposable nested-Plasma runtime check.
#
# Everything runs inside a throwaway DBus session and a throwaway KWin Wayland
# compositor:
#   1. builds/installs the wallpaper KPackage, the QML module and the
#      WorldService into a private prefix (repo `stage/`),
#   2. starts a nested headless `kwin_wayland --virtual` on a private socket,
#      with N virtual outputs,
#   3. probes the outputs Qt sees (names, logical size, DPR, origins) and feeds
#      exactly those rectangles to the WorldService as its topology,
#   4. starts the real WorldService binary on the private bus,
#   5. starts `plasmashell --no-respawn` inside that private bus/display,
#   6. selects the Galactic Chaos wallpaper through Plasma's own scripting
#      D-Bus API and captures evidence that the package loaded, its QML module
#      was imported and its client subscribed,
#   7. grabs one containment image per output,
#   8. drives the real settings page (contents/ui/configGeneral.qml) and
#      measures that the simulation pace actually changes.
#
# Safety: it never touches the live session. No `plasmashell --replace`, no
# writes to ~/.config, ~/.local/share or /run/user/<uid>, no `systemctl --user`
# against the live session, no system install. Every nested process gets its own
# XDG_* trees (private XDG_RUNTIME_DIR, mode 0700) and is wrapped in `timeout`.
#
# Usage:
#   runtime/nested-plasma-check.sh [--width N] [--height N] [--scale F]
#                                  [--outputs N] [--no-build]
#
# Exit status: 0 when every check passed, 1 otherwise. Evidence is written to
# runtime/evidence/<UTC timestamp>/ (git-ignored) and its path is printed.
set -uo pipefail

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)

# ---------------------------------------------------------------------------
# Outer half: create the private session bus, then re-exec below it.
# ---------------------------------------------------------------------------
if [ -z "${GC_NESTED_INNER:-}" ]; then
    exec dbus-run-session -- env GC_NESTED_INNER=1 bash "${BASH_SOURCE[0]}" "$@"
fi

WIDTH=1280
HEIGHT=800
SCALE=1
OUTPUTS=1
DO_BUILD=1
while [ $# -gt 0 ]; do
    case "$1" in
        --width)    WIDTH="$2"; shift 2 ;;
        --height)   HEIGHT="$2"; shift 2 ;;
        --scale)    SCALE="$2"; shift 2 ;;
        --outputs)  OUTPUTS="$2"; shift 2 ;;
        --no-build) DO_BUILD=0; shift ;;
        -h|--help)  sed -n '2,31p' "$0"; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done

export PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:$PATH"
STAGE="$REPO/stage"
BUILD="$REPO/build"
QMLTESTRUNNER="/usr/lib/qt6/bin/qmltestrunner"
EV="$REPO/runtime/evidence/$(date -u +%Y%m%dT%H%M%SZ)"
mkdir -p "$EV"

PASSED=()
FAILED=()
note() { printf '%s\n' "$*"; }
record() { # record PASS|FAIL <message>
    if [ "$1" = PASS ]; then PASSED+=("$2"); note "PASS  $2"
    else FAILED+=("$2"); note "FAIL  $2"; fi
}

# ---------------------------------------------------------------------------
# Private filesystem/display environment. Nothing here is shared with the live
# session: separate XDG_RUNTIME_DIR (mode 0700), config, data, cache, HOME.
# ---------------------------------------------------------------------------
NEST=$(mktemp -d "${TMPDIR:-/tmp}/gc-nested-XXXXXX")
export XDG_RUNTIME_DIR="$NEST/run"
export XDG_CONFIG_HOME="$NEST/config"
export XDG_DATA_HOME="$NEST/share"
export XDG_CACHE_HOME="$NEST/cache"
export HOME="$NEST/home"
mkdir -p "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_CACHE_HOME" "$HOME"
chmod 700 "$XDG_RUNTIME_DIR"
export WAYLAND_DISPLAY="gc-nested-runtime"
export QT_QPA_PLATFORM=wayland
export KDE_FULL_SESSION=true
export XDG_CURRENT_DESKTOP=KDE
export XDG_SESSION_TYPE=wayland
ulimit -c 0

note "== Galactic Chaos nested Plasma check =="
note "evidence: $EV"
note "private root: $NEST"

# ---------------------------------------------------------------------------
# 1. Build + install into the private prefix.
# ---------------------------------------------------------------------------
if [ "$DO_BUILD" = 1 ]; then
    cmake -S "$REPO" -B "$BUILD" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
          -DCMAKE_INSTALL_PREFIX="$STAGE" > "$EV/configure.log" 2>&1
    record $([ $? -eq 0 ] && echo PASS || echo FAIL) "cmake configure"
    cmake --build "$BUILD" -j"$(nproc)" > "$EV/build.log" 2>&1
    record $([ $? -eq 0 ] && echo PASS || echo FAIL) "cmake build"
    cmake --install "$BUILD" > "$EV/install.log" 2>&1
    record $([ $? -eq 0 ] && echo PASS || echo FAIL) "cmake install into private prefix"
fi

if [ ! -x "$STAGE/bin/galactic-chaos-worldservice" ]; then
    note "FATAL: $STAGE/bin/galactic-chaos-worldservice missing; run without --no-build"
    exit 1
fi

# The package is installed into the private XDG_DATA_HOME, so KPackage/Plasma
# see it without any system or user install. The QML module is found through
# QML_IMPORT_PATH (Qt's import-path environment variable).
cp -r "$STAGE/share/plasma" "$XDG_DATA_HOME"/
export QML_IMPORT_PATH="$STAGE/lib/qml"

# ---------------------------------------------------------------------------
# 2. Nested headless compositor.
# ---------------------------------------------------------------------------
cleanup() {
    for pid in "${MON_PID:-}" "${PLASMA_PID:-}" "${SVC_PID:-}" "${KWIN_PID:-}"; do
        [ -n "$pid" ] && kill "$pid" 2>/dev/null
    done
}
trap cleanup EXIT

timeout 60s kwin_wayland --virtual --socket "$WAYLAND_DISPLAY" \
    --no-lockscreen --no-global-shortcuts --no-kactivities \
    --width "$WIDTH" --height "$HEIGHT" --scale "$SCALE" \
    --output-count "$OUTPUTS" > "$EV/kwin.log" 2>&1 &
KWIN_PID=$!
ready=0
for _ in $(seq 1 80); do
    [ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ] && { ready=1; break; }
    sleep 0.25
done
if [ "$ready" = 1 ]; then
    record PASS "nested kwin_wayland --virtual started (socket $WAYLAND_DISPLAY, $OUTPUTS output(s))"
else
    record FAIL "nested kwin_wayland --virtual did not create its socket"
    note "kwin.log:"; sed -n '1,40p' "$EV/kwin.log"
    exit 1
fi

# Output probe: the screens Qt sees from inside the nested compositor. These
# rectangles are the per-view geometry (name, logical size, DPR, origin) and
# are what the WorldService topology is built from.
timeout 60s "$QMLTESTRUNNER" -input "$REPO/runtime/output-probe.qml" \
    -platform wayland > "$EV/output-probe.log" 2>&1
grep -o 'PROBE screen=.*' "$EV/output-probe.log" > "$EV/outputs.txt"
SCREEN_COUNT=$(wc -l < "$EV/outputs.txt" | tr -d ' ')
if [ "${SCREEN_COUNT:-0}" -ge 1 ]; then
    record PASS "output probe: $SCREEN_COUNT output(s) reported by Qt"
    while read -r line; do note "  $line"; done < "$EV/outputs.txt"
else
    record FAIL "output probe produced no output report"
fi

# "name width height dpr x y", one line per output.
awk '/PROBE screen=/ {
    name=""; w=""; h=""; dpr=""; x=""; y="";
    for (i = 1; i <= NF; i++) {
        split($i, kv, "=");
        if (kv[1] == "screen") name = kv[2];
        else if (kv[1] == "logical") { split(kv[2], wh, "x"); w = wh[1]; h = wh[2]; }
        else if (kv[1] == "dpr") dpr = kv[2];
        else if (kv[1] == "origin") { split(kv[2], xy, ","); x = xy[1]; y = xy[2]; }
    }
    if (name != "" && w != "") print name, w, h, dpr, x, y;
}' "$EV/outputs.txt" > "$EV/views.txt"
note "views: $(tr '\n' ';' < "$EV/views.txt")"

TOPO="$EV/topology.json"
awk 'BEGIN { printf "["; first = 1 }
{
    if (!first) printf ",";
    first = 0;
    printf "{\"id\":\"%s\",\"x\":%s,\"y\":%s,\"width\":%s,\"height\":%s,\"dpr\":%s}", $1, $5, $6, $2, $3, $4;
}
END { printf "]\n" }' "$EV/views.txt" > "$TOPO"
note "topology: $(cat "$TOPO")"

# ---------------------------------------------------------------------------
# 3. WorldService on the private bus (the same binary the activation file
#    starts) plus a monitor recording every World1 method call.
# ---------------------------------------------------------------------------
timeout 60s "$STAGE/bin/galactic-chaos-worldservice" \
    --topology "$TOPO" --seed 24301 --speed 1 > "$EV/worldservice.log" 2>&1 &
SVC_PID=$!
bus_has_owner() {
    gdbus call --session --dest org.freedesktop.DBus \
        --object-path /org/freedesktop/DBus --method org.freedesktop.DBus.NameHasOwner \
        "$1" 2>/dev/null | grep -q true
}
svc_ready=0
for _ in $(seq 1 60); do
    bus_has_owner org.nachotek.GalacticChaos.WorldService && { svc_ready=1; break; }
    sleep 0.1
done
record $([ "$svc_ready" = 1 ] && echo PASS || echo FAIL) "WorldService owns org.nachotek.GalacticChaos.WorldService on the private bus"

svc_prop() { # svc_prop <property>
    gdbus call --session --dest org.nachotek.GalacticChaos.WorldService \
        --object-path /org/nachotek/GalacticChaos/World \
        --method org.freedesktop.DBus.Properties.Get \
        org.nachotek.GalacticChaos.World1 "$1" 2>/dev/null \
        | sed -n 's/.*<\(.*\)>.*/\1/p' | awk '{print $NF}'
}

timeout 60s dbus-monitor --session "type='method_call',interface='org.nachotek.GalacticChaos.World1'" \
    > "$EV/dbus-monitor.log" 2>&1 &
MON_PID=$!
sleep 0.5

# ---------------------------------------------------------------------------
# 4. plasmashell inside the private session.
# ---------------------------------------------------------------------------
timeout 60s plasmashell --no-respawn > "$EV/plasmashell.log" 2>&1 &
PLASMA_PID=$!
plasma_ready=0
for _ in $(seq 1 100); do
    bus_has_owner org.kde.plasmashell && { plasma_ready=1; break; }
    sleep 0.2
done
record $([ "$plasma_ready" = 1 ] && echo PASS || echo FAIL) "nested plasmashell started on the private bus"
if [ "$plasma_ready" != 1 ]; then
    note "plasmashell.log:"; sed -n '1,60p' "$EV/plasmashell.log"
    exit 1
fi

shell_eval() {
    gdbus call --session --dest org.kde.plasmashell --object-path /PlasmaShell \
        --method org.kde.PlasmaShell.evaluateScript "$1" 2>&1 | sed -n "s/^('\(.*\)',)$/\1/p"
}
desktop_count=0
for _ in $(seq 1 80); do
    desktop_count=$(shell_eval 'print(desktops().length)')
    [ "${desktop_count:-0}" -ge 1 ] 2>/dev/null && break
    sleep 0.25
done
if [ "${desktop_count:-0}" -ge 1 ]; then
    record PASS "plasmashell created $desktop_count desktop containment(s) for $SCREEN_COUNT output(s)"
else
    record FAIL "plasmashell created no desktop containments"
fi
shell_eval 'print(desktops().map(function(d){return String(d.screen)}).join(","))' > "$EV/containment-screens.txt" 2>&1
note "containment screen indices: $(cat "$EV/containment-screens.txt")"

# ---------------------------------------------------------------------------
# 5. Package recognition in the isolated data dir.
# ---------------------------------------------------------------------------
kpackagetool6 --type=Plasma/Wallpaper --list > "$EV/kpackagetool-list.log" 2>&1
if grep -q 'org.nachotek.galactic-chaos' "$EV/kpackagetool-list.log"; then
    record PASS "kpackagetool6 --type=Plasma/Wallpaper --list recognises the package (isolated data dir)"
else
    record FAIL "kpackagetool6 --list does not list the package"
fi

# ---------------------------------------------------------------------------
# 6. Baseline, then select the wallpaper through Plasma's scripting API.
# ---------------------------------------------------------------------------
world1_calls() { grep -c "member=\(Snapshot\|QueryDelta\|SetSpeed\)" "$EV/dbus-monitor.log" 2>/dev/null || true; }
note "World1 method calls before selecting the wallpaper: $(world1_calls)"

before=$(gdbus call --session --dest org.kde.plasmashell --object-path /PlasmaShell \
         --method org.kde.PlasmaShell.wallpaper 0 2>&1)
note "wallpaper before: $(printf '%s' "$before" | sed -n "s/.*wallpaperPlugin': <'\(.*\)'>.*/\1/p")"

shell_eval 'desktops().forEach(function(d){ d.wallpaperPlugin = "org.nachotek.galactic-chaos" }); print("selected")' > "$EV/select.log" 2>&1
selected=0
for _ in $(seq 1 80); do
    cur=$(gdbus call --session --dest org.kde.plasmashell --object-path /PlasmaShell \
          --method org.kde.PlasmaShell.wallpaper 0 2>&1)
    case "$cur" in *org.nachotek.galactic-chaos*) selected=1; break ;; esac
    sleep 0.25
done
record $([ "$selected" = 1 ] && echo PASS || echo FAIL) "Plasma reports org.nachotek.galactic-chaos as the selected wallpaper"

# The wallpaper root's WorldServiceClient calls Snapshot() as soon as it is
# instantiated, so a Snapshot call from plasmashell proves both that the
# package QML was instantiated and that the org.nachotek.galacticchaos QML
# module (the C++ D-Bus client) was imported and ran.
snapshot_seen=0
for _ in $(seq 1 100); do
    grep -q 'member=Snapshot' "$EV/dbus-monitor.log" && { snapshot_seen=1; break; }
    sleep 0.25
done
if [ "$snapshot_seen" = 1 ]; then
    sender=$(grep -m1 'member=Snapshot' "$EV/dbus-monitor.log" | sed -n 's/.*sender=\([^ ]*\).*/\1/p')
    record PASS "wallpaper root issued Snapshot() from the nested plasmashell (sender $sender): package instantiated and QML module imported"
else
    record FAIL "no Snapshot() call from the wallpaper root: package/QML module did not run"
fi

# QML / module import noise on the shell log.
if grep -qE 'org\.nachotek|is not a type|Cannot assign|Unable to assign|module .* is not installed' \
        "$EV/plasmashell.log" 2>/dev/null; then
    record FAIL "plasmashell log contains QML/module errors (see plasmashell.log)"
else
    record PASS "no QML/module errors in the plasmashell log"
fi

# ---------------------------------------------------------------------------
# 7. One containment image per output.
# ---------------------------------------------------------------------------
while read -r name w h dpr x y; do
    shot="$EV/containment-$name.png"
    grab_ok=0
    for _ in $(seq 1 20); do
        if gdbus call --session --dest org.kde.plasmashell \
            --object-path /PlasmaShell --method org.kde.PlasmaShell.grabContainmentImage \
            "$name" "$w" "$h" "$shot" 2>"$EV/grab-$name.log" | grep -q true && [ -s "$shot" ]; then
            grab_ok=1; break
        fi
        sleep 0.5
    done
    if [ "$grab_ok" = 1 ]; then
        record PASS "containment image for $name: $(file -b "$shot")"
    else
        record FAIL "containment image capture failed for $name (see grab-$name.log)"
    fi
done < "$EV/views.txt"

# Diagnostic: do the containments show *different* slices of the one World?
# They only can if the wallpaper root resolves its view from a fed topology
# source. Today main.qml leaves that source unfed, so both views draw the World
# origin; this prints the measured overlap instead of hiding it.
if [ "$SCREEN_COUNT" -ge 2 ] && command -v python3 >/dev/null 2>&1; then
    first=$(cut -d' ' -f1 "$EV/views.txt" | head -1)
    second=$(cut -d' ' -f1 "$EV/views.txt" | sed -n 2p)
    if [ -s "$EV/containment-$first.png" ] && [ -s "$EV/containment-$second.png" ]; then
        note "per-view content overlap ($first vs $second): $(python3 "$REPO/runtime/image-overlap.py" \
            "$EV/containment-$first.png" "$EV/containment-$second.png")"
    fi
fi

# ---------------------------------------------------------------------------
# 8. Speed: measure the pace, drive the settings page, measure it again.
# ---------------------------------------------------------------------------
measure_pace() { # simulated seconds per wall second, over ~2 s
    local t0 t1 w0 w1
    t0=$(svc_prop elapsedUsec); w0=$(date +%s%N)
    sleep 2
    t1=$(svc_prop elapsedUsec); w1=$(date +%s%N)
    awk -v a="$t0" -v b="$t1" -v wa="$w0" -v wb="$w1" \
        'BEGIN { if (b <= a || wb <= wa) { print 0; exit } printf "%.2f", ((b-a)/1e6)/((wb-wa)/1e9) }'
}

speed_before=$(svc_prop speed)
pace_before=$(measure_pace)
note "service speed before settings: ${speed_before:-?}x; measured pace ${pace_before} sim-s per wall-s"

timeout 60s "$QMLTESTRUNNER" -input "$REPO/runtime/settings-probe.qml" \
    -platform wayland > "$EV/settings-probe.log" 2>&1
if grep -q '^Totals: .*0 failed' "$EV/settings-probe.log"; then
    record PASS "settings page (configGeneral.qml) drives SetSpeed on the live service"
else
    record FAIL "settings probe failed (see settings-probe.log)"
fi

speed_after=$(svc_prop speed)
pace_after=$(measure_pace)
note "service speed after settings: ${speed_after:-?}x; measured pace ${pace_after} sim-s per wall-s"

if awk -v s="${speed_after:-0}" 'BEGIN { exit !(s > 10) }'; then
    record PASS "service reports the settings-page multiplier (${speed_after}x, was ${speed_before:-?}x)"
else
    record FAIL "service did not report the settings-page multiplier (got '${speed_after:-}')"
fi
if awk -v a="$pace_before" -v b="$pace_after" 'BEGIN { exit !(a > 0 && b > a * 4) }'; then
    record PASS "simulation pace changed with the setting (${pace_before} -> ${pace_after} sim-s per wall-s)"
else
    record FAIL "simulation pace did not change as expected (before=${pace_before} after=${pace_after})"
fi

# ---------------------------------------------------------------------------
# 9. Teardown + summary. Only our own children are signalled.
# ---------------------------------------------------------------------------
kill "$MON_PID" "$PLASMA_PID" "$SVC_PID" "$KWIN_PID" 2>/dev/null
MON_PID=; PLASMA_PID=; SVC_PID=; KWIN_PID=

note ""
note "== summary =="
for line in ${PASSED[@]+"${PASSED[@]}"}; do note "PASS  $line"; done
for line in ${FAILED[@]+"${FAILED[@]}"}; do note "FAIL  $line"; done
note "passed: ${#PASSED[@]}  failed: ${#FAILED[@]}"
note "evidence kept in: $EV"

[ "${#FAILED[@]}" -eq 0 ]
