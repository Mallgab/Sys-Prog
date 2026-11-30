# Video script

Target: **12–15 minutes**, segments in the order the requirements list them. Times are a
guide (total about 14:30). Commands are for Kali; the second machine is the Chromebook
(Debian) on the same iPhone hotspot.

Marked **✏️ YOUR WORDS** = say it yourself, about what really happened to you. Do not read
the notes out: they are reminders.

## Before recording (checklist)

- [ ] The GitHub repo is **public** (open the URL in a private browser window: no login).
- [ ] Both machines on the hotspot, plugged in, Chromebook set not to sleep.
- [ ] Every old chat stopped on every machine: `pkill -f 'chat --nick'`.
- [ ] Terminal **opaque** (Kali: Settings → Appearance → transparency 0 %) and the browser
      closed: in earlier screenshots a Gmail window with your address showed through.
- [ ] Font size big enough to read at 1080p (Ctrl + `+` a few times), dark theme.
- [ ] A ~5 MB picture ready **in the folder the chat runs in** (`/file` does not expand
      `~`), e.g. pick one from `ls -l /usr/share/backgrounds/kali/` and
      `cp /usr/share/backgrounds/kali/<one>.png ~/video-demo/Sys-Prog/photo.png` after
      step 1; and no old `downloads/` folder on the receiver.
- [ ] `sudo` used once just before recording, so tcpdump does not ask for the password on screen.
- [ ] Split the terminal into panes (Kali terminal: right click → Split) so command and
      reaction are visible together.

## 1. Clone from the public repo and build (1:00)

Show that it starts from nothing.

```bash
cd ~ && rm -rf video-demo && mkdir video-demo && cd video-demo
git clone https://github.com/Mallgab/Sys-Prog.git
cd Sys-Prog && make
git log -1 --oneline
```

> Tip: the `gcc ... -Wall -Wextra -std=c17` lines must be visible, and that no warning
> appears. Say: "only build-essential is needed; Monocypher is vendored as source in
> third_party."

## 2. Two terminals: they find each other (0:45)

Split the terminal into two panes, both in `~/video-demo/Sys-Prog`.

```bash
./chat --nick alice
```

```bash
./chat --nick bob
```

> Tip: point at `* found bob at 127.0.0.1:...` and `* bob joined`: no address was typed,
> and the TCP port is different on every start (port 0 = any free port).

## 3. Chat (0:30)

Type `hi bob` in alice and `hi alice` in bob. Then `/peers` in alice, and `/help`.

> Tip: the format `[HH:MM:SS] <nick>: text`. Say "the message goes straight from one
> program to the other over TCP: there is no server."

## 4. How discovery works (1:30)

Explain with `src/discovery.c` open (or the Discovery section of ARCHITECTURE.md):

- every 2 s a 14–44 byte UDP beacon to port 47474: `CHAT`, version, type, **TCP port**,
  **random instance id**, nick;
- sent to `127.255.255.255` (same machine) and to every interface's broadcast address
  (`getifaddrs`), so the same binary works on one machine and on a LAN;
- `SO_REUSEPORT`: several chats on one machine share port 47474; `SO_BROADCAST` to send;
- the receiver takes the **IP from the packet's source** and the port from the beacon;
- own beacon ignored (same id); not heard for 10 s = gone;
- **connect rule**: the lower id connects, so each pair gets exactly one connection.

> Tip: show the beacon table in README.md for a second. Optional:
> `sudo tcpdump -l -i lo -X udp port 47474` shows `CHAT` and the nick in a beacon.

## 5. Architecture (3:00)

Open ARCHITECTURE.md and go through, in this order:

1. **Modules** (the diagram): main, discovery, peers, net, frame, crypto, filexfer, ui;
   "frame.c is the only place that knows the field order."
2. **The poll loop** (the ASCII diagram): one process, one thread, no locks; what is in
   the poll list; beacon timer; why stdin is in the same loop.
3. **The frame**: 12-byte header, big endian with shifts, never a struct on the wire,
   length checked before allocating (64 KiB).
4. **One message, step by step** (the 15 steps): keyboard → stdin → `msg_encode` →
   `chat_seal` → output buffer → `send` → TCP → bob's poll → one `read` → header check
   → whole payload? → `chat_open` → print.
5. **Robustness**: input and output buffers (a half-sent frame or a slow peer never
   freezes the loop), SIGINT only sets a flag, SIGPIPE ignored, clean shutdown with BYE,
   ownership of every allocation (the table in ARCHITECTURE.md).

> Tip: scroll slowly, zoom on the diagrams. This segment can be longer than in a live
> defense: show the real functions (`on_peer`, `frame_parse`) for a few seconds each.

## 6. Development approach (2:30)

**The order** (show `git log --oneline --reverse` scrolling):

| Step | Commits | What |
|---|---|---|
| 0 | `9c2fbf7` | new design, Makefile, CI on GitHub Actions |
| 1 minimum task | `e70273a` … `686dfb1` | frame.c + unit tests, net.c, discovery and peers, poll loop and connect rule, smoke test |
| 2 group chat | `94c196e` | 3-chat test: full mesh, kill -9, Ctrl-C |
| 3 encryption | `c714f53` … `0f1ab1c` | Monocypher vendored, sealing every frame, tests, tcpdump proof |
| 4 files | `baaaf08` … `d98ec0c` | FILE_* formats, non-blocking writes, `/file`, sha256 proof |
| 5 two machines | `bf0f326` … `1dfbb61` | "connect anyway" for NAT, TWO-MACHINES.md |
| 6 hardening | `a0e6754` … `a40d2ce` | input buffers, HELLO deadline, hostile and Valgrind tests, Linux address fix |
| 7 docs | (last commits) | README, ARCHITECTURE, this script |

Say how you worked: small steps, a test for each feature (`make test` runs 9 suites),
each phase tested on the Mac **and** in Kali before the next.

**✏️ YOUR WORDS: how you used the AI.** Be honest and short: I used Claude Code as an
assistant; it wrote code in phases, I tested every phase on my machines, decided, and
committed; AI-LOG.md records what it did and what I did.

**✏️ YOUR WORDS: problems you met** (pick 2–3, say them in your own words; each is in
AI-LOG.md):

- **Private repo**: `git clone` in Kali asked for a username and password → used a
  token; the repo must be public for the submission.
- **tcpdump showed nothing** with `| grep`: tcpdump buffers 4 KiB when its output is a
  pipe → `tcpdump -l`.
- **Old chats joined the tests** (an old Kali build kept connecting to the Mac's test
  chats): discovery works across machines, so the tests need a quiet network.
- **The Chromebook could not be reached**: Debian runs behind ChromeOS NAT
  (`100.115.92.x`); its beacons arrived but every connection to it timed out, and it
  worked only when its chat had the lower id → the "connect anyway after 6 s" rule.
  Also: `make` and `ufw` missing, and the Chromebook fell off the hotspot once.
- **Found by testing in Kali, not on the Mac**: on Linux one machine is heard as
  127.0.0.1 and as 172.20.10.3, so a refused peer was retried → all local addresses
  count as one.
- **Found while hardening**: typing `CHAT` into `nc` froze the whole chat (it waited for
  the rest of the frame) → per-peer input buffer.

> Tip: for each problem, one sentence "what I saw", one "why", one "the fix". Show the
> commit for it in `git log`.

## 7. The extras, each working, then how it is made

### 7a. Group chat, +1 (1:00)

Three panes: `./chat --nick alice`, `./chat --nick bob`, `./chat --nick carol`. A line in
each. Then in a fourth pane:

```bash
ss -tnp | grep chat
```

6 lines = 3 connections (each seen from both ends). Then `kill -9 $(pgrep -f 'nick carol')`
→ alice and bob print `* carol left`; Ctrl-C in bob → `* bye`, alice prints `* bob left`.

> How: lower id connects, so N chats = N(N−1)/2 connections; a typed line goes to every
> peer; "left" from a closed socket, BYE, or 10 s of silence, printed once.

### 7b. Encryption, +1 (1:30)

Pane 1: `sudo tcpdump -l -i lo -A 'tcp' | grep --line-buffered -i pineapple`

Panes 2 and 3: `./chat --nick alice --plain` and `./chat --nick bob --plain`; type
`pineapple` → it appears in tcpdump. Ctrl-C both, start them **without** `--plain`, type
`pineapple` again → tcpdump stays silent. To show the packets are there:
`sudo tcpdump -l -i lo -A 'tcp and greater 100'`: `CHAT` then random bytes, length 69.

> Tip: the startup line says `PLAIN TEXT` or `encrypted`. How: key = BLAKE2b(passphrase);
> each frame: random 24-byte nonce, XChaCha20-Poly1305, 16-byte MAC over the header too;
> a wrong MAC closes the connection. Say the limits (pre-shared key, beacons not hidden).

### 7c. File transfer, +1 (1:15)

On the two machines (or two folders on one machine, each chat needs its own `downloads/`):

```bash
/file photo.png
```

Receiver prints `* received downloads/photo.png (… bytes, hash OK)`. Then on the sender:

```bash
sha256sum photo.png
```

and on the receiver:

```bash
sha256sum downloads/photo.png
```

Same hash. Send it again: `photo-1.png` (never overwrites). An empty file works too.

> How: BEGIN (id, size, name), 32 KiB DATA chunks, one per loop pass, END with BLAKE2b;
> names with `/` or `..` refused; chat keeps working during the transfer.

### 7d. Two machines, +2 (1:30)

On both machines:

```bash
git log -1 --oneline
```

```bash
ip -brief address
```

Same commit, different addresses (Kali `172.20.10.3`, Chromebook: in ChromeOS network
settings, e.g. `172.20.10.4`). Start `./chat --nick kali` and `./chat --nick chromebook`,
`/peers` on both shows **the other machine's IP**, a few lines, the file from 7c if not
done there.

> Tip: say why a phone hotspot (university Wi-Fi isolates clients), and that the
> Chromebook is behind NAT, so it connects out (the "connect anyway" rule).

### Optional, if time is left: hardening (0:45)

Next to a running chat, in another pane (port from its startup line):

```bash
printf 'CHAT\x01\x02\x00\x00\xff\xff\xff\xff' | nc 127.0.0.1 PORT
```

→ `refused a frame …: payload too long`, chat keeps running. And `bash tests/valgrind.sh`
→ `ERROR SUMMARY: 0 errors`.

## End (0:15)

"All of it is in the public repo: README for usage, ARCHITECTURE for the design,
`make test` for the tests."
