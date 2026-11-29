# rbs-sysprog: System Programming (C and Linux), RBS Fall 2026

Peer-to-peer terminal chat in C17/POSIX. One thread, one `poll()` loop.

## Build

```
make          # builds week12/chat and week12/framedump
make test     # runs the framedump test cases
make debug    # builds with -fsanitize=address,undefined -g
make clean
```

## Week 12

Concurrency rule: one thread and one poll() loop watch the listening socket, stdin and every peer; a descriptor is only read after poll() reports it readable, and SIGINT/SIGTERM only set a flag that the loop checks.
Connect rule: when two instances hear each other's beacons, only the one with the lower instance_id connects (to the beacon's source IP and tcp_port), and never if a connection to that instance already exists (matched by address for --connect, or by same host + HELLO nick for an accepted one); --connect IP:PORT always connects.
Module layout: week12/netio.c holds read_all, write_all and the seven-step decoder frame_read_report (frame_read wraps it); frame.c holds the header checks and byte helpers; framedump.c and chat.c both call that one decoder.
Known limit: read_all is blocking, so a peer that sends 11 bytes of a header and then stops stalls the whole loop; every other peer and stdin wait until that peer sends the 12th byte or closes.

Run the checks:

```
make -C week12 test          # 8 framedump cases
make -C week12 acceptance    # grader-style checks (valgrind parts run on Linux only)
```

Experiment results for the week are in `week12/notes.md`.

## Rung 2: discovery (Phase 2)

No addresses are needed on the command line:

```
./chat --nick a                  # terminal 1 (or machine 1)
./chat --nick b --port 47476     # terminal 2 (or machine 2, any port)
```

- Every 2 s each instance broadcasts an 80-byte beacon to UDP 47474: to 127.255.255.255, and to every up IPv4 interface's broadcast address (or only to `--broadcast ADDR`).
- A peer not heard for 10 s is lost. It gets one `DISCOVERY lost` line, and its TCP connection is closed (`LOST fd=n`). This catches Wi-Fi being switched off.
- Discovery lines go to **stderr**, so the stdout grammar from week 12 is unchanged: `DISCOVERY self`, `DISCOVERY join nick=.. id=.. addr=..`, `DISCOVERY lost nick=.. id=.. reason=closed|bye|reject|expired`.
- macOS limit: the Mac loopback has no broadcast, so on one Mac discovery needs Wi-Fi (or another interface) to be up. See `week12/notes.md`.

