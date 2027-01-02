#!/usr/bin/env bash
# Run against a built tree and save evidence from a disposable Plasma session.
set -euo pipefail

repo=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck source=runtime/private-session.sh
source "$repo/runtime/private-session.sh"
build=$(realpath "${1:?usage: installed-plasma-smoke.sh BUILD EVIDENCE}")
mkdir -p "${2:?supply an evidence directory}"
evidence=$(realpath "$2")
service=org.nachotek.GalacticChaos.WorldService
interface=org.nachotek.GalacticChaos.World1
world_path=/org/nachotek/GalacticChaos/World

SMOKE_ROOT_OWNED=0
if [[ -z ${GC_SMOKE_ROOT:-} ]]; then
    SMOKE_ROOT_OWNED=1
    if ! GC_SMOKE_ROOT=$(mktemp -d); then
        echo "installed-plasma-smoke.sh: could not create private root" >&2
        exit 1
    fi
    if [[ -z $GC_SMOKE_ROOT || $GC_SMOKE_ROOT == / || $GC_SMOKE_ROOT != /* ]]; then
        echo "installed-plasma-smoke.sh: invalid private root: '$GC_SMOKE_ROOT'" >&2
        exit 1
    fi
    export GC_SMOKE_ROOT
    if ! gc_prepare_private_dirs "$GC_SMOKE_ROOT" "$GC_SMOKE_ROOT/data" \
            "$GC_SMOKE_ROOT/data/dbus-1/services" "$GC_SMOKE_ROOT/probes" \
            "$GC_SMOKE_ROOT/run" "$GC_SMOKE_ROOT/config" \
            "$GC_SMOKE_ROOT/cache" "$GC_SMOKE_ROOT/state" "$GC_SMOKE_ROOT/home"; then
        rm -rf -- "$GC_SMOKE_ROOT" 2>/dev/null || true
        echo "installed-plasma-smoke.sh: could not prepare private directories under $GC_SMOKE_ROOT" >&2
        exit 1
    fi
    export XDG_DATA_HOME="$GC_SMOKE_ROOT/data"
    export HOME="$GC_SMOKE_ROOT/home"
    export XDG_RUNTIME_DIR="$GC_SMOKE_ROOT/run"
    export XDG_CONFIG_HOME="$GC_SMOKE_ROOT/config"
    export XDG_CACHE_HOME="$GC_SMOKE_ROOT/cache"
    export XDG_STATE_HOME="$GC_SMOKE_ROOT/state"
    export XDG_CONFIG_DIRS=/etc/xdg XDG_DATA_DIRS=/usr/local/share:/usr/share
    unset DISPLAY DBUS_SESSION_BUS_ADDRESS DBUS_STARTER_ADDRESS \
        DBUS_STARTER_BUS_TYPE QML_IMPORT_PATH QML2_IMPORT_PATH QT_QUICK_BACKEND
    export WAYLAND_DISPLAY=gc-installed-smoke QT_QPA_PLATFORM=wayland
    export KDE_FULL_SESSION=true XDG_CURRENT_DESKTOP=KDE XDG_SESSION_TYPE=wayland
    ACTIVE_SESSION_PID=""
    SESSION_ID=""
    SESSION_ID_FILE="$GC_SMOKE_ROOT/session-id"
    export GC_SMOKE_SESSION_ID_FILE="$SESSION_ID_FILE"

    cleanup_smoke_root() {
        local rc=$?
        trap - EXIT INT TERM
        if [[ $SMOKE_ROOT_OWNED == 1 ]]; then
            local active_pid="${ACTIVE_SESSION_PID:-}"
            local session_id="${SESSION_ID:-}"
            if [[ -z $session_id && -n ${SESSION_ID_FILE:-} \
                    && -s $SESSION_ID_FILE ]]; then
                session_id=$(< "$SESSION_ID_FILE") || session_id=""
            fi
            if [[ -z $session_id ]]; then
                gc_write_private_teardown "$evidence/teardown.txt" \
                    "$GC_SMOKE_ROOT" "" preserved \
                    "private session id unavailable" || true
                echo "teardown failed; private root preserved: $GC_SMOKE_ROOT" >&2
                [[ $rc -eq 0 ]] && rc=1
            elif ! gc_remove_private_root "$GC_SMOKE_ROOT/run" \
                    "$GC_SMOKE_ROOT" "$evidence/teardown.txt" 3 \
                    "$session_id" "$GC_SMOKE_ROOT/run/$WAYLAND_DISPLAY"; then
                echo "teardown failed; private root preserved: $GC_SMOKE_ROOT" >&2
                [[ $rc -eq 0 ]] && rc=1
            fi
            if [[ -n $active_pid ]]; then
                wait "$active_pid" 2>/dev/null || true
                ACTIVE_SESSION_PID=""
            fi
            SESSION_ID=""
        fi
        exit "$rc"
    }
    trap cleanup_smoke_root EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM

    cmake --install "$build" --prefix "$GC_SMOKE_ROOT/stage" >"$evidence/install.log"
    ln -s "$GC_SMOKE_ROOT/stage/share/plasma" "$XDG_DATA_HOME/plasma"
    ln -s "$XDG_DATA_HOME/plasma/wallpapers/org.nachotek.galactic-chaos" "$GC_SMOKE_ROOT/package"
    cp "$repo/runtime/installed-live-probe.qml" "$repo/runtime/installed-import-probe.qml" "$GC_SMOKE_ROOT/probes/"
    cat >"$XDG_DATA_HOME/dbus-1/services/$service.service" <<SERVICE
[D-BUS Service]
Name=$service
Exec=$GC_SMOKE_ROOT/stage/bin/galactic-chaos-worldservice
SERVICE
    cp /usr/share/dbus-1/services/org.kde.ActivityManager.service \
        "$XDG_DATA_HOME/dbus-1/services/"
    cat >"$GC_SMOKE_ROOT/bus.conf" <<BUS
<busconfig>
  <type>session</type>
  <listen>unix:tmpdir=$GC_SMOKE_ROOT</listen>
  <servicedir>$XDG_DATA_HOME/dbus-1/services</servicedir>
  <policy context="default">
    <allow send_destination="*"/>
    <allow receive_sender="*"/>
    <allow own="*"/>
  </policy>
</busconfig>
BUS
    if ! parent_session=$(gc_session_id_of "$$"); then
        echo "installed-plasma-smoke.sh: cannot read current session id" >&2
        exit 1
    fi
    status=0
    setsid --wait env GC_PARENT_SESSION_ID="$parent_session" bash -c '
        line=$(< "/proc/$$/stat") || exit 1
        rest=${line##*) }
        read -r _ _ _ session _ <<< "$rest"
        [[ $session == "$$" ]] || exit 1
        [[ $session != "${GC_PARENT_SESSION_ID:-}" ]] || exit 1
        printf "%s\n" "$$" > "$1" || exit 1
        shift
        exec "$@"
    ' bash "$SESSION_ID_FILE" dbus-run-session --config-file="$GC_SMOKE_ROOT/bus.conf" -- \
        bash "$0" "$build" "$evidence" &
    SESSION_PID=$!
    ACTIVE_SESSION_PID=$SESSION_PID
    for _ in {1..100}; do
        [[ -s $SESSION_ID_FILE ]] && break
        sleep .01
    done
    if [[ -s $SESSION_ID_FILE ]]; then
        SESSION_ID=$(< "$SESSION_ID_FILE")
    else
        echo "installed-plasma-smoke.sh: private session leader was not recorded" >&2
    fi
    wait "$SESSION_PID" || status=$?
    exit "$status"
fi

export XDG_RUNTIME_DIR="$GC_SMOKE_ROOT/run" XDG_CONFIG_HOME="$GC_SMOKE_ROOT/config"
export XDG_CACHE_HOME="$GC_SMOKE_ROOT/cache" HOME="$GC_SMOKE_ROOT/home"
export XDG_STATE_HOME="$GC_SMOKE_ROOT/state"
export XDG_CONFIG_DIRS=/etc/xdg XDG_DATA_DIRS=/usr/local/share:/usr/share
export WAYLAND_DISPLAY=gc-installed-smoke QT_QPA_PLATFORM=wayland QT_FORCE_STDERR_LOGGING=1
export KDE_FULL_SESSION=true XDG_CURRENT_DESKTOP=KDE XDG_SESSION_TYPE=wayland
unset DISPLAY DBUS_STARTER_ADDRESS DBUS_STARTER_BUS_TYPE \
    QML_IMPORT_PATH QML2_IMPORT_PATH QT_QUICK_BACKEND GALACTIC_CHAOS_TOPOLOGY \
    GALACTIC_CHAOS_TOPOLOGY_JSON GALACTIC_CHAOS_SPEED GALACTIC_CHAOS_SEED \
    GALACTIC_CHAOS_WORLD_CONFIG
gc_prepare_private_dirs "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME" \
    "$XDG_CACHE_HOME" "$XDG_STATE_HOME" "$HOME"
ulimit -c 0

bus_call() {
    gdbus call --session --timeout 5 --dest org.freedesktop.DBus \
        --object-path /org/freedesktop/DBus --method "org.freedesktop.DBus.$1" "${@:2}"
}

shell_call() {
    gdbus call --session --timeout 10 --dest org.kde.plasmashell \
        --object-path /PlasmaShell --method "org.kde.PlasmaShell.$1" "${@:2}"
}

stop_world() {
    local pid
    pid=$(bus_call GetConnectionUnixProcessID "$service" 2>/dev/null |
        sed -nE 's/^\(uint32 ([0-9]+),\)$/\1/p') || true
    if [[ -n $pid ]]; then kill "$pid" 2>/dev/null || true; fi
}

cleanup() {
    local rc=$?
    trap - EXIT INT TERM
    local session_id="" teardown_ok=1
    if [[ -n ${GC_SMOKE_SESSION_ID_FILE:-} && -r $GC_SMOKE_SESSION_ID_FILE ]]; then
        session_id=$(< "$GC_SMOKE_SESSION_ID_FILE") || session_id=""
    fi
    if [[ -z $session_id ]]; then
        echo "installed-plasma-smoke.sh: private session id unavailable" >&2
        teardown_ok=0
    fi
    if ! gc_reap_private_processes "$XDG_RUNTIME_DIR" 3 "" "$session_id" >/dev/null; then
        teardown_ok=0
    fi
    if ! gc_wait_private_socket_unbound "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" 3; then
        teardown_ok=0
    fi
    if (( !teardown_ok )); then
        [[ $rc -ne 0 ]] || rc=1
    fi
    exit "$rc"
}
kwin_wayland --virtual --socket "$WAYLAND_DISPLAY" --no-lockscreen --no-global-shortcuts \
    --no-kactivities --width 800 --height 600 --output-count 3 >"$evidence/kwin.log" 2>&1 &
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
for _ in {1..100}; do
    [[ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]] && break
    sleep .1
done
[[ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]]

kscreen-doctor output.Virtual-1.disable output.Virtual-2.disable >"$evidence/live-output.log" 2>&1
kscreen-doctor -o >>"$evidence/live-output.log"

# Start the staged executable by default D-Bus activation, through the
# installed WallpaperItem. The QML probe checks native pixels and texture draws.
timeout 70s /usr/lib/qt6/bin/qmltestrunner -input "$GC_SMOKE_ROOT/probes/installed-live-probe.qml" \
    InstalledLiveWallpaper::test_renderFramesPaint \
    >"$evidence/live-render.log" 2>&1
timeout 30s /usr/lib/qt6/bin/qmltestrunner -input "$GC_SMOKE_ROOT/probes/installed-import-probe.qml" \
    >"$evidence/signed-render.log" 2>&1
grep -q '^PASS.*test_signedOriginPixels' "$evidence/signed-render.log"
stop_world
for _ in {1..40}; do
    [[ $(bus_call NameHasOwner "$service") == "(false,)" ]] && break
    sleep .1
done
rm "$XDG_DATA_HOME/dbus-1/services/$service.service"

python3 "$repo/runtime/probe-worldservice.py" --dense-seam >"$evidence/frames.log" 2>&1 &
for _ in {1..40}; do
    [[ $(bus_call NameHasOwner "$service") == "(true,)" ]] && break
    sleep .1
done
[[ $(bus_call NameHasOwner "$service") == "(true,)" ]]

# Queue all three D-Bus messages before the receiver can dispatch any of them.
timeout 25s /usr/lib/qt6/bin/qmltestrunner -input "$GC_SMOKE_ROOT/probes/installed-live-probe.qml" \
    InstalledLiveWallpaper::test_fdBurstPaintsNewestCompleteFrame >"$evidence/fd-burst.log" 2>&1 &
burst_timeout=$!
for _ in {1..200}; do
    grep -q 'READY FOR FD BURST' "$evidence/fd-burst.log" && break
    kill -0 "$burst_timeout" 2>/dev/null || break
    sleep .05
done
grep -q 'READY FOR FD BURST' "$evidence/fd-burst.log"
burst_client=$(pgrep -P "$burst_timeout" -x qmltestrunner)
kill -STOP "$burst_client"
burst_status=0
gdbus call --session --timeout 5 --dest "$service" --object-path "$world_path" \
    --method "$interface.SendFdBurst" >"$evidence/fd-burst-send.log" || burst_status=$?
kill -CONT "$burst_client"
wait "$burst_timeout"
[[ $burst_status == 0 ]]

# The compositor exposes an adjacent seam plus a gap at mixed DPRs.
kscreen-doctor output.Virtual-0.position.0,0 \
    output.Virtual-1.enable output.Virtual-1.position.800,0 output.Virtual-1.scale.1.5 \
    output.Virtual-2.enable output.Virtual-2.position.1480,120 >"$evidence/configure.log" 2>&1
kscreen-doctor -o >"$evidence/outputs.log"
timeout 15s /usr/lib/qt6/bin/qmltestrunner -input "$repo/runtime/output-probe.qml" \
    >"$evidence/qt-outputs.log" 2>&1

QT_MESSAGE_PATTERN='%{category}: %{message}' \
    QT_LOGGING_RULES='galacticchaos.pacing.paint.debug=true' \
    plasmashell --no-respawn >"$evidence/plasmashell.log" 2>&1 &
for _ in {1..80}; do
    if shell_call evaluateScript 'print(desktops().length)' 2>/dev/null | grep -q 3; then break; fi
    sleep .25
done
shell_call evaluateScript 'desktops().forEach(d => d.wallpaperPlugin = "org.nachotek.galactic-chaos"); print("selected")'
for _ in {1..80}; do
    grep -q 'startup speed=.* applied' "$evidence/plasmashell.log" && break
    sleep .25
done
grep -q 'startup speed=.* applied' "$evidence/plasmashell.log"

for phase in negative before during after gap; do
    held=$(gdbus call --session --timeout 5 --dest "$service" --object-path "$world_path" \
        --method "$interface.HoldFrame" "$phase")
    tick=$(sed -nE 's/^\(uint64 ([0-9]+),\)$/\1/p' <<<"$held")
    [[ -n $tick ]]
    for screen in Virtual-0 Virtual-1 Virtual-2; do
        # Grab only after this View finished painting the held publication.
        paint="^galacticchaos.pacing.paint: [0-9]+ $screen $tick [0-9]+$"
        for _ in {1..100}; do
            grep -qE "$paint" "$evidence/plasmashell.log" && break
            sleep .05
        done
        grep -qE "$paint" "$evidence/plasmashell.log"
        shot="$evidence/$phase-$screen.png"
        rm -f "$shot"
        for _ in {1..20}; do
            if shell_call grabContainmentImage "$screen" 0 0 "$shot" | grep -q true &&
                [[ -s $shot ]]; then break; fi
            sleep .25
        done
        [[ -s $shot ]]
    done
done
kscreen-doctor -o >"$evidence/outputs-after.log"
grep 'TOPOLOGY root.*matched' "$evidence/plasmashell.log" | sort -u >"$evidence/views.txt"
python3 "$repo/runtime/check-installed-seam.py" "$evidence" | tee "$evidence/seam-pixels.log"
