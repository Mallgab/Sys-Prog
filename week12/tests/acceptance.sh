#!/usr/bin/env bash
# acceptance.sh -- reproduces the grader's week 12 checks (rung 1).
# Run from anywhere: bash week12/tests/acceptance.sh  (or: make acceptance)
# Works on Linux and macOS (bash 3.2). Checks that need a tool this machine
# lacks (valgrind; ulimit -v on macOS) print SKIP instead of failing.
# Uses TCP ports 47475-47480 on 127.0.0.1; they must be free.
set -u
cd "$(dirname "$0")/.."          # week12/
OUT=tests/out
mkdir -p "$OUT"

passed=0; failed=0; skipped=0

pass() { echo "PASS $1"; passed=$((passed + 1)); }
fail() { echo "FAIL $1"; failed=$((failed + 1)); }
skip() { echo "SKIP $1"; skipped=$((skipped + 1)); }

# expect NAME GOT WANT
expect() {
    if [ "$2" = "$3" ]; then pass "$1"; else fail "$1 (got '$2', want '$3')"; fi
}

# count PATTERN FILE: number of lines matching an extended regex
count() { grep -c -E "$1" "$2" 2>/dev/null; }

# with_timeout SECONDS CMD...: kill CMD with SIGALRM after SECONDS
# (macOS has no timeout(1); perl's alarm survives exec).
with_timeout() { perl -e 'alarm shift; exec @ARGV' "$@"; }

# ------------------------------------------------------------------ 1
echo "== 1. build with zero warnings"
make clean >/dev/null
mkdir -p "$OUT"                  # make clean removes tests/out
make 2>&1 | tee "$OUT/build.log" >/dev/null
expect "1 warnings" "$(grep -c 'warning:' "$OUT/build.log")" 0
if [ ! -x ./chat ] || [ ! -x ./framedump ]; then
    fail "1 build produced chat and framedump"
    echo "acceptance: $passed passed, $failed failed, $skipped skipped"
    exit 1
fi

# ------------------------------------------------------------------ 2
echo "== 2. rung 1: two chats exchange one message each"
( sleep 2; echo hello from a; sleep 5 ) |
    ./chat --nick a --port 47475 --seconds 8 > "$OUT/a.log" &
sleep 1
( sleep 2; echo hello from b; sleep 2 ) |
    ./chat --nick b --port 47476 --connect 127.0.0.1:47475 --seconds 5 > "$OUT/b.log"
wait
expect "2 a got b's message" \
    "$(count '^MSG b [0-9]{2}:[0-9]{2}:[0-9]{2} hello from b$' "$OUT/a.log")" 1
expect "2 b got a's message" \
    "$(count '^MSG a [0-9]{2}:[0-9]{2}:[0-9]{2} hello from a$' "$OUT/b.log")" 1
expect "2 a saw b's BYE" "$(count '^CLOSE reason=bye$' "$OUT/a.log")" 1

# ------------------------------------------------------------------ 3
echo "== 3. hostile length over TCP, then a good frame"
./chat --nick t --listen-only --seconds 6 > "$OUT/t.log" &
chat_pid=$!
sleep 1
with_timeout 4 nc 127.0.0.1 47475 < tests/huge.bin > /dev/null
sleep 0.5
with_timeout 4 nc 127.0.0.1 47475 < tests/good.bin > /dev/null &
wait "$chat_pid"; status=$?
wait
expect "3 one payload_len REJECT" \
    "$(count '^REJECT reason=payload_len got=65537 max=65536$' "$OUT/t.log")" 1
expect "3 one CLOSE reason=reject" "$(count '^CLOSE reason=reject$' "$OUT/t.log")" 1
expect "3 one OK for good.bin" "$(count '^OK type=0x12 payload_len=0$' "$OUT/t.log")" 1
expect "3 exit status" "$status" 0

# ------------------------------------------------------------------ 4
echo "== 4. cipher on: plaintext never on the wire"
with_timeout 6 nc -l 47480 < /dev/null > "$OUT/wire.bin" &
nc_pid=$!
sleep 0.5
( sleep 1; echo secretword; sleep 1 ) |
    ./chat --nick c --port 47477 --connect 127.0.0.1:47480 --seconds 3 > "$OUT/c.log"
wait "$nc_pid"
expect "4 wire starts with RBSC" "$(head -c 4 "$OUT/wire.bin")" RBSC
expect "4 no plaintext on the wire" "$(grep -c secretword "$OUT/wire.bin")" 0

# ------------------------------------------------------------------ 5
echo "== 5. two peers vanish (kill -9), a third still works"
./chat --nick k --listen-only --seconds 6 > "$OUT/k.log" &
chat_pid=$!
sleep 1
# sleep keeps each nc's stdin open, so nc stays connected until killed.
# The subshells keep bash from printing "Killed: 9" job reports; the
# sleep feeders simply run out on their own a few seconds later.
( sleep 8 | nc 127.0.0.1 47475 > /dev/null ) &
( sleep 8 | nc 127.0.0.1 47475 > /dev/null ) &
sleep 1
pkill -9 -x nc
sleep 0.5
with_timeout 4 nc 127.0.0.1 47475 < tests/good.bin > /dev/null &
wait "$chat_pid"; status=$?
wait
expect "5 two LOST lines" "$(count '^LOST fd=[0-9]+$' "$OUT/k.log")" 2
expect "5 one OK line" "$(count '^OK type=0x12 payload_len=0$' "$OUT/k.log")" 1
expect "5 exit status" "$status" 0

# ------------------------------------------------------------------ 6
echo "== 6. bad command lines: no stdout, exit 2"
for args in "" "--nick" "--nick 0123456789abcdef0123456789abcdef"; do
    # $args is split on purpose
    out=$(./chat $args 2>/dev/null); status=$?
    expect "6 './chat $args' stdout empty" "$out" ""
    expect "6 './chat $args' exit 2" "$status" 2
done

# ------------------------------------------------------------------ 7
echo "== 7. valgrind, two-peer session"
if command -v valgrind >/dev/null 2>&1; then
    ( sleep 2; echo valgrind check; sleep 3 ) |
        valgrind --error-exitcode=1 --leak-check=full -q \
        ./chat --nick v --seconds 6 > "$OUT/v.log" 2> "$OUT/v.err" &
    vg_pid=$!
    sleep 2
    ( sleep 1; echo hi from w; sleep 1 ) |
        ./chat --nick w --port 47478 --connect 127.0.0.1:47475 --seconds 3 > "$OUT/w.log"
    wait "$vg_pid"; status=$?
    expect "7 valgrind exit status" "$status" 0
    expect "7 message arrived under valgrind" \
        "$(count '^MSG w [0-9:]{8} hi from w$' "$OUT/v.log")" 1
else
    skip "7 valgrind not installed (runs in CI on Ubuntu)"
fi

# ------------------------------------------------------------------ 8
echo "== 8. evil length allocates nothing"
out=$( (ulimit -v 65536 2>/dev/null || exit 99; ./framedump < tests/evil.bin) ); status=$?
if [ "$status" -eq 99 ]; then
    skip "8 ulimit -v not supported here (macOS); checked without the limit"
    out=$(./framedump < tests/evil.bin); status=$?
fi
expect "8 refusal printed" "$(printf '%s\n' "$out" | head -1)" \
    "REJECT reason=payload_len got=4294967295 max=65536"
expect "8 exit 2" "$status" 2
if command -v valgrind >/dev/null 2>&1; then
    heap_good=$(valgrind ./framedump < tests/good.bin 2>&1 >/dev/null | grep 'total heap usage' | sed 's/^==[0-9]*== *//')
    heap_evil=$(valgrind ./framedump < tests/evil.bin 2>&1 >/dev/null | grep 'total heap usage' | sed 's/^==[0-9]*== *//')
    echo "   good: $heap_good"
    echo "   evil: $heap_evil"
    expect "8 same heap usage for good and evil" "$heap_evil" "$heap_good"
else
    skip "8 heap comparison needs valgrind"
fi

echo "acceptance: $passed passed, $failed failed, $skipped skipped"
[ "$failed" -eq 0 ]
