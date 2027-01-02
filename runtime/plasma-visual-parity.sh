#!/usr/bin/env bash
# Opt-in isolated staged Plasma visual-parity capture (#43).
#
# usage: plasma-visual-parity.sh BUILD EVIDENCE [--case CASE[,CASE...]]
#                                           [--references DIR]
#
# Every run installs the build into a throwaway prefix, starts a private
# dbus-run-session, KWin virtual outputs, plasmashell and the staged
# WorldService under private XDG/HOME trees, captures real containment images,
# tears its own process group down, and finally runs check-plasma-parity.py.
set -euo pipefail

repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
# shellcheck source=runtime/private-session.sh
source "$repo/runtime/private-session.sh"
all_cases=(survey lifecycle passage starburst dust-poor merger seam seam-motion)
parity_wayland_display=gc-parity
usage() {
    cat <<'EOF'
usage: plasma-visual-parity.sh BUILD EVIDENCE [--case CASE[,CASE...]]
                                           [--references DIR]

Opt-in isolated staged Plasma visual-parity capture and checks.

cases (default: all):
  survey       fresh opening and developed Survey (seed 24301, ticks 120/720)
  lifecycle    fresh Big Bang, exact-tick late join, post-collapse restart
  passage      physics-8 reference close passage (seed 8)
  starburst    physics-8 reference Starburst (seed 8)
  dust-poor    physics-8 reference dust-poor encounter (seed 126)
  merger       physics-8 reference merger and consecutive coalescence frames (seed 897)
  seam         physics-8 reference frames compared to the unbroken seam reference
  seam-motion  two-output galactic seam continuity and decorative drift (seed 107)

Options:
  --case LIST        comma-separated cases or "all" (default: all)
  --references DIR   Viewer reference directory (default: .verification/reference116-extended)
EOF
}

usage_fail() {
    echo "plasma-visual-parity.sh: $1" >&2
    echo "Try --help for usage." >&2
    exit 2
}

if [[ ${1:-} == --help || ${1:-} == -h ]]; then
    usage
    exit 0
fi

# Internal re-entry per isolated Plasma session.
if [[ ${1:-} == --child ]]; then
    run=${2:?}
    root=${GC_PARITY_ROOT:?}
    evidence=${GC_PARITY_EVIDENCE:?}
    work=${GC_PARITY_WORK:?}
    run_ev="$evidence/runs/$run"
    : "${HOME:?}" "${XDG_CONFIG_HOME:?}" "${XDG_DATA_HOME:?}" \
        "${XDG_CACHE_HOME:?}" "${XDG_STATE_HOME:?}" "${XDG_RUNTIME_DIR:?}"
    if [[ -n ${DISPLAY:-} || -z ${WAYLAND_DISPLAY:-} \
          || $HOME != "$work/home" || $XDG_CONFIG_HOME != "$work/config" \
          || $XDG_DATA_HOME != "$work/data" || $XDG_CACHE_HOME != "$work/cache" \
          || $XDG_STATE_HOME != "$work/state" || $XDG_RUNTIME_DIR != "$work/run" ]]; then
        echo "plasma-visual-parity.sh: --child requires the private per-run environment" >&2
        exit 2
    fi
    ulimit -c 0

    seed=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["seed"])' \
        "$run_ev/plan.json")
    outputs=$(python3 -c 'import json,sys; print(len(json.load(open(sys.argv[1]))["views"]))' \
        "$run_ev/plan.json")
    world_config=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1])).get("world_config") or "")' \
        "$run_ev/plan.json")
    mode=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["mode"])' \
        "$run_ev/plan.json")

    cleanup() {
        local rc=$?
        trap - EXIT INT TERM
        local session_id="" teardown_ok=1
        if [[ -n ${GC_PARITY_SESSION_ID_FILE:-} \
              && -r $GC_PARITY_SESSION_ID_FILE ]]; then
            session_id=$(< "$GC_PARITY_SESSION_ID_FILE") || session_id=""
        fi
        if [[ -z $session_id ]]; then
            echo "plasma-visual-parity.sh: private session id unavailable" >&2
            teardown_ok=0
        fi
        if ! gc_reap_private_processes "$XDG_RUNTIME_DIR" 3 "" \
                "$session_id" >/dev/null; then
            teardown_ok=0
        fi
        if ! gc_wait_private_socket_unbound \
                "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" 3; then
            teardown_ok=0
        fi
        if (( !teardown_ok )); then
            [[ $rc -ne 0 ]] || rc=1
        fi
        exit "$rc"
    }
    trap cleanup EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM
    trap 'exit 129' HUP

    shell_call() {
        gdbus call --session --timeout 5 --dest org.kde.plasmashell \
            --object-path /PlasmaShell --method "org.kde.PlasmaShell.$1" "${@:2}"
    }
    shell_eval() {
        shell_call evaluateScript "$1" 2>&1 \
            | sed -n "s/^('\\(.*\\)',)$/\\1/p"
    }

    kwin_wayland --virtual --socket "$WAYLAND_DISPLAY" --no-lockscreen \
        --no-global-shortcuts --no-kactivities --width 1920 --height 1080 \
        --output-count "$outputs" >"$run_ev/kwin.log" 2>&1 &
    for _ in {1..150}; do
        [[ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]] && break
        sleep .1
    done
    [[ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]]
    for ((i = 1; i < outputs; ++i)); do
        kscreen-doctor "output.Virtual-$i.position.$((i * 1920)),0" \
            >/dev/null 2>&1 || true
    done
    timeout 20s kscreen-doctor -o >"$run_ev/outputs.log" 2>&1 || true

    service_args=(--scene survey --seed "$seed" --density 1200)
    if [[ -n $world_config ]]; then
        service_args+=(--world-config "$world_config")
    fi
    "$root/stage/bin/galactic-chaos-worldservice" "${service_args[@]}" \
        >"$run_ev/service.log" 2>&1 &
    for _ in {1..150}; do
        if gdbus call --session --timeout 5 --dest org.freedesktop.DBus \
            --object-path /org/freedesktop/DBus --method \
            org.freedesktop.DBus.NameHasOwner \
            org.nachotek.GalacticChaos.WorldService 2>/dev/null | grep -q true; then
            break
        fi
        sleep .1
    done

    plasmashell --no-respawn >"$run_ev/plasmashell.log" 2>&1 &
    ready=0
    for _ in {1..120}; do
        if shell_call evaluateScript \
            "if (desktops().length === $outputs) print('ready')" \
            2>/dev/null | grep -q ready; then
            ready=1
            break
        fi
        sleep .25
    done
    [[ $ready == 1 ]] || {
        echo "plasmashell did not create $outputs desktop(s)" >&2
        exit 1
    }
    # Pin measurement quality Q0 through the private wallpaper config.
    shell_call evaluateScript \
        "desktops().forEach(function(d){ d.currentConfigGroup = ['Wallpaper', 'org.nachotek.galactic-chaos', 'General']; d.writeConfig('QualityPin', 0); }); print('wrote-quality-pin')" \
        >"$run_ev/config.log" 2>&1 || true
    select_js="desktops().forEach(d => d.wallpaperPlugin = 'org.nachotek.galactic-chaos'); print('selected')"
    if [[ $mode == lifecycle ]]; then
        select_js="desktops().filter(d => d.screen === 0).forEach(d => d.wallpaperPlugin = 'org.nachotek.galactic-chaos'); print('selected')"
    fi
    selected=0
    for _ in {1..80}; do
        if shell_call evaluateScript "$select_js" 2>/dev/null \
            | grep -q selected; then
            selected=1
            break
        fi
        sleep .25
    done
    [[ $selected == 1 ]] || {
        echo "Plasma did not accept the wallpaper selection" >&2
        exit 1
    }

    python3 "$repo/runtime/capture-plasma-parity.py" "$run_ev"
    exit $?
fi

(( $# >= 2 )) || usage_fail "missing BUILD and EVIDENCE arguments"
build_arg=$1
evidence_arg=$2
shift 2
cases_csv="all"
references_arg="${GC_VISUAL_PARITY_REFERENCES:-$repo/.verification/reference116-extended}"
while (( $# )); do
    case "$1" in
        --case)
            (( $# >= 2 )) || usage_fail "--case needs a value"
            cases_csv=$2
            shift 2
            ;;
        --references)
            (( $# >= 2 )) || usage_fail "--references needs a path"
            references_arg=$2
            shift 2
            ;;
        *)
            usage_fail "unknown argument: $1"
            ;;
    esac
done
if [[ $cases_csv == all ]]; then
    selected_cases=("${all_cases[@]}")
else
    IFS=',' read -r -a requested <<<"$cases_csv"
    selected_cases=()
    for case_name in "${requested[@]}"; do
        case_name=${case_name//[[:space:]]/}
        [[ -n $case_name ]] || continue
        known=0
        for candidate in "${all_cases[@]}"; do
            [[ $candidate == "$case_name" ]] && known=1
        done
        (( known )) || usage_fail "unknown case: $case_name"
        selected_cases+=("$case_name")
    done
    (( ${#selected_cases[@]} > 0 )) || usage_fail "no cases selected"
fi
references=$(realpath -m "$references_arg")
if [[ ! -d $references || ! -f "$references/frames.sha256" ]]; then
    usage_fail "reference directory with frames.sha256 is missing: $references"
fi

build=$(realpath "$build_arg")
evidence=$(realpath -m "$evidence_arg")

physics_version=$(sed -n 's/.*kPhysicsVersion[[:space:]]*=[[:space:]]*\([0-9][0-9]*\);.*/\1/p' \
    "$repo/src/core/world.h" | head -n 1)
if [[ $physics_version != 8 ]]; then
    echo "physics version is '${physics_version:-unknown}', expected reference version 8" >&2
    exit 1
fi

if [[ -e $evidence ]]; then
    if [[ ! -d $evidence ]]; then
        echo "FAIL evidence path is not a directory: $evidence" >&2
        exit 2
    fi
    existing=$(ls -A -- "$evidence" 2>/dev/null || true)
    if [[ -n $existing ]]; then
        echo "FAIL refusing to reuse non-empty evidence directory (no deletion): $evidence" >&2
        exit 2
    fi
else
    mkdir -p -- "$evidence" || {
        echo "FAIL cannot create evidence directory: $evidence" >&2
        exit 2
    }
fi
mkdir -p "$evidence/runs"

if ! parent_session=$(gc_session_id_of "$$"); then
    echo "plasma-visual-parity.sh: cannot read current session id" >&2
    exit 1
fi
root=$(mktemp -d "${TMPDIR:-/tmp}/gc-parity.XXXXXX")

current_run=""
current_run_ev=""
current_work=""
current_wayland="$parity_wayland_display"
session_pid=""
current_session_id=""
session_active=0
parent_cleanup_failed=0
summary_written=0

stop_session_group() { # stop_session_group <fresh-session-pid>
    local sid=$1 i
    [[ -n $sid ]] || return 0
    kill -TERM -- "-$sid" 2>/dev/null || true
    for ((i = 0; i < 40; ++i)); do
        kill -0 -- "-$sid" 2>/dev/null || break
        sleep .1
    done
    kill -KILL -- "-$sid" 2>/dev/null || true
    for ((i = 0; i < 20; ++i)); do
        kill -0 -- "-$sid" 2>/dev/null || break
        sleep .1
    done
    if ! kill -0 -- "-$sid" 2>/dev/null; then
        wait "$sid" 2>/dev/null || true
    fi
}

teardown_run() { # teardown_run <run> <run-evidence> <work> <session-pid> <wayland-display> [session-id]
    local run=$1 run_ev=$2 work=$3 wayland=$5 session_id="${6:-}"
    trap '' INT TERM HUP
    local tfile="$run_ev/teardown.txt"
    local failed=0 survivors reap_status sock socket_status
    : > "$tfile" 2>/dev/null || true
    if [[ -z $session_id && -s "$work/session-id" ]]; then
        session_id=$(< "$work/session-id") || session_id=""
    fi
    if [[ ! $session_id =~ ^[1-9][0-9]*$ ]]; then
        session_id=""
        echo "FAIL teardown: private session id unavailable" >> "$tfile"
        failed=1
    else
        stop_session_group "$session_id"
        reap_status=0
        survivors=$(gc_reap_private_processes "$work/run" 3 "" \
            "$session_id") || reap_status=$?
        if (( reap_status != 0 )) || [[ -n $survivors ]]; then
            echo "FAIL teardown: leftover private processes remain: ${survivors:-unknown}" >> "$tfile"
            failed=1
        else
            echo "PASS teardown: no private processes remain" >> "$tfile"
        fi
    fi
    sock="$work/run/$wayland"
    socket_status=0
    gc_wait_private_socket_unbound "$sock" 3 || socket_status=$?
    if (( socket_status == 1 )); then
        echo "FAIL teardown: private Wayland socket still held" >> "$tfile"
        failed=1
    elif (( socket_status != 0 )); then
        echo "FAIL teardown: private socket scanner failed (status $socket_status)" >> "$tfile"
        failed=1
    elif [[ -e $sock || -S $sock ]]; then
        rm -f -- "$sock" 2>/dev/null || true
        if [[ -e $sock || -S $sock ]]; then
            echo "FAIL teardown: private Wayland socket remains: $sock" >> "$tfile"
            failed=1
        else
            echo "PASS teardown: private Wayland socket released" >> "$tfile"
        fi
    else
        echo "PASS teardown: private Wayland socket released" >> "$tfile"
    fi
    if (( failed )); then
        echo "RESULT: FAIL" >> "$tfile"
        echo "teardown failed; private root preserved: $root" >> "$tfile"
        parent_cleanup_failed=1
        cp -f "$tfile" "$evidence/teardown.txt" 2>/dev/null || true
        return 1
    fi
    echo "RESULT: PASS" >> "$tfile"
    cp -f "$tfile" "$evidence/teardown.txt" 2>/dev/null || true
    return 0
}

handle_signal() {
    exit "$1"
}

finish_parent() {
    local rc=$?
    trap - EXIT
    trap '' INT TERM HUP
    set +e
    if (( session_active )); then
        teardown_run "$current_run" "$current_run_ev" "$current_work" \
            "$session_pid" "$current_wayland" "$current_session_id"
        session_active=0
    fi
    if (( parent_cleanup_failed && rc == 0 )); then
        rc=1
    fi
    if (( rc != 0 && ! summary_written )) && [[ -d $evidence ]]; then
        {
            echo "FAIL  harness exited before its summary (status $rc)"
            if [[ -n $current_run ]]; then
                echo "FAIL  capture run $current_run did not complete (status $rc)"
            fi
            echo "RESULT: FAIL 0/1"
        } > "$evidence/summary.txt" 2>/dev/null || true
        summary_written=1
    fi
    if [[ -n $root && -e $root ]]; then
        if (( rc == 0 && ! parent_cleanup_failed )); then
            if ! rm -rf -- "$root" 2>/dev/null || [[ -e $root ]]; then
                {
                    echo "FAIL teardown: private root deletion failed: $root"
                    echo "NOTE teardown: private root preserved: $root"
                    echo "RESULT: FAIL"
                } > "$evidence/teardown.txt" 2>/dev/null || true
                if [[ -f $evidence/summary.txt ]]; then
                    {
                        echo "FAIL  teardown: private root deletion failed: $root"
                        echo "RESULT: FAIL 0/1"
                    } >> "$evidence/summary.txt" 2>/dev/null || true
                fi
                echo "teardown failed: private root deletion failed; private root preserved: $root" >&2
                rc=1
            fi
        else
            echo "private root preserved: $root" >&2
        fi
    fi
    exit "$rc"
}
trap finish_parent EXIT
trap 'handle_signal 130' INT
trap 'handle_signal 143' TERM
trap 'handle_signal 129' HUP

mkdir -p "$root/stage"
if ! cmake --install "$build" --prefix "$root/stage" \
    >"$evidence/install.log" 2>&1; then
    tail -60 "$evidence/install.log" >&2
    exit 1
fi
if [[ ! -x "$root/stage/bin/galactic-chaos-worldservice" ]]; then
    echo "staged WorldService binary is missing" >&2
    exit 1
fi
checkout_sha=$(git -C "$repo" rev-parse HEAD 2>/dev/null || echo unknown)
staged_sha256=$(sha256sum "$root/stage/bin/galactic-chaos-worldservice")
staged_sha256=${staged_sha256%% *}
{
    uname -sr
    lscpu | sed -n '/^Model name:/p'
    gc_run_host_probe "$root/host-probe" kwin_wayland --version
    gc_run_host_probe "$root/host-probe" plasmashell --version
    printf 'Checkout source git SHA: %s\n' "$checkout_sha"
    printf 'Checkout physics version (src/core/world.h kPhysicsVersion): %s\n' "$physics_version"
    printf 'Staged service SHA-256: %s\n' "$staged_sha256"
    printf 'Viewer reference directory: %s\n' "$references"
} >"$evidence/host.txt"

has_case() {
    local wanted=$1 candidate
    for candidate in "${selected_cases[@]}"; do
        [[ $candidate == "$wanted" ]] && return 0
    done
    return 1
}

write_plan() {
    local run=$1 mode=$2 seed=$3 outputs=$4 ticks=$5 extra=$6 world_config=$7
    local phases=$8
    PLAN_PATH="$evidence/runs/$run/plan.json" PLAN_MODE="$mode" \
    PLAN_SEED="$seed" PLAN_OUTPUTS="$outputs" PLAN_TICKS="$ticks" \
    PLAN_EXTRA="$extra" PLAN_WORLD_CONFIG="$world_config" \
    PLAN_PHASES="$phases" python3 - <<'PY'
import json, os
def numbers(value):
    return [int(item) for item in value.split() if item]
outputs = int(os.environ["PLAN_OUTPUTS"])
views = [{"id": f"Virtual-{i}", "x": i * 1920, "y": 0,
          "width": 1920, "height": 1080, "dpr": 1} for i in range(outputs)]
plan = {
    "mode": os.environ["PLAN_MODE"],
    "seed": int(os.environ["PLAN_SEED"]),
    "density": 1200,
    "scene": "survey",
    "views": views,
    "ticks": numbers(os.environ["PLAN_TICKS"]),
    "extra_state_ticks": numbers(os.environ["PLAN_EXTRA"]),
    "phases": [item for item in os.environ["PLAN_PHASES"].split(",") if item],
    "world_config": os.environ["PLAN_WORLD_CONFIG"] or None,
    "decorative_delay": 4.0,
    "big_bang_tick": 120,
    "late_join_tick": 600,
    "restart_offsets": [24, 120, 360],
    "seam_tick": 450,
    "motion_tick": 570,
    "quality": 0,
}
with open(os.environ["PLAN_PATH"], "w", encoding="utf-8") as out:
    out.write(json.dumps(plan, indent=2) + "\n")
PY
}

runs=()
if has_case passage || has_case starburst || has_case seam; then
    tick_set=()
    if has_case passage; then
        tick_set+=(3200 3333 3387 3568 3865)
    fi
    if has_case starburst; then
        tick_set+=(3387 3568 3748 3928 4108)
    fi
    if has_case seam; then
        tick_set+=(3200 3333 3387 3568)
    fi
    ticks=$(printf '%s\n' "${tick_set[@]}" | sort -nu | paste -sd' ' -)
    runs+=(seed8)
    mkdir -p "$evidence/runs/seed8"
    write_plan seed8 held 8 1 "$ticks" "" "" ""
fi
if has_case survey; then
    runs+=(survey)
    mkdir -p "$evidence/runs/survey"
    write_plan survey held 24301 1 "120 720" "" "" ""
fi
if has_case lifecycle; then
    runs+=(lifecycle)
    mkdir -p "$evidence/runs/lifecycle"
    write_plan lifecycle lifecycle 24301 2 "" "" \
        "dust-per-pixel=0.00006,star-formation-interval=1,collapse-seconds=8" \
        "big-bang,late-join,restart-24,restart-120,restart-360"
fi
if has_case dust-poor; then
    runs+=(dust-poor)
    mkdir -p "$evidence/runs/dust-poor"
    write_plan dust-poor held 126 1 "1230 1231 1550 1952" "3000" "" ""
fi
if has_case merger; then
    runs+=(merger)
    mkdir -p "$evidence/runs/merger"
    write_plan merger held 897 1 \
        "12871 12988 12989 12990 12991 12992 12993 12994 13111" "" "" ""
fi
if has_case seam-motion; then
    runs+=(seam-motion)
    mkdir -p "$evidence/runs/seam-motion"
    write_plan seam-motion seam-motion 107 2 "" "" "" ""
fi

cases_field=$(IFS=,; echo "${selected_cases[*]}")
runs_json='{'
for run in "${runs[@]}"; do
    [[ $runs_json == '{' ]] || runs_json+=','
    runs_json+="\"$run\": $(cat "$evidence/runs/$run/plan.json")"
done
runs_json+='}'
MANIFEST_PATH="$evidence/manifest.json" MANIFEST_CASES="$cases_field" \
MANIFEST_REFS="$references" MANIFEST_RUNS="$runs_json" \
MANIFEST_CHECKOUT="$checkout_sha" MANIFEST_STAGED="$staged_sha256" \
python3 - <<'PY'
import json, os
manifest = {
    "schema": 1,
    "physics_version": 8,
    "references": os.environ["MANIFEST_REFS"],
    "cases": os.environ["MANIFEST_CASES"].split(","),
    "runs": json.loads(os.environ["MANIFEST_RUNS"]),
    "host": {
        "checkout_sha": os.environ["MANIFEST_CHECKOUT"],
        "staged_service_sha256": os.environ["MANIFEST_STAGED"],
    },
}
with open(os.environ["MANIFEST_PATH"], "w", encoding="utf-8") as out:
    out.write(json.dumps(manifest, indent=2) + "\n")
PY

for run in "${runs[@]}"; do
    run_ev="$evidence/runs/$run"
    work="$root/work-$run"
    current_run=$run
    current_run_ev=$run_ev
    current_work=$work
    current_wayland="$parity_wayland_display"
    session_pid=""
    current_session_id=""
    session_active=0
    mkdir -p "$work/home" "$work/config" "$work/data/dbus-1/services" \
        "$work/cache" "$work/state" "$work/run" "$work/tmp" || exit 1
    chmod 700 "$work/home" "$work/config" "$work/data" "$work/cache" \
        "$work/state" "$work/run" "$work/tmp" || exit 1
    ln -sfn "$root/stage/share/plasma" "$work/data/plasma"
    if [[ -f /usr/share/dbus-1/services/org.kde.ActivityManager.service ]]; then
        cp /usr/share/dbus-1/services/org.kde.ActivityManager.service \
            "$work/data/dbus-1/services/"
    fi
    cat >"$work/bus.conf" <<BUS
<busconfig>
  <type>session</type>
  <listen>unix:tmpdir=$work/run</listen>
  <servicedir>$work/data/dbus-1/services</servicedir>
  <policy context="default">
    <allow send_destination="*"/>
    <allow receive_sender="*"/>
    <allow own="*"/>
  </policy>
</busconfig>
BUS
    echo "running isolated Plasma capture: $run"
    setsid --wait env GC_PARENT_SESSION_ID="$parent_session" bash -c '
        line=$(< "/proc/$$/stat") || exit 1
        rest=${line##*) }
        read -r _ _ _ session _ <<< "$rest"
        [[ $session == "$$" ]] || exit 1
        [[ $session != "${GC_PARENT_SESSION_ID:-}" ]] || exit 1
        printf "%s\n" "$$" > "$1" || exit 1
        shift
        exec "$@"
    ' bash "$work/session-id" env \
        -u DISPLAY -u WAYLAND_DISPLAY -u DBUS_SESSION_BUS_ADDRESS \
        -u DBUS_STARTER_ADDRESS -u DBUS_STARTER_BUS_TYPE \
        -u QML_IMPORT_PATH -u QML2_IMPORT_PATH -u QT_QUICK_BACKEND \
        -u SESSION_MANAGER -u KDEHOME -u XAUTHORITY -u ICEAUTHORITY \
        -u GALACTIC_CHAOS_TOPOLOGY -u GALACTIC_CHAOS_TOPOLOGY_JSON \
        -u GALACTIC_CHAOS_SPEED -u GALACTIC_CHAOS_SEED -u GALACTIC_CHAOS_WORLD_CONFIG \
        HOME="$work/home" \
        XDG_CONFIG_HOME="$work/config" \
        XDG_DATA_HOME="$work/data" \
        XDG_CACHE_HOME="$work/cache" \
        XDG_STATE_HOME="$work/state" \
        XDG_RUNTIME_DIR="$work/run" \
        TMPDIR="$work/tmp" \
        XDG_CONFIG_DIRS=/etc/xdg \
        XDG_DATA_DIRS=/usr/local/share:/usr/share \
        WAYLAND_DISPLAY="$current_wayland" \
        QT_QPA_PLATFORM=wayland \
        KDE_FULL_SESSION=true \
        XDG_CURRENT_DESKTOP=KDE \
        XDG_SESSION_TYPE=wayland \
        QT_LOGGING_RULES='galacticchaos.pacing.publish.debug=true;galacticchaos.pacing.paint.debug=true;galacticchaos.visual.cycle.debug=true' \
        QT_MESSAGE_PATTERN='%{category}: %{message}' \
        QSG_INFO=1 \
        QT_FORCE_STDERR_LOGGING=1 \
        GALACTIC_CHAOS_CAPTURE=1 \
        GC_PARITY_ROOT="$root" \
        GC_PARITY_EVIDENCE="$evidence" \
        GC_PARITY_WORK="$work" \
        GC_PARITY_SESSION_ID_FILE="$work/session-id" \
        dbus-run-session --config-file="$work/bus.conf" -- \
        bash "$repo/runtime/plasma-visual-parity.sh" --child "$run" \
        >"$run_ev/run.log" 2>&1 &
    session_pid=$!
    session_active=1
    for _ in {1..100}; do
        [[ -s $work/session-id ]] && break
        sleep .01
    done
    current_session_id=""
    if [[ -s $work/session-id ]]; then
        current_session_id=$(< "$work/session-id")
    fi
    status=0
    wait "$session_pid" || status=$?
    teardown_failed=0
    teardown_run "$run" "$run_ev" "$work" "$session_pid" \
        "$current_wayland" "$current_session_id" || teardown_failed=1
    session_active=0
    trap 'handle_signal 130' INT
    trap 'handle_signal 143' TERM
    trap 'handle_signal 129' HUP
    if (( status != 0 || teardown_failed )); then
        if (( status != 0 )); then
            echo "capture run $run failed (status $status):" >&2
            tail -80 "$run_ev/run.log" >&2 || true
        fi
        if (( teardown_failed )); then
            echo "capture run $run teardown failed:" >&2
            sed -n '1,20p' "$run_ev/teardown.txt" >&2 || true
        fi
        {
            if (( status != 0 )); then
                echo "FAIL  capture run $run exited $status"
            fi
            if (( teardown_failed )); then
                echo "FAIL  capture run $run teardown failed"
            fi
            echo "RESULT: FAIL 0/1"
        } | tee "$evidence/summary.txt" >&2
        summary_written=1
        exit 1
    fi
done

checker_args=("$evidence" --references "$references")
if [[ $cases_csv != all ]]; then
    checker_args+=(--case "$cases_csv")
fi
set +e
python3 "$repo/runtime/check-plasma-parity.py" "${checker_args[@]}" \
    | tee "$evidence/summary.txt"
status=${PIPESTATUS[0]}
set -e
summary_written=1
exit "$status"
