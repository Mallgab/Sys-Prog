#!/usr/bin/env bash
# smoke.sh -- the minimum task on one machine: two chats started with no
# address find each other, connect, and each receives the other's message.
#
#   bash tests/smoke.sh                 (make test runs it)
#   ARGS=--plain bash tests/smoke.sh    the same without encryption
#
# No other chat may be running on this network (it would join the test).
# Exit status: the number of failed checks.
set -u
cd "$(dirname "$0")/.."
OUT=tests/out
mkdir -p "$OUT"
CHAT=${CHAT:-./chat}
ARGS=${ARGS:-}                  # extra options for both chats, e.g. --plain

passed=0; failed=0
check() {   # check NAME GOT WANT
    if [ "$2" = "$3" ]; then echo "PASS $1"; passed=$((passed + 1))
    else echo "FAIL $1 (got '$2', want '$3')"; failed=$((failed + 1)); fi
}
count() { grep -c -E -- "$1" "$2" 2>/dev/null; }
# Kills the command after N seconds (portable: no timeout(1) on macOS).
with_timeout() { perl -e 'alarm shift; exec @ARGV' "$@"; }

# Each chat gets its line on stdin after 5 s (time to discover and connect),
# then stdin stays open 3 s more so the other's message can arrive, then
# EOF makes it leave cleanly.
( sleep 5; echo "hello from a"; sleep 3 ) |
    with_timeout 20 "$CHAT" --nick a $ARGS > "$OUT/a.log" 2> "$OUT/a.err" &
pid_a=$!
( sleep 5; echo "hello from b"; sleep 3 ) |
    with_timeout 20 "$CHAT" --nick b $ARGS > "$OUT/b.log" 2> "$OUT/b.err" &
pid_b=$!
wait "$pid_a"; status_a=$?
wait "$pid_b"; status_b=$?

check "a found b (discovery)"         "$(count '^\* found b at ' "$OUT/a.log")" 1
check "b found a (discovery)"         "$(count '^\* found a at ' "$OUT/b.log")" 1
check "a: b joined (TCP + HELLO)"     "$(count '^\* b joined$' "$OUT/a.log")" 1
check "b: a joined (TCP + HELLO)"     "$(count '^\* a joined$' "$OUT/b.log")" 1
check "a received b's message once"   "$(count '^\[[0-9:]{8}\] <b>: hello from b$' "$OUT/a.log")" 1
check "b received a's message once"   "$(count '^\[[0-9:]{8}\] <a>: hello from a$' "$OUT/b.log")" 1
check "a exit status"                 "$status_a" 0
check "b exit status"                 "$status_b" 0
check "a shut down cleanly"           "$(count '^\* bye$' "$OUT/a.log")" 1
check "b shut down cleanly"           "$(count '^\* bye$' "$OUT/b.log")" 1

echo "smoke${ARGS:+ ($ARGS)}: $passed passed, $failed failed"
[ "$failed" -eq 0 ] || { echo "--- a.log"; cat "$OUT/a.log"; echo "--- b.log"; cat "$OUT/b.log"; }
exit "$failed"
