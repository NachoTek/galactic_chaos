#!/usr/bin/env bash
# runtime/nested-plasma-check.sh — disposable nested-Plasma runtime check.
#
# Everything runs inside a throwaway DBus session and a throwaway KWin Wayland
# compositor:
#   1. configures/builds/installs the wallpaper KPackage, the QML module and
#      the WorldService into an isolated build/stage tree (never the repo root,
#      never /usr),
#   2. starts a nested headless `kwin_wayland --virtual` on a private socket,
#      with N virtual outputs,
#   3. probes the outputs Qt sees (names, logical size, DPR, origins) and feeds
#      exactly those rectangles to the WorldService as its simulation topology,
#   4. PROBE PHASE: runs a deterministic probe WorldService with known objects
#      on both sides of the output seam (plus one straddling it), starts
#      `plasmashell --no-respawn`, selects the wallpaper through Plasma's own
#      scripting D-Bus API, grabs one containment image per output and asserts
#      by pixel coverage that each view renders only its own slice,
#   5. ACTIVATION PHASE: no service is started by hand; the private bus holds
#      the normal .service file in the isolated XDG_DATA_HOME, so the wallpaper
#      client's SetTopology() activates the service with no topology injected.
#      The service's reported World bounds must equal the nested output union,
#   6. REAL PHASE: runs the real WorldService binary, restarts the nested
#      shell, captures real containment images, checks the authoritative
#      QScreen topology ingestion/cross-check, proves the persisted speed is
#      applied once at shell startup (#22), drives the real settings page and
#      measures the pace change, and captures each output twice >= 5 s apart to
#      prove the shipped wallpaper VISIBLY MOVES (fails when the simulation is
#      held with --freeze-motion).
#
# Safety: it never touches the live session. No `plasmashell --replace`, no
# writes to ~/.config, ~/.local/share or /run/user/<uid>, no `systemctl --user`
# against the live session, no system install. Every nested process gets its
# own XDG_* trees (private XDG_RUNTIME_DIR, mode 0700), is started in its own
# process group with `setsid`, wrapped in `timeout`, and torn down by killing
# that group only. Teardown verifies no process from this run still holds the
# private Wayland socket.
#
# Usage:
#   runtime/nested-plasma-check.sh [--width N] [--height N] [--scale F]
#                                  [--outputs N] [--no-build] [--self-test]
#                                  [--motion-speed F] [--motion-seconds S]
#                                  [--freeze-motion] [--misposition-probe]
#                                  [--check-missing-module] [--slice-only]
#
# Exit status: 0 when every check passed, 1 otherwise (the verdict is also
# written to $EV/summary.txt and printed last on stdout as
# `RESULT: PASS|FAIL n/m`). Evidence is written to
# runtime/evidence/<UTC timestamp>/ (git-ignored) and its path is printed.
#
# --self-test injects one passing and one failing check and exits before the
# build/compositor, so the zero/non-zero contract itself is testable without a
# Plasma session (runtime/self-test.sh).
set -uo pipefail

HARNESS=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=${GC_VERIFICATION_SOURCE_ROOT:-${HARNESS%/*}}

# ---------------------------------------------------------------------------
# Outer half: create the private session bus, then re-exec below it.
# ---------------------------------------------------------------------------
if [ -z "${GC_NESTED_INNER:-}" ]; then
    # The bus daemon scans XDG_DATA_HOME/dbus-1/services at startup, so the
    # service description must exist BEFORE dbus-run-session starts. The
    # activation phase later relies on this file (not on a hand-started
    # service) to prove the normally activated path.
    GC_NEST_ROOT=$(mktemp -d "${TMPDIR:-/tmp}/gc-nested-XXXXXX")
    mkdir -p "$GC_NEST_ROOT/run" "$GC_NEST_ROOT/config" "$GC_NEST_ROOT/share/dbus-1/services" \
             "$GC_NEST_ROOT/cache" "$GC_NEST_ROOT/home"
    cat > "$GC_NEST_ROOT/share/dbus-1/services/org.nachotek.GalacticChaos.WorldService.service" <<EOF
[D-BUS Service]
Name=org.nachotek.GalacticChaos.WorldService
Exec=$REPO/runtime/stage/bin/galactic-chaos-worldservice
EOF
    export XDG_DATA_HOME="$GC_NEST_ROOT/share"
    exec dbus-run-session -- env GC_NESTED_INNER=1 GC_NEST_ROOT="$GC_NEST_ROOT" \
        XDG_DATA_HOME="$XDG_DATA_HOME" bash "${BASH_SOURCE[0]}" "$@"
fi

WIDTH=1280
HEIGHT=800
SCALE=1
OUTPUTS=1
DO_BUILD=1
SELF_TEST=0
MOTION_SPEED=1.0     # shipping default speed; the check is not a fast-forward
MOTION_SECONDS=5     # wall seconds between the two captures
FREEZE_MOTION=0
MISPOSITION_PROBE=0
CHECK_MISSING_MODULE=0
SLICE_ONLY=0
while [ $# -gt 0 ]; do
    case "$1" in
        --width)    WIDTH="$2"; shift 2 ;;
        --height)   HEIGHT="$2"; shift 2 ;;
        --scale)    SCALE="$2"; shift 2 ;;
        --outputs)  OUTPUTS="$2"; shift 2 ;;
        --motion-speed) MOTION_SPEED="$2"; shift 2 ;;
        --motion-seconds) MOTION_SECONDS="$2"; shift 2 ;;
        --freeze-motion) FREEZE_MOTION=1; shift ;;
        --misposition-probe) MISPOSITION_PROBE=1; shift ;;
        --check-missing-module) CHECK_MISSING_MODULE=1; shift ;;
        --slice-only) SLICE_ONLY=1; shift ;;
        --no-build) DO_BUILD=0; shift ;;
        --self-test) SELF_TEST=1; shift ;;
        -h|--help)  sed -n '2,47p' "$0"; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done

export PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:$PATH"

# Self-containment: the installed wallpaper package carries the native QML
# module inside contents/ui/imports/galacticchaos and imports it by a
# package-relative directory import. Nothing in this run may rely on a QML
# import path. The nested shell has no build-tree fallback: these are unset even
# if the caller exported them.
unset QML_IMPORT_PATH QML2_IMPORT_PATH
BUILD="$REPO/runtime/build"
STAGE="$REPO/runtime/stage"
QMLTESTRUNNER="/usr/lib/qt6/bin/qmltestrunner"
EV="$REPO/runtime/evidence/$(date -u +%Y%m%dT%H%M%SZ)"
mkdir -p "$EV"

PASSED=()
FAILED=()
SKIPPED=()
PHASE_TIMES=()
CUR_PHASE=""
PHASE_STARTED=0
RESULT_SEEN=""
note() { printf '%s\n' "$*"; }
record() { # record PASS|FAIL <message>
    if [ "$1" = PASS ]; then PASSED+=("$2"); note "PASS  $2"
    else FAILED+=("$2"); note "FAIL  $2"; fi
}
record_skip() { # record_skip <message> — bounded window produced nothing to assert
    SKIPPED+=("$1"); note "SKIP  $1"
}

# Phase timing: every `== phase ==` heading closes the previous phase. The
# per-phase seconds land in summary.txt so a slow run is diagnosable without
# re-reading logs.
phase() { # phase <name>
    local now=$SECONDS
    if [ -n "$CUR_PHASE" ]; then
        PHASE_TIMES+=("$CUR_PHASE: $((now - PHASE_STARTED))s")
    fi
    CUR_PHASE="$1"
    PHASE_STARTED=$now
    note ""
    note "== $1 =="
}

# Durable verdict. Wave 5 shipped a green run whose summary was unrecoverable:
# the result existed only on stdout, and a killed caller discarded it. Every
# CHECK line, the counts, the per-phase seconds and the exit code are written
# here, and the last line is the same `RESULT:` line printed to stdout.
write_summary() { # write_summary <exit-code>
    local code="$1"
    local total=$(( ${#PASSED[@]} + ${#FAILED[@]} ))
    local verdict=PASS
    [ "$code" -ne 0 ] && verdict=FAIL
    {
        echo "Galactic Chaos nested Plasma check — summary"
        echo "generated: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
        echo "evidence: $EV"
        echo "geometry: ${WIDTH}x${HEIGHT} scale=${SCALE} outputs=${OUTPUTS}"
        echo ""
        echo "phases:"
        for entry in ${PHASE_TIMES[@]+"${PHASE_TIMES[@]}"}; do echo "  $entry"; done
        if [ -n "$CUR_PHASE" ]; then
            echo "  $CUR_PHASE: $((SECONDS - PHASE_STARTED))s (final)"
        fi
        echo ""
        echo "checks:"
        for line in ${PASSED[@]+"${PASSED[@]}"}; do echo "PASS  $line"; done
        for line in ${FAILED[@]+"${FAILED[@]}"}; do echo "FAIL  $line"; done
        for line in ${SKIPPED[@]+"${SKIPPED[@]}"}; do echo "SKIP  $line"; done
        echo ""
        echo "passed: ${#PASSED[@]}  failed: ${#FAILED[@]}  skipped: ${#SKIPPED[@]}"
        echo "exit code: $code"
        echo "RESULT: $verdict ${#PASSED[@]}/$total"
    } > "$EV/summary.txt"
    RESULT_SEEN=1
    note ""
    note "passed: ${#PASSED[@]}  failed: ${#FAILED[@]}  skipped: ${#SKIPPED[@]}"
    note "evidence kept in: $EV"
    note "summary written to: $EV/summary.txt"
    note "RESULT: $verdict ${#PASSED[@]}/$total"
}

summary_and_exit() { # summary_and_exit <status>
    local code="${1:-1}"
    teardown
    # The process status is the verdict, never the wrapper's status: any failed
    # check makes this non-zero.
    [ "${#FAILED[@]}" -ne 0 ] && code=1
    write_summary "$code"
    exit "$code"
}

# ---------------------------------------------------------------------------
# Private filesystem/display environment. Nothing here is shared with the live
# session: separate XDG_RUNTIME_DIR (mode 0700), config, data, cache, HOME.
# ---------------------------------------------------------------------------
NEST="${GC_NEST_ROOT:?GC_NEST_ROOT missing from the private bus environment}"
export XDG_RUNTIME_DIR="$NEST/run"
export XDG_CONFIG_HOME="$NEST/config"
export XDG_DATA_HOME="$NEST/share"
export XDG_CACHE_HOME="$NEST/cache"
export HOME="$NEST/home"
mkdir -p "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_CACHE_HOME" "$HOME"
chmod 700 "$XDG_RUNTIME_DIR"
SECONDS=0
export WAYLAND_DISPLAY="gc-nested-runtime"
export QT_QPA_PLATFORM=wayland
export KDE_FULL_SESSION=true
export XDG_CURRENT_DESKTOP=KDE
export XDG_SESSION_TYPE=wayland
# Qt otherwise routes qDebug/QML console output to journald for a Plasma app;
# force it to stderr so the harness keeps the wallpaper root's own log evidence.
export QT_FORCE_STDERR_LOGGING=1
ulimit -c 0

note "== Galactic Chaos nested Plasma check =="
note "evidence: $EV"
note "private root: $NEST"
note "build: $BUILD  stage: $STAGE"

# --self-test: prove the verdict contract without a compositor. One synthetic
# pass and one synthetic failure must produce a non-zero exit status and a
# `RESULT: FAIL 1/2` line in both summary.txt and stdout. A caller that trusts
# `$?` must see the failure, not a zero from a wrapper.
if [ "$SELF_TEST" = 1 ]; then
    phase "self-test (synthetic verdict)"
    record PASS "self-test: synthetic passing check"
    record FAIL "self-test: synthetic failing check (deliberate)"
    summary_and_exit 1
fi

# ---------------------------------------------------------------------------
# Process-group helpers. Every nested process is its own session/group leader,
# so teardown can signal exactly that group and nothing else. Never kill by
# process name, never signal the live session.
# ---------------------------------------------------------------------------
NESTED_PIDS=()
LAST_PID=""
GROUP_TIMEOUT=420
start_group() { # start_group <log-basename> <command...>
    local log="$1"; shift
    local -a cmd=("$@")
    # SIGKILL fallback: a child that ignores TERM must still die when its
    # budget expires (the coordinator saw a run outlive a bare `timeout 420`).
    if [ "${cmd[0]:-}" = timeout ]; then
        cmd=(timeout -k 15 "${cmd[@]:1}")
    else
        cmd=(timeout -k 15 "$GROUP_TIMEOUT" "${cmd[@]}")
    fi
    setsid "${cmd[@]}" > "$EV/$log.log" 2>&1 &
    LAST_PID=$!
    NESTED_PIDS+=("$LAST_PID")
}

stop_group() { # stop_group <pid>
    local pid="${1:-}"
    [ -n "$pid" ] || return 0
    kill -TERM -- "-$pid" 2>/dev/null
    for _ in $(seq 1 30); do
        kill -0 -- "-$pid" 2>/dev/null || break
        sleep 0.1
    done
    kill -KILL -- "-$pid" 2>/dev/null
    for _ in $(seq 1 30); do
        kill -0 -- "-$pid" 2>/dev/null || break
        sleep 0.1
    done
    wait "$pid" 2>/dev/null
    return 0
}

bus_owner_pid() { # bus_owner_pid <bus-name> -> pid or empty
    gdbus call --session --dest org.freedesktop.DBus \
        --object-path /org/freedesktop/DBus \
        --method org.freedesktop.DBus.GetConnectionUnixProcessID "$1" 2>/dev/null \
        | sed -n 's/^(uint32 \([0-9]*\),)$/\1/p'
}

TEARDOWN_DONE=""
teardown() {
    [ -n "$TEARDOWN_DONE" ] && return 0
    TEARDOWN_DONE=1
    trap - EXIT INT TERM

    # A bus-activated service is a child of dbus-daemon, not of this script's
    # process groups; it inherits the bus's stdout/stderr and can keep the
    # caller's pipe open after everything else exits. Kill it by pid.
    local svc_pid
    svc_pid=$(bus_owner_pid org.nachotek.GalacticChaos.WorldService)
    if [ -n "$svc_pid" ]; then
        kill -TERM "$svc_pid" 2>/dev/null
        sleep 0.3
        kill -KILL "$svc_pid" 2>/dev/null
    fi

    for pid in ${NESTED_PIDS[@]+"${NESTED_PIDS[@]}"}; do
        stop_group "$pid"
    done
    sleep 0.3
    local leftovers
    leftovers=$(remaining_private_processes)
    if [ -n "$leftovers" ]; then
        note "FAIL  teardown: processes still alive in the private session: $leftovers"
        FAILED+=("teardown left processes in the private session")
        for pid in $leftovers; do kill -KILL "$pid" 2>/dev/null; done
    else
        note "PASS  teardown: no processes remain in the private session"
        PASSED+=("teardown: no processes remain in the private session")
    fi
    if fuser -s "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" 2>/dev/null; then
        note "FAIL  teardown: a process still holds the private Wayland socket"
        FAILED+=("private Wayland socket still held after teardown")
    else
        note "PASS  teardown: no process holds the private Wayland socket"
        PASSED+=("teardown: private Wayland socket released")
    fi
    if [ "${SECONDS:-9999}" -lt 600 ]; then
        note "PASS  teardown completed in ${SECONDS}s (bounded < 600s)"
        PASSED+=("teardown completed in ${SECONDS}s (bounded)")
    else
        note "FAIL  teardown completed only after ${SECONDS}s"
        FAILED+=("teardown exceeded its bounded time")
    fi
    rm -rf "$NEST" 2>/dev/null
}

# Fallback: if the script dies without reaching summary_and_exit (set -u error,
# a signal, an unexpected exit), the verdict is still written to disk with a
# non-zero status. A green-looking run is never left without a summary.
unexpected_exit() {
    local code=$?
    teardown
    if [ -z "$RESULT_SEEN" ]; then
        [ "$code" -eq 0 ] && code=1
        note "FAIL  harness exited before its summary (status $code)"
        FAILED+=("harness exited before its summary (status $code)")
        write_summary "$code"
    fi
}
trap unexpected_exit EXIT INT TERM


is_self_or_ancestor() { # exclude the scanner (BASHPID) and harness ancestors
    local candidate="$1" cur="$$" depth=0 line rest state ppid
    while [ -n "$cur" ] && [ "$cur" != 0 ] && [ "$depth" -lt 64 ]; do
        [ "$candidate" = "$cur" ] && return 0
        line=""
        IFS= read -r line < "/proc/$cur/stat" || return 1
        rest=${line##*) }
        read -r state ppid _ <<< "$rest"
        [ -n "${ppid:-}" ] || return 1
        cur="$ppid"
        depth=$((depth + 1))
    done
    return 1
}

remaining_private_processes() {
    # PIDs (other than this script, its command-substitution scanner and its
    # ancestor chain) whose environment carries this run's private
    # XDG_RUNTIME_DIR. Pure bash reads of /proc/*/environ: no helper process of
    # our own can be mistaken for a leftover.
    local needle="XDG_RUNTIME_DIR=$XDG_RUNTIME_DIR"
    local d pid entry found
    for d in /proc/[0-9]*; do
        pid=${d#/proc/}
        [ "$pid" = "$$" ] && continue
        [ "$pid" = "${BASHPID:-$$}" ] && continue
        [ "$pid" = "${PPID:-0}" ] && continue
        is_self_or_ancestor "$pid" && continue
        [ -r "$d/environ" ] || continue
        found=0
        {
            while IFS= read -r -d '' entry; do
                if [ "$entry" = "$needle" ]; then found=1; break; fi
            done
        } 2>/dev/null < "$d/environ"
        [ "$found" = 1 ] && echo "$pid"
    done
}

cleanup() {
    teardown
}

# ---------------------------------------------------------------------------
# 1. Configure/build/install into the isolated build + stage trees.
# ---------------------------------------------------------------------------
if [ "$DO_BUILD" = 1 ]; then
    # Isolated build directory: never reuse `$REPO/build`, which other runs and
    # local work may have configured with a different prefix. Relative install
    # dirs keep every artefact inside $STAGE (an absolute KDE_INSTALL_QMLDIR
    # would install into /usr/lib/qt6/qml).
    if ! cmake -S "$REPO" -B "$BUILD" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
            -DCMAKE_INSTALL_PREFIX="$STAGE" \
            -DKDE_INSTALL_QMLDIR=lib/qml \
            -DKDE_INSTALL_DATADIR=share \
            -DKDE_INSTALL_BINDIR=bin > "$EV/configure.log" 2>&1; then
        record FAIL "cmake configure (see configure.log)"
        summary_and_exit 1
    fi
    record PASS "cmake configure (isolated $BUILD, relative install dirs)"
    if ! cmake --build "$BUILD" -j"$(nproc)" > "$EV/build.log" 2>&1; then
        record FAIL "cmake build (see build.log)"
        summary_and_exit 1
    fi
    record PASS "cmake build"
    if ! cmake --install "$BUILD" > "$EV/install.log" 2>&1; then
        record FAIL "cmake install into private prefix (see install.log)"
        summary_and_exit 1
    fi
    record PASS "cmake install into private prefix"
fi

if [ ! -x "$STAGE/bin/galactic-chaos-worldservice" ]; then
    record FAIL "staged galactic-chaos-worldservice missing; run without --no-build"
    summary_and_exit 1
fi
if [ ! -d "$STAGE/lib/qml/org/nachotek/galacticchaos" ]; then
    record FAIL "staged QML module missing under $STAGE/lib/qml"
    summary_and_exit 1
fi

# The package is installed into the private XDG_DATA_HOME so KPackage/Plasma
# see it without any system or user install. The native module is bundled
# *inside* that package; no QML_IMPORT_PATH is exported or used.
cp -r "$STAGE/share/plasma" "$XDG_DATA_HOME"/
PKG_DIR="$XDG_DATA_HOME/plasma/wallpapers/org.nachotek.galactic-chaos"

if [ -z "${QML_IMPORT_PATH:-}" ] && [ -z "${QML2_IMPORT_PATH:-}" ]; then
    record PASS "pristine QML env: QML_IMPORT_PATH and QML2_IMPORT_PATH are unset"
else
    record FAIL "QML import path leaked into the run (QML_IMPORT_PATH=${QML_IMPORT_PATH:-} QML2_IMPORT_PATH=${QML2_IMPORT_PATH:-})"
fi

if [ -f "$PKG_DIR/contents/ui/imports/galacticchaos/qmldir" ] \
        && [ -f "$PKG_DIR/contents/ui/imports/galacticchaos/libgalacticchaosplugin.so" ]; then
    record PASS "installed package bundles the native QML module (contents/ui/imports/galacticchaos)"
else
    record FAIL "installed package does not bundle qmldir + native plugin under contents/ui/imports/galacticchaos"
    summary_and_exit 1
fi

# Direct import proof, from the INSTALLED package path only. The probe lives in
# $EV/probes/ next to a `package` symlink to the installed KPackage, so its
# `import "../package/contents/ui/imports/galacticchaos"` is the installed
# directory import — not the build tree. Offscreen: no compositor needed.
PROBE_DIR="$EV/probes"
mkdir -p "$PROBE_DIR"
ln -sfn "$PKG_DIR" "$EV/package"
cp "$HARNESS/installed-import-probe.qml" "$HARNESS/settings-probe.qml" "$PROBE_DIR/"
timeout 60s "$QMLTESTRUNNER" -input "$PROBE_DIR/installed-import-probe.qml" \
    -platform offscreen > "$EV/installed-import.log" 2>&1
if grep -q '^Totals: .*0 failed' "$EV/installed-import.log"; then
    record PASS "installed package directory import loads the bundled plugin and its C++ types (no QML_IMPORT_PATH)"
else
    record FAIL "installed package directory import failed (see installed-import.log)"
    sed -n '1,30p' "$EV/installed-import.log" | while read -r line; do note "  $line"; done
fi

# ---------------------------------------------------------------------------
# 2. Nested headless compositor.
# ---------------------------------------------------------------------------
start_group kwin timeout 900s kwin_wayland --virtual --socket "$WAYLAND_DISPLAY" \
    --no-lockscreen --no-global-shortcuts --no-kactivities \
    --width "$WIDTH" --height "$HEIGHT" --scale "$SCALE" \
    --output-count "$OUTPUTS"
KWIN_PID=$LAST_PID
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
    summary_and_exit 1
fi

# Output probe: the screens Qt sees from inside the nested compositor. These
# rectangles are the per-view geometry (name, logical size, DPR, origin) and
# are what the WorldService uses to size the simulated World.
timeout 60s "$QMLTESTRUNNER" -input "$HARNESS/output-probe.qml" \
    -platform wayland > "$EV/output-probe.log" 2>&1
grep -o 'PROBE screen=.*' "$EV/output-probe.log" > "$EV/outputs.txt"
SCREEN_COUNT=$(wc -l < "$EV/outputs.txt" | tr -d ' ')
if [ "$SCREEN_COUNT" = "$OUTPUTS" ]; then
    record PASS "output probe: $SCREEN_COUNT output(s) reported by Qt"
    while read -r line; do note "  $line"; done < "$EV/outputs.txt"
else
    record FAIL "output probe: Qt reported $SCREEN_COUNT output(s), expected $OUTPUTS"
    summary_and_exit 1
fi

# "name width height dpr x y", one line per output, ordered left to right.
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
}' "$EV/outputs.txt" | sort -k5,5n -k1,1 > "$EV/views.txt"
if ! awk -v w="$WIDTH" -v h="$HEIGHT" -v dpr="$SCALE" -v n="$OUTPUTS" '
    $2 * $4 != w || $3 * $4 != h || $4 != dpr { bad=1 }
    END { exit (bad || NR != n) }' "$EV/views.txt"; then
    record FAIL "output probe: observed Views do not match requested raster ${WIDTH}x${HEIGHT} at DPR $SCALE"
    summary_and_exit 1
fi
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

# Qt vs kscreen output names. A live two-output probe reported the second
# screen as DP-1 while kscreen-doctor listed DP-2; the wallpaper selects its
# view by QScreen::name, so the TOPOLOGY journal lines are the authority.
# Log both name sets here so a naming disagreement is visible in evidence
# instead of being inferred from a screenshot.
timeout 20s kscreen-doctor -o 2>&1 \
    | sed -r 's/\x1B\[[0-9;]*[mK]//g' > "$EV/kscreen-outputs.txt" || true
awk '$1 == "Output:" { print $3 }' "$EV/kscreen-outputs.txt" | sort -u > "$EV/kscreen-names.txt"
{
    echo "qt:"
    awk '{ print $1 }' "$EV/views.txt" | sort -u
    echo "kscreen:"
    cat "$EV/kscreen-names.txt"
} > "$EV/screen-names.txt"
note "screen names (Qt then kscreen): $(tr '\n' ' ' < "$EV/screen-names.txt")"
qt_names=$(awk '{ print $1 }' "$EV/views.txt" | sort -u)
ks_names=$(cat "$EV/kscreen-names.txt")
if [ -z "$ks_names" ]; then
    record PASS "screen names: kscreen-doctor produced no output; the Qt probe names are authoritative ($(echo "$qt_names" | tr '\n' ' '))"
elif [ "$qt_names" = "$ks_names" ]; then
    record PASS "screen names: Qt and kscreen agree ($(echo "$qt_names" | tr '\n' ' '))"
else
    record FAIL "screen names: Qt [$(echo "$qt_names" | tr '\n' ' ')] != kscreen [$(echo "$ks_names" | tr '\n' ' ')] (see screen-names.txt)"
fi

# ---------------------------------------------------------------------------
# Shared helpers.
# ---------------------------------------------------------------------------
bus_has_owner() {
    gdbus call --session --dest org.freedesktop.DBus \
        --object-path /org/freedesktop/DBus --method org.freedesktop.DBus.NameHasOwner \
        "$1" 2>/dev/null | grep -q true
}

wait_for_owner() { # wait_for_owner <bus-name> <tries>
    local tries="${2:-60}"
    for _ in $(seq 1 "$tries"); do
        bus_has_owner "$1" && return 0
        sleep 0.1
    done
    return 1
}

shell_eval() {
    gdbus call --session --dest org.kde.plasmashell --object-path /PlasmaShell \
        --method org.kde.PlasmaShell.evaluateScript "$1" 2>&1 | sed -n "s/^('\\(.*\\)',)$/\\1/p"
}

PLASMA_PID=""
start_plasmashell() { # start_plasmashell <log-name>
    start_group "$1" timeout 900s plasmashell --no-respawn
    PLASMA_PID=$LAST_PID
    local ok=0
    for _ in $(seq 1 120); do
        bus_has_owner org.kde.plasmashell && { ok=1; break; }
        sleep 0.2
    done
    [ "$ok" = 1 ]
}

stop_plasmashell() {
    stop_group "${PLASMA_PID:-}"
    PLASMA_PID=""
}

select_wallpaper() { # select_wallpaper <log-name>
    local log="$1"
    shell_eval 'desktops().forEach(function(d){ d.wallpaperPlugin = "org.nachotek.galactic-chaos" }); print("selected")' > "$EV/$log.log" 2>&1
    local selected=0 cur
    for _ in $(seq 1 80); do
        cur=$(gdbus call --session --dest org.kde.plasmashell --object-path /PlasmaShell \
              --method org.kde.PlasmaShell.wallpaper 0 2>&1)
        case "$cur" in *org.nachotek.galactic-chaos*) selected=1; break ;; esac
        sleep 0.25
    done
    [ "$selected" = 1 ]
}

wallpaper_snapshot_calls() { # <monitor-log>
    local owner
    owner=$(gdbus call --session --dest org.freedesktop.DBus \
        --object-path /org/freedesktop/DBus --method org.freedesktop.DBus.GetNameOwner \
        org.kde.plasmashell 2>/dev/null | cut -d"'" -f2)
    [ -n "$owner" ] || return 1
    awk -v sender="sender=$owner" '
        /^method call / && /interface=org[.]nachotek[.]GalacticChaos[.]World1; member=Snapshot(Render|Packed)?$/ {
            for (i=1; i<=NF; i++) if ($i == sender) print
        }' "$EV/$1.log"
}

wait_for_snapshot() { # <monitor-log> <tries>
    local log="$1" tries="${2:-100}"
    for _ in $(seq 1 "$tries"); do
        wallpaper_snapshot_calls "$log" > "$EV/$log-snapshot.txt"
        [ -s "$EV/$log-snapshot.txt" ] && return 0
        sleep 0.25
    done
    return 1
}

qml_import_errors() { # excludes the Qt warning about a directory's module identifier
    grep -Ei 'is not a type|Cannot assign|Unable to assign|Type .+ unavailable|module .+ is not installed|import .+ has no qmldir|No such (file or directory|directory)|plugin .+ not found|cannot load library' "$1"
}

check_topology_log() { # check_topology_log <phase> <plasma-log>
    local phase="$1" log="$2"
    local matched
    matched=$(grep -c "TOPOLOGY root screen=.* matched" "$EV/$log.log" 2>/dev/null || true)
    if [ "${matched:-0}" -ge "$SCREEN_COUNT" ]; then
        record PASS "$phase: every wallpaper root matched an authoritative output ($matched matched, $SCREEN_COUNT output(s))"
    else
        record FAIL "$phase: only ${matched:-0}/$SCREEN_COUNT roots logged a matched output view"
    fi
    if grep -q "TOPOLOGY MISMATCH" "$EV/$log.log" 2>/dev/null; then
        record FAIL "$phase: root Screen.* values disagree with the authoritative output (TOPOLOGY MISMATCH)"
        grep "TOPOLOGY MISMATCH" "$EV/$log.log" | sed -n '1,6p'
    else
        record PASS "$phase: root Screen.* values agree with the authoritative output view"
    fi
    if grep -q "has no matching output" "$EV/$log.log" 2>/dev/null; then
        record FAIL "$phase: a wallpaper root had no matching output view (rendered nothing)"
        grep "has no matching output" "$EV/$log.log" | sed -n '1,6p'
    else
        record PASS "$phase: no wallpaper root fell back to a missing view"
    fi
}

grab_containments() { # grab_containments <prefix>
    local prefix="$1" name w h dpr x y shot grab_ok
    while read -r name w h dpr x y; do
        shot="$EV/$prefix-$name.png"
        grab_ok=0
        for _ in $(seq 1 20); do
            if gdbus call --session --dest org.kde.plasmashell \
                --object-path /PlasmaShell --method org.kde.PlasmaShell.grabContainmentImage \
                "$name" "$w" "$h" "$shot" 2>"$EV/grab-$prefix-$name.log" | grep -q true && [ -s "$shot" ]; then
                grab_ok=1; break
            fi
            sleep 0.5
        done
        if [ "$grab_ok" = 1 ]; then
            printf '%s %s %s\n' "$(date -u +%Y-%m-%dT%H:%M:%S.%NZ)" "$prefix" "$name" >> "$EV/capture-times.txt"
            record PASS "$prefix containment image for $name: $(file -b "$shot")"
        else
            record FAIL "$prefix containment image capture failed for $name (see grab-$prefix-$name.log)"
        fi
    done < "$EV/views.txt"
}

# ---------------------------------------------------------------------------
# 3. PROBE PHASE — deterministic objects, per-view slicing proof.
# ---------------------------------------------------------------------------
phase "probe phase: known objects across the seam"

if [ "$SCREEN_COUNT" -ge 2 ]; then
    PYVER=$(python3 -c 'import sys;print("python%d.%d" % sys.version_info[:2])')
    PROBE_PYTHONPATH="/usr/lib/$PYVER/site-packages"
    if python3 -c 'import dbus.service' >/dev/null 2>&1; then
        :
    elif [ -d "$PROBE_PYTHONPATH" ] && PYTHONPATH="$PROBE_PYTHONPATH" python3 -c 'import dbus.service' >/dev/null 2>&1; then
        export PYTHONPATH="$PROBE_PYTHONPATH${PYTHONPATH:+:$PYTHONPATH}"
    else
        record FAIL "probe service needs python3 dbus/gi (see probe-worldservice.log)"
    fi

    probe_args=(--topology "$TOPO" --layout-out "$EV/probe-layout.json")
    if [ "$MISPOSITION_PROBE" = 1 ]; then
        probe_args+=(--misposition)
    fi
    start_group probe-worldservice python3 "$HARNESS/probe-worldservice.py" "${probe_args[@]}"
    PROBE_PID=$LAST_PID
    if wait_for_owner org.nachotek.GalacticChaos.WorldService 80; then
        record PASS "probe WorldService owns the bus name with fixed probe objects"
    else
        record FAIL "probe WorldService did not register (see probe-worldservice.log)"
    fi

    start_group probe-dbus-monitor timeout 120s dbus-monitor --session \
        "type='method_call',interface='org.nachotek.GalacticChaos.World1'"
    MON_PID=$LAST_PID
    sleep 0.5

    if start_plasmashell plasmashell-probe; then
        record PASS "nested plasmashell started (probe phase)"
    else
        record FAIL "nested plasmashell failed to start (probe phase)"
    fi

    if select_wallpaper probe-select; then
        record PASS "probe phase: Plasma reports org.nachotek.galactic-chaos as the wallpaper"
    else
        record FAIL "probe phase: wallpaper selection failed"
    fi

    if wait_for_snapshot probe-dbus-monitor 120; then
        record PASS "probe phase: wallpaper root issued Snapshot() (package + QML module ran)"
    else
        record FAIL "probe phase: no Snapshot() from the wallpaper root"
    fi

    check_topology_log "probe phase" plasmashell-probe

    sleep 2
    grab_containments probe

    left_name=$(sed -n 1p "$EV/views.txt" | awk '{print $1}')
    right_name=$(sed -n 2p "$EV/views.txt" | awk '{print $1}')
    if [ -s "$EV/probe-$left_name.png" ] && [ -s "$EV/probe-$right_name.png" ]; then
        if python3 "$HARNESS/check-slicing.py" \
                "$EV/probe-$left_name.png" "$EV/probe-$right_name.png" \
                --layout "$EV/probe-layout.json" > "$EV/slicing.log" 2>&1; then
            record PASS "per-view slicing: each containment renders only its own half-open World slice"
        else
            record FAIL "per-view slicing: coverage check failed (see slicing.log)"
        fi
        sed -n '1,24p' "$EV/slicing.log" | while read -r line; do note "  $line"; done
    else
        record FAIL "per-view slicing: probe containment images missing"
    fi

    stop_group "$MON_PID"
    stop_plasmashell
    stop_group "$PROBE_PID"
else
    note "only one output; skipping the two-view slicing proof"
    if [ "$SLICE_ONLY" = 1 ]; then
        record FAIL "slice-only requires two adjacent outputs"
    fi
fi
if [ "$SLICE_ONLY" = 1 ]; then
    summary_and_exit 0
fi

# ---------------------------------------------------------------------------
# 3b. ACTIVATION PHASE — the normally activated service, no topology injected.
#     The private bus already knows the .service file (written into the private
#     XDG_DATA_HOME before dbus-run-session started). Nothing starts the
#     service here: the wallpaper client's SetTopology() is what both activates
#     it and gives it the real output union. The service's reported World
#     extent must equal the nested compositor's outputs.
# ---------------------------------------------------------------------------
phase "activation phase: bus-activated WorldService, no --topology, no env"

# Make sure no service owns the name going into the phase.
if bus_has_owner org.nachotek.GalacticChaos.WorldService; then
    stale_pid=$(bus_owner_pid org.nachotek.GalacticChaos.WorldService)
    [ -n "$stale_pid" ] && kill -KILL "$stale_pid" 2>/dev/null
    sleep 0.5
fi

SVC_FILE="$XDG_DATA_HOME/dbus-1/services/org.nachotek.GalacticChaos.WorldService.service"
if grep -q '^Exec=.*galactic-chaos-worldservice$' "$SVC_FILE" 2>/dev/null \
        && ! grep -q '^Exec=.*--' "$SVC_FILE"; then
    record PASS "activation: private bus has the normal .service file (Exec has no arguments)"
    note "  $(grep '^Exec=' "$SVC_FILE")"
else
    record FAIL "activation: the private .service file is missing or has arguments"
fi

start_group dbus-monitor-activation timeout 120s dbus-monitor --session \
    "type='method_call',interface='org.nachotek.GalacticChaos.World1'"
MON_ACT_PID=$LAST_PID
sleep 0.5

if start_plasmashell plasmashell-activation; then
    record PASS "activation phase: nested plasmashell started with no service running"
else
    record FAIL "activation phase: nested plasmashell failed to start"
fi
if select_wallpaper activation-select; then
    record PASS "activation phase: wallpaper selected; its client must trigger activation"
else
    record FAIL "activation phase: wallpaper selection failed"
fi

if wait_for_owner org.nachotek.GalacticChaos.WorldService 120; then
    activated_pid=$(bus_owner_pid org.nachotek.GalacticChaos.WorldService)
    record PASS "activation: the wallpaper's client activated the service (pid ${activated_pid:-?}) with no topology injection"
else
    record FAIL "activation: no WorldService owner appeared (wallpaper did not activate it)"
fi

if wait_for_snapshot dbus-monitor-activation 80; then
    record PASS "activation phase: wallpaper root fetched a Snapshot from the activated service"
else
    record FAIL "activation phase: no Snapshot() from the wallpaper root"
fi

sleep 1
timeout 30s python3 "$HARNESS/activation-views.py" > "$EV/activation-views.txt" 2>&1
if [ -s "$EV/activation-views.txt" ]; then
    note "activation views:"
    sed -n '1,20p' "$EV/activation-views.txt" | while read -r line; do note "  $line"; done
    act_configured=$(sed -n 's/^CONFIGURED //p' "$EV/activation-views.txt")
    act_count=$(sed -n 's/^COUNT //p' "$EV/activation-views.txt")
    act_bounds=$(sed -n 's/^BOUNDS //p' "$EV/activation-views.txt")
    if [ "${act_configured:-0}" = 1 ]; then
        record PASS "activation: service reports a topology configured by the client"
    else
        record FAIL "activation: service still has no configured topology"
    fi
    if [ "${act_count:-0}" = "$SCREEN_COUNT" ]; then
        record PASS "activation: service views match the nested output count ($act_count)"
    else
        record FAIL "activation: service views ($act_count) != nested outputs ($SCREEN_COUNT)"
    fi
    expected_bounds=$(awk '
        { if (NR == 1 || $5 < minx) minx = $5; if (NR == 1 || $6 < miny) miny = $6
          if ($5 + $2 > maxx) maxx = $5 + $2; if ($6 + $3 > maxy) maxy = $6 + $3 }
        END { printf "%.0f %.0f %.0f %.0f", minx, miny, maxx, maxy }' "$EV/views.txt")
    note "  activation World bounds: ${act_bounds:-none}; nested-output union: $expected_bounds"
    if [ "${act_bounds:-}" = "$expected_bounds" ]; then
        record PASS "activation: World bounds equal the union of the nested outputs ($act_bounds)"
    else
        record FAIL "activation: World bounds '${act_bounds:-}' != nested-output union '$expected_bounds'"
    fi
else
    record FAIL "activation: could not read the activated service's Snapshot"
fi

check_topology_log "activation phase" plasmashell-activation

stop_group "$MON_ACT_PID"
stop_plasmashell
if [ -n "${activated_pid:-}" ]; then
    kill -TERM "$activated_pid" 2>/dev/null
    sleep 0.3
    kill -KILL "$activated_pid" 2>/dev/null
fi
sleep 0.5

# ---------------------------------------------------------------------------
# 4. REAL PHASE — package recognition, real service, topology, speed.
# ---------------------------------------------------------------------------
phase "real phase: authoritative topology + speed"

kpackagetool6 --type=Plasma/Wallpaper --list > "$EV/kpackagetool-list.log" 2>&1
if grep -q 'org.nachotek.galactic-chaos' "$EV/kpackagetool-list.log"; then
    record PASS "kpackagetool6 --type=Plasma/Wallpaper --list recognises the package (isolated data dir)"
else
    record FAIL "kpackagetool6 --list does not list the package"
fi

export QT_LOGGING_RULES='galacticchaos.pacing.paint.debug=true;galacticchaos.pacing.world.debug=true;galacticchaos.pacing.publication.debug=true;galacticchaos.pacing.advance.debug=true'
start_capture_world() { # start_capture_world <log> <seed>
    start_group "$1" timeout 600s env GALACTIC_CHAOS_CAPTURE=1 "$STAGE/bin/galactic-chaos-worldservice" \
        --topology "$TOPO" --seed "$2" --speed 1
    SVC_PID=$LAST_PID
    wait_for_owner org.nachotek.GalacticChaos.WorldService 80
}
if start_capture_world worldservice 24301; then
    record PASS "real WorldService owns org.nachotek.GalacticChaos.WorldService on the private bus"
else
    record FAIL "real WorldService did not register (see worldservice.log)"
fi

svc_prop() { # svc_prop <property>
    gdbus call --session --dest org.nachotek.GalacticChaos.WorldService \
        --object-path /org/nachotek/GalacticChaos/World \
        --method org.freedesktop.DBus.Properties.Get \
        org.nachotek.GalacticChaos.World1 "$1" 2>/dev/null \
        | sed -n 's/.*<\(.*\)>.*/\1/p' | awk '{print $NF}'
}

svc_set_speed() { # svc_set_speed <multiplier>
    gdbus call --session --dest org.nachotek.GalacticChaos.WorldService \
        --object-path /org/nachotek/GalacticChaos/World \
        --method org.nachotek.GalacticChaos.World1.SetSpeed "$1" >/dev/null 2>&1
}

start_group dbus-monitor timeout 600s dbus-monitor --session \
    "type='method_call',interface='org.nachotek.GalacticChaos.World1'"
MON_PID=$LAST_PID
sleep 0.5

if start_plasmashell plasmashell; then
    record PASS "nested plasmashell started on the private bus"
else
    record FAIL "nested plasmashell did not start (see plasmashell.log)"
    summary_and_exit 1
fi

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

if select_wallpaper select; then
    record PASS "Plasma reports org.nachotek.galactic-chaos as the selected wallpaper"
else
    record FAIL "Plasma did not select org.nachotek.galactic-chaos"
fi

if wait_for_snapshot dbus-monitor 120; then
    sender=$(grep -m1 'member=Snapshot' "$EV/dbus-monitor.log" | sed -n 's/.*sender=\([^ ]*\).*/\1/p')
    record PASS "wallpaper root issued Snapshot() from the nested plasmashell (sender $sender): package instantiated and QML module imported"
else
    record FAIL "no Snapshot() call from the wallpaper root: package/QML module did not run"
fi

if qml_import_errors "$EV/plasmashell.log" > "$EV/qml-import-errors.log"; then
    record FAIL "plasmashell log contains QML/module errors (see plasmashell.log)"
else
    record PASS "no QML/module errors in the plasmashell log"
fi

check_topology_log "real phase" plasmashell

sleep 2
grab_containments containment

# Diagnostic + proof: the two real containment images must be disjoint slices
# in World space. Comparing pixels at the same local coordinate is misleading
# (two different objects can sit at the same local position in different
# views), so map every bright pixel back to World coordinates and intersect
# there. A correct pair of half-open views overlaps only in deliberate seam
# glow.
if [ "$SCREEN_COUNT" -ge 2 ] && command -v python3 >/dev/null 2>&1; then
    first=$(sed -n 1p "$EV/views.txt" | awk '{print $1}')
    second=$(sed -n 2p "$EV/views.txt" | awk '{print $1}')
    first_x=$(sed -n 1p "$EV/views.txt" | awk '{print $5}')
    second_x=$(sed -n 2p "$EV/views.txt" | awk '{print $5}')
    if [ -s "$EV/containment-$first.png" ] && [ -s "$EV/containment-$second.png" ]; then
        note "same-local-image overlap (diagnostic only): $(python3 "$HARNESS/image-overlap.py" \
            "$EV/containment-$first.png" "$EV/containment-$second.png")"
        world_overlap=$(python3 "$HARNESS/image-world-overlap.py" \
            "$EV/containment-$first.png" "$EV/containment-$second.png" \
            --shift-x "$((second_x - first_x))")
        note "world-space content overlap ($first vs $second): $world_overlap"
        world_pct=$(printf '%s\n' "$world_overlap" | sed -n 's/.*overlap=\([0-9.]*\)%.*/\1/p')
        if awk -v p="${world_pct:-100}" 'BEGIN { exit !(p < 5.0) }'; then
            record PASS "real phase: the two containment images occupy disjoint World regions (${world_pct}% overlap)"
        else
            record FAIL "real phase: containment images overlap in World space (${world_pct}%)"
        fi
    fi
fi

# ---------------------------------------------------------------------------
# 4a. Visible motion — correlate displacement of captured World objects.
# ---------------------------------------------------------------------------
phase "visible motion: the shipped wallpaper moves"

topo_names=$(grep -o "TOPOLOGY root screen='[^']*'" "$EV/plasmashell.log"     | sed -n "s/.*screen='\([^']*\)'.*/\1/p" | sort -u)
if [ -n "$topo_names" ] && [ "$topo_names" = "$qt_names" ]; then
    record PASS "screen names: TOPOLOGY journal names equal the Qt probe names ($(echo "$topo_names" | tr '\n' ' '))"
else
    record FAIL "screen names: TOPOLOGY journal names [${topo_names:-none}] != Qt probe names [$qt_names]"
fi

motion_args=()
if [ "$FREEZE_MOTION" = 1 ]; then
    motion_args+=(--freeze)
fi
if python3 "$HARNESS/capture-motion.py" --topology "$TOPO" --evidence "$EV"         --speed "$MOTION_SPEED" --seconds "$MOTION_SECONDS" "${motion_args[@]}"         > "$EV/motion-capture.log" 2>&1; then
    cat "$EV/motion-capture.log"
    record PASS "visible motion: captured each View with matching paint and World render ticks"
    while read -r name _rest; do
        before="$EV/motion-before-$name.png"
        after="$EV/motion-after-$name.png"
        args=(--label "$name" --state-a "$EV/motion-before.json" --state-b "$EV/motion-after.json")
        if python3 "$HARNESS/check-motion.py" "$before" "$after" "${args[@]}"                 > "$EV/motion-$name.log" 2>&1; then
            record PASS "visible motion ($name): $(tail -1 "$EV/motion-$name.log" | sed 's/^PASS: //')"
        else
            record FAIL "visible motion ($name): no measured World displacement (see motion-$name.log)"
        fi
        if python3 "$HARNESS/check-motion.py" "$before" "$before" "${args[@]}"                 > "$EV/motion-identical-$name.log" 2>&1; then
            record FAIL "visible motion ($name): identical-frame control accepted"
        elif grep -q '^FAIL: identical luminance frames' "$EV/motion-identical-$name.log"; then
            record PASS "visible motion ($name): identical-frame control rejected"
        else
            record FAIL "visible motion ($name): identical-frame control did not run successfully"
        fi
    done < "$EV/views.txt"
else
    record FAIL "visible motion: timed render capture failed (see motion-capture.log)"
    cat "$EV/motion-capture.log"
fi

# ---------------------------------------------------------------------------
# 4b. Find an approaching body in the live seeded World and bracket both
# captures with the same service render tick before checking the seam pixels.
# ---------------------------------------------------------------------------
if [ "$SCREEN_COUNT" -ne 2 ]; then
    record_skip "real seam crossing needs two outputs (got $SCREEN_COUNT)"
else
    phase "real seam crossing: a simulated body spans both views"
    seam_args=()
    seam_ready=1
    if [ "$(cat "$EV/views.txt")" = "$(printf 'Virtual-0 1920 1080 1 0 0\nVirtual-1 1920 1080 1 1920 0')" ]; then
        # Survey seed 107 has dense core 16 at (1920.013, 858.254) on Tick 450.
        # Use a fresh service so motion and pace keep their stock seed 24301.
        stop_group "$SVC_PID"
        start_capture_world worldservice-seam 107 || seam_ready=0
        seam_args=(--reference-tick 450)
    fi
    seam_status=1
    if [ "$seam_ready" = 1 ]; then
        timeout 80s python3 "$HARNESS/real-seam-crossing.py" \
            --layout "$EV/probe-layout.json" --evidence "$EV" "${seam_args[@]}" > "$EV/real-seam.log" 2>&1
        seam_status=$?
    else
        echo "Seam fixture WorldService did not register" > "$EV/real-seam.log"
    fi
    cat "$EV/real-seam.log"
    case "$seam_status" in
        0) record PASS "real seam crossing: same-tick containments align at the body (see real-seam-pixels.log)" ;;
        2) record_skip "real seam crossing: no qualifying live body reached the seam in the bounded search (#43)" ;;
        *) record FAIL "real seam crossing: same-tick pixel proof failed (see real-seam.log)" ;;
    esac
    if [ "${#seam_args[@]}" -gt 0 ]; then
        stop_group "$SVC_PID"
        mv "$EV/worldservice.log" "$EV/worldservice-motion.log"
        start_capture_world worldservice 24301 || record FAIL "pace WorldService did not register"
    fi
fi

# ---------------------------------------------------------------------------
# 5. #22 — persisted speed applied once at shell startup, single writer.
# ---------------------------------------------------------------------------
speed_before=$(svc_prop speed)
note "service speed before restart: ${speed_before:-?}x"

# Write the persisted config through Plasma's own scripting API (private
# XDG_CONFIG_HOME only), then restart the nested shell. A fresh shell must
# read configuration.Speed and apply it to the service exactly once.
shell_eval 'desktops().forEach(function(d){ d.currentConfigGroup = ["Wallpaper", "org.nachotek.galactic-chaos", "General"]; d.writeConfig("Speed", 4); }); print("wrote-speed")' > "$EV/write-config.log" 2>&1
note "config write: $(cat "$EV/write-config.log")"
sleep 0.5
stop_plasmashell
sleep 1
if start_plasmashell plasmashell-restart; then
    record PASS "nested plasmashell restarted for the startup-speed check"
else
    record FAIL "nested plasmashell failed to restart"
fi
select_wallpaper select-restart >/dev/null 2>&1 || true

startup_speed=""
for _ in $(seq 1 60); do
    startup_speed=$(svc_prop speed)
    awk -v s="${startup_speed:-0}" 'BEGIN { exit !(s > 3.5 && s < 4.5) }' && break
    sleep 0.25
done
if awk -v s="${startup_speed:-0}" 'BEGIN { exit !(s > 3.5 && s < 4.5) }'; then
    record PASS "#22 startup: persisted config speed (4x) reached the service without opening settings"
else
    record FAIL "#22 startup: persisted speed not applied on shell start (service ${startup_speed:-?}x)"
fi

applied_lines=$(grep -c "TOPOLOGY startup speed=4" "$EV/plasmashell-restart.log" 2>/dev/null || true)
other_writer=$(grep -c "another containment is the writer" "$EV/plasmashell-restart.log" 2>/dev/null || true)
if [ "${applied_lines:-0}" = 1 ]; then
    record PASS "#22 single writer: exactly one containment applied the startup speed ($applied_lines applied, ${other_writer:-0} deferred)"
else
    record FAIL "#22 single writer: expected exactly one startup-speed application, got ${applied_lines:-0} (deferred ${other_writer:-0})"
fi

check_topology_log "restart phase" plasmashell-restart

# ---------------------------------------------------------------------------
# 6. Speed: real settings page 4x -> 20x plus fixed two 12 s equal windows per
#    speed, classified by the same shared analyzer/criteria as
#    runtime/measure-plasma-pace.sh. The nested service is the dense reference
#    workload (--density default 1200, survey); the classifier requires real
#    4x/20x readback, coherent public diagnostics, saturation of the simulation
#    thread (measured from advanceTo thread CPU/step cost, not aggregate
#    process CPU), bounded live progress, several publication commits per
#    window with bounded intercommit gaps, and >=75% publication tracking.
#    Sparse scaling stays in the pace matrix and worldservice-speed.
# ---------------------------------------------------------------------------
PACE_DIR="$EV/pace"
PACE_WINDOW_SECONDS=12
# Readiness timeout is deliberately beyond the 5 s intercommit gap bound; an
# incomplete same-speed publication bracket fails closed.
PACE_BRACKET_TIMEOUT=12
wait_for_speed_commit() { # <log> <speed> <fresh|after> <since_ns> [timeout_s]
    python3 - "$@" <<'PY'
import sys, time
from pathlib import Path
path = Path(sys.argv[1])
speed = float(sys.argv[2])
mode = sys.argv[3]
since = int(sys.argv[4])
timeout = float(sys.argv[5]) if len(sys.argv) > 5 else 12.0
prefix = "galacticchaos.pacing.publication: "
deadline = time.monotonic() + timeout
while True:
    if path.exists():
        try:
            lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        except OSError:
            lines = []
        for raw in lines:
            if not raw.startswith(prefix):
                continue
            parts = raw[len(prefix):].split()
            if len(parts) != 6:
                continue
            try:
                mono = int(parts[0])
                row_speed = float(parts[5])
            except ValueError:
                continue
            if abs(row_speed - speed) > 0.05:
                continue
            if (mode == "after" and mono > since) or (
                mode == "fresh" and mono >= since
            ):
                print(mono)
                raise SystemExit(0)
    if time.monotonic() >= deadline:
        print(
            f"timed out waiting for {speed:g}x publication commit "
            f"({mode}) at {since} ns",
            file=sys.stderr,
        )
        raise SystemExit(1)
    time.sleep(0.05)
PY
}
mkdir -p "$PACE_DIR"
PACE_COMMIT=${GC_VERIFICATION_HEAD:-$(git -C "$REPO" rev-parse HEAD 2>/dev/null || echo unknown)}
printf '{"case":"nested-%s","workload":"dense","outputs":%s,"density":1200,"seed":24301,"window_seconds":12,"windows":2,"warmup":2,"settle":0,"monotonic_clock":"CLOCK_MONOTONIC","commit":"%s","branch":"nested"}\n' \
    "$SCREEN_COUNT" "$SCREEN_COUNT" "$PACE_COMMIT" > "$PACE_DIR/meta.json"
ln -sfn ../worldservice.log "$PACE_DIR/service.log"

# Warm up at the persisted 4x rate before the first measurement window.
sleep 2
SVC_PACE_PID=$(bus_owner_pid org.nachotek.GalacticChaos.WorldService || true)
PACE_MON_PID=""
if [ -n "$SVC_PACE_PID" ]; then
    start_group pace-monitor python3 "$HARNESS/plasma-pace-monitor.py" \
        --output "$PACE_DIR/monitor.jsonl" --pid "$SVC_PACE_PID" --interval 0.1
    PACE_MON_PID=$LAST_PID
fi
pace_monitor_ready=0
for _ in $(seq 1 120); do
    # CPU sampling may start while the first public property call is still
    # queued behind a dense advance. Wait for a successful reply as well.
    if grep -q '"kind": "props".*"worldTick":' "$PACE_DIR/monitor.jsonl" 2>/dev/null; then
        pace_monitor_ready=1
        break
    fi
    sleep 0.1
done
pace_publication_ok=1
if [ "$pace_monitor_ready" = 1 ]; then
    sleep 0.4
    printf 'label\tspeed\tstart_mono_ns\tend_mono_ns\tstart_wall_ms\tend_wall_ms\n' > "$PACE_DIR/windows.tsv"
    stamp_pace() {
        python3 -c 'import time; print(time.clock_gettime_ns(time.CLOCK_MONOTONIC), time.time_ns() // 1000000)'
    }
    record_pace_window() {
        local label="$1" speed="$2" s_mono s_wall e_mono e_wall
        read -r s_mono s_wall < <(stamp_pace)
        sleep "$PACE_WINDOW_SECONDS"
        read -r e_mono e_wall < <(stamp_pace)
        printf '%s\t%s\t%s\t%s\t%s\t%s\n' \
            "$label" "$speed" "$s_mono" "$e_mono" "$s_wall" "$e_wall" >> "$PACE_DIR/windows.tsv"
    }
    read -r bracket_start_ns _ < <(stamp_pace)
    if wait_for_speed_commit "$PACE_DIR/service.log" 4 fresh \
            "$bracket_start_ns" "$PACE_BRACKET_TIMEOUT"; then
        record_pace_window "4x-w1" 4
        record_pace_window "4x-w2" 4
        read -r bracket_end_ns _ < <(stamp_pace)
        if ! wait_for_speed_commit "$PACE_DIR/service.log" 4 after \
                "$bracket_end_ns" "$PACE_BRACKET_TIMEOUT"; then
            record FAIL "pace 4x publication tail bracket missing after windows (bounded readiness)"
            pace_publication_ok=0
        fi
    else
        record FAIL "pace 4x publication bracket missing before windows (bounded readiness)"
        pace_publication_ok=0
    fi
fi
note "service speed before settings: ${startup_speed:-?}x"

timeout 60s "$QMLTESTRUNNER" -input "$PROBE_DIR/settings-probe.qml" \
    -platform wayland > "$EV/settings-probe.log" 2>&1
if grep -q '^Totals: .*0 failed' "$EV/settings-probe.log"; then
    record PASS "settings page (configGeneral.qml) drives SetSpeed on the live service"
else
    record FAIL "settings probe failed (see settings-probe.log)"
fi
ln -sfn ../settings-probe.log "$PACE_DIR/settings-probe.log"

speed_after=$(svc_prop speed)
if [ "$pace_monitor_ready" = 1 ]; then
    sleep 0.5
    read -r bracket_start_ns _ < <(stamp_pace)
    if wait_for_speed_commit "$PACE_DIR/service.log" 20 fresh \
            "$bracket_start_ns" "$PACE_BRACKET_TIMEOUT"; then
        record_pace_window "20x-w1" 20
        record_pace_window "20x-w2" 20
        read -r bracket_end_ns _ < <(stamp_pace)
        if ! wait_for_speed_commit "$PACE_DIR/service.log" 20 after \
                "$bracket_end_ns" "$PACE_BRACKET_TIMEOUT"; then
            record FAIL "pace 20x publication tail bracket missing after windows (bounded readiness)"
            pace_publication_ok=0
        fi
    else
        record FAIL "pace 20x publication bracket missing before windows (bounded readiness)"
        pace_publication_ok=0
    fi
fi
note "service speed after settings: ${speed_after:-?}x"

if awk -v a="${startup_speed:-0}" -v b="${speed_after:-0}" \
        'BEGIN { exit !(a > 3.95 && a < 4.05 && b > 19.95 && b < 20.05) }'; then
    record PASS "service readback: persisted 4x then real settings-page 20x (${startup_speed}x -> ${speed_after}x)"
else
    record FAIL "service readback did not report 4x then 20x (got '${startup_speed:-}' -> '${speed_after:-}')"
fi

pace_rc=1
if [ "$pace_monitor_ready" = 1 ] && [ -s "$PACE_DIR/monitor.jsonl" ] \
        && [ -s "$PACE_DIR/windows.tsv" ] && [ -s "$PACE_DIR/service.log" ]; then
    python3 "$HARNESS/analyze-plasma-pace.py" "$PACE_DIR" \
        --wait-for-bracket 15 \
        --json-out "$PACE_DIR/analysis.json" \
        --text-out "$PACE_DIR/analysis.txt" > "$PACE_DIR/analysis.stdout" 2>&1
    pace_rc=$?
fi
if [ "$pace_publication_ok" != 1 ]; then
    pace_rc=1
fi
if [ -n "$PACE_MON_PID" ]; then
    stop_group "$PACE_MON_PID"
    PACE_MON_PID=""
fi

world_before=NA
world_after=NA
pub_before=NA
pub_after=NA
sim_before=NA
sim_after=NA
step_before=NA
step_after=NA
cap_before=NA
cap_after=NA
discard_before=NA
discard_after=NA
if [ -f "$PACE_DIR/analysis.json" ]; then
    eval "$(python3 - "$PACE_DIR/analysis.json" <<'PY'
import json, shlex, sys
try:
    data = json.load(open(sys.argv[1], encoding="utf-8"))
except Exception:
    data = {}
summary = data.get("summary_by_speed", {})

def value(speed, key):
    item = summary.get(speed, {})
    val = item.get(key)
    return "NA" if val is None else str(val)

pairs = {
    "world_before": value("4.0", "actual_pace_mean"),
    "world_after": value("20.0", "actual_pace_mean"),
    "pub_before": value("4.0", "published_pace_mean"),
    "pub_after": value("20.0", "published_pace_mean"),
    "sim_before": value("4.0", "sim_thread_cores_mean"),
    "sim_after": value("20.0", "sim_thread_cores_mean"),
    "step_before": value("4.0", "cpu_us_per_step_aggregate"),
    "step_after": value("20.0", "cpu_us_per_step_aggregate"),
    "cap_before": value("4.0", "capacity_pace_aggregate"),
    "cap_after": value("20.0", "capacity_pace_aggregate"),
    "discard_before": value("4.0", "discarded_sim_s_total"),
    "discard_after": value("20.0", "discarded_sim_s_total"),
}
for name, val in pairs.items():
    print(f"{name}={shlex.quote(val)}")
PY
)"
fi
printf 'speed_before=%s\nspeed_after=%s\nworld_pace_before=%s\nworld_pace_after=%s\npublished_pace_before=%s\npublished_pace_after=%s\nsim_thread_cores_before=%s\nsim_thread_cores_after=%s\nstep_cpu_us_before=%s\nstep_cpu_us_after=%s\ncapacity_before=%s\ncapacity_after=%s\ndiscarded_sim_s_before=%s\ndiscarded_sim_s_after=%s\n' \
    "${startup_speed:-?}" "${speed_after:-?}" "$world_before" "$world_after" \
    "$pub_before" "$pub_after" "$sim_before" "$sim_after" \
    "$step_before" "$step_after" "$cap_before" "$cap_after" \
    "$discard_before" "$discard_after" > "$EV/pace.txt"
note "live World pace ${world_before} -> ${world_after}, published ${pub_before} -> ${pub_after} sim-s per wall-s; simulation-thread cores ${sim_before} -> ${sim_after}, step CPU ${step_before} -> ${step_after} us, capacity ${cap_before} -> ${cap_after} sim-s per wall-s"

if [ "$pace_rc" = 0 ]; then
    record PASS "simulation pace matches matrix classifier (live World ${world_before} -> ${world_after}, published ${pub_before} -> ${pub_after}; simulated cores ${sim_before} -> ${sim_after}; capacity ${cap_before} -> ${cap_after}; see pace/analysis.txt)"
else
    pace_detail=$(python3 - "$PACE_DIR/analysis.json" <<'PY' 2>/dev/null || true
import json, sys
try:
    data = json.load(open(sys.argv[1], encoding="utf-8"))
except Exception:
    data = {}
failed = [c.get("name", "?") for c in data.get("criteria", []) if not c.get("ok")]
if data.get("error"):
    print(data["error"])
elif failed:
    print("failed: " + "; ".join(failed))
PY
)
    [ -n "$pace_detail" ] || pace_detail="see pace/analysis.txt"
    record FAIL "simulation pace classification failed (shared matrix classifier): ${pace_detail}"
    if [ -f "$PACE_DIR/analysis.txt" ]; then tail -20 "$PACE_DIR/analysis.txt"; fi
fi

# The copy in XDG_DATA_HOME is disposable. Start a fresh shell to avoid
# reusing compiled QML or a cached plugin from the successful import.
if [ "$CHECK_MISSING_MODULE" = 1 ]; then
    phase "negative control: bundled QML module removed"
    stop_group "$MON_PID"
    stop_plasmashell
    mv "$PKG_DIR/contents/ui/imports/galacticchaos" "$NEST/removed-module" || summary_and_exit 1
    rm -rf "$XDG_CACHE_HOME"
    timeout 30s "$QMLTESTRUNNER" -input "$PROBE_DIR/installed-import-probe.qml" \
        -platform offscreen > "$EV/missing-module-import.log" 2>&1
    import_status=$?
    start_group missing-module-dbus timeout 45s dbus-monitor --session \
        "type='method_call',interface='org.nachotek.GalacticChaos.World1'"
    MON_PID=$LAST_PID
    sleep 0.5
    if start_plasmashell plasmashell-missing-module && select_wallpaper select-missing-module; then
        if wait_for_snapshot missing-module-dbus 20; then
            record FAIL "missing-module control: wallpaper still issued Snapshot()"
        elif qml_import_errors "$EV/plasmashell-missing-module.log" > "$EV/missing-module-errors.log" \
                && [ "$import_status" -ne 0 ] \
                && qml_import_errors "$EV/missing-module-import.log" > "$EV/missing-module-probe-errors.log"; then
            record PASS "missing-module control: staged import rejected with QML errors and no wallpaper Snapshot()"
        else
            record FAIL "missing-module control: module rejection was not observed in both QML logs"
        fi
    else
        record FAIL "missing-module control: could not start the shell and select the wallpaper"
    fi
fi

# Explicit teardown (the EXIT trap repeats it idempotently).
stop_group "$MON_PID"
stop_plasmashell
stop_group "$SVC_PID"

if [ "${#FAILED[@]}" -eq 0 ]; then
    summary_and_exit 0
fi
summary_and_exit 1
