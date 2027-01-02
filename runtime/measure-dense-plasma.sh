#!/usr/bin/env bash
# Measure completed scene paints in actual Plasma wallpaper containments.
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck source=runtime/private-session.sh
source "$repo/runtime/private-session.sh"
usage='usage: measure-dense-plasma.sh BUILD EVIDENCE survey {1|2|4} [--seed SEED] [--window START:END] [--publish-hz HZ] [--visual-parity | --supernova-parity TICK[,TICK...] | --supernova-live TICKS]'
fail_usage() {
    echo "measure-dense-plasma.sh: $1" >&2
    echo "$usage" >&2
    exit 2
}
(( $# >= 4 )) || fail_usage "missing arguments"
build_arg=$1
evidence_arg=$2
scene=$3
outputs=$4
shift 4
case "$scene" in survey) ;; *) fail_usage "scene must be survey (retired scripted scenes are not accepted)" ;; esac
case "$outputs" in 1|2|4) ;; *) fail_usage "output count must be 1, 2 or 4" ;; esac

seed=${GC_PACING_SEED:-24301}
window=${GC_PACING_WINDOW:-240:1200}
publish_hz=
mode=
supernova_ticks=
while (( $# )); do
    case "$1" in
        --seed)
            (( $# >= 2 )) || fail_usage "--seed needs a value"
            seed=$2
            shift 2
            ;;
        --window)
            (( $# >= 2 )) || fail_usage "--window needs START:END"
            window=$2
            shift 2
            ;;
        --publish-hz)
            (( $# >= 2 )) || fail_usage "--publish-hz needs a value"
            publish_hz=$2
            shift 2
            ;;
        --visual-parity)
            [[ -z $mode ]] || fail_usage "choose only one mode"
            mode=parity
            shift
            ;;
        --supernova-parity|--supernova-live)
            [[ -z $mode ]] || fail_usage "choose only one mode"
            (( $# >= 2 )) || fail_usage "$1 needs TICKS"
            mode=${1#--}
            supernova_ticks=$2
            shift 2
            ;;
        *)
            fail_usage "unknown argument: $1"
            ;;
    esac
done

[[ $seed =~ ^[0-9]+$ ]] || fail_usage "seed must be a non-negative integer"
seed_norm=${seed#"${seed%%[!0]*}"}
[[ -n $seed_norm ]] || seed_norm=0
if (( ${#seed_norm} > 20 )) || { (( ${#seed_norm} == 20 )) && [[ $seed_norm > 18446744073709551615 ]]; }; then
    fail_usage "seed is out of range"
fi
seed=$seed_norm
normalize_window_tick() {
    local tick=$1 label=$2 norm
    norm=${tick#"${tick%%[!0]*}"}
    [[ -n $norm ]] || norm=0
    if (( ${#norm} > 19 )) || { (( ${#norm} == 19 )) && [[ $norm > 9223372036854775687 ]]; }; then
        fail_usage "window $label is out of range"
    fi
    printf '%s\n' "$norm"
}
[[ $window =~ ^([0-9]+)[:-]([0-9]+)$ ]] || fail_usage "window must be START:END"
window_start=$(normalize_window_tick "${BASH_REMATCH[1]}" start)
window_end=$(normalize_window_tick "${BASH_REMATCH[2]}" end)
(( window_end > window_start )) || fail_usage "window end must be greater than start"
window="${window_start}:${window_end}"
if [[ -n $publish_hz ]]; then
    [[ $publish_hz =~ ^[0-9]+([.][0-9]+)?$ ]] \
        || fail_usage "publish-hz must be a positive number"
    awk -v hz="$publish_hz" 'BEGIN { exit !(hz > 0) }' \
        || fail_usage "publish-hz must be a positive number"
fi
if [[ -n $mode && -n $publish_hz ]]; then
    fail_usage "--publish-hz cannot be combined with $mode"
fi
if [[ -n $mode && $outputs == 4 ]]; then
    fail_usage "special capture modes support only 1 or 2 outputs"
fi

if [[ $mode == parity ]]; then
    runs=(parity)
elif [[ -n $mode ]]; then
    runs=("$mode")
else
    runs=(timing captures)
fi

build=$(realpath "$build_arg")
evidence=$(realpath -m "$evidence_arg")

if [[ -z ${GC_PACING_ROOT:-} ]]; then
    if ! mkdir -p -- "$evidence"; then
        echo "measure-dense-plasma.sh: could not create evidence directory: $evidence" >&2
        exit 1
    fi
    if ! GC_PACING_ROOT=$(mktemp -d); then
        echo "measure-dense-plasma.sh: could not create private root" >&2
        exit 1
    fi
    if [[ -z $GC_PACING_ROOT || $GC_PACING_ROOT == / || $GC_PACING_ROOT != /* ]]; then
        echo "measure-dense-plasma.sh: invalid private root: '$GC_PACING_ROOT'" >&2
        exit 1
    fi
    export GC_PACING_ROOT
    if ! chmod 700 -- "$GC_PACING_ROOT"; then
        rm -rf -- "$GC_PACING_ROOT" 2>/dev/null || true
        echo "measure-dense-plasma.sh: could not secure private root: $GC_PACING_ROOT" >&2
        exit 1
    fi
    ACTIVE_SESSION_PID=""
    ACTIVE_SESSION_ID=""
    SESSION_ID=""
    ACTIVE_RUN=""
    ACTIVE_RUN_ROOT=""
    TEARDOWN_FAILED=0
    PRESERVE_ROOT=0
    SOCKETS_VERIFIED=0
    TEARDOWN_DETAIL=""

    cleanup_run_processes() { # <run> <run-root> <run-evidence-dir> [session-id]
        local run="$1" run_root="$2" ev_dir="$3" session_id="${4:-}"
        local runtime_dir="$run_root/run"
        local tfile="$ev_dir/teardown.txt"
        local survivors="" reap_rc=0 socket_rc=0
        if [[ -z $session_id && -s "$run_root/session-id" ]]; then
            session_id=$(< "$run_root/session-id") || session_id=""
        fi
        survivors=$(gc_reap_private_processes "$runtime_dir" 3 "" "$session_id") || reap_rc=$?
        if (( reap_rc != 0 )); then
            if [[ -n $survivors ]]; then
                gc_write_private_teardown "$tfile" "$GC_PACING_ROOT" "$survivors" preserved || true
                TEARDOWN_DETAIL="private processes remain after $run"
            else
                gc_write_private_teardown "$tfile" "$GC_PACING_ROOT" "" preserved \
                    "private process scanner failed (status $reap_rc)" || true
                TEARDOWN_DETAIL="private process scanner failed after $run (status $reap_rc)"
            fi
            TEARDOWN_FAILED=1
            PRESERVE_ROOT=1
            return 1
        fi
        if [[ -n $survivors ]]; then
            gc_write_private_teardown "$tfile" "$GC_PACING_ROOT" "$survivors" preserved || true
            TEARDOWN_DETAIL="private processes remain after $run"
            TEARDOWN_FAILED=1
            PRESERVE_ROOT=1
            return 1
        fi
        if [[ -z $session_id ]]; then
            gc_write_private_teardown "$tfile" "$GC_PACING_ROOT" "" preserved \
                "private session id unavailable after $run" || true
            TEARDOWN_DETAIL="private session id unavailable after $run"
            TEARDOWN_FAILED=1
            PRESERVE_ROOT=1
            return 1
        fi
        gc_wait_private_socket_unbound "$runtime_dir/gc-pacing" 3 || socket_rc=$?
        if (( socket_rc != 0 )); then
            if (( socket_rc == 1 )); then
                gc_write_private_teardown "$tfile" "$GC_PACING_ROOT" "" preserved \
                    "private Wayland socket still bound after $run" || true
                TEARDOWN_DETAIL="private Wayland socket still bound after $run"
            else
                gc_write_private_teardown "$tfile" "$GC_PACING_ROOT" "" preserved \
                    "private socket scanner failed after $run (status $socket_rc)" || true
                TEARDOWN_DETAIL="private socket scanner failed after $run (status $socket_rc)"
            fi
            TEARDOWN_FAILED=1
            PRESERVE_ROOT=1
            return 1
        fi
        if ! gc_write_private_teardown "$tfile" "$GC_PACING_ROOT" "" processes "" 1; then
            TEARDOWN_DETAIL="could not write per-run teardown report for $run"
            TEARDOWN_FAILED=1
            PRESERVE_ROOT=1
            return 1
        fi
        return 0
    }

    cleanup_pacing_root() {
        local rc=$?
        trap - EXIT INT TERM
        if [[ -n $ACTIVE_RUN && -n $ACTIVE_RUN_ROOT ]]; then
            if [[ -z ${ACTIVE_SESSION_ID:-} \
                    && -s "$ACTIVE_RUN_ROOT/session-id" ]]; then
                ACTIVE_SESSION_ID=$(< "$ACTIVE_RUN_ROOT/session-id") || true
            fi
            cleanup_run_processes "$ACTIVE_RUN" "$ACTIVE_RUN_ROOT" \
                "$evidence/$ACTIVE_RUN" "${ACTIVE_SESSION_ID:-}" || true
            ACTIVE_RUN=""
            ACTIVE_RUN_ROOT=""
        fi
        if [[ -n $ACTIVE_SESSION_PID ]]; then
            wait "$ACTIVE_SESSION_PID" 2>/dev/null || true
            ACTIVE_SESSION_PID=""
        fi
        if [[ $TEARDOWN_FAILED -eq 0 && $PRESERVE_ROOT -eq 0 ]]; then
            local sock
            for sock in "$GC_PACING_ROOT"/*/run/gc-pacing; do
                [[ -e $sock || -S $sock ]] || continue
                if ! gc_wait_private_socket_unbound "$sock" 3; then
                    TEARDOWN_FAILED=1
                    PRESERVE_ROOT=1
                    TEARDOWN_DETAIL="private Wayland socket still bound: $sock"
                    break
                fi
            done
            if [[ $TEARDOWN_FAILED -eq 0 && $PRESERVE_ROOT -eq 0 ]]; then
                SOCKETS_VERIFIED=1
            fi
        fi
        if [[ $TEARDOWN_FAILED -eq 0 && $PRESERVE_ROOT -eq 0 \
                && -n ${GC_PACING_ROOT:-} && -e $GC_PACING_ROOT ]]; then
            if ! rm -rf -- "$GC_PACING_ROOT" 2>/dev/null || [[ -e $GC_PACING_ROOT ]]; then
                TEARDOWN_FAILED=1
                PRESERVE_ROOT=1
                TEARDOWN_DETAIL="private root deletion failed: $GC_PACING_ROOT"
            fi
        fi
        if [[ $TEARDOWN_FAILED -eq 0 && $PRESERVE_ROOT -eq 0 ]]; then
            if ! gc_write_private_teardown "$evidence/teardown.txt" "$GC_PACING_ROOT" "" removed "" "$SOCKETS_VERIFIED"; then
                echo "teardown failed: could not write teardown report" >&2
                [[ $rc -eq 0 ]] && rc=1
            fi
        else
            if [[ -n ${TEARDOWN_DETAIL:-} ]]; then
                gc_write_private_teardown "$evidence/teardown.txt" "$GC_PACING_ROOT" "" preserved \
                    "$TEARDOWN_DETAIL" || true
            else
                gc_write_private_teardown "$evidence/teardown.txt" "$GC_PACING_ROOT" "" preserved || true
            fi
            echo "teardown failed; private root preserved: ${GC_PACING_ROOT:-}" >&2
            [[ $rc -eq 0 ]] && rc=1
        fi
        exit "$rc"
    }
    trap cleanup_pacing_root EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM

    cmake --install "$build" --prefix "$GC_PACING_ROOT/stage" >"$evidence/install.log"
    checkout_sha=$(git -C "$repo" rev-parse HEAD)
    physics_version=$(sed -n 's/.*kPhysicsVersion[[:space:]]*=[[:space:]]*\([0-9][0-9]*\);.*/\1/p' \
        "$repo/src/core/world.h" | head -n 1)
    [[ -n $physics_version ]] || {
        echo "could not read kPhysicsVersion from src/core/world.h" >&2
        exit 1
    }
    staged_sha256=$(sha256sum "$GC_PACING_ROOT/stage/bin/galactic-chaos-worldservice")
    staged_sha256=${staged_sha256%% *}
    {
        uname -sr
        lscpu | sed -n '/^Model name:/p'
        gc_run_host_probe "$GC_PACING_ROOT/host-probe" kwin_wayland --version
        gc_run_host_probe "$GC_PACING_ROOT/host-probe" plasmashell --version
        printf 'Checkout source git SHA: %s\n' "$checkout_sha"
        printf 'Checkout physics version (src/core/world.h kPhysicsVersion): %s\n' "$physics_version"
        printf 'Staged service SHA-256: %s\n' "$staged_sha256"
    } >"$evidence/host.txt"
    export XDG_DATA_HOME="$GC_PACING_ROOT/data"
    mkdir -m 700 -p "$XDG_DATA_HOME/dbus-1/services"
    chmod 700 "$XDG_DATA_HOME"
    ln -s "$GC_PACING_ROOT/stage/share/plasma" "$XDG_DATA_HOME/plasma"
    cp /usr/share/dbus-1/services/org.kde.ActivityManager.service "$XDG_DATA_HOME/dbus-1/services/"
    cat >"$GC_PACING_ROOT/bus.conf" <<BUS
<busconfig>
  <type>session</type>
  <listen>unix:tmpdir=$GC_PACING_ROOT</listen>
  <servicedir>$XDG_DATA_HOME/dbus-1/services</servicedir>
  <policy context="default">
    <allow send_destination="*"/>
    <allow receive_sender="*"/>
    <allow own="*"/>
  </policy>
</busconfig>
BUS
    child_args=(--seed "$seed" --window "$window")
    [[ -z $publish_hz ]] || child_args+=(--publish-hz "$publish_hz")
    if [[ $mode == parity ]]; then
        child_args+=(--visual-parity)
    elif [[ -n $mode ]]; then
        child_args+=("--$mode" "$supernova_ticks")
    fi
    if ! parent_session=$(gc_session_id_of "$$"); then
        echo "measure-dense-plasma.sh: cannot read current session id" >&2
        exit 1
    fi
    for run in "${runs[@]}"; do
        mkdir -p "$evidence/$run"
        run_root="$GC_PACING_ROOT/$run"
        run_session_file="$run_root/session-id"
        gc_prepare_private_dirs "$run_root" "$run_root/home" "$run_root/config" \
            "$run_root/cache" "$run_root/state" "$run_root/run"
        ACTIVE_RUN="$run"
        ACTIVE_RUN_ROOT="$run_root"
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
        ' bash "$run_session_file" env \
            -u DBUS_SESSION_BUS_ADDRESS -u DBUS_STARTER_ADDRESS -u DBUS_STARTER_BUS_TYPE \
            -u DISPLAY -u QML_IMPORT_PATH -u QML2_IMPORT_PATH -u QT_QUICK_BACKEND \
            HOME="$run_root/home" \
            XDG_RUNTIME_DIR="$run_root/run" \
            XDG_CONFIG_HOME="$run_root/config" \
            XDG_DATA_HOME="$XDG_DATA_HOME" \
            XDG_CACHE_HOME="$run_root/cache" \
            XDG_STATE_HOME="$run_root/state" \
            XDG_CONFIG_DIRS=/etc/xdg \
            XDG_DATA_DIRS=/usr/local/share:/usr/share \
            WAYLAND_DISPLAY=gc-pacing \
            QT_QPA_PLATFORM=wayland \
            KDE_FULL_SESSION=true \
            XDG_CURRENT_DESKTOP=KDE \
            XDG_SESSION_TYPE=wayland \
            GC_PACING_RUN="$run" \
            GC_PACING_SESSION_ID_FILE="$run_session_file" \
            dbus-run-session --config-file="$GC_PACING_ROOT/bus.conf" -- \
            bash "$0" "$build" "$evidence" "$scene" "$outputs" "${child_args[@]}" &
        SESSION_PID=$!
        ACTIVE_SESSION_PID=$SESSION_PID
        for _ in {1..100}; do
            [[ -s $run_session_file ]] && break
            sleep .01
        done
        SESSION_ID=""
        if [[ -s $run_session_file ]]; then
            SESSION_ID=$(< "$run_session_file")
        fi
        ACTIVE_SESSION_ID=$SESSION_ID
        wait "$SESSION_PID" || status=$?
        if ! cleanup_run_processes "$run" "$run_root" "$evidence/$run" "$SESSION_ID"; then
            ACTIVE_RUN=""
            ACTIVE_RUN_ROOT=""
            ACTIVE_SESSION_PID=""
            ACTIVE_SESSION_ID=""
            exit 1
        fi
        ACTIVE_RUN=""
        ACTIVE_RUN_ROOT=""
        ACTIVE_SESSION_PID=""
        ACTIVE_SESSION_ID=""
        SESSION_ID=""
        if (( status != 0 )); then
            exit "$status"
        fi
    done
    exit 0
fi

run_root="$GC_PACING_ROOT/$GC_PACING_RUN"
export HOME="$run_root/home"
export XDG_RUNTIME_DIR="$run_root/run" XDG_CONFIG_HOME="$run_root/config"
export XDG_DATA_HOME="${XDG_DATA_HOME:-$GC_PACING_ROOT/data}"
export XDG_CACHE_HOME="$run_root/cache"
export XDG_STATE_HOME="$run_root/state"
export XDG_CONFIG_DIRS=/etc/xdg XDG_DATA_DIRS=/usr/local/share:/usr/share
run_evidence="$evidence/$GC_PACING_RUN"
export WAYLAND_DISPLAY=gc-pacing QT_QPA_PLATFORM=wayland
export KDE_FULL_SESSION=true XDG_CURRENT_DESKTOP=KDE XDG_SESSION_TYPE=wayland
export QT_LOGGING_RULES='galacticchaos.pacing.publish.debug=true;galacticchaos.pacing.paint.debug=true'
if [[ $GC_PACING_RUN == supernova-* ]]; then
    QT_LOGGING_RULES+=';galacticchaos.pacing.advance.debug=true;galacticchaos.pacing.world.debug=true;galacticchaos.pacing.publication.debug=true'
fi
export QT_MESSAGE_PATTERN='%{category}: %{message}' QSG_INFO=1 QT_FORCE_STDERR_LOGGING=1
unset DISPLAY DBUS_STARTER_ADDRESS DBUS_STARTER_BUS_TYPE \
    QML_IMPORT_PATH QML2_IMPORT_PATH QT_QUICK_BACKEND GALACTIC_CHAOS_CAPTURE \
    GALACTIC_CHAOS_TOPOLOGY GALACTIC_CHAOS_TOPOLOGY_JSON GALACTIC_CHAOS_SPEED \
    GALACTIC_CHAOS_SEED GALACTIC_CHAOS_WORLD_CONFIG
gc_prepare_private_dirs "$run_root" "$HOME" "$XDG_CONFIG_HOME" \
    "$XDG_CACHE_HOME" "$XDG_STATE_HOME" "$XDG_RUNTIME_DIR"
ulimit -c 0

shell_call() {
    gdbus call --session --timeout 5 --dest org.kde.plasmashell \
        --object-path /PlasmaShell --method "org.kde.PlasmaShell.$1" "${@:2}"
}
cleanup() {
    local rc=$?
    trap - EXIT INT TERM
    local session_id="" teardown_ok=1
    if [[ -n ${GC_PACING_SESSION_ID_FILE:-} && -r $GC_PACING_SESSION_ID_FILE ]]; then
        session_id=$(< "$GC_PACING_SESSION_ID_FILE") || session_id=""
    fi
    if [[ -z $session_id ]]; then
        echo "measure-dense-plasma.sh: private session id unavailable" >&2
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
    --no-kactivities --width 1920 --height 1080 --output-count "$outputs" >"$run_evidence/kwin.log" 2>&1 &
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
for _ in {1..100}; do
    [[ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]] && break
    sleep .1
done
[[ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]]
for ((i=1; i<outputs; ++i)); do
    kscreen-doctor "output.Virtual-$i.position.$((i * 1920)),0"
done
kscreen-doctor -o >"$run_evidence/outputs.log"

# Start the installed executable without a topology. The actual WallpaperItem
# supplies the output layout and selects the persisted 1x speed when ready.
service_args=()
if [[ -n $publish_hz ]]; then
    service_args+=(--publish-hz "$publish_hz")
fi
if [[ $GC_PACING_RUN == supernova-* ]]; then
    service_args=(--density 1200)
fi
if [[ $GC_PACING_RUN == supernova-parity || $GC_PACING_RUN == captures ]]; then
    export GALACTIC_CHAOS_CAPTURE=1
fi
if [[ $GC_PACING_RUN == parity ]]; then
    service_args=()
    export GALACTIC_CHAOS_CAPTURE=1
    QT_LOGGING_RULES+=';galacticchaos.visual.cycle.debug=true'
    if [[ $scene == survey && $outputs == 2 ]]; then
        # Deplete a small dust budget through normal formation, then collapse.
        service_args=(--density 1200 --world-config dust-per-pixel=0.00006,star-formation-interval=1,collapse-seconds=8)
    fi
fi
"$GC_PACING_ROOT/stage/bin/galactic-chaos-worldservice" --scene "$scene" --seed "$seed" "${service_args[@]}" \
    >"$run_evidence/service.log" 2>&1 &
plasmashell --no-respawn >"$run_evidence/plasmashell.log" 2>&1 &
for _ in {1..80}; do
    if shell_call evaluateScript "if (desktops().length === $outputs) print('ready')" 2>/dev/null | grep -q ready; then
        break
    fi
    sleep .25
done
select="desktops()"
if [[ $GC_PACING_RUN == parity && $scene == survey && $outputs == 2 ]]; then
    select="desktops().filter(d => d.screen === 0)"
fi
shell_call evaluateScript "if (desktops().length === $outputs) {
    $select.forEach(d => d.wallpaperPlugin = 'org.nachotek.galactic-chaos');
    print('selected');
}" | grep -q selected

last_published_tick() {
    awk '/^galacticchaos.pacing.publish:/ {tick=$3} END {print tick+0}' "$run_evidence/service.log"
}

wait_for_tick() {
    local target=$1 last_tick=-1 previous=-2 stall_seconds=${GC_PACING_STALL_SECONDS:-300}
    local last_progress=$SECONDS
    while true; do
        last_tick=$(last_published_tick)
        if (( last_tick >= target )); then
            return
        fi
        if (( last_tick != previous )); then
            previous=$last_tick
            last_progress=$SECONDS
        elif (( SECONDS - last_progress >= stall_seconds )); then
            echo "Timed out waiting for tick $target: no publication progress for ${stall_seconds}s (last publication: $last_tick)" >&2
            return 1
        fi
        sleep .2
    done
}

set_capture_tick() {
    gdbus call --session --timeout 5 --dest org.nachotek.GalacticChaos.WorldService \
        --object-path /org/nachotek/GalacticChaos/World \
        --method org.nachotek.GalacticChaos.World1.SetCaptureTick "$1" | grep -q true
}

hold_tick() {
    local tick=$1 published painted armed=
    local deadline
    deadline=$((SECONDS + ${GC_PACING_ARM_SECONDS:-30}))
    # The first containment may still be delivering SetTopology.
    while (( SECONDS < deadline )); do
        if set_capture_tick "$tick"; then
            armed=yes
            break
        fi
        published=$(last_published_tick)
        if (( published >= tick )); then
            break
        fi
        sleep .02
    done
    if [[ $armed != yes ]]; then
        echo "Could not arm the capture at tick $tick (last publication: $(last_published_tick))" >&2
        return 1
    fi
    if ! wait_for_tick "$tick"; then
        return 1
    fi

    # A completed paint on every View proves delivery. The publication trace
    # alone can appear before the service sends either RenderFrame signal.
    deadline=$((SECONDS + ${GC_PACING_HOLD_SECONDS:-30}))
    while (( SECONDS < deadline )); do
        published=$(last_published_tick)
        if (( published > tick )); then
            echo "Overshot tick $tick before all Views painted it (published $published)" >&2
            return 1
        fi
        if (( published < tick )); then
            sleep .02
            continue
        fi
        painted=$(awk -v tick="$tick" -v outputs="$outputs" '
            /^galacticchaos.pacing.paint:/ { latest[$3] = $4 }
            END {
                for (i=0; i<outputs; ++i)
                    if (latest["Virtual-" i] != tick) exit
                print "yes"
            }' "$run_evidence/plasmashell.log")
        [[ $painted == yes ]] && break
        sleep .02
    done
    if [[ $painted != yes ]]; then
        echo "Timed out waiting for all Views to paint tick $tick (last publication: $(last_published_tick))" >&2
        return 1
    fi
    published=$(last_published_tick)
    if (( published != tick )); then
        echo "Published tick $published does not match held tick $tick" >&2
        return 1
    fi
}

capture() {
    local label=$1 view=$2 start end image
    image="$label-$view.png"
    start=$(date +%s%3N)
    shell_call grabContainmentImage "$view" 0 0 "$run_evidence/$image" | grep -q true
    end=$(date +%s%3N)
    [[ -s "$run_evidence/$image" ]]
    printf '%s\t%s\t%s\t%s\t%s\n' "$label" "$view" "$start" "$end" "$image" >>"$run_evidence/calls.tsv"
}

if [[ $GC_PACING_RUN == supernova-* ]]; then
    python3 "$repo/runtime/capture-supernova.py" "$run_evidence" "$outputs" "$seed" \
        "${GC_PACING_RUN#supernova-}" "$supernova_ticks" | tee "$run_evidence/receipts.log"
    exit
elif [[ $GC_PACING_RUN == parity ]]; then
    printf 'phase\tview\tstart_ms\tend_ms\timage\n' >"$run_evidence/calls.tsv"
    if [[ $scene-$outputs == survey-2 ]]; then
        wait_for_tick 520
        shell_call evaluateScript "desktops().filter(d => d.screen === 1).forEach(d => d.wallpaperPlugin = 'org.nachotek.galactic-chaos')"
        wait_for_tick 600
        capture late-join Virtual-0
        capture late-join Virtual-1
        restart=
        for _ in {1..300}; do
            restart=$(awk '/visual.cycle:/ && $3 == 1 {print $2; exit}' "$run_evidence/service.log")
            [[ -n $restart ]] && break
            sleep .1
        done
        [[ -n $restart ]]
        for offset in 24 120 360; do
            wait_for_tick "$((restart + offset))"
            capture "restart-$offset" Virtual-0
            capture "restart-$offset" Virtual-1
        done
    else
        case "$scene-$outputs" in
            survey-1) targets=(120 720) ;;
            *) echo "Unexpected parity capture target $scene-$outputs" >&2; exit 2 ;;
        esac
        for target in "${targets[@]}"; do
            hold_tick "$target"
            for ((i=0; i<outputs; ++i)); do
                capture "$target" "Virtual-$i"
            done
        done
    fi
    python3 "$repo/runtime/summarize-visual-parity.py" "$run_evidence" "$scene" "$outputs" | tee "$run_evidence/summary.csv"
    exit
elif [[ $GC_PACING_RUN == timing ]]; then
    case "$scene" in survey) end_tick=$((window_end + 120)) ;; esac
    wait_for_tick "$end_tick"
else
    printf 'phase\tview\tstart_ms\tend_ms\timage\n' >"$run_evidence/calls.tsv"
    while IFS=$'\t' read -r phase target; do
        [[ -n $phase && -n $target ]] || continue
        hold_tick "$target"
        for (( i=0; i<outputs; ++i )); do
            capture "$phase" "Virtual-$i"
        done
    done <"$evidence/timing/capture-plan.tsv"
fi
summary_args=("$evidence" "$scene" "$outputs" "$GC_PACING_RUN" --seed "$seed" --window "$window")
if [[ $GC_PACING_RUN == timing ]]; then
    summary_args+=(--write-plan)
fi
python3 "$repo/runtime/summarize-dense-plasma.py" "${summary_args[@]}" | tee "$run_evidence/summary.txt"
