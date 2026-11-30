# P2P terminal chat in C

Course work for **System Programming (C and Linux)**, Riga Business School, 2026.

A chat for the terminal with **no server**: every copy of the program finds the others
with UDP broadcast and talks to each of them over its own TCP connection.

- Minimum task: two terminals on one Linux machine find each other and chat.
- Extras: **group chat** (full mesh), **encryption** (XChaCha20-Poly1305),
  **file transfer** (`/file`), and **two machines** on one network.
- One process, one thread, one `poll()` loop. C17, no libraries to install.

```
* you are alice (id 3f2a91c4), TCP port 41625; looking for peers (UDP 47474)
* encrypted (XChaCha20-Poly1305, DEFAULT key: use --key)
* found bob at 127.0.0.1:39725
* bob joined
[14:02:11] <bob>: hi alice
hello bob
/file photo.png
* sending photo.png (5000000 bytes) to 1 peer(s)
* sent photo.png to bob (5000000 bytes)
```

## Build and run

On Ubuntu, Debian or Kali you need only `build-essential` (and `git`):

```bash
git clone https://github.com/Mallgab/Sys-Prog.git && cd Sys-Prog && make
```

Then, in two terminals:

```bash
./chat --nick alice
```

```bash
./chat --nick bob
```

No address is typed: within about 2 s each prints `* found ...` and `* ... joined`.
Type a line and press Enter to send it to everyone.

```
./chat --nick NAME [--port P] [--key PASSPHRASE] [--plain]
```

| Option | Meaning |
|---|---|
| `--nick NAME` | 1–31 characters, no control characters. Required. |
| `--port P` | TCP port to listen on. Default `0`: the system picks a free one and the beacon announces it, so several chats run on one machine with no flags. Choose one only for a firewall rule. |
| `--key PASSPHRASE` | Shared passphrase for encryption. Default `rbs-sysprog-chat` (so the demo works without typing one). Everyone in a chat must use the same one. |
| `--plain` | No encryption. Only for showing the difference in a packet capture. |

| Command | What it does |
|---|---|
| a normal line | sent to every connected peer |
| `/file PATH` | sends the file to every peer; they save it in `downloads/` |
| `/peers` | lists the connected peers: nick, instance id, IP:port |
| `/help` | lists the commands |
| `/quit` | leaves (so do Ctrl-C and Ctrl-D) |

What you see:

| Line | Meaning |
|---|---|
| `* found bob at 172.20.10.3:41353` | bob's beacon was heard (UDP) |
| `* bob joined` | the TCP connection is up and bob's HELLO arrived |
| `[14:02:11] <bob>: text` | a message (time from the sender's clock) |
| `* bob left` | bob said BYE, its connection closed, or it was silent for 10 s |
| `* received downloads/x.png (N bytes, hash OK)` | a file arrived and its BLAKE2b hash matched |
| `* refused a frame from ...: reason; closing that connection` | bad input: only that connection is closed |

## Make targets and tests

| Command | What it does |
|---|---|
| `make` | builds `./chat` with `gcc -Wall -Wextra -std=c17 -O2 -g` (zero warnings) |
| `make debug` | rebuilds with `-fsanitize=address,undefined` |
| `make test` | all tests below except Valgrind (about 2 minutes) |
| `make clean` | removes everything `make` built |
| `bash tests/valgrind.sh` | Linux only: three chats and a file transfer under Valgrind |

| Test | What it proves |
|---|---|
| `tests/test_frame.c` | every wire format: round trips, big endian, 64 KiB limit, `0xFFFFFFFF`, bad magic and version, unsafe file names |
| `tests/test_crypto.c` | seal and open, wrong key, one flipped bit, changed header, fresh nonces |
| `tests/smoke.sh` | the minimum task: two chats, no address, each gets the other's message (encrypted and `--plain`) |
| `tests/group.sh` | three chats: full mesh, every message once, `kill -9` and Ctrl-C each give one "left" |
| `tests/crypto.sh` | chats with different keys or `--plain` never join and say so once |
| `tests/file.sh` | text, 5 MiB and empty files byte-identical; `name-1.txt` instead of overwriting; files both ways at once |
| `tests/fallback.sh` | a peer that cannot be reached (NAT) still gets connected |
| `tests/hostile.sh` | wrong magic and version, `0xFFFFFFFF`, half a frame, injected messages, escapes, `../` names, bad MAC |
| `tests/valgrind.sh` | 0 errors, nothing definitely or possibly lost |

The tests start real chats on UDP 47474, so **no other chat may run on the same network**
while they run (it would join in). `fallback.sh` and `hostile.sh` use `python3` as a fake or
hostile peer. GitHub Actions runs `make`, `make test` and `make debug` on Ubuntu 24.04.

## Protocol

All integers are big endian, written and read byte by byte with shifts (`frame.c`); no C
struct is ever sent. Every field order is in `frame.c` as named offsets.

**UDP beacon** (port 47474, every 2 s, to `127.255.255.255` and to the broadcast address of
every up IPv4 interface):

| Field | Bytes |
|---|---|
| magic `CHAT` | 4 |
| version (1) | 1 |
| type (0x10, beacon) | 1 |
| tcp_port | 2 |
| instance_id (random, never 0) | 4 |
| nick_len | 1 |
| nick | 1–31 |

**TCP frame** (the header is checked before anything is allocated):

| Field | Bytes |
|---|---|
| magic `CHAT` | 4 |
| version (1) | 1 |
| type | 1 |
| reserved (0) | 2 |
| payload_len | 4 (at most 65 536) |
| payload | payload_len |

| Type | Payload (before encryption) |
|---|---|
| 0x01 HELLO | instance_id (4), nick_len (1), nick |
| 0x02 MSG | timestamp (8, seconds since 1970), text |
| 0x03 FILE_BEGIN | file_id (4), size (8), name_len (1), name |
| 0x04 FILE_DATA | file_id (4), data (1 B – 32 KiB) |
| 0x05 FILE_END | file_id (4), BLAKE2b-256 hash of the file (32) |
| 0x06 BYE | empty |
| other | ignored, the connection stays open |

With encryption (the default) the payload on the wire is
`nonce (24, random) | MAC (16) | ciphertext`, and the 12-byte header is the associated
data: it is readable, but changing it makes the MAC fail.

## Architecture in short

```
main.c       command line, the poll() loop, the connect rule, commands
discovery.c  UDP beacons and the table of chats heard ("found")
peers.c      TCP connections: per-peer input and output buffers
net.c        sockets, read_all / write_all, frame_build / frame_parse (+ sealing)
frame.c      every wire format, field by field
crypto.c     Monocypher: key from passphrase, seal / open
filexfer.c   one outgoing and one incoming file per peer
ui.c         everything printed, and parsing what is typed
```

Each pass of the loop sends a beacon if due, drops chats silent for 10 s, `poll()`s the
listening socket, the UDP socket, stdin and every peer, then handles what is ready. The
lower instance id opens the TCP connection, so N chats form a full mesh. See
[ARCHITECTURE.md](ARCHITECTURE.md) for the loop, the buffers and the path of one message.

## The extras and how to show them

| Extra | Demo | How it works |
|---|---|---|
| Group chat | three terminals, then `ss -tnp \| grep chat` shows 3 connections (6 lines) | lower id connects to higher id; a typed line goes to every peer |
| Encryption | `sudo tcpdump -l -i lo -A 'tcp' \| grep --line-buffered -i pineapple` shows the word with `--plain` and nothing without | XChaCha20-Poly1305 per frame, key = BLAKE2b(passphrase) |
| File transfer | `/file photo.png`, then `sha256sum photo.png downloads/photo.png` | BEGIN, 32 KiB chunks one per loop pass, END with BLAKE2b; never overwrites |
| Two machines | [TWO-MACHINES.md](TWO-MACHINES.md): same commit, `ip -brief address`, firewall, hotspot | beacons go to every interface's broadcast; connect to the beacon's source address |

`tcpdump -l` matters: without it tcpdump buffers 4 KiB before passing anything to `grep`.

## Limits (what this does not do)

- **The key is pre-shared and only as strong as the passphrase.** BLAKE2b is fast, so a
  short passphrase can be guessed offline from a capture; the default one is public.
  There is no key exchange, so no forward secrecy (a leaked passphrase opens old
  captures) and no replay protection. A real design would use an X25519 handshake per
  connection (Monocypher has it) and a slow password hash (Argon2) for the passphrase.
- **Not hidden:** beacons (nick, TCP port, instance id), and each frame's type and length.
  `--key` is visible in `ps` to other users of the machine.
- **Nicks are not unique and not proved:** anyone with the key can call themself "bob".
- **One local network, IPv4 broadcast:** no internet, no IPv6. Wi-Fi with client isolation
  (eduroam, cafés) blocks it: use a phone hotspot. Behind NAT (Linux on a Chromebook,
  WSL2 without mirrored networking) it works only because the other side connects.
- **A failing connect can freeze the loop for up to 1 s** (the connect timeout); it is
  retried every 10 s, not at every beacon.
- **Files:** one file at a time per peer (`/file` again while one is going says so), no
  resume, and no size limit on the receiving disk. A peer more than 1 MiB behind is
  disconnected.
- **Sizes:** at most 32 peers, 64 chats heard, 4 096 bytes per typed line (longer lines
  go in pieces), 255-byte file names.

## Repository

| Path | What |
|---|---|
| `src/` | the program (8 modules, `.c` + `.h` each) |
| `third_party/` | Monocypher 4.0.2, unmodified, with `LICENCE.md` (BSD-2-Clause or CC0) |
| `tests/` | unit tests and test scripts |
| [ARCHITECTURE.md](ARCHITECTURE.md) | modules, the poll loop, the frame, one message step by step |
| [TWO-MACHINES.md](TWO-MACHINES.md) | checklist for two computers: network, firewall, WSL2, Chromebook |
| [VIDEO-SCRIPT.md](VIDEO-SCRIPT.md) | the shot list for the submission video |
| [AI-LOG.md](AI-LOG.md) | what was done with an AI assistant (Claude Code) and what I did |
