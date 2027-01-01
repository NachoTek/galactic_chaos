#!/usr/bin/env bash
# Measure completed scene paints in actual Plasma wallpaper containments.
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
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
    mkdir -p "$evidence"
    GC_PACING_ROOT=$(mktemp -d)
    export GC_PACING_ROOT
    trap 'rm -rf "$GC_PACING_ROOT"' EXIT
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
        kwin_wayland --version
        plasmashell --version
        printf 'Checkout source git SHA: %s\n' "$checkout_sha"
        printf 'Checkout physics version (src/core/world.h kPhysicsVersion): %s\n' "$physics_version"
        printf 'Staged service SHA-256: %s\n' "$staged_sha256"
    } >"$evidence/host.txt"
    export XDG_DATA_HOME="$GC_PACING_ROOT/data"
    mkdir -p "$XDG_DATA_HOME/dbus-1/services"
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
    for run in "${runs[@]}"; do
        mkdir -p "$evidence/$run"
        GC_PACING_RUN=$run dbus-run-session --config-file="$GC_PACING_ROOT/bus.conf" -- \
            bash "$0" "$build" "$evidence" "$scene" "$outputs" "${child_args[@]}"
    done
    exit
fi

run_root="$GC_PACING_ROOT/$GC_PACING_RUN"
mkdir "$run_root"
export XDG_RUNTIME_DIR="$run_root/run" XDG_CONFIG_HOME="$run_root/config"
export XDG_CACHE_HOME="$run_root/cache"
export XDG_STATE_HOME="$run_root/state" XDG_DATA_DIRS=/usr/local/share:/usr/share
run_evidence="$evidence/$GC_PACING_RUN"
export WAYLAND_DISPLAY=gc-pacing QT_QPA_PLATFORM=wayland
export KDE_FULL_SESSION=true XDG_CURRENT_DESKTOP=KDE XDG_SESSION_TYPE=wayland
export QT_LOGGING_RULES='galacticchaos.pacing.publish.debug=true;galacticchaos.pacing.paint.debug=true'
if [[ $GC_PACING_RUN == supernova-* ]]; then
    QT_LOGGING_RULES+=';galacticchaos.pacing.advance.debug=true;galacticchaos.pacing.world.debug=true;galacticchaos.pacing.publication.debug=true'
fi
export QT_MESSAGE_PATTERN='%{category}: %{message}' QSG_INFO=1 QT_FORCE_STDERR_LOGGING=1
unset QML_IMPORT_PATH QML2_IMPORT_PATH QT_QUICK_BACKEND GALACTIC_CHAOS_CAPTURE \
    GALACTIC_CHAOS_TOPOLOGY GALACTIC_CHAOS_TOPOLOGY_JSON GALACTIC_CHAOS_SPEED \
    GALACTIC_CHAOS_SEED GALACTIC_CHAOS_WORLD_CONFIG
mkdir -m 700 "$XDG_RUNTIME_DIR"
ulimit -c 0

shell_call() {
    gdbus call --session --timeout 5 --dest org.kde.plasmashell \
        --object-path /PlasmaShell --method "org.kde.PlasmaShell.$1" "${@:2}"
}
cleanup() {
    kill "${children[@]}" 2>/dev/null || true
    wait || true
}

kwin_wayland --virtual --socket "$WAYLAND_DISPLAY" --no-lockscreen --no-global-shortcuts \
    --no-kactivities --width 1920 --height 1080 --output-count "$outputs" >"$run_evidence/kwin.log" 2>&1 &
children=("$!")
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
children+=("$!")
plasmashell --no-respawn >"$run_evidence/plasmashell.log" 2>&1 &
children+=("$!")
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
