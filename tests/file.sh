#!/usr/bin/env bash
# file.sh -- /file between two chats, encrypted. Checks:
#   a small text file, a 5 MiB random file and an empty file arrive with
#   the same bytes (cmp) and "hash OK"; sending the same name again gives
#   name-1.ext instead of overwriting; a missing file is refused locally;
#   b sends 5 MiB to a AT THE SAME TIME as a sends 5 MiB to b (with
#   blocking writes this could hang both chats); and a chat line sent while
#   the files are moving still arrives.
#
#   bash tests/file.sh        (make test runs it; takes about 14 s)
#
# Each chat runs in its own folder under tests/out/, so each has its own
# downloads/. No other chat may be running on this network.
# Exit status: the number of failed checks.
set -u
cd "$(dirname "$0")/.."
ROOT=$PWD
OUT=$ROOT/tests/out
CHAT=${CHAT:-$ROOT/chat}
case "$CHAT" in /*) ;; *) CHAT=$ROOT/$CHAT ;; esac    # the chats run elsewhere

passed=0; failed=0
check() {   # check NAME GOT WANT
    if [ "$2" = "$3" ]; then echo "PASS $1"; passed=$((passed + 1))
    else echo "FAIL $1 (got '$2', want '$3')"; failed=$((failed + 1)); fi
}
count() { grep -c -E -- "$1" "$2" 2>/dev/null; }
same() { cmp -s "$1" "$2" && echo same || echo different; }
TIMEOUT=(perl -e 'alarm shift; exec @ARGV')

rm -rf "$OUT/fa" "$OUT/fb" "$OUT/files"
mkdir -p "$OUT/fa" "$OUT/fb" "$OUT/files"
F=$OUT/files
printf 'hello file\nsecond line\n' > "$F/note.txt"
head -c 5242880 /dev/urandom > "$F/big.bin"
head -c 5242880 /dev/urandom > "$F/big_b.bin"
: > "$F/empty.dat"

# a: sends big.bin, then (one at a time) the others; b: sends big_b.bin
# at the same moment, then a chat line while both files are moving.
( sleep 4; echo "/file $F/big.bin"; sleep 3
  echo "/file $F/note.txt"; sleep 1
  echo "/file $F/empty.dat"; sleep 1
  echo "/file $F/note.txt"; sleep 1
  echo "/file $F/missing.txt"; sleep 3 ) |
    (cd "$OUT/fa" && exec "${TIMEOUT[@]}" 30 "$CHAT" --nick a) > "$OUT/fa.log" 2> "$OUT/fa.err" &
pid_a=$!
( sleep 4; echo "/file $F/big_b.bin"; echo "typed during the transfer"; sleep 9 ) |
    (cd "$OUT/fb" && exec "${TIMEOUT[@]}" 30 "$CHAT" --nick b) > "$OUT/fb.log" 2> "$OUT/fb.err" &
pid_b=$!
wait "$pid_a"; status_a=$?
wait "$pid_b"; status_b=$?

A=$OUT/fa/downloads; B=$OUT/fb/downloads
check "b: big.bin hash OK"          "$(count '^\* received downloads/big\.bin \(5242880 bytes, hash OK\)$' "$OUT/fb.log")" 1
check "b: big.bin same bytes"       "$(same "$F/big.bin" "$B/big.bin")" same
check "a: big_b.bin hash OK (both directions at once)" \
      "$(count '^\* received downloads/big_b\.bin \(5242880 bytes, hash OK\)$' "$OUT/fa.log")" 1
check "a: big_b.bin same bytes"     "$(same "$F/big_b.bin" "$A/big_b.bin")" same
check "b: note.txt hash OK"         "$(count '^\* received downloads/note\.txt \(23 bytes, hash OK\)$' "$OUT/fb.log")" 1
check "b: note.txt same bytes"      "$(same "$F/note.txt" "$B/note.txt")" same
check "b: second note.txt -> note-1.txt" \
      "$(count '^\* received downloads/note-1\.txt \(23 bytes, hash OK\)$' "$OUT/fb.log")" 1
check "b: note-1.txt same bytes"    "$(same "$F/note.txt" "$B/note-1.txt")" same
check "b: empty.dat hash OK"        "$(count '^\* received downloads/empty\.dat \(0 bytes, hash OK\)$' "$OUT/fb.log")" 1
check "b: empty.dat is empty"       "$(wc -c < "$B/empty.dat" | tr -d ' ')" 0
check "a: sender reports each send" "$(count '^\* sent (big\.bin|note\.txt|empty\.dat) to b ' "$OUT/fa.log")" 4
check "a: missing file refused"     "$(count '^\* cannot send .*missing\.txt: ' "$OUT/fa.log")" 1
check "a: chat line arrived during the transfer" \
      "$(count '^\[[0-9:]{8}\] <b>: typed during the transfer$' "$OUT/fa.log")" 1
check "b: only the 4 files in downloads/" "$(ls "$B" | wc -l | tr -d ' ')" 4
check "a exit status" "$status_a" 0
check "b exit status" "$status_b" 0

echo "file: $passed passed, $failed failed"
if [ "$failed" -ne 0 ]; then
    for me in a b; do echo "--- f$me.log"; cat "$OUT/f$me.log"; echo "--- f$me.err"; cat "$OUT/f$me.err"; done
fi
exit "$failed"
