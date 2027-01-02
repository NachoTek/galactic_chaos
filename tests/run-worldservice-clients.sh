#!/usr/bin/env bash
# Client proof against the real simulation-backed WorldService (Ticket #20).
# All calls run on the disposable session bus supplied by CTest.
set -euo pipefail
: "${WORLDSERVICE:?WORLDSERVICE must point at the built service binary}"
: "${CLIENT:?CLIENT must point at the built client binary}"
svc=""
ulimit -c 0

stop_service() {
    if [ -n "$svc" ]; then
        kill "$svc" 2>/dev/null || true
        wait "$svc" 2>/dev/null || true
        svc=""
        # Do not let the next scenario start while the old owner is still
        # registered on the private bus.
        local i
        for i in $(seq 1 100); do
            if ! gdbus call --session --dest org.freedesktop.DBus \
                --object-path /org/freedesktop/DBus \
                --method org.freedesktop.DBus.NameHasOwner \
                org.nachotek.GalacticChaos.WorldService 2>/dev/null | grep -q true; then
                break
            fi
            sleep .05
        done
    fi
}
trap stop_service EXIT

wait_for_owner() {
    local i
    for i in $(seq 1 100); do
        if gdbus call --session --dest org.freedesktop.DBus \
            --object-path /org/freedesktop/DBus \
            --method org.freedesktop.DBus.NameHasOwner \
            org.nachotek.GalacticChaos.WorldService 2>/dev/null | grep -q true; then
            return 0
        fi
        sleep .05
    done
    echo "WorldService never appeared on the bus" >&2
    return 1
}

wait_for_live_snapshot() {
    local i
    for i in $(seq 1 100); do
        if "$CLIENT" read 2>/dev/null; then
            return 0
        fi
        sleep .05
    done
    echo "WorldService never served a live Snapshot" >&2
    return 1
}

start_service() {
    local seed=$1
    # The service defers topology to the first client; these protocol proofs
    # explicitly opt in to the built-in fixture. Horizon capture is off so the
    # scene does not race dense-scene Star removals (#78). A slower speed keeps
    # the known seeded lifecycle ticks observable without opening a change-log
    # gap: the logical tick sequence is identical at every speed.
    "$WORLDSERVICE" --default-topology --density 64 --log-ticks 32 \
        --world-config black-hole-horizon-scale=0 --seed "$seed" --speed 0.25 &
    svc=$!
    # Wait for the service to own its bus name before anything calls it. A call
    # to a name nobody owns makes the bus start whatever the host has installed
    # under that name, and that copy then races this one for the name (#36).
    # Asking the daemon does not touch the name; a fixed sleep races on slow
    # runs.
    wait_for_owner
    wait_for_live_snapshot
}

start_deferred_service() {
    local seed=$1
    "$WORLDSERVICE" --density 64 --log-ticks 32 \
        --world-config black-hole-horizon-scale=0 --seed "$seed" --speed 0.25 &
    svc=$!
    # The service defers World generation for up to 10 s waiting for the first
    # SetTopology(); waiting for the owner never calls the well-known name.
    wait_for_owner
}

run_protocol_checks() {
    "$CLIENT" stable
    # QueryDelta catch-up from the cursor and gap/fallback signalling.
    "$CLIENT" delta
    # Advancing snapshots replay through the second tick and share moving IDs.
    "$CLIENT" motion
}

seed_birth=12332787361993376026
seed_merger=7377132307322161639

# Additive RefreshTopology contract on a deferred service: first writer only,
# strict validation, atomic view update, World continuity and no transfer after
# the writer connection disconnects or reconnects.
start_deferred_service "$seed_birth"
"$CLIENT" topology-refresh
stop_service

# Seed with a known birth at world tick 182 (Star 4446). A snapshot before the
# birth and one after it must replay through QueryDelta to exact membership.
start_service "$seed_birth"
"$CLIENT" lifecycle 182 add 4446
run_protocol_checks
"$CLIENT" topology-explicit
stop_service

# Seed with births 4447/4448 at tick 182 and a merger removing Star 2942 at
# tick 308. Exercise both lifecycle crossings in the same service lifetime.
start_service "$seed_merger"
"$CLIENT" lifecycle 182 add 4447 4448
"$CLIENT" lifecycle 308 remove 2942
run_protocol_checks
stop_service
