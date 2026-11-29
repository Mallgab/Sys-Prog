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

Draft written in Phase 0; each line is confirmed against the code in Phase 1.

Concurrency rule: one thread and one poll() loop watch the listening socket, stdin and every peer; nothing blocks except a read_all on a descriptor poll() reported readable.
Connect rule: in rung 1 only the side given --connect IP:PORT connects; the other side accepts (the beacon rule, lower instance_id connects, arrives in Phase 2).
Module layout: week12/netio.c holds read_all, write_all and the seven-step decoder frame_read; framedump.c and chat.c both call that one decoder.
Known limit: read_all is blocking, so a peer that sends 11 bytes of a header and then stops stalls the whole loop; every other peer and stdin wait until that peer sends more or closes.
