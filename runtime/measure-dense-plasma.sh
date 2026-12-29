#!/usr/bin/env bash
# Measure completed scene paints in actual Plasma wallpaper containments.
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
usage='usage: measure-dense-plasma.sh BUILD EVIDENCE survey {1|2} [--visual-parity | --publish-hz HZ | --supernova-parity TICK[,TICK...] | --supernova-live TICKS]'
build=$(realpath "${1:?$usage}")
evidence=$(realpath -m "${2:?$usage}")
scene=${3:?$usage}
outputs=${4:?$usage}
case "$scene" in survey) ;; *) exit 2 ;; esac
case "$outputs" in 1|2) ;; *) exit 2 ;; esac
shift 4
if [[ ${1:-} == --visual-parity ]]; then
    [[ $# == 1 ]]
    runs=(parity)
elif [[ ${1:-} == --supernova-parity || ${1:-} == --supernova-live ]]; then
    [[ $# == 2 ]]
    runs=("${1#--}")
else
    runs=(timing captures)
fi

if [[ -z ${GC_PACING_ROOT:-} ]]; then
    mkdir -p "$evidence"
    {
        uname -sr
        lscpu | sed -n '/^Model name:/p'
        kwin_wayland --version
        plasmashell --version
    } >"$evidence/host.txt"
    GC_PACING_ROOT=$(mktemp -d)
    export GC_PACING_ROOT
    trap 'rm -rf "$GC_PACING_ROOT"' EXIT
    cmake --install "$build" --prefix "$GC_PACING_ROOT/stage" >"$evidence/install.log"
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
    for run in "${runs[@]}"; do
        mkdir -p "$evidence/$run"
        GC_PACING_RUN=$run dbus-run-session --config-file="$GC_PACING_ROOT/bus.conf" -- \
            bash "$0" "$build" "$evidence" "$scene" "$outputs" "$@"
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
unset QML_IMPORT_PATH QML2_IMPORT_PATH QT_QUICK_BACKEND GALACTIC_CHAOS_TOPOLOGY \
    GALACTIC_CHAOS_TOPOLOGY_JSON GALACTIC_CHAOS_SPEED GALACTIC_CHAOS_SEED \
    GALACTIC_CHAOS_WORLD_CONFIG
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
if [[ $outputs == 2 ]]; then
    kscreen-doctor output.Virtual-1.position.1920,0
fi
kscreen-doctor -o >"$run_evidence/outputs.log"

# Start the installed executable without a topology. The actual WallpaperItem
# supplies the output layout and selects the persisted 1x speed when ready.
service_args=("$@")
seed=${GC_PACING_SEED:-24301}
if [[ $GC_PACING_RUN == supernova-* ]]; then
    service_args=(--density 1200)
fi
if [[ $GC_PACING_RUN == supernova-parity ]]; then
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
    local last_tick
    for _ in {1..2800}; do
        last_tick=$(last_published_tick)
        if (( last_tick >= $1 )); then
            return
        fi
        sleep .05
    done
    echo "Timed out waiting for tick $1 (last publication: $last_tick)" >&2
    return 1
}

set_capture_tick() {
    gdbus call --session --timeout 5 --dest org.nachotek.GalacticChaos.WorldService \
        --object-path /org/nachotek/GalacticChaos/World \
        --method org.nachotek.GalacticChaos.World1.SetCaptureTick "$1" | grep -q true
}

hold_tick() {
    local tick=$1 published painted armed=
    # The first containment may still be delivering SetTopology.
    for _ in {1..50}; do
        if set_capture_tick "$tick"; then
            armed=yes
            break
        fi
        if (( $(last_published_tick) >= tick )); then
            break
        fi
        sleep .02
    done
    if [[ $armed != yes ]]; then
        echo "Could not arm the capture at tick $tick" >&2
        return 1
    fi
    wait_for_tick "$tick"

    # A completed paint on every View proves delivery. The publication trace
    # alone can appear before the service sends either RenderFrame signal.
    for _ in {1..100}; do
        published=$(last_published_tick)
        if (( published > tick )); then
            echo "Overshot tick $tick before all Views painted it (published $published)" >&2
            return 1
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
        echo "Timed out waiting for all Views to paint tick $tick" >&2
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
        "${GC_PACING_RUN#supernova-}" "$2" | tee "$run_evidence/receipts.log"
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
    case "$scene" in survey) end_tick=1320 ;; esac
    wait_for_tick "$end_tick"
else
    printf 'phase\tview\tstart_ms\tend_ms\timage\n' >"$run_evidence/calls.tsv"
    while IFS=$'\t' read -r phase target; do
        wait_for_tick "$target"
        for (( i=0; i<outputs; ++i )); do
            capture "$phase" "Virtual-$i"
        done
    done <"$evidence/timing/capture-plan.tsv"
fi
python3 "$repo/runtime/summarize-dense-plasma.py" "$evidence" "$scene" "$outputs" "$GC_PACING_RUN" | tee "$run_evidence/summary.txt"
