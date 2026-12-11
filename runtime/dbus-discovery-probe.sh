#!/usr/bin/env bash
# runtime/dbus-discovery-probe.sh — what a session bus does with a D-Bus
# activation file that appears *after* the bus started.
#
# Issue #30 observed the live bus reporting
# org.nachotek.GalacticChaos.WorldService as "not activatable" after a
# mid-session install. This probe answers the narrow bus question on a
# disposable dbus-daemon session (the same implementation dbus-run-session, and
# therefore the nested harness, uses):
#
#   case before_start  the .service file is in place before the bus starts
#   case after_start   the .service file is added while the bus is running,
#                      then the bus is asked to reload (SIGHUP)
#
# It prints key=value lines and never touches the live session: every case runs
# under its own dbus-run-session with a private XDG_DATA_HOME.
#
# Exit status 0 when the before_start case activates (the bus contract every
# install relies on). The after_start case is reported as observed, not
# prescribed: dbus-daemon 1.16 re-scans the service directory on an activation
# request, so a late file can activate even while ListActivatableNames is stale.
set -uo pipefail

PROBE_NAME=org.gc.DiscoveryProbe
PROBE_OBJ=/org/gc/DiscoveryProbe
PROBE_IFACE=org.gc.DiscoveryProbe
STUB_DIR=$(mktemp -d "${TMPDIR:-/tmp}/gc-dbus-probe-XXXXXX")
trap 'rm -rf "$STUB_DIR"' EXIT

# Activated process: owns the name and answers Ping. dbus-python and GLib live
# in the distro site-packages on this host, not on the default sys.path.
cat > "$STUB_DIR/stub.py" <<'PY'
import sys
sys.path.insert(0, "/usr/lib/python3.14/site-packages")
import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

DBusGMainLoop(set_as_default=True)


class Probe(dbus.service.Object):
    @dbus.service.method("org.gc.DiscoveryProbe", out_signature="s")
    def Ping(self):
        return "pong"


bus = dbus.SessionBus()
dbus.service.BusName("org.gc.DiscoveryProbe", bus)
Probe(bus, "/org/gc/DiscoveryProbe")
GLib.MainLoop().run()
PY
cat > "$STUB_DIR/stub.sh" <<EOF
#!/bin/sh
export PYTHONPATH="/usr/lib/python3.14/site-packages\${PYTHONPATH:+:\$PYTHONPATH}"
exec python3 "$STUB_DIR/stub.py"
EOF
chmod +x "$STUB_DIR/stub.sh"

write_service() { # write_service <data-home>
    mkdir -p "$1/dbus-1/services"
    cat > "$1/dbus-1/services/$PROBE_NAME.service" <<EOF
[D-BUS Service]
Name=$PROBE_NAME
Exec=$STUB_DIR/stub.sh
EOF
}

list_activatable() {
    gdbus call --session --dest org.freedesktop.DBus \
        --object-path /org/freedesktop/DBus \
        --method org.freedesktop.DBus.ListActivatableNames 2>/dev/null
}
has_activatable() {
    list_activatable | grep -q "$PROBE_NAME"
}
ping() {
    timeout 10s gdbus call --session --dest "$PROBE_NAME" \
        --object-path "$PROBE_OBJ" --method "$PROBE_IFACE.Ping" 2>&1
}
bus_pid() {
    gdbus call --session --dest org.freedesktop.DBus \
        --object-path /org/freedesktop/DBus \
        --method org.freedesktop.DBus.GetConnectionUnixProcessID \
        org.freedesktop.DBus 2>/dev/null | sed -n 's/.*uint32 \([0-9]*\).*/\1/p'
}
report_dirs() {
    echo "XDG_DATA_HOME=${XDG_DATA_HOME:-<unset>}"
    echo "XDG_DATA_DIRS=${XDG_DATA_DIRS:-<unset> (default /usr/local/share:/usr/share)}"
    echo "service_file=$XDG_DATA_HOME/dbus-1/services/$PROBE_NAME.service"
}

case_before() {
    echo "== case before_start =="
    report_dirs
    echo "activatable_before=$(has_activatable && echo yes || echo no)"
    local out; out=$(ping)
    echo "ping=$out"
    case "$out" in
        *pong*) echo "activation_before_start=ok"; return 0 ;;
        *)      echo "activation_before_start=fail"; return 1 ;;
    esac
}
export -f case_before write_service list_activatable has_activatable ping bus_pid report_dirs
export PROBE_NAME PROBE_OBJ PROBE_IFACE STUB_DIR

case_after() {
    echo "== case after_start =="
    report_dirs
    echo "activatable_before_add=$(has_activatable && echo yes || echo no)"
    write_service "$XDG_DATA_HOME"
    echo "file_added=yes"
    echo "activatable_after_add=$(has_activatable && echo yes || echo no)"
    local out; out=$(ping)
    echo "ping_after_add=$out"
    echo "activation_after_add=$(case "$out" in *pong*) echo ok ;; *) echo fail ;; esac)"
    local pid; pid=$(bus_pid)
    echo "bus_pid=$pid"
    if [ -n "$pid" ]; then
        kill -HUP "$pid" 2>/dev/null || true
        sleep 0.5
        echo "reload=SIGHUP sent"
    fi
    echo "activatable_after_reload=$(has_activatable && echo yes || echo no)"
    out=$(ping)
    echo "ping_after_reload=$out"
    echo "activation_after_reload=$(case "$out" in *pong*) echo ok ;; *) echo fail ;; esac)"
}
export -f case_after

echo "bus_impl=$(dbus-daemon --version 2>&1 | head -1)"
echo "dbus_broker_installed=$(command -v dbus-broker-launch >/dev/null && echo yes || echo no)"

# --- case before_start: file exists before the bus launches ------------------
D1=$(mktemp -d "${TMPDIR:-/tmp}/gc-bus-before-XXXXXX")
write_service "$D1"
XDG_DATA_HOME="$D1" XDG_DATA_DIRS=/usr/local/share:/usr/share \
    dbus-run-session -- bash -c 'case_before'
rc_before=$?
rm -rf "$D1"

# --- case after_start: file appears while the bus is running ----------------
D2=$(mktemp -d "${TMPDIR:-/tmp}/gc-bus-after-XXXXXX")
XDG_DATA_HOME="$D2" XDG_DATA_DIRS=/usr/local/share:/usr/share \
    dbus-run-session -- bash -c 'case_after'
rc_after=$?
rm -rf "$D2"

echo "exit_before=$rc_before exit_after=$rc_after"
if [ "$rc_before" -eq 0 ] && [ "$rc_after" -eq 0 ]; then
    exit 0
fi
exit 1
