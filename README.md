# rbs-sysprog: System Programming (C and Linux), RBS Fall 2026

Peer-to-peer terminal chat in C17/POSIX. One thread, one `poll()` loop, no `malloc`.

**Rung claimed: 2** (discovery on the local network, several peers, peer loss).
**Twist: none.**

## Build

```
make            # builds week12/chat and week12/framedump (zero warnings)
make test       # the 8 framedump cases
make debug      # rebuild with -fsanitize=address,undefined -g
make clean
make -C week12 acceptance   # grader-style checks 1-12 (valgrind parts: Linux only)
make -C week12 bench        # the PERFORMANCE.md measurements
```

Flags: `-Wall -Wextra -std=c17 -D_POSIX_C_SOURCE=200809L`. Only `week12/discovery.c` defines
extra feature macros (`_DEFAULT_SOURCE`, `_DARWIN_C_SOURCE`) because `getifaddrs`, the
`IFF_*` flags and `SO_REUSEPORT` are not POSIX.

## Usage

```
./week12/chat --nick NAME [--port P] [--connect IP:PORT]... [--listen-only]
              [--seconds N] [--broadcast ADDR]
./week12/framedump < frames.bin
```

| Option | Meaning |
|---|---|
| `--nick NAME` | 1-31 bytes, sent in HELLO and in the beacon (required) |
| `--port P` | TCP listening port, default 47475 |
| `--connect IP:PORT` | connect at start; may be repeated (up to 16) |
| `--listen-only` | do not read stdin |
| `--seconds N` | send BYE to everyone and exit after N seconds |
| `--broadcast ADDR` | send beacons only to ADDR instead of every interface |

Two terminals, no addresses needed (rung 2):

```
./week12/chat --nick a
./week12/chat --nick b --port 47476
```

Every typed line goes to every peer. stdout carries only the graded lines:

```
PEER fd=N                                  a connection was added
OK type=0x11 payload_len=N                 a frame passed the decoder
MSG nick HH:MM:SS text                     a deciphered message
IGNORE type=0x.. payload_len=N             unknown type; the connection stays open
REJECT reason=magic|version|payload_len|truncated|hello|message ...
CLOSE reason=reject|bye
LOST fd=N                                  the peer ended without BYE (or expired)
rejected: N                                last line at exit
```

Discovery lines go to stderr: `DISCOVERY self|join|lost ...`.
`framedump` prints one `OK`/`IGNORE`/`REJECT` line per frame, stops at the first `REJECT`,
and ends with `rejected: N` (exit 0, or 2 after a REJECT).

## Protocol

All integers are big endian and are read and written with explicit shifts
(`be32_get`/`be32_put` in `week12/frame.c`). No struct is ever written to the network.

**Frame** (every TCP message): 12-byte header, then `payload_len` bytes.

```
0  4  magic "RBSC"     4  1  version = 1     5  1  type
6  2  reserved = 0     8  4  payload_len, 0..65536
```

Types: `0x10` HELLO, `0x11` MESSAGE, `0x12` BYE; any other type is IGNOREd.
The decoder (`frame_read_report` in `week12/netio.c`) works in seven steps: read the 12-byte header,
check magic, check version, assemble the length, **check the limit before any read or
allocation**, read the payload into the caller's buffer, and IGNORE an unknown type.

**HELLO** payload: 32 zero bytes (public-key slot), `nick_len` (4 bytes, *assumed, see spec 2.4*),
nick. Sent once, right after connecting or accepting.

**MESSAGE** payload: 8-byte timestamp (seconds), 4-byte `text_len`, text.
`text_len` must equal `payload_len - 12`.

**BYE**: empty payload, sent on clean exit.

**XOR layer**: the text bytes of a MESSAGE are XORed with the 16-byte class key
(`week12/classkey.h`, key byte 0 on text byte 0, repeating). The header, timestamp and lengths are
not ciphered. XOR is its own inverse, so `xor_class_key` both enciphers and deciphers.
*The key in the repo is a placeholder.*

**Beacon** (UDP 47474, broadcast every 2 s, exactly 80 bytes, never passed to the frame decoder):

```
0  4  magic "RBSC"   4  1  version 1     5  1  type 0x01    6  2  tcp_port
8  4  instance_id    12 32 key (zeros)   44 4  nick_len     48 32 nick, zero padded
```

## Rules in one sentence each

Concurrency rule: one thread and one poll() loop watch the listening socket, stdin, the UDP beacon socket and every peer; a descriptor is only read after poll() reports it readable, and SIGINT/SIGTERM only set a `sig_atomic_t` flag that the loop checks.
Connect rule: when two instances hear each other's beacons, only the one with the lower instance_id connects (to the beacon's source IP and tcp_port), and never if a connection to that instance already exists (matched by address for --connect, or by same host + HELLO nick for an accepted one); --connect IP:PORT always connects.
Ownership rule: every buffer is static or on the stack and belongs to the file that declares it; a `struct frame` only borrows its payload pointer, and the one library allocation (`getifaddrs`) is freed in the same function.

## Capability map

| | Capability | Where it is met | Evidence |
|---|---|---|---|
| C1 | Two terminals on one machine | `chat.c`: `connect_peer`, `add_connection`, `send_line`, `handle_peer` | acceptance 2, 4, 9 |
| C2 | Two machines | `discovery.c`: `beacon_send_all` broadcasts on every up interface; `--connect IP:PORT` | Mac ↔ Kali VM (bridged) over a phone hotspot, 29.11.2026: discovery, messages, kill -9, restart, adapter off → `expired`, hostile `nc` refused; two physical computers: **TODO (partner demo)** |
| C3 | Dynamic memory with a stated ownership rule, no leaks | no `malloc` at all; ownership comments on every buffer (`g_rx`, `g_tx` in `chat.c`, `g_wire` in `netio.c`, `g_payload` in `framedump.c`); `getifaddrs`/`freeifaddrs` in `discovery.c` | acceptance 7 (valgrind: 0 leaks), 8 (an evil length allocates nothing) |
| C4 | **TODO: wording from the spec** | | |
| C5 | Hostile and unknown input survived | `netio.c`: `frame_read_report` (limit checked before reading); `payload.c`: `hello_parse`, `message_parse`; `discovery.c`: `beacon_parse` | `make test` (8 cases), acceptance 3, 8, 12 |
| C6 | Persistent history (optional) | not done | |
| C7 | Several peers at once | `peers.c` table (16 peers); `--connect` repeatable; discovery mesh | acceptance 5, 10 |
| C8 | **TODO: wording from the spec** | | |
| C9 | A peer that disappears | read of 0 → `LOST` (`handle_peer` in `chat.c`); 10 s beacon expiry (`expire_known` in `mesh.c`); one loss line per instance (`print_lost` in `mesh.c`) | acceptance 5, 11 |
| C10 | Clean under ASan/UBSan/Valgrind | `make debug`; valgrind in CI | acceptance 7; ASan mesh run in `week12/notes.md` |
| C11 | Twist against a classmate's program (optional) | twist: none | |

## Module layout

Module layout: week12/netio.c holds read_all, write_all and the seven-step decoder frame_read_report (frame_read wraps it); frame.c holds the header checks and byte helpers; framedump.c and chat.c both call that one decoder.

| File | Role |
|---|---|
| `skeleton/*.h` | handed-out contracts (stand-ins until the official ones arrive; never edited) |
| `week12/frame.c` | byte helpers, header checks, `frame_encode`/`frame_decode` |
| `week12/netio.c` | `read_all`, `write_all` (retry on EINTR), the decoder, `frame_write` (one `write` per frame) |
| `week12/payload.c` | HELLO and MESSAGE build/parse, XOR layer |
| `week12/peers.c` | the fixed peer table and `peers_poll` |
| `week12/discovery.c`, `known.c` | beacons, the UDP socket, the instance_id → connection list |
| `week12/chat.c` | rung 1: options, sockets, the peer table's connections, the poll loop, stdin, incoming frames, shutdown |
| `week12/mesh.c` | rung 2 decisions: beacons heard → the connect rule, dedup (`link_or_connect`), expiry; calls back into `chat.c` to connect, add and drop connections (`mesh.h`) |
| `week12/framedump.c` | reads frames from stdin and prints the decoder's verdict |
| `week12/tests/` | test frames, `run_tests.sh`, `acceptance.sh` |
| `week12/bench/` | `beacon_rtt.c` and `perf.sh` for `PERFORMANCE.md` |

## Known limits

Known limit: read_all is blocking, so a peer that sends 11 bytes of a header and then stops stalls the whole loop; every other peer and stdin wait until that peer sends the 12th byte or closes.

- macOS drops broadcasts to 127.255.255.255 (the loopback interface has no broadcast), so two
  instances on one Mac discover each other only while Wi-Fi or another interface is up;
  `--connect` always works (`week12/notes.md`).
- IPv4 only. At most 16 peers and 32 known instances; a 17th connection is refused and closed.
- Each instance_id gets one connection lifetime: if a connection ends while the other side
  keeps beaconing with the same id, no new connection is made until that program restarts (new id).
- A typed line longer than 4096 bytes is sent as several messages.
- The class key is a placeholder, and the HELLO `nick_len` width (4 bytes) has not yet been
  checked against spec 2.4.

Measurements: `PERFORMANCE.md`. Experiments for week 12: `week12/notes.md`. AI use: `AI-LOG.md`.
