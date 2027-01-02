#!/usr/bin/env bash
# Negative test for the harness verdict contract.
#
# Wave 5's failure mode: a caller reported exit 0 because its *wrapper* (a
# `tail` pipeline) succeeded, while the harness's real failure was buried in
# the log. The harness now writes $EV/summary.txt and its own process status is
# the verdict. This test forces one deliberate failing check and asserts:
#
#   1. the harness exits with status 1,
#   2. the sole deliberate failure is recorded (passed: 1 failed: 1), and
#   3. summary.txt and the last stdout line both end `RESULT: FAIL 1/2`.
#
# It runs --self-test, which routes through the shared verdict writer before
# any private session is created, so it works on a Plasma-free CI runner.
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

check "$([ "$status" -eq 1 ] && echo 1 || echo 0)" \
      "harness exits with status 1 when the sole deliberate check fails (status $status)"

LAST_LINE=$(awk 'NF { last = $0 } END { print last }' "$LOG")
check "$([ "$LAST_LINE" = "RESULT: FAIL 1/2" ] && echo 1 || echo 0)" \
      "the last stdout line is exactly RESULT: FAIL 1/2 ('$LAST_LINE')"

check "$(grep -q '^FAIL  self-test: synthetic failing check (deliberate)$' "$LOG" \
        && [ "$(grep -c '^FAIL  ' "$LOG")" -eq 1 ] && echo 1 || echo 0)" \
      "stdout records exactly the sole deliberate failure"

EV=$(sed -n 's/^evidence: //p' "$LOG" | head -n 1)
check "$([ -n "$EV" ] && [ -f "$EV/summary.txt" ] && echo 1 || echo 0)" \
      "summary.txt was written to disk ($EV/summary.txt)"

if [ -f "$EV/summary.txt" ]; then
    SUMMARY_LAST=$(awk 'NF { last = $0 } END { print last }' "$EV/summary.txt")
    check "$([ "$SUMMARY_LAST" = "RESULT: FAIL 1/2" ] && echo 1 || echo 0)" \
          "summary.txt ends with exactly RESULT: FAIL 1/2 ('$SUMMARY_LAST')"
    check "$(grep -qE '^passed: 1  failed: 1  skipped: [0-9]+$' "$EV/summary.txt" && echo 1 || echo 0)" \
          "summary.txt records exactly the injected failure"
    check "$(grep -q '^FAIL  self-test: synthetic failing check (deliberate)$' "$EV/summary.txt" \
            && [ "$(grep -c '^FAIL  ' "$EV/summary.txt")" -eq 1 ] && echo 1 || echo 0)" \
          "summary.txt records exactly the sole deliberate failure"
    check "$(grep -q '^exit code: 1$' "$EV/summary.txt" && echo 1 || echo 0)" \
          "summary.txt records exit code 1"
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
