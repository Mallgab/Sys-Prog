#!/usr/bin/env bash
# perf.sh -- the three PERFORMANCE.md measurements, each run 5 times; prints
# every run and the median. Run from anywhere: make -C week12 bench
# Uses TCP 47485-47488 on 127.0.0.1 and UDP 47474 (no other chat running).
set -u
cd "$(dirname "$0")/.."          # week12/
OUT=bench/out
mkdir -p "$OUT"
RUNS=5

now() { perl -MTime::HiRes=time -e 'printf "%.6f\n", time'; }
with_timeout() { perl -e 'alarm shift; exec @ARGV' "$@"; }
# median of the numbers on stdin (RUNS is odd, so the middle one)
median() { sort -n | awk '{ v[NR] = $1 } END { print v[int((NR + 1) / 2)] }'; }

echo "machine: $(uname -sm), $(uname -r)"
echo "cpu:     $(sysctl -n machdep.cpu.brand_string 2>/dev/null || grep -m1 'model name' /proc/cpuinfo | cut -d: -f2)"
echo "cc:      $(cc --version | head -1)"
echo

# ------------------------------------------------------------ 1
echo "== 1. beacon round trip over loopback (mean of 10000 per run)"
for r in $(seq $RUNS); do
    ./bench/beacon_rtt 10000 | sed 's/rtt_us=//'
done > "$OUT/rtt.txt"
cat "$OUT/rtt.txt" | tr '\n' ' '; echo
echo "median: $(median < "$OUT/rtt.txt") us"
echo

# ------------------------------------------------------------ 2
N=50000
echo "== 2. MESSAGE frames per second, one peer over loopback ($N x 20 chars)"
awk -v n=$N 'BEGIN { for (i = 0; i < n; i++) printf "%020d\n", i }' > "$OUT/lines.txt"
for r in $(seq $RUNS); do
    ./chat --nick rx --port 47485 --listen-only --seconds 60 \
        > "$OUT/rx.log" 2>/dev/null &
    rx=$!
    sleep 0.5
    t0=$(now)
    ./chat --nick tx --port 47486 --connect 127.0.0.1:47485 --seconds 60 \
        < "$OUT/lines.txt" > /dev/null 2>&1 &
    tx=$!
    while [ "$(grep -c '^MSG tx ' "$OUT/rx.log")" -lt $N ]; do sleep 0.01; done
    t1=$(now)
    kill "$tx" "$rx"; wait "$tx" "$rx" 2>/dev/null
    awk -v a="$t0" -v b="$t1" -v n=$N 'BEGIN { printf "%.0f\n", n / (b - a) }'
done > "$OUT/fps.txt"
cat "$OUT/fps.txt" | tr '\n' ' '; echo
echo "median: $(median < "$OUT/fps.txt") frames/s"
echo

# ------------------------------------------------------------ 3
echo "== 3. bytes on the wire per 20-character message (TCP payload)"
for r in $(seq $RUNS); do
    # nc must keep its stdin open, or it quits after the first bytes arrive
    sleep 3 | with_timeout 5 nc -l 47487 > "$OUT/wire.bin" &
    nc_pid=$!
    sleep 0.3
    echo 12345678901234567890 |
        ./chat --nick w --port 47488 --connect 127.0.0.1:47487 --seconds 1 \
        > /dev/null 2>&1
    wait "$nc_pid" 2>/dev/null
    # framedump prints "OK type=0x11 payload_len=32" for the MESSAGE frame
    ./framedump < "$OUT/wire.bin" |
        awk -F'payload_len=' '/type=0x11/ { print 12 + $2 }'
done > "$OUT/wire.txt"
cat "$OUT/wire.txt" | tr '\n' ' '; echo
echo "median: $(median < "$OUT/wire.txt") bytes"
