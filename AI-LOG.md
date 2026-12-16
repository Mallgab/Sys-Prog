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
- Done (29.11.2026, Kali VM): ran `ss-count-three-peers` on Linux, 6 lines for a 3-peer mesh (`notes.md`).

### Phase 2: rung 2 discovery (29.11.2026)

What the AI did:
- Wrote `discovery.c/.h`: the 80-byte beacon codec, the shared UDP socket (SO_REUSEADDR, plus
  SO_REUSEPORT on macOS), the broadcast list from `getifaddrs`, and `same_host`.
  Wrote `known.c/.h`: the instance_id -> connection list.
- Extended `chat.c` with beacons in the same poll loop, the connect rule, dedup (rules a/b/c in
  `link_or_connect`), 10 s expiry, one loss line per instance, `--broadcast`, and a 1 s
  connect timeout. Changed my stand-in `peers_poll` to take several extra descriptors.
- Measured on macOS: 127.255.255.255 is silently dropped (`notes.md`), so on one Mac,
  discovery runs over en0's broadcast.
- Tests: the Phase 1 checks still pass unchanged, and the dedup with `--connect` was repeated
  6 times (both id orders, always 1 connection). Added checks 9-12: discovery without
  --connect, a 3-instance mesh, kill -9 + restart + SIGSTOP expiry, and a hostile frame with
  a real peer. Result on macOS: 41 passed, 0 failed, 3 skipped. A 3-instance mesh under
  ASan/UBSan printed no reports.

What I did:
- TODO: run the two-machine hotspot demo with a partner, and the hostile `nc` from the other machine.
- Done (29.11.2026, Kali VM): three instances on one Linux machine all received the broadcast (`notes.md`, beacon-share-port).

### Phase 3: defense deliverables (29.11.2026)

What the AI did:
- Rewrote `README.md`: usage, the stdout grammar, a protocol section (frame, HELLO, MESSAGE, BYE,
  XOR layer, beacon), the rung claimed (2), the capability map C1-C11, the concurrency, connect
  and ownership rules, and known limits. C4 and C8 are left for me (wording from the spec).
- Wrote `week12/bench/beacon_rtt.c` and `week12/bench/perf.sh` (`make -C week12 bench`), ran
  them on my Mac and wrote `PERFORMANCE.md`: median beacon round trip 22.2 us, about 110 000
  frames/s, and 44 bytes per 20-character message.
- Found and removed a stray copy of acceptance checks 9-12 inside check 1's "build failed" branch
  (added by mistake in Phase 2; it ran only when the build failed).

What I did:
- TODO: fill in C4 and C8 from the spec, and the hotspot rows in `PERFORMANCE.md`.
- TODO: check the CI run on GitHub Actions is green on the final commit.
- Done (29.11.2026): demo parts E1-E6 between my Mac (172.20.10.2) and the Kali VM (172.20.10.3, bridged) on a phone hotspot: discovery with one connection (the lower id, the Mac, connected), messages both ways, kill -9, restart, network adapter off -> expiry, and the hostile `huge.bin` refused while the real peer kept talking.
- Done (29.11.2026, Kali VM): `make -C week12 acceptance` on Linux gave 44 passed, 0 failed, 0 skipped, including the valgrind checks 7 and 8 (good and evil frame: the same 1 alloc / 1 free, 4096 bytes, which is stdio's buffer).

### Split of chat.c (29.11.2026)

What the AI did:
- Moved the rung 2 logic out of `chat.c` (761 -> 568 lines) into `week12/mesh.c` and `mesh.h`:
  `handle_beacon` (now `mesh_handle_beacon`), `link_or_connect`, `expire_known`,
  `maybe_send_beacon`, `print_lost` and the discovery state `g_disc`. The function bodies moved
  unchanged; only names and parameters changed. `chat.c` keeps the sockets, the peer table and
  the poll loop, and exports `now_ms`, `connect_peer`, `add_connection` and `drop_peer` to mesh.c.
- Checked: zero warnings, `make test` 8/8, a 3-instance mesh under ASan/UBSan with no reports,
  and `make acceptance` on macOS: 41 passed, 0 failed, 3 skipped (valgrind), once no other chat was
  running. While my Kali VM chat was still on the hotspot, checks 9-10 failed only because the
  test chats correctly discovered and connected to it.

What I did:
- TODO: read `mesh.h` first, then `mesh.c`, and be able to explain why the split runs both ways.

## Video submission rework

The course work is now submitted as a recorded video (deadline 06.12.2026), with a new design
of my own (see `claude-code-prompt-video.md`, kept outside the repo). The previous rung 2
version for the oral defense is preserved under the git tag `oral-defense-rung2`.

### Phase 0: setup (30.11.2026)

What the AI did:
- Tagged the old version `oral-defense-rung2`, then removed `week12/`, `skeleton/`,
  `PERFORMANCE.md` and the old Makefile from the working tree (they stay in git history).
- Wrote the new `.gitignore` (`chat`, `*.o`, `downloads/`, test output), a top-level `Makefile`
  (`all`, `debug`, `test`, `clean`) building `./chat` from `src/`, a placeholder `src/main.c`, a
  stub `README.md`, and a CI job that checks the build, the warnings, the tests and `make debug` on Ubuntu.

What I did:
- TODO: make the GitHub repo public and check what the public history shows.

### Phase 1: minimum task (30.11.2026)

What the AI did:
- Wrote the modules `src/frame.c` (every wire format with named offsets, big-endian shifts),
  `net.c` (`read_all`, `write_all`, listen, connect with a 1 s timeout, `frame_send` in one
  write, `frame_recv` that checks the length before `malloc`), `discovery.c` (UDP 47474
  beacons to 127.255.255.255 and every interface's broadcast, the "heard" table, 10 s
  expiry, `getrandom` ids), `peers.c` (the TCP connection table), `ui.c` (output and
  commands) and `main.c` (arguments, the poll loop, the lower-id connect rule, HELLO dedup).
- Wrote `tests/test_frame.c` (unit tests for every format, including 0xFFFFFFFF, wrong magic
  or version, truncated and malformed payloads) and `tests/smoke.sh` (two chats, no address).
- Checked on macOS: zero warnings, unit tests 0 failures, smoke 10/10, the same under
  ASan/UBSan, and hostile `nc` input (wrong magic, wrong version, length 0xFFFFFFFF) refused
  and closed in 0.05 s for all three while a real peer kept chatting; an unknown type is ignored.

What I did:
- Ran `make && make test` in the Kali VM: zero warnings, unit tests 0 failures, smoke 10/10.
- Started `alice` and `bob` in two Kali terminals: both found each other at 127.0.0.1,
  joined, and each message arrived once on the other side.

### Phase 2: group chat (30.11.2026)

What the AI did:
- The full mesh already came from Phase 1: every pair applies the lower-id connect rule,
  so N chats get N(N-1)/2 connections, and the HELLO id check closes any duplicate.
- Wrote `tests/group.sh` (now part of `make test`): three chats, each must see 2 joins and
  both other messages exactly once; `/peers` lists both; `kill -9 c` and SIGINT to `b`
  (the same signal as Ctrl-C) each give exactly one "left" line, also after the 10 s
  beacon timeout has passed; `b` still exits 0 with "* bye".
- Its first run failed: `kill` hit a bash subshell, not the chat, because a shell function
  in a pipeline runs in a forked subshell. Fixed by calling perl directly, so `$!` is the
  chat's pid. Then 18/18, also with ASan/UBSan, with no sanitizer reports.
- During that run my Kali `alice` was still running and joined the Mac chats over the
  hotspot, an early sign that two machines work.

What I did:
- TODO: in Kali, run three chats in three terminals, check `ss -tnp | grep chat` shows
  3 connections (6 lines), then `kill -9` one and Ctrl-C another and watch the "left" lines.

### Phase 3: encryption (30.11.2026)

What the AI did:
- Vendored Monocypher 4.0.2 (`third_party/monocypher.c`, `.h`, `LICENCE.md`: BSD-2 or CC0)
  from the author's GitHub tag; it builds with our flags and zero warnings.
- Wrote `src/crypto.c`: the key is BLAKE2b-256 of `--key PASSPHRASE` (default passphrase
  documented); every frame payload becomes nonce(24, random) | MAC(16) | ciphertext with
  XChaCha20-Poly1305 (`crypto_aead_lock`), and the 12-byte header is the associated data,
  so changing the type or length fails the MAC. `net.c` seals in `frame_send` and opens in
  `frame_recv`; a wrong MAC closes that connection. `--plain` turns it off.
- A refused instance is remembered in the heard table, so the side that connects does not
  retry every 2 s (one "refused" line per pair, not one per beacon).
- Tests: `tests/test_crypto.c` (round trip, wrong key, a flipped ciphertext bit, a changed
  MAC, a changed header, too short, fresh nonces, empty payload), smoke runs both
  encrypted and `--plain`, `tests/crypto.sh` (three chats with different keys or `--plain`:
  nobody joins, each refusal printed once). Also clean under ASan/UBSan.
- The first `crypto.sh` run failed because my Kali chats (still the Phase 2 build, which
  has no encryption) kept connecting to the Mac test chats.

What I did:
- In Kali: `make && make test` passed (group 18/18, crypto 14/14).
- tcpdump proof in Kali: with `--plain` the capture shows `CHAT...` then `pineapple` in the
  clear; without it the same message is a 69-byte TCP payload (12 header + 24 nonce + 16 MAC
  + 8 timestamp + 9 text), `payload_len` reads 0x39 = 57, and the rest is random bytes.
- Learned: tcpdump block-buffers into a pipe, so `| grep` showed nothing until I added `-l`
  (and `grep --line-buffered`).
- Stopped the old Kali chats; then `crypto.sh` passed 14/14 and the whole `make test` passed.

### Phase 4: file transfer (30.11.2026)

What the AI did:
- Added the FILE_BEGIN / FILE_DATA / FILE_END formats to `frame.c` (named offsets; a name
  with `/`, `\`, `..` or control characters is refused when decoding) and `src/filexfer.c`:
  per peer one outgoing and one incoming transfer, BLAKE2b-256 over the file, one 32 KiB
  chunk per loop pass, `downloads/<name>` created with `O_EXCL` (never overwrites; an
  existing name gets `-1`, `-2`, ...), and a failed or interrupted file is deleted.
- Changed how frames are written: every frame now goes into the peer's output buffer and
  is written with `send(MSG_DONTWAIT)`, and poll() waits for POLLOUT while bytes are left.
  With blocking writes, two chats sending files to each other could both block in write()
  and never read again. A new chunk is made only when that peer's buffer is empty.
- Tests: unit tests for names and the three formats; `tests/file.sh` (text file, 5 MiB
  random file, empty file, a repeated name -> `note-1.txt`, a missing file, 5 MiB in both
  directions at once, a chat line during the transfer): 16/16, also under ASan/UBSan.
  Checked by hand that killing the sender mid-transfer deletes the partial file.

What I did:
- In Kali, sent `note.txt` (16 bytes), `photo.bin` (5 000 000 random bytes) and `empty.txt`
  (0 bytes) from alice to bob, with bob in another folder (`~/peer2`): all three printed
  "hash OK", and `sha256sum` matched for each pair (the empty file is `e3b0c442...`).

### Phase 5: two machines (30.11.2026)

What the AI did:
- Wrote `TWO-MACHINES.md`: the same commit on both (`git log -1 --oneline`), the same
  subnet (`ip -brief address`, ping), firewalls (ufw: UDP 47474 and a fixed `--port`),
  Wi-Fi client isolation (use a phone hotspot), WSL2 mirrored networking (not tested
  here), bridged VMs, and the test steps. No code changes were needed: discovery already
  sends to every interface's broadcast address and connects to the beacon's source.
- Pointed out that a bridged VM on the same Mac is one physical computer.
- My second machine turned out to be a Chromebook: Debian runs at `100.115.92.x` behind
  ChromeOS's NAT. Its beacons arrived, but every TCP connection to it timed out (tested
  from the Mac with `nc`, also with ChromeOS port forwarding for TCP 5000). It only
  worked when its chat happened to get the lower id, because then it connected out.
- So the AI added a "connect anyway" rule: if a peer is heard for 6 s and still has
  no connection, the higher id connects too. If both connect at once, both sides keep
  the connection the lower id started (the same one on both sides). A failed connect
  is reported once and retried every 10 s instead of at every beacon (each try can
  freeze the loop for up to 1 s). `tests/fallback.sh` checks it with fake peers in
  Python: 6/6, also under ASan/UBSan.
- Added a Chromebook section to `TWO-MACHINES.md`.

What I did:
- Installed `build-essential` on the Chromebook's Debian, found it fell off the hotspot
  once (asleep / another Wi-Fi), and got it joining Kali.
- After the fix, Kali and the Chromebook (both at `9d14e8c`): with Kali's id higher, the
  Chromebook connected at once and messages went both ways; with Kali's id lower, Kali's
  connect timed out once (one stderr line), and the Chromebook joined about 6 s later.
- TODO: for the video, also /peers on both, a file with matching sha256 on both
  machines, and Ctrl-C on one side.

### Phase 6: hardening (30.11.2026)

What the AI did:
- Found that a peer sending half a frame froze the whole chat: `frame_recv` used
  `read_all`, which waits for the full header and payload. Typing `CHAT` into `nc` was
  enough. Now each peer has an input buffer: one `read()` per POLLIN, and `frame_parse`
  takes out only whole frames (the header is still checked as soon as its 12 bytes are
  there, so `0xFFFFFFFF` is refused before anything is allocated or awaited).
- A connection that sends no HELLO within 10 s is closed (32 idle `nc` connections
  would otherwise fill the peer table), and a MSG before HELLO is refused instead of
  being shown as `<?>`.
- `tests/hostile.sh` (in `make test`, Python as the attacker): wrong magic, wrong version,
  `0xFFFFFFFF`, 64 KiB + 1, a MSG before HELLO, an escape sequence in a nick, half a
  header kept open (the chat keeps working, and closes it after 10 s), an unknown type
  (ignored), an escape in a message (shown as `?`), a FILE_BEGIN named `../evil`, and
  random bytes to an encrypted chat. 21/21, also under ASan/UBSan.
- The full suite found a bug in Phase 5's "connect anyway" rule: in `crypto.sh` a pair
  with different keys was refused twice, because the refused connection arrived before
  the beacon, and 6 s later the higher id connected anyway. Now a chat never uses the
  rule toward an address that has ever connected to it (chats there can reach it).
  `crypto.sh` 14/14 three times in a row, full `make test` passes, also under ASan/UBSan.
- In Kali the same `crypto.sh` still failed (3 refusals instead of 2): on Linux a chat
  hears a beacon both through the loopback broadcast and through eth0, so one machine
  shows up as 127.0.0.1 AND as 172.20.10.3, and the address check above did not match.
  Now every address of this machine (127.x and our own interface addresses) counts as
  one ("reached locally"). The Mac never showed it: there beacons come only via en0.
- `tests/valgrind.sh` for Linux: three chats under memcheck, messages, a 1 MiB file to two
  peers, one leaving by SIGINT; checks 0 errors and nothing definitely or possibly lost.

What I did:
- In Kali (after the address fix, no other chats running): `make debug && make test`
  passed every suite with no sanitizer reports, and `bash tests/valgrind.sh` passed
  (three chats and a 1 MiB file under memcheck: 0 errors, nothing definitely or
  possibly lost).
- Hostile `nc` in Kali: two frames claiming `0xFFFFFFFF` bytes were each refused with
  "payload too long" while the chat stayed connected to the Chromebook. (Pasting a
  command into the chat tab sends it as a message: run them in a second tab.)

### Phase 7: documentation (30.11.2026)

What the AI did:
- Wrote `README.md` (build, options, commands, output lines, tests, protocol tables,
  architecture in short, how to show each extra, limits), `ARCHITECTURE.md` (modules and
  ownership, the poll loop as ASCII, the buffers, the connect rule, the frame, one
  message in 15 steps, discovery, file transfer) and `VIDEO-SCRIPT.md` (a checklist
  before recording, then the shot list in the order of the requirements, about 14:30,
  with commands and a tip per segment, and marked spots for my own words).
- The message path in the course prompt says "read_all header, read_all payload"; since
  Phase 6 the code reads once into a buffer instead, and ARCHITECTURE.md describes what
  the code does and why.
- While checking `/help` for the docs, found that `./chat < /dev/null` never ended on
  macOS: poll() reports POLLNVAL for /dev/null there, and stdin was only checked for
  POLLIN/POLLHUP/POLLERR, so the loop spun. POLLNVAL now counts too (read() then returns
  0, end of input). Also aligned the `/help` columns.

What I did:
- TODO: read the three documents, put my own problems into the marked spots of
  `VIDEO-SCRIPT.md`, make the repo public, and record.

### Phase 8: file transfer removed, comments shortened (15.12.2026)

What the AI did:
- Removed file transfer (`filexfer.c/.h`, the FILE_* frames, `/file`, `read_all` and
  `write_all`, `tests/file.sh`). Group chat, encryption and two machines already give the
  maximum of 10 points for extras, and less code means fewer places for bugs.
  Types 0x03-0x05 are now unused and ignored.
- `frame_parse` now decrypts into a buffer the caller passes (one static 64 KiB buffer in
  `on_peer`), so receiving a frame allocates nothing.
- Dropped the file checks from `test_frame.c`, `hostile.sh` (now 19 checks) and
  `valgrind.sh` (now checks a message instead of a file). Updated README, ARCHITECTURE and
  TWO-MACHINES.
- Rewrote the code comments: a short header per file and a short comment before each
  function or block, no end-of-line comments. Checked with `gcc -E -P` that the code
  itself did not change; `make` has zero warnings and `make test` passes on macOS.
- Helped me write the code explanation for the video and the steps for the tcpdump test.

What I did:
- tcpdump test in Kali (15.12.2026): with `--plain` the nicks and `hi` are readable (the
  message frame is 22 bytes = 12 header + 8 timestamp + 2 text), and Ctrl-C sends a
  12-byte BYE. With `--key rbs-sysprog-chat` on both sides, the HELLOs are 60 and 62 bytes
  and the message `big word` is 68 bytes: each frame is 40 bytes longer (24 nonce + 16 MAC),
  no text is readable, and bob still shows the message.
- TODO: rerun `bash tests/valgrind.sh` in Kali after the file transfer removal.
