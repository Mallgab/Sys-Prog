#!/usr/bin/env bash
# group.sh -- group chat: three chats on one machine form a full mesh
# (every pair has one TCP connection), every message reaches both others
# exactly once, and both ways of leaving are noticed exactly once:
#   c is killed with kill -9 (no BYE; the kernel closes its sockets)
#   b gets SIGINT, the same signal as Ctrl-C (sends BYE, exits cleanly)
#
#   bash tests/group.sh        (make test runs it; takes about 22 s)
#
# Timeline (seconds):  0 start a b c   5 each sends a line   6 a types /peers
#                      8 kill -9 c     10 SIGINT b           21 a's stdin ends
# a keeps running past 18 s, so the 10 s beacon timeout for c and b has
# passed: that checks the timeout does not print a second "left" line.
#
# No other chat may be running on this network (it would join the test).
# Exit status: the number of failed checks.
set -u
cd "$(dirname "$0")/.."
OUT=tests/out
mkdir -p "$OUT"
CHAT=${CHAT:-./chat}

passed=0; failed=0
check() {   # check NAME GOT WANT
    if [ "$2" = "$3" ]; then echo "PASS $1"; passed=$((passed + 1))
    else echo "FAIL $1 (got '$2', want '$3')"; failed=$((failed + 1)); fi
}
count() { grep -c -E -- "$1" "$2" 2>/dev/null; }
# Kills the command after N seconds (portable: no timeout(1) on macOS).
# Not a shell function: bash would run a function in a forked subshell and
# $! would be that subshell. A plain command in a pipeline is exec()ed, and
# perl exec()s the chat, so $! is the chat's own pid (needed for kill).
TIMEOUT=(perl -e 'alarm shift; exec @ARGV')
( sleep 5; echo "hello from a"; sleep 1; echo "/peers"; sleep 15 ) |
    "${TIMEOUT[@]}" 40 "$CHAT" --nick a > "$OUT/ga.log" 2> "$OUT/ga.err" &
pid_a=$!
( sleep 5; echo "hello from b"; sleep 10 ) |
    "${TIMEOUT[@]}" 40 "$CHAT" --nick b > "$OUT/gb.log" 2> "$OUT/gb.err" &
pid_b=$!
( sleep 5; echo "hello from c"; sleep 10 ) |
    "${TIMEOUT[@]}" 40 "$CHAT" --nick c > "$OUT/gc.log" 2> "$OUT/gc.err" &
pid_c=$!

sleep 8;  kill -9   "$pid_c"
sleep 2;  kill -INT "$pid_b"
{ wait "$pid_c"; } 2>/dev/null; status_c=$?   # hide bash's "Killed: 9"
wait "$pid_b"; status_b=$?
wait "$pid_a"; status_a=$?

for me in a b c; do
    log="$OUT/g$me.log"
    others=$(echo a b c | tr ' ' '\n' | grep -v "$me")
    check "$me: 2 peers joined (full mesh)" "$(count '^\* [abc] joined$' "$log")" 2
    for o in $others; do
        check "$me received $o's message once" \
              "$(count "^\[[0-9:]{8}\] <$o>: hello from $o\$" "$log")" 1
    done
done
check "a: /peers lists b and c"       "$(count '^\* [bc] \(id [0-9a-f]{8}\) at ' "$OUT/ga.log")" 2
check "a: c left once (kill -9)"      "$(count '^\* c left$' "$OUT/ga.log")" 1
check "a: b left once (Ctrl-C)"       "$(count '^\* b left$' "$OUT/ga.log")" 1
check "b: c left once (kill -9)"      "$(count '^\* c left$' "$OUT/gb.log")" 1
check "b exit status after SIGINT"    "$status_b" 0
check "b shut down cleanly"           "$(count '^\* bye$' "$OUT/gb.log")" 1
check "c was killed (status 137)"     "$status_c" 137
check "a exit status"                 "$status_a" 0
check "a shut down cleanly"           "$(count '^\* bye$' "$OUT/ga.log")" 1

echo "group: $passed passed, $failed failed"
if [ "$failed" -ne 0 ]; then
    for me in a b c; do echo "--- g$me.log"; cat "$OUT/g$me.log"; done
fi
exit "$failed"
