# AI log

Honest record of what an AI assistant (Claude Code) wrote and what I did myself.

## Week 12

### Phase 0: repository setup (29.11.2026)

What the AI did:
- Created this repository from an empty folder (`git init`).
- Wrote **stand-in** headers `skeleton/frame.h`, `skeleton/netio.h`, `skeleton/peers.h`
  from the declarations in my prompt, because I did not have the official
  handed-out headers on my machine. Each is marked `STAND-IN` at the top.
- Put a clearly marked **placeholder** XOR key in `week12/classkey.h`.
- Created `.gitignore`, `README.md`, this file, `.github/workflows/ci.yml` and a
  top-level `Makefile` that delegates to `week12/`.

What I did:
- TODO: copy the official skeleton headers over the stand-ins.
- TODO: paste the real class key into `week12/classkey.h`.
- Created the GitHub repository (Mallgab/Sys-Prog) and told the AI to add it as
  `origin` and push.

### Phase 1: HW12 core, rung 1 (29.11.2026)

What the AI did:
- Wrote all of `week12/`: `frame.c` (big-endian helpers, header checks, frame_encode/decode),
  `netio.c` (read_all, write_all, the seven-step decoder `frame_read_report`, frame_write),
  `payload.c` (HELLO, MESSAGE, XOR layer), `peers.c` plus `peers_api.h` (my own guessed
  signatures for the four peers.h functions), `framedump.c`, `chat.c` and the `Makefile`.
- Created the seven test frames (`tests/make_frames.sh`), `tests/run_tests.sh` (8 cases)
  and `tests/acceptance.sh` (the grader's checks 1-8).
- Ran on macOS: `make test` gives 8 passed, 0 failed. `acceptance.sh` gives 21 passed,
  0 failed, 3 skipped (valgrind and `ulimit -v` don't exist or don't work on macOS).
  ASan/UBSan build (`make debug`) ran clean on a two-peer session, the hostile frames, a bad
  HELLO, a bad MESSAGE and an unknown type with a payload.
- Ran the experiments in `week12/notes.md` with small throwaway programs and quoted the real
  output. Left `ss-count-three-peers` (needs Linux) and `beacon-bytes` (Phase 2) as TODO.
- Added an acceptance step with valgrind to CI, so the valgrind checks run on Ubuntu.
- Design choices I should be able to defend: no malloc anywhere (fixed static buffers), one
  write() per frame, HELLO/MESSAGE payload checks only in chat (framedump does only the seven
  steps), and HELLO nick_len assumed to be 4 bytes (still to check against spec 2.4).

What I did:
- TODO: read every file and be able to explain the poll loop and the decoder line by line.
- TODO: check HELLO nick_len width and the XOR key alignment against the official spec.
- TODO: paste the real class key and the official headers, then rerun `make test` and `make acceptance`.
- TODO: run `ss-count-three-peers` on Linux.
