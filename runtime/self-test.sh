#!/usr/bin/env bash
# Negative test for the harness verdict contract.
#
# Wave 5's failure mode: a caller reported exit 0 because its *wrapper* (a
# `tail` pipeline) succeeded, while the harness's real failure was buried in
# the log. The harness now writes $EV/summary.txt and its own process status is
# the verdict. This test forces one deliberate failing check and asserts both:
#
#   1. the harness exits non-zero, and
#   2. summary.txt and the last stdout line both carry `RESULT: FAIL ...`.
#
# It runs --self-test, which stops before the build/compositor, so it works on
# a Plasma-free CI runner.
set -uo pipefail

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
LOG=$(mktemp "${TMPDIR:-/tmp}/gc-selftest-XXXXXX.log")
failures=0

check() { # check <ok> <message>
    if [ "$1" = 1 ]; then
        echo "PASS  $2"
    else
        echo "FAIL  $2"
        failures=$((failures + 1))
    fi
}

timeout -k 15 120 bash "$REPO/runtime/nested-plasma-check.sh" --self-test > "$LOG" 2>&1
status=$?

check "$([ "$status" -ne 0 ] && echo 1 || echo 0)" \
      "harness exits non-zero when a check fails (status $status)"

LAST_LINE=$(awk 'NF { last = $0 } END { print last }' "$LOG")
check "$(printf '%s' "$LAST_LINE" | grep -qE '^RESULT: FAIL [0-9]+/[0-9]+$' && echo 1 || echo 0)" \
      "the last stdout line is a RESULT verdict ('$LAST_LINE')"

EV=$(sed -n 's/^evidence: //p' "$LOG" | head -n 1)
check "$([ -n "$EV" ] && [ -f "$EV/summary.txt" ] && echo 1 || echo 0)" \
      "summary.txt was written to disk ($EV/summary.txt)"

if [ -f "$EV/summary.txt" ]; then
    check "$(grep -qE '^RESULT: FAIL [0-9]+/[0-9]+$' "$EV/summary.txt" && echo 1 || echo 0)" \
          "summary.txt ends with the same RESULT verdict"
    check "$(grep -qE '^passed: [0-9]+  failed: 1  skipped: [0-9]+$' "$EV/summary.txt" && echo 1 || echo 0)" \
          "summary.txt records exactly the injected failure"
    check "$(grep -qE '^exit code: [1-9]' "$EV/summary.txt" && echo 1 || echo 0)" \
          "summary.txt records a non-zero exit code"
    check "$(grep -q 'phases:' "$EV/summary.txt" && grep -q 's (final)$' "$EV/summary.txt" \
            && echo 1 || echo 0)" \
          "summary.txt records per-phase seconds"
fi

echo "self-test: status=$status last='$LAST_LINE'"
if [ "$failures" -eq 0 ]; then
    echo "self-test: OK: failure propagates to the process status and to summary.txt"
    rm -f "$LOG"
    exit 0
fi
echo "self-test: $failures failure(s); log kept at $LOG"
exit 1
