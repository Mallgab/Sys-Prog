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
Connect rule: in rung 1 only the side given --connect IP:PORT connects and the other side accepts; the beacon rule (lower instance_id connects) arrives in Phase 2.
Module layout: week12/netio.c holds read_all, write_all and the seven-step decoder frame_read_report (frame_read wraps it); frame.c holds the header checks and byte helpers; framedump.c and chat.c both call that one decoder.
Known limit: read_all is blocking, so a peer that sends 11 bytes of a header and then stops stalls the whole loop; every other peer and stdin wait until that peer sends the 12th byte or closes.

Run the checks:

```
make -C week12 test          # 8 framedump cases
make -C week12 acceptance    # grader-style checks (valgrind parts run on Linux only)
```

Experiment results for the week are in `week12/notes.md`.
