#!/usr/bin/env bash
# fallback.sh -- the "connect anyway" rule and quiet connect errors, with
# two FAKE peers (a small Python script speaking the wire format) and one
# real chat x (--plain, so the fakes need no crypto):
#   nat   has the LOWEST id (1) and never connects, like a chat behind NAT
#         (Linux on a Chromebook, WSL). x has the higher id, so normally it
#         would wait forever; it must connect anyway after about 6 s.
#   dead  has the HIGHEST id and advertises a port where nobody listens, so
#         x's connects fail. x must say so ONCE, not at every beacon.
#
#   bash tests/fallback.sh       (make test runs it; takes about 16 s;
#                                 needs python3)
#
# No other chat may be running on this machine.
# Exit status: the number of failed checks.
set -u
cd "$(dirname "$0")/.."
OUT=tests/out
mkdir -p "$OUT"
CHAT=${CHAT:-./chat}

passed=0; failed=0
check() {   # check NAME GOT WANT
    if [ "$2" = "$3" ]; then echo "PASS $1"; passed=$((passed + 1))
    else echo "FAIL $1 (got '$2', want '$3')"; failed=$((failed + 1)); fi
}
count() { grep -c -E -- "$1" "$2" 2>/dev/null; }
TIMEOUT=(perl -e 'alarm shift; exec @ARGV')

( sleep 15 ) | "${TIMEOUT[@]}" 25 "$CHAT" --nick x --plain > "$OUT/fx.log" 2> "$OUT/fx.err" &
pid_x=$!
sleep 0.5

# The fakes send their beacons straight to x's UDP port (unicast to
# 127.0.0.1:47474). nat answers x's HELLO with its own and one message.
python3 -I - > "$OUT/fakes.log" 2>&1 <<'EOF'
import socket, struct, time

def beacon(port, ident, nick):
    n = nick.encode()
    return b"CHAT" + bytes([1, 0x10]) + struct.pack(">HI", port, ident) + bytes([len(n)]) + n

def frame(ftype, payload):
    return b"CHAT" + bytes([1, ftype, 0, 0]) + struct.pack(">I", len(payload)) + payload

def read_exact(s, n):
    b = b""
    while len(b) < n:
        c = s.recv(n - len(b))
        if not c:
            raise EOFError
        b += c
    return b

lst = socket.socket(); lst.bind(("127.0.0.1", 0)); lst.listen(1); lst.setblocking(False)
nat_port = lst.getsockname()[1]
tmp = socket.socket(); tmp.bind(("127.0.0.1", 0)); dead_port = tmp.getsockname()[1]
tmp.close()                                  # nobody listens there now

udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
start = time.time(); next_beacon = 0; conn = None
while time.time() - start < 13:
    if time.time() >= next_beacon:
        udp.sendto(beacon(nat_port, 1, "nat"), ("127.0.0.1", 47474))
        udp.sendto(beacon(dead_port, 0xFFFFFFFF, "dead"), ("127.0.0.1", 47474))
        next_beacon = time.time() + 1
    if conn is None:
        try:
            conn, _ = lst.accept()
            print("accepted after %.1f s" % (time.time() - start))
            conn.setblocking(True); conn.settimeout(3)
            hdr = read_exact(conn, 12)
            body = read_exact(conn, struct.unpack(">I", hdr[8:12])[0])
            print("first frame type %d from %s" % (hdr[5], body[5:5 + body[4]].decode()))
            conn.sendall(frame(1, struct.pack(">I", 1) + bytes([3]) + b"nat"))
            conn.sendall(frame(2, struct.pack(">Q", int(time.time())) + b"hello through NAT"))
        except BlockingIOError:
            pass
    time.sleep(0.05)
EOF
wait "$pid_x"; status_x=$?

delay=$(sed -n 's/^accepted after \([0-9.]*\) s$/\1/p' "$OUT/fakes.log")
in_window=$(awk -v d="${delay:-0}" 'BEGIN { print (d >= 4.5 && d <= 9.5) ? "yes" : "no (" d " s)" }')
check "x connected to the lower id after ~6 s" "$in_window" yes
check "x sent its HELLO first"            "$(count '^first frame type 1 from x$' "$OUT/fakes.log")" 1
check "x: nat joined once"                "$(count '^\* nat joined$' "$OUT/fx.log")" 1
check "x: message through the link"       "$(count '^\[[0-9:]{8}\] <nat>: hello through NAT$' "$OUT/fx.log")" 1
check "x: connect failure to dead said once" "$(count 'cannot connect to dead at ' "$OUT/fx.err")" 1
check "x exit status"                     "$status_x" 0

echo "fallback: $passed passed, $failed failed"
if [ "$failed" -ne 0 ]; then
    echo "--- fx.log"; cat "$OUT/fx.log"; echo "--- fx.err"; cat "$OUT/fx.err"
    echo "--- fakes.log"; cat "$OUT/fakes.log"
fi
exit "$failed"
