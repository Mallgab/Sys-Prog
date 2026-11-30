#!/usr/bin/env bash
# valgrind.sh -- three chats under Valgrind (memcheck): messages, a 1 MiB
# file from a to b and c, then b leaves with SIGINT (Ctrl-C) and a and c by
# end of input. Every chat must report 0 errors and 0 bytes "definitely"
# or "possibly lost". ("Still reachable" blocks, if any, belong to the C
# library, e.g. its time zone cache for localtime_r; the summary is printed.)
#
#   bash tests/valgrind.sh      (Linux only: sudo apt install valgrind;
#                                not part of make test, takes about 40 s)
#
# No other chat may be running on this network.
# Exit status: the number of failed checks.
set -u
cd "$(dirname "$0")/.."
ROOT=$PWD
OUT=$ROOT/tests/out
CHAT=$ROOT/chat

if ! command -v valgrind > /dev/null; then
    echo "valgrind is not installed (Debian/Ubuntu/Kali: sudo apt install valgrind)"
    exit 1
fi
[ -x "$CHAT" ] || { echo "build ./chat first (make)"; exit 1; }

passed=0; failed=0
check() {   # check NAME GOT WANT
    if [ "$2" = "$3" ]; then echo "PASS $1"; passed=$((passed + 1))
    else echo "FAIL $1 (got '$2', want '$3')"; failed=$((failed + 1)); fi
}
count() { grep -c -E -- "$1" "$2" 2>/dev/null; }
VG=(valgrind --leak-check=full --show-leak-kinds=all --errors-for-leak-kinds=definite
    --error-exitcode=99)

rm -rf "$OUT/va" "$OUT/vb" "$OUT/vc"; mkdir -p "$OUT/va" "$OUT/vb" "$OUT/vc"
head -c 1048576 /dev/urandom > "$OUT/va/blob.bin"

# Valgrind makes each chat about 20x slower: generous sleeps.
( sleep 10; echo "hello from a"; sleep 2; echo "/file blob.bin"; sleep 18 ) |
    (cd "$OUT/va" && exec "${VG[@]}" --log-file="$OUT/va.vg" "$CHAT" --nick a) > "$OUT/va.log" 2>&1 &
pid_a=$!
( sleep 40 ) |
    (cd "$OUT/vb" && exec "${VG[@]}" --log-file="$OUT/vb.vg" "$CHAT" --nick b) > "$OUT/vb.log" 2>&1 &
pid_b=$!
( sleep 10; echo "hello from c"; sleep 20 ) |
    (cd "$OUT/vc" && exec "${VG[@]}" --log-file="$OUT/vc.vg" "$CHAT" --nick c) > "$OUT/vc.log" 2>&1 &
pid_c=$!

sleep 28; kill -INT "$pid_b"
wait "$pid_b"; status_b=$?
wait "$pid_a"; status_a=$?
wait "$pid_c"; status_c=$?

for me in a b c; do
    vg="$OUT/v$me.vg"
    check "$me: 2 peers joined"            "$(count '^\* [abc] joined$' "$OUT/v$me.log")" 2
    check "$me: valgrind 0 errors"         "$(count 'ERROR SUMMARY: 0 errors' "$vg")" 1
    check "$me: nothing definitely lost"   "$(count 'definitely lost: [1-9]' "$vg")" 0
    check "$me: nothing possibly lost"     "$(count 'possibly lost: [1-9]' "$vg")" 0
done
for me in b c; do
    check "$me: blob.bin hash OK" "$(count '^\* received downloads/blob\.bin \(1048576 bytes, hash OK\)$' "$OUT/v$me.log")" 1
done
check "a exit status" "$status_a" 0
check "b exit status (SIGINT)" "$status_b" 0
check "c exit status" "$status_c" 0

for me in a b c; do echo "v$me: $(grep -E 'in use at exit|ERROR SUMMARY' "$OUT/v$me.vg" | sed 's/^==[0-9]*== *//' | tr '\n' ' ')"; done
echo "valgrind: $passed passed, $failed failed"
if [ "$failed" -ne 0 ]; then
    for me in a b c; do echo "--- v$me.log"; cat "$OUT/v$me.log"; echo "--- v$me.vg (end)"; tail -20 "$OUT/v$me.vg"; done
fi
exit "$failed"
