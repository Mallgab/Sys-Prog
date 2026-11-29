# Week 12 notes: experiments

Each value below was measured on 29.11.2026 on macOS 26.6.2 (Darwin 25.6.0, arm64), Apple clang 21.0.0, over loopback.
The throwaway programs live in `scratch/` (git-ignored), and the exact output is quoted.
**TODO** marks a value that still has to be measured on Linux or by me.

tcp-two-writes: two `write(fd, frame, 12)` calls in a row, then the receiver sleeps 100 ms and does one `read(fd, buf, 100)`. The read returns **24** bytes. TCP is a byte stream, so write boundaries are not kept. That is why the decoder reads exactly 12 header bytes and then exactly payload_len bytes, never "one read = one frame". It is also why `frame_write` encodes the header and payload into one buffer and makes one `write`.

sigpipe-status: SIGPIPE was *not* ignored. The peer closes, our first `write` of 1 byte returns 1 (the data was accepted locally and the peer answered with RST), and the second `write` kills the process. Shell status **141** = 128 + 13 (SIGPIPE). "still alive" was never printed. chat calls `signal(SIGPIPE, SIG_IGN)`, so a write to a dead peer returns -1/EPIPE, and the peer is dropped with a `LOST` line.

no-reuse-bind: the server closes an accepted connection first, so the port is left in TIME_WAIT. Then:
```
bind (SO_REUSEADDR=0): ok                      <- first bind
bind (SO_REUSEADDR=0): Address already in use  <- re-bind without the option
bind (SO_REUSEADDR=1): ok                      <- re-bind with it
```
chat sets SO_REUSEADDR on the listening socket, so a restarted chat binds 47475 at once.

udp-frame-bytes: two `sendto` calls of one 12-byte frame each, then `recvfrom(fd, buf, 100)` twice. It returns **12** and **12**. UDP keeps datagram boundaries, which TCP does not. A `recvfrom(fd, buf, 5)` on a 12-byte datagram returns **5**, and the other 7 bytes are discarded. So the beacon receive buffer must be at least 80 bytes, and a datagram that is not exactly 80 bytes is dropped. *(VERIFY: I read this key as "bytes per UDP receive". Check the wording on the assignment sheet.)*

huge-payload-len: `xxd tests/huge.bin` gives `5242 5343 0111 0000 0001 0001`. Bytes 8-11 are `00 01 00 01`, which is 0x00010001 = **65537** big endian. That is one above the limit, so framedump prints `REJECT reason=payload_len got=65537 max=65536` (exit 2). Read little endian, the same bytes would be 0x01000100 = 16777472, an "enormous got=" that points to a byte-order bug.

two-frames-one-read: one `write` of 24 bytes holding two frames, then one `read(fd, buf, 100)`, returns **24** bytes, both frames together. framedump on `good.bin good.bin` prints two `OK type=0x12 payload_len=0` lines (test case good+good), because `read_all` asks for exactly 12 bytes at a time.

ss-count-three-peers (measured on Kali Linux ARM64 in VirtualBox, 29.11.2026): three chats a, b, c (`--listen-only`, ports 47475/47476/47477, discovery only, no `--connect`) formed a full mesh. `ss -tnp state established '( sport >= :47475 and sport <= :47477 ) or ( dport >= :47475 and dport <= :47477 )'` listed **6** lines: 3 connections, each seen from both ends, and each chat pid in exactly 2 lines. Ids a=0d602312 < b=18168de9 < c=820ad816. a connected to b and to c from ephemeral ports, b connected to c, and c (highest id) only accepted, as the connect rule says. c printed its two `PEER fd=` lines before its `DISCOVERY join` lines (it accepted before hearing the beacons), and dedup still linked them by HELLO nick. Note: a filter on `sport = :47475` alone misses connections that a opened, because their local port is ephemeral. Earlier macOS equivalent, with one `chat --listen-only` and three `nc` peers: `netstat -an -p tcp | awk '$4 ~ /\.47475$/ && $6=="ESTABLISHED"' | wc -l` gives **3** (one socket per peer on the chat side). Counting both directions gives **6**, because each `nc` end is listed too. chat's own log showed `PEER fd=4`, `PEER fd=5`, `PEER fd=6`.

lost-lines: acceptance test 5, with two `nc` peers killed by `pkill -9 -x nc`. chat printed **2** lines, `LOST fd=4` and `LOST fd=5`, one per peer, as soon as the kernel closed their sockets (read returned 0). Then a third `nc` sent good.bin and chat printed `OK type=0x12 payload_len=0` and exited 0. With three peers killed by an alarm, it printed `LOST fd=5`, `LOST fd=4`, `LOST fd=6`. The order follows the downward loop over the table.

beacon-bytes: one beacon from `./chat --nick x` (port 47475), captured by a Python UDP socket on 47474: **80 bytes** from 192.168.243.4:
```
52 42 53 43 | 01 | 01 | b9 73 | 7c 85 5b 67 | 00 x32 | 00 00 00 01 | 78 00 x31
magic         ver  type  47475   instance_id   key      nick_len=1    "x" + zero padding
```

read-all-clean-end: `read_all(0, buf, 12)` in a loop on stdin:
```
0 bytes  -> 0                 (clean end: no REJECT)
2 bytes  -> 2, then 0         (short count: the decoder reports truncated got=2)
12 bytes -> 12, then 0
24 bytes -> 12, 12, then 0
```

peers-loop-direction: 4 peers (fds 10-13), each removed in one loop with my `peers_remove`, which moves the last peer into the hole.
```
upward loop removing all 4: 2 left (fds: 13 12)
downward loop removing all 4: 0 left
```
Going upward, the peer that is moved into slot i is never visited, so half the peers are skipped. Going downward, the moved peer has already been visited.

known-limit (extra, measured): one `nc` sends 11 header bytes and holds the connection for 4 s. A second chat connects 0.5 s later, sends "are you there" and exits at 17:42:32 after 2 s. The listener prints nothing for that second peer (no `PEER`, no `MSG`) until the `nc` closes and the stalled `read_all` returns 11 (`REJECT reason=truncated want=12 got=11`). Only then do `PEER fd=4` and `MSG m 17:42:31 are you there` appear. The kernel had queued the connection and its bytes the whole time. The fix is per-peer buffers with O_NONBLOCK (hard tier).

beacon-share-port (Phase 2, measured on macOS): two UDP sockets bound to 0.0.0.0:47474. With SO_REUSEADDR only, the second `bind` fails with `Address already in use`. With SO_REUSEADDR + SO_REUSEPORT, both bind, and a broadcast to the en0 address 192.168.243.255 reaches **both** sockets. So `discovery.c` sets SO_REUSEPORT on macOS/BSD. On Linux, SO_REUSEADDR alone is enough: confirmed on Kali Linux (29.11.2026). Three instances on one machine all bound UDP 47474 and each printed `DISCOVERY join` for the other two with `addr=127.0.0.1`, so Linux also delivers the 127.255.255.255 loopback broadcast that macOS drops.

loopback-broadcast-macos (Phase 2, measured): on macOS, `sendto(127.255.255.255:47474)` returns 80 (success), but **no socket receives it**. `lo0` has flags `UP,LOOPBACK,RUNNING,MULTICAST` and no BROADCAST. One-machine discovery on a Mac therefore works only through an up interface's broadcast address (en0 here). All the beacons above arrived from 192.168.243.4, not 127.0.0.1. On Linux, 127.255.255.255 is delivered. With Wi-Fi off and no other interface up, two instances on one Mac do not find each other; `--connect` still works.
