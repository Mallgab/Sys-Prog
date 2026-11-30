# Running the chat on two machines

The chat needs no address: each machine broadcasts a UDP beacon on port 47474, and the
other connects over TCP to the port in that beacon. So both machines must be on the
**same local network**, and that network must let broadcasts and direct connections
through. This checklist goes from "same code" to "messages and files cross".

## 1. The same code on both

On each machine:

```bash
git clone https://github.com/Mallgab/Sys-Prog.git && cd Sys-Prog && make
git log -1 --oneline
```

Both must print the **same commit hash**. Machines on different commits may not
understand each other: the frame format or the encryption changed between phases.
Stop every old `./chat` first (`pkill -f 'chat --nick'`), or it joins in.

## 2. The same network

```bash
ip -brief address          # Linux (macOS: ifconfig en0)
```

Look for the interface that is UP with a private address, e.g. `eth0 UP 172.20.10.3/28`.
Both machines need an address in the **same subnet** (here 172.20.10.0/28; the
broadcast is 172.20.10.15). Then check from one to the other:

```bash
ping -c 3 172.20.10.2      # the other machine's address
```

If ping fails, fix the network before trying the chat.

## 3. Firewalls

The chat needs **UDP 47474** in (beacons) and its **TCP port** in (connections).
By default the TCP port is random (`--port 0`), so with a firewall on, pick a fixed one:

| System | Firewall on? | What to do |
|---|---|---|
| Ubuntu / Kali | `sudo ufw status` | `sudo ufw allow 47474/udp` and `sudo ufw allow 5000/tcp`, then run `./chat --nick NAME --port 5000`. Kali has no ufw by default. |
| macOS | System Settings → Network → Firewall | If on: allow incoming connections for `chat` when macOS asks, or turn it off for the demo. |
| Windows (WSL2) | Windows Defender Firewall | See section 5. |

Symptom of a firewall: `* found X at ...` appears (UDP got in), stderr says
`cannot connect to X at ...`, and `* X joined` appears only if X can connect to us
instead (after about 6 s). If not even `found` appears, UDP 47474 is blocked.

## 4. Wi-Fi client isolation: use a phone hotspot

University and café Wi-Fi (eduroam too) usually has **client isolation**: every laptop
can reach the internet, but not each other, and broadcasts are dropped. Ping between
the two machines then fails even though both are "on the same Wi-Fi". The fix is a
network you control: a **phone hotspot** (both machines join it) or a home router.
A phone hotspot was used for the tests in this repo.

## 5. Windows: WSL2 needs mirrored networking

By default WSL2 sits behind a NAT on a virtual network: other machines cannot see its
broadcasts or connect to it. Windows 11 (22H2 or later) can mirror the Windows network
into WSL instead. In `%UserProfile%\.wslconfig`:

```ini
[wsl2]
networkingMode=mirrored
```

then `wsl --shutdown` and start WSL again; `ip -brief address` inside WSL should now
show the same address as Windows. The Hyper-V firewall also has to let traffic in
(PowerShell as administrator):

```powershell
Set-NetFirewallHyperVVMSetting -Name '{40E0AC32-46A5-438A-A0B2-2B479E8F2E90}' -DefaultInboundAction Allow
```

Not tested here (no Windows machine was available). If broadcasts still do not arrive in
WSL, run that side natively on Linux or macOS instead.

## 6. Chromebook: Linux sits behind ChromeOS

On a Chromebook, "Linux development environment" runs Debian in a small VM behind
ChromeOS's own NAT. Signs: `hostname -I` in Debian shows `100.115.92.x`, while the
other machines see the Chromebook's beacons from its Wi-Fi address (e.g. 172.20.10.4).
Outgoing connections work; incoming ones are dropped (`Connection timed out`).

- The Chromebook's real address is in ChromeOS, not in Debian: click the clock, then
  Network, then the network's name. Keep it on the hotspot, plugged in and awake: when
  it sleeps or switches to a saved Wi-Fi, it disappears from the hotspot.
- `make` is not installed at first: `sudo apt update && sudo apt install -y build-essential git`.
- ChromeOS has Settings → About ChromeOS → Developers → Linux development environment →
  Port forwarding. Forwarding TCP 5000 (and running `./chat --port 5000`) did not let
  connections in during our test.
- It works anyway: when the lower-id side cannot connect, the higher-id side connects
  after 6 s ("connect anyway" rule in `main.c`), and the Chromebook can always connect
  out. The other side prints one `cannot connect to ...` line on stderr; that is expected.

## 7. A virtual machine as the second machine

A VM counts as a separate host on the network only in **bridged** mode (VirtualBox:
Settings → Network → Attached to: Bridged Adapter, on the Wi-Fi interface). Then it has
its own address on the hotspot, and every packet goes over the network. With the default
NAT mode it cannot be reached. It is still one physical computer, though: for the
strongest demo use two real computers.

## 8. The test

On machine A run `./chat --nick mac` and on machine B run `./chat --nick kali`:

1. Both print `* found ... at <other machine's IP>:<port>` and `* ... joined`.
2. `/peers` on each shows the **other machine's IP**, not 127.0.0.1.
3. A line typed on one appears on the other.
4. `/file photo.bin` on one, then `sha256sum photo.bin` (macOS: `shasum -a 256`) on the
   sender and `sha256sum downloads/photo.bin` on the receiver: the same hash.
5. On a Linux side, `sudo tcpdump -l -i eth0 -A 'tcp and greater 100'` (the interface
   from `ip -brief address`) shows only `CHAT` headers and random bytes (encrypted); run
   both chats with `--plain` and the typed text appears.
6. Ctrl-C on one: the other prints `* ... left`.
