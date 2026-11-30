#!/usr/bin/env bash
# crypto.sh -- chats that do not share a key never talk, and say so once.
#   a uses --key one, b uses --key two, c uses --plain
# Every pair must be refused on both sides (a wrong MAC, or a HELLO that is
# not plain text), nobody joins, no message is shown, and the refusal is
# printed ONCE per pair even though beacons keep coming every 2 s.
#
#   bash tests/crypto.sh       (make test runs it; takes about 10 s)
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
TIMEOUT=(perl -e 'alarm shift; exec @ARGV')

( sleep 5; echo "secret from a"; sleep 5 ) |
    "${TIMEOUT[@]}" 20 "$CHAT" --nick a --key one > "$OUT/ka.log" 2> "$OUT/ka.err" &
pid_a=$!
( sleep 5; echo "secret from b"; sleep 5 ) |
    "${TIMEOUT[@]}" 20 "$CHAT" --nick b --key two > "$OUT/kb.log" 2> "$OUT/kb.err" &
pid_b=$!
( sleep 5; echo "secret from c"; sleep 5 ) |
    "${TIMEOUT[@]}" 20 "$CHAT" --nick c --plain   > "$OUT/kc.log" 2> "$OUT/kc.err" &
pid_c=$!
wait "$pid_a"; status_a=$?
wait "$pid_b"; status_b=$?
wait "$pid_c"; status_c=$?

for me in a b c; do
    log="$OUT/k$me.log"
    check "$me: nobody joined"              "$(count ' joined$' "$log")" 0
    check "$me: no message shown"           "$(count '^\[[0-9:]{8}\] <' "$log")" 0
    check "$me: refused each other chat once" "$(count '^\* refused ' "$log")" 2
done
check "a: says it is encrypted"  "$(count '^\* encrypted \(XChaCha20-Poly1305, your --key\)$' "$OUT/ka.log")" 1
check "c: says it is plain text" "$(count '^\* PLAIN TEXT ' "$OUT/kc.log")" 1
check "a exit status" "$status_a" 0
check "b exit status" "$status_b" 0
check "c exit status" "$status_c" 0

echo "crypto: $passed passed, $failed failed"
if [ "$failed" -ne 0 ]; then
    for me in a b c; do echo "--- k$me.log"; cat "$OUT/k$me.log"; done
fi
exit "$failed"
