#!/usr/bin/env bash
# hostile.sh -- what a hostile or broken peer can and cannot do. A Python
# script (no crypto needed: x runs with --plain) connects straight to the
# chats' TCP ports and sends:
#   wrong magic, wrong version, length 0xFFFFFFFF, length 64 KiB + 1
#       -> refused at once (no waiting for 4 GiB), only that connection closed
#   "CHA" and then nothing (half a header, kept open)
#       -> x keeps working meanwhile; closed after the 10 s HELLO deadline
#   a MSG before any HELLO            -> refused, not shown
#   a HELLO whose nick has an escape  -> refused
#   after a good HELLO: an unknown type (ignored, connection kept), a MSG
#   with a terminal escape (shown with '?'), a FILE_BEGIN named "../evil"
#       (refused, nothing written)
#   to the encrypted chat y: a frame with random bytes -> bad MAC, closed
#
#   bash tests/hostile.sh       (make test runs it; takes about 15 s;
#                                needs python3)
#
# No other chat may be running on this network.
# Exit status: the number of failed checks.
set -u
cd "$(dirname "$0")/.."
ROOT=$PWD
OUT=$ROOT/tests/out
CHAT=${CHAT:-$ROOT/chat}
case "$CHAT" in /*) ;; *) CHAT=$ROOT/$CHAT ;; esac

passed=0; failed=0
check() {   # check NAME GOT WANT
    if [ "$2" = "$3" ]; then echo "PASS $1"; passed=$((passed + 1))
    else echo "FAIL $1 (got '$2', want '$3')"; failed=$((failed + 1)); fi
}
count() { grep -c -E -- "$1" "$2" 2>/dev/null; }
TIMEOUT=(perl -e 'alarm shift; exec @ARGV')

rm -rf "$OUT/hx" "$OUT/hy"; mkdir -p "$OUT/hx" "$OUT/hy"
( sleep 16 ) | (cd "$OUT/hx" && exec "${TIMEOUT[@]}" 25 "$CHAT" --nick x --plain) > "$OUT/hx.log" 2> "$OUT/hx.err" &
pid_x=$!
( sleep 16 ) | (cd "$OUT/hy" && exec "${TIMEOUT[@]}" 25 "$CHAT" --nick y) > "$OUT/hy.log" 2> "$OUT/hy.err" &
pid_y=$!
sleep 1

python3 -I - "$OUT/hx.log" "$OUT/hy.log" > "$OUT/hostile.log" 2>&1 <<'EOF'
import os, re, socket, struct, sys, time

def port_of(log):
    m = re.search(r"TCP port (\d+)", open(log).read())
    return int(m.group(1))
X, Y = port_of(sys.argv[1]), port_of(sys.argv[2])

def frame(ftype, payload, magic=b"CHAT", version=1, length=None):
    n = len(payload) if length is None else length
    return magic + bytes([version, ftype, 0, 0]) + struct.pack(">I", n) + payload

def hello(ident, nick):
    return frame(1, struct.pack(">I", ident) + bytes([len(nick)]) + nick)

def msg(text):
    return frame(2, struct.pack(">Q", int(time.time())) + text)

def closed_by_chat(s, wait=2.0):
    """True if the chat closes the connection within `wait` seconds."""
    s.settimeout(wait)
    end = time.time() + wait
    try:
        while time.time() < end:
            if s.recv(4096) == b"":       # its HELLO comes first: skip it
                return True
    except ConnectionResetError:
        return True
    except socket.timeout:
        return False
    return False

def attack(port, data):
    s = socket.create_connection(("127.0.0.1", port))
    t = time.time()
    s.sendall(data)
    c = closed_by_chat(s)
    s.close()
    return c, time.time() - t

for name, data in [
    ("bad_magic",   frame(2, b"x" * 8, magic=b"XXXX")),
    ("bad_version", frame(2, b"x" * 8, version=2)),
    ("len_ffffffff", frame(2, b"", length=0xFFFFFFFF)),
    ("len_64k_plus_1", frame(2, b"", length=65537)),
    ("msg_before_hello", msg(b"injected without hello")),
    ("escape_in_nick", hello(5, b"ev\x1b[2Jil")),
]:
    c, dt = attack(X, data)
    print("%s closed=%s secs=%.2f" % (name, c, dt))

# Half a header, kept open while a good peer talks to x.
half = socket.create_connection(("127.0.0.1", X))
half.sendall(b"CHA")
half_opened = time.time()

good = socket.create_connection(("127.0.0.1", X))
good.sendall(hello(2, b"ok"))
time.sleep(0.3)
good.sendall(frame(0x77, b"unknown type"))           # ignored
good.sendall(msg(b"still alive"))                     # shown: x was not frozen
good.sendall(msg(b"red \x1b[31m text"))               # shown with '?'
time.sleep(0.5)
print("good_after_unknown_type closed=%s" % closed_by_chat(good, 0.5))
good.sendall(frame(3, struct.pack(">IQ", 9, 5) + bytes([7]) + b"../evil"))
print("file_dotdot closed=%s" % closed_by_chat(good))
good.close()

# Encrypted chat: random bytes cannot pass the MAC.
c, dt = attack(Y, frame(2, os.urandom(60)))
print("bad_mac closed=%s secs=%.2f" % (c, dt))

# The half-header connection: closed by the HELLO deadline (10 s).
half.settimeout(14 - (time.time() - half_opened))
try:
    while half.recv(4096) != b"":
        pass
    print("half_header closed=True after=%.0f" % (time.time() - half_opened))
except (socket.timeout, ConnectionResetError) as e:
    print("half_header closed=%s" % isinstance(e, ConnectionResetError))
EOF
wait "$pid_x"; status_x=$?
wait "$pid_y"; status_y=$?

H=$OUT/hostile.log
for c in bad_magic bad_version len_ffffffff len_64k_plus_1 msg_before_hello escape_in_nick bad_mac; do
    check "$c: connection closed by the chat" "$(count "^$c closed=True " "$H")" 1
done
check "0xFFFFFFFF refused at once (< 1 s)"  "$(awk '/^len_ffffffff/ { split($3, t, "="); print (t[2] < 1) ? "yes" : "no" }' "$H")" yes
check "x says bad magic"                 "$(count 'refused a frame from a new connection: bad magic' "$OUT/hx.log")" 1
check "x says payload too long (twice)"  "$(count 'payload too long' "$OUT/hx.log")" 2
check "injected text not shown"          "$(count 'injected without hello' "$OUT/hx.log")" 0
check "x kept working during a half frame" "$(count '^\[[0-9:]{8}\] <ok>: still alive$' "$OUT/hx.log")" 1
check "unknown type ignored, kept open"  "$(count '^good_after_unknown_type closed=False' "$H")" 1
check "escape shown as '?'"              "$(count '^\[[0-9:]{8}\] <ok>: red \?\[31m text$' "$OUT/hx.log")" 1
check "no raw escape byte in the output" "$(grep -c $'\x1b' "$OUT/hx.log")" 0
check "FILE_BEGIN ../evil closed it"     "$(count '^file_dotdot closed=True' "$H")" 1
check "nothing written outside downloads/" "$(ls "$OUT" | grep -c evil)" 0
check "half header closed by the deadline" "$(count '^half_header closed=True after=1[0-3]$' "$H")" 1
# y refuses x once anyway (x is --plain), plus once for the random bytes.
check "y says authentication failed"     "$(count 'authentication failed' "$OUT/hy.log")" 2
check "x exit status" "$status_x" 0
check "y exit status" "$status_y" 0

echo "hostile: $passed passed, $failed failed"
if [ "$failed" -ne 0 ]; then
    echo "--- hostile.log"; cat "$H"; echo "--- hx.log"; cat "$OUT/hx.log"; echo "--- hy.log"; cat "$OUT/hy.log"
fi
exit "$failed"
