# Performance

Three measurements. Each is the **median of 5 runs**, produced by `make -C week12 bench`
(`week12/bench/perf.sh`; measurement 1 also uses `week12/bench/beacon_rtt.c`).

Machine: Apple M2, 8 GB, macOS 26.6 (Darwin 25.6.0, arm64).
Compiler: Apple clang 21.0.0, `-O2 -Wall -Wextra -std=c17 -D_POSIX_C_SOURCE=200809L`.
Date: 29.11.2026. All three run over loopback (127.0.0.1) on one machine.

| # | Measurement | Median | Unit | The 5 runs |
|---|---|---|---|---|
| 1 | Beacon round trip over loopback | **22.2** | µs | 23.62, 21.28, 22.23, 23.09, 22.21 |
| 2 | MESSAGE frames received per second, one peer over loopback | **109 855** | frames/s | 74 381, 62 806, 110 300, 109 855, 110 360 |
| 3 | Bytes on the wire per 20-character message | **44** | bytes (TCP payload) | 44, 44, 44, 44, 44 |

## 1. Beacon round trip: 22.2 µs

How: `beacon_rtt` forks. The parent builds an 80-byte beacon (`beacon_build`) and sends it to
the child over UDP on 127.0.0.1. The child checks it with `beacon_parse` and sends it back, and
the parent parses the echo and checks the instance_id. Each run is the mean of 10 000 round trips.

Mechanism: each round trip costs four system calls (two `sendto`, two `recv`) and two process
wakeups through the scheduler. Nothing reaches a network card, so the wakeups, not the
80 bytes, set the time.

## 2. Frames per second: about 110 000 frames/s

How: a `rx` chat listens with `--listen-only`. A `tx` chat connects with `--connect` and reads
50 000 lines of 20 characters from a file on stdin. The clock starts just before `tx` starts
and stops when `rx`'s stdout holds 50 000 `MSG` lines. The script checks this every 10 ms,
which adds at most about 2 % to a run of about 0.45 s. The time includes starting
`tx` and its TCP connect.

Mechanism: the sender makes one `write` per frame, because `frame_write` encodes the header and
payload into `g_wire` first. The receiver handles one frame per loop pass: one `poll`, two
`read`s (header, then payload) and two line-buffered `printf` lines (`OK ...` and `MSG ...`), so
system calls per frame set the rate, not bytes.

The first two runs were slower (74 381 and 62 806). This is likely other load on the laptop or
a cold start; the median ignores them. The rate depends on the machine, so a Linux run can differ.

## 3. Bytes on the wire per 20-character message: 44 bytes

How: `nc -l` captures everything a chat sends after `--connect`. The test types one
20-character line, and `framedump` reads the capture back. The MESSAGE frame reports
`payload_len=32`, so the frame is 12 + 32 = **44 bytes**: 12 header + 8 timestamp +
4 text_len + 20 text. The XOR layer does not change the length.

Mechanism: the frame is fixed overhead plus the text. There is no padding and no per-message
handshake, so the size is `24 + text length`. On the network each frame also carries IP and TCP
headers, usually 20 + 32 bytes with TCP timestamps. That gives about 96 bytes per packet, but
this figure is computed, not measured. Measuring it needs `tcpdump`, which needs root.

## TODO (me): over the phone hotspot, two machines

| Measurement | How | Result |
|---|---|---|
| Discovery time (start of the second chat → `DISCOVERY join`) | start `./week12/chat --nick b` on machine 2, note the time to the join line on machine 1; 5 runs | TODO |
| Frames/s over Wi-Fi | as in measurement 2, but `--connect <partner-ip>:47485` | TODO |
| Expiry after Wi-Fi off | time from switching Wi-Fi off to `reason=expired` (expect 10-12 s) | TODO |
