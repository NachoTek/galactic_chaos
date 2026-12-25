#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "$0")"
python3 receiver.py &
receiver_pid=$!
remote_source=$(base64 -w0 forward.py)
ssh -o BatchMode=yes -o ExitOnForwardFailure=yes \
  -o ServerAliveInterval=15 -o ServerAliveCountMax=2 \
  -R 127.0.0.1:18773:127.0.0.1:18773 opsdocker \
  "exec python3 -c \"import base64; exec(base64.b64decode('$remote_source'))\"" \
  < <(sleep infinity) &
ssh_pid=$!
trap 'kill "$receiver_pid" "$ssh_pid" 2>/dev/null || true' EXIT
wait -n "$receiver_pid" "$ssh_pid"
