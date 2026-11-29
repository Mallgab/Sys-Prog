#!/usr/bin/env bash
# acceptance.sh -- reproduces the grader's week 12 checks (rung 1).
# Run from anywhere: bash week12/tests/acceptance.sh  (or: make acceptance)
# Works on Linux and macOS (bash 3.2). Checks that need a tool this machine
# lacks (valgrind; ulimit -v on macOS) print SKIP instead of failing.
# Uses TCP ports 47475-47480 on 127.0.0.1 and UDP 47474; they must be free,
# and no other chat should be running on this network during the run.
# Phase 2 checks (9-12) need working broadcast: on macOS that means Wi-Fi or
# another non-loopback interface must be up (macOS drops 127.255.255.255).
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
    # ================================================================ Phase 2
# The chats' stderr (DISCOVERY lines) goes to *.err files in $OUT.

# ------------------------------------------------------------------ 9
echo "== 9. discovery with no --connect: two instances find each other"
( sleep 5; echo hello from a; sleep 3 ) |
    ./chat --nick a --seconds 9 > "$OUT/da.log" 2> "$OUT/da.err" &
( sleep 5; echo hello from b; sleep 3 ) |
    ./chat --nick b --port 47476 --seconds 9 > "$OUT/db.log" 2> "$OUT/db.err" &
wait
expect "9 a listed b (join line)" "$(count '^DISCOVERY join nick=b ' "$OUT/da.err")" 1
expect "9 one connection on a" "$(count '^PEER fd=' "$OUT/da.log")" 1
expect "9 one connection on b" "$(count '^PEER fd=' "$OUT/db.log")" 1
expect "9 a got b's message once" "$(count '^MSG b [0-9:]{8} hello from b$' "$OUT/da.log")" 1
expect "9 b got a's message once" "$(count '^MSG a [0-9:]{8} hello from a$' "$OUT/db.log")" 1

# ------------------------------------------------------------------ 10
echo "== 10. three instances on loopback form a full mesh"
for n in a b c; do
    case $n in a) port=47475;; b) port=47476;; c) port=47477;; esac
    ( sleep 5; echo from $n; sleep 4 ) |
        ./chat --nick $n --port $port --seconds 10 > "$OUT/m$n.log" 2> "$OUT/m$n.err" &
done
wait
for n in a b c; do
    expect "10 $n has 2 connections" "$(count '^PEER fd=' "$OUT/m$n.log")" 2
    expect "10 $n got 2 messages" "$(count '^MSG [abc] [0-9:]{8} from [abc]$' "$OUT/m$n.log")" 2
done

# ------------------------------------------------------------------ 11
echo "== 11. kill -9, restart, then 'wireless off' (SIGSTOP) -> expiry"
./chat --nick a --listen-only --seconds 30 > "$OUT/la.log" 2> "$OUT/la.err" &
a_pid=$!
sleep 0.3
./chat --nick b --port 47476 --listen-only --seconds 30 > /dev/null 2>&1 &
b_pid=$!
sleep 4                                   # discovered and connected
kill -9 "$b_pid"; wait "$b_pid" 2>/dev/null
sleep 1
expect "11 kill -9: one loss line" \
    "$(count '^DISCOVERY lost nick=b .*reason=closed$' "$OUT/la.err")" 1
( sleep 4; echo back again; sleep 30 ) |
    ./chat --nick b --port 47476 --seconds 25 > /dev/null 2>&1 &
sleep 0.2
b_pid=$(pgrep -n -f 'chat --nick b --port 47476 --seconds 25')
sleep 5                                   # rediscovered, message sent
expect "11 restarted b listed again" "$(count '^DISCOVERY join nick=b ' "$OUT/la.err")" 2
expect "11 message from restarted b" "$(count '^MSG b [0-9:]{8} back again$' "$OUT/la.log")" 1
kill -STOP "$b_pid"                       # beacons stop, TCP stays open
sleep 12                                  # > 10 s expiry
expect "11 wireless off: expiry loss line" \
    "$(count '^DISCOVERY lost nick=b .*reason=expired$' "$OUT/la.err")" 1
expect "11 two loss lines in total (one per instance)" \
    "$(count '^DISCOVERY lost nick=b ' "$OUT/la.err")" 2
expect "11 two LOST lines on stdout" "$(count '^LOST fd=' "$OUT/la.log")" 2
kill -CONT "$b_pid" 2>/dev/null; kill "$b_pid" 2>/dev/null
kill "$a_pid" 2>/dev/null; wait 2>/dev/null

# ------------------------------------------------------------------ 12
echo "== 12. hostile frame refused at once, real peer still talks"
( sleep 5; echo still here; sleep 3 ) |
    ./chat --nick r --port 47476 --seconds 9 > /dev/null 2> "$OUT/r.err" &
./chat --nick h --listen-only --seconds 9 > "$OUT/h.log" 2> "$OUT/h.err" &
sleep 1
with_timeout 5 nc 127.0.0.1 47475 < tests/huge.bin > /dev/null; status=$?
expect "12 nc ends at once (status 0, not killed by timeout)" "$status" 0
wait
expect "12 REJECT then CLOSE" "$(count '^CLOSE reason=reject$' "$OUT/h.log")" 1
expect "12 real message still arrives" "$(count '^MSG r [0-9:]{8} still here$' "$OUT/h.log")" 1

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
( sleep 8 | nc 127.0.0.1 47475 > /dev/null ) 2>/dev/null &
( sleep 8 | nc 127.0.0.1 47475 > /dev/null ) 2>/dev/null &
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

# ================================================================ Phase 2
# The chats' stderr (DISCOVERY lines) goes to *.err files in $OUT.

# ------------------------------------------------------------------ 9
echo "== 9. discovery with no --connect: two instances find each other"
( sleep 5; echo hello from a; sleep 3 ) |
    ./chat --nick a --seconds 9 > "$OUT/da.log" 2> "$OUT/da.err" &
( sleep 5; echo hello from b; sleep 3 ) |
    ./chat --nick b --port 47476 --seconds 9 > "$OUT/db.log" 2> "$OUT/db.err" &
wait
expect "9 a listed b (join line)" "$(count '^DISCOVERY join nick=b ' "$OUT/da.err")" 1
expect "9 one connection on a" "$(count '^PEER fd=' "$OUT/da.log")" 1
expect "9 one connection on b" "$(count '^PEER fd=' "$OUT/db.log")" 1
expect "9 a got b's message once" "$(count '^MSG b [0-9:]{8} hello from b$' "$OUT/da.log")" 1
expect "9 b got a's message once" "$(count '^MSG a [0-9:]{8} hello from a$' "$OUT/db.log")" 1

# ------------------------------------------------------------------ 10
echo "== 10. three instances on loopback form a full mesh"
for n in a b c; do
    case $n in a) port=47475;; b) port=47476;; c) port=47477;; esac
    ( sleep 5; echo from $n; sleep 4 ) |
        ./chat --nick $n --port $port --seconds 10 > "$OUT/m$n.log" 2> "$OUT/m$n.err" &
done
wait
for n in a b c; do
    expect "10 $n has 2 connections" "$(count '^PEER fd=' "$OUT/m$n.log")" 2
    expect "10 $n got 2 messages" "$(count '^MSG [abc] [0-9:]{8} from [abc]$' "$OUT/m$n.log")" 2
done

# ------------------------------------------------------------------ 11
echo "== 11. kill -9, restart, then 'wireless off' (SIGSTOP) -> expiry"
./chat --nick a --listen-only --seconds 30 > "$OUT/la.log" 2> "$OUT/la.err" &
a_pid=$!
sleep 0.3
./chat --nick b --port 47476 --listen-only --seconds 30 > /dev/null 2>&1 &
b_pid=$!
sleep 4                                   # discovered and connected
kill -9 "$b_pid"; wait "$b_pid" 2>/dev/null
sleep 1
expect "11 kill -9: one loss line" \
    "$(count '^DISCOVERY lost nick=b .*reason=closed$' "$OUT/la.err")" 1
( sleep 4; echo back again; sleep 30 ) |
    ./chat --nick b --port 47476 --seconds 25 > /dev/null 2>&1 &
sleep 0.2
b_pid=$(pgrep -n -f 'chat --nick b --port 47476 --seconds 25')
sleep 5                                   # rediscovered, message sent
expect "11 restarted b listed again" "$(count '^DISCOVERY join nick=b ' "$OUT/la.err")" 2
expect "11 message from restarted b" "$(count '^MSG b [0-9:]{8} back again$' "$OUT/la.log")" 1
kill -STOP "$b_pid"                       # beacons stop, TCP stays open
sleep 12                                  # > 10 s expiry
expect "11 wireless off: expiry loss line" \
    "$(count '^DISCOVERY lost nick=b .*reason=expired$' "$OUT/la.err")" 1
expect "11 two loss lines in total (one per instance)" \
    "$(count '^DISCOVERY lost nick=b ' "$OUT/la.err")" 2
expect "11 two LOST lines on stdout" "$(count '^LOST fd=' "$OUT/la.log")" 2
kill -CONT "$b_pid" 2>/dev/null; kill "$b_pid" 2>/dev/null
kill "$a_pid" 2>/dev/null; wait 2>/dev/null

# ------------------------------------------------------------------ 12
echo "== 12. hostile frame refused at once, real peer still talks"
( sleep 5; echo still here; sleep 3 ) |
    ./chat --nick r --port 47476 --seconds 9 > /dev/null 2> "$OUT/r.err" &
./chat --nick h --listen-only --seconds 9 > "$OUT/h.log" 2> "$OUT/h.err" &
sleep 1
with_timeout 5 nc 127.0.0.1 47475 < tests/huge.bin > /dev/null; status=$?
expect "12 nc ends at once (status 0, not killed by timeout)" "$status" 0
wait
expect "12 REJECT then CLOSE" "$(count '^CLOSE reason=reject$' "$OUT/h.log")" 1
expect "12 real message still arrives" "$(count '^MSG r [0-9:]{8} still here$' "$OUT/h.log")" 1

echo "acceptance: $passed passed, $failed failed, $skipped skipped"
[ "$failed" -eq 0 ]
