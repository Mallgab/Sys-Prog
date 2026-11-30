# Architecture

One process, one thread, one `poll()` loop. There are no threads and no locks: at any
moment the program does exactly one thing, and `poll()` decides what that is. Nothing
ever waits on one peer while another one has data: every socket is read only after
`poll()` says it is readable, and every write is non-blocking.

## Modules

Each module is one `.c` and one `.h` in `src/`. An arrow means "calls".

```
                     main.c   arguments, the poll() loop, connect rule, commands
             ┌─────────┬──────┴───┬──────────┬──────────┐
             v         v          v          v          v
       discovery.c  peers.c    net.c     filexfer.c    ui.c
       UDP beacons  TCP table  sockets   /file state   output and
       "heard"      in / out   frames    both ways     typed commands
       table        buffers    sealing
             │                    │          │
             └───────> frame.c <──┴──────────┘   every wire format, field by field
                                  │
                                  v
                              crypto.c  ──>  third_party/monocypher.c
                              seal / open     XChaCha20-Poly1305, BLAKE2b
```

| Module | Owns | Main functions |
|---|---|---|
| `main.c` | `struct app`: the whole state (static in `main`) | `main` (the loop), `on_beacon` (connect rule), `on_accept`, `on_peer`, `handle_frame`, `on_hello`, `on_stdin`, `send_text`, `start_file`, `pump_files` |
| `discovery.c` | the UDP socket, our beacon, the `heard` table (64 entries) | `discovery_open`, `discovery_send_if_due`, `discovery_receive`, `discovery_expire`, `discovery_is_local` |
| `peers.c` | the TCP table (32 entries), each peer's input and output buffer | `peers_add`, `peers_remove`, `peer_read`, `peer_consume`, `peer_queue`, `peer_flush` |
| `net.c` | the key, one static output frame buffer | `read_all`, `write_all`, `net_listen`, `net_connect`, `frame_build`, `frame_parse` |
| `frame.c` | nothing: callers pass the buffers | `*_encode` / `*_decode` for header, HELLO, MSG, FILE_*, beacon; `nick_valid`, `file_name_valid` |
| `crypto.c` | nothing | `chat_key_from_passphrase`, `chat_seal`, `chat_open`, `chat_random`, `chat_wipe` |
| `filexfer.c` | open files of transfers in progress | `xfer_out_start` / `next` / `stop`, `xfer_in_begin` / `data` / `end` / `abort` |
| `ui.c` | nothing | `ui_parse`, `ui_message`, `ui_status`, `ui_help` |

**Who frees what** (also commented at each allocation):

| Allocation | Owner | Freed by |
|---|---|---|
| a peer's output buffer `p->out` (grows, at most 1 MiB) | the peer entry | `peers_remove` |
| a peer's input buffer `p->in` (64 KiB + 12, on its first read) | the peer entry | `peers_remove` |
| a received payload (`frame_parse` result) | `on_peer` | `free(payload)` right after `handle_frame` |
| file descriptors of transfers | `struct xfer_out` / `xfer_in` | `xfer_out_stop` / `xfer_in_abort` (called by `peers_remove`) |
| `getifaddrs` lists | the function that asked | `freeifaddrs` in the same function |

Everything else is static or on the stack. At shutdown `main` removes every peer, closes
the UDP and listening sockets and wipes the key, so Valgrind sees no leaks.

## The poll loop

```
            ┌───────────────────────────────────────────────────────────┐
            │ 1. send our beacon if 2 s have passed                     │
            │ 2. forget chats not heard for 10 s  -> "* bob left"       │
            │ 3. close connections with no HELLO after 10 s             │
            │ 4. build the poll list:                                   │
            │      [0] listening TCP socket   POLLIN                    │
            │      [1] UDP socket (47474)     POLLIN                    │
            │      [2] stdin                  POLLIN  (-1 after EOF)    │
            │      [3..] every peer           POLLIN, + POLLOUT if its  │
            │                                 output buffer is not empty│
            │ 5. poll(), sleeping until the next beacon (at most 1 s),  │
            │    or not at all if a file chunk can be made now          │
            └──────────────────────────────┬────────────────────────────┘
                                           │ something is ready
                                           │ (EINTR from Ctrl-C: back to the top,
                                           │  where while (!g_stop) ends the loop)
                                           v
            ┌───────────────────────────────────────────────────────────┐
            │ 6. each peer:  readable -> on_peer: one read(), handle    │
            │                            every whole frame now buffered │
            │                writable -> peer_flush: send what is left  │
            │ 7. pump_files: one 32 KiB file chunk to each peer whose   │
            │                output buffer is empty                     │
            │ 8. listener readable -> accept, send our HELLO            │
            │ 9. UDP readable      -> a beacon: "* found", connect rule │
            │10. stdin readable    -> read, handle each complete line   │
            └──────────────────────────────┬────────────────────────────┘
                                           │
                                           └──> back to 1, until g_stop
```

`g_stop` is set by the SIGINT/SIGTERM handler (it does nothing else), by `/quit` and by
end of input. Then the loop ends and `main` sends BYE to every peer, closes every fd,
frees every buffer and prints `* bye`. SIGPIPE is ignored, so writing to a peer that just
died gives an error code (EPIPE) instead of killing the program.

### Why buffers on both sides

- **Input.** A frame can arrive in pieces. If the loop read "until the frame is
  complete", a peer that sends half a frame (or a person typing `CHAT` into `nc`) would
  freeze the whole chat. So `on_peer` does **one** `read()` into the peer's buffer and
  `frame_parse` takes out only whole frames; half a frame waits for the next pass.
- **Output.** `frame_build` makes the bytes, `peer_queue` appends them to the peer's
  output buffer, and `peer_flush` sends with `send(MSG_DONTWAIT)`: whatever the socket
  does not take now stays buffered, and the loop asks for POLLOUT. With blocking writes,
  two chats sending files to each other could both wait in `write()` forever.

### The connect rule

Every chat hears every other chat's beacon. For each one it is not connected to:

1. same instance id already connected -> nothing to do;
2. that chat refused our key before -> do not try again;
3. **our id is lower -> connect**; higher -> wait, the other one connects to us;
4. still not connected 6 s after its first beacon, and nothing from its machine has ever
   connected to us -> connect anyway (it cannot reach us: NAT, as on a Chromebook);
5. a failed connect is reported once and retried every 10 s.

If both sides connect at the same moment, `on_hello` keeps the connection the **lower**
id started. Both sides compute the same answer, so both close the same one. Result:
exactly one TCP connection per pair; N chats give N(N−1)/2 connections, a full mesh.

## The frame

```
 byte   0         4      5      6          8                    12
        ┌─────────┬──────┬──────┬──────────┬────────────────────┬────────────────────┐
        │ C H A T │ ver  │ type │ reserved │ payload_len (BE)   │ payload            │
        │    4    │  1   │  1   │    2     │        4           │ payload_len bytes  │
        └─────────┴──────┴──────┴──────────┴────────────────────┴────────────────────┘
                                                                  │
                                    with encryption (default):    v
                                 ┌───────────┬──────────┬──────────────────┐
                                 │ nonce 24  │ MAC 16   │ ciphertext       │
                                 │ (random)  │ Poly1305 │ = plaintext size │
                                 └───────────┴──────────┴──────────────────┘
```

- The header is checked as soon as its 12 bytes are in: magic, version, and
  `payload_len <= 65 536`. A frame claiming `0xFFFFFFFF` bytes is refused before any
  allocation and before waiting for it, and only that connection is closed.
- The header is the AEAD's associated data: readable on the wire (the receiver needs
  the length), but changing a byte of it makes the MAC fail.
- The offsets live in `frame.c` as named constants (`HDR_LEN = 8`, `MSG_TEXT = 8`, ...).
  Adding a field means changing those constants and one encode and one decode function.

Example, an encrypted MSG with the text `pineapple` (9 bytes): payload = 8 (timestamp)
+ 9 = 17, on the wire 17 + 40 = 57 = 0x39, so the TCP segment carries 12 + 57 = **69**
bytes, and tcpdump shows `CHAT` followed by random bytes.

## How one message travels from one terminal to the other

alice types `hi bob` and presses Enter; bob sees `[14:02:11] <alice>: hi bob`.

**At alice**

1. **Keyboard.** The terminal collects the line and gives it to the program when Enter is
   pressed: stdin becomes readable.
2. **poll wakes up.** `poll()` returns with `POLLIN` on `fds[2]` (stdin).
3. **stdin read.** `on_stdin` does one `read()` into the line buffer (`struct line_buf`,
   4 KiB) and finds the `\n`.
4. **Command or text?** `on_line` calls `ui_parse`: not starting with `/`, so `CMD_TEXT`.
5. **Frame encode.** `send_text` calls `msg_encode`: 8-byte timestamp (big endian, with
   shifts) + the text. Then, for **every** peer, `send_frame`.
6. **Encrypt.** `frame_build` writes the 12-byte header with the final length (text + 8
   + 40), then `chat_seal`: 24 random bytes from `getrandom` as nonce,
   `crypto_aead_lock` encrypts the payload and computes the 16-byte MAC over the header
   and the ciphertext.
7. **Write.** `peer_queue` appends the frame to that peer's output buffer; `peer_flush`
   calls `send(..., MSG_DONTWAIT)`. Usually the kernel takes it all at once; any rest
   is sent when `poll()` reports POLLOUT.
8. **Kernel / TCP.** The kernel splits the bytes into TCP segments and sends them to bob's
   machine (or through loopback on the same machine). TCP handles loss, order and
   retransmission.

**At bob**

9. **poll wakes up.** The bytes reach bob's socket buffer; bob's `poll()` returns with
   `POLLIN` on alice's fd.
10. **Read.** `on_peer` finds alice by fd and does one `read()` into alice's input buffer.
11. **Validate the header.** `frame_parse`: are 12 bytes there? `frame_header_decode`
    checks magic `CHAT`, version 1 and length <= 64 KiB. Bad -> refuse, close only this
    connection.
12. **Whole payload?** If fewer than `payload_len` bytes are buffered, stop here and wait
    for the next `poll()`. Here all 69 bytes came in one segment.
13. **Decrypt.** `take_payload` allocates the plaintext buffer (17 bytes) and calls
    `chat_open`: `crypto_aead_unlock` checks the MAC first and decrypts only if it is
    right. Wrong key or a changed byte -> "authentication failed", close.
14. **Handle.** `peer_consume` removes the 69 bytes from the buffer; `handle_frame` sees
    `FT_MSG`, checks that alice has sent HELLO, and `msg_decode` reads the timestamp and
    the text.
15. **Print.** `ui_message` prints `[14:02:11] <alice>: hi bob`, turning any control
    character into `?` (so a peer cannot send terminal escape sequences). Then
    `free(payload)`.

## Discovery

- Every chat opens one UDP socket on `0.0.0.0:47474` with `SO_REUSEADDR` and
  `SO_REUSEPORT` (several chats on one machine share the port) and `SO_BROADCAST`.
- Every 2 s it sends its beacon to `127.255.255.255` (chats on the same machine; macOS
  ignores that address) and to the broadcast address of every up, non-loopback IPv4
  interface from `getifaddrs` (e.g. `172.20.10.15` on a phone hotspot).
- A received beacon is checked (exact length, magic, version, type, valid nick, port not
  0); our own (same instance id) is ignored. The address it came from (`recvfrom`) is
  where we connect: the beacon carries only the port.
- A chat not heard for 10 s is removed, and its connection closed (`* bob left`, once).

The instance id is 4 random bytes from `getrandom` (macOS: `getentropy`), never 0. It
tells apart two chats with the same nick and decides who connects.

## File transfer

```
sender (per peer: struct xfer_out)            receiver (per peer: struct xfer_in)
  /file photo.png
  FILE_BEGIN id, size, "photo.png"  ───────>  checks the name, creates downloads/photo.png
                                              with O_EXCL (exists? photo-1.png, ...)
  FILE_DATA id, 32 KiB   (one per loop pass,
  FILE_DATA id, 32 KiB    only when the peer's
  ...                     output buffer is empty) -> appends, hashes with BLAKE2b
  FILE_END id, BLAKE2b-256  ───────────────>  size and hash match? keep it:
                                              "* received downloads/photo.png (..., hash OK)"
                                              no? delete it
```

A file to three peers is three independent transfers (each with its own open file), so
a slow peer does not hold back a fast one. Chat lines keep flowing between the chunks.
If the sender disconnects in the middle, the receiver deletes the partial file.
