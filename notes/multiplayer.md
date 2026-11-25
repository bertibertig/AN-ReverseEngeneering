# Multiplayer: TCP instead of DirectPlay (`net/annet.c`)

`annet.dll` replaces `DPLAYX.dll` (import renamed by `patch_widescreen.py
--net`) and the `IDirectPlay4A` object that the game creates with
`CoCreateInstance`. DirectPlay itself is not used: it is an optional feature on
Windows 10/11, incomplete in Wine, opens ports in both directions and finds
games only by one broadcast. Everything below is the same on Windows and Linux.
Patched and unpatched games cannot play with each other.

## How the game keeps in step

- The host is authoritative. The tick scheduler (`0x4b3940`) is created in
  `0x485a30`, which only the host runs. Clients have no simulation; they
  replay the host's ordered events (`0x452f90`, event table `0x4afcdc`) and
  send commands to player id 1, the server.
- A client therefore diverges only if an event is lost, doubled or reordered,
  or if the terrain differs: that is the one thing every computer generates
  itself (`0x4494c0`, seed in message `0xfd`; integer arithmetic and square
  root only).
- `annet.dll` guarantees the first: one TCP stream per client, numbered
  messages, kept until acknowledged, resent after a reconnect.
- The second is compared once per game (checksum of height and ground). A
  difference is written to the log (`DESYNC: ...`); it is not repaired.
- No per-tick comparison is made, so there is no cost while playing: the
  network thread sleeps in `select` and sends immediately (`TCP_NODELAY`).

Measured with three games on one computer (objects of the table at `0x4b3954`
read from all processes): the same ids with the same classes, also after a
severed socket, 16 s of a frozen client and a client waiting in its menu.

## Connection

- Star over the host. TCP and UDP port 47630; if taken, the next up to 47637.
  Only the host needs to be reachable: allow the game in its firewall
  (Windows asks on the first start; choose private networks). On Linux:
  TCP and UDP 47630-47637.
- Lost connection: the client reconnects by itself, 30 s in a game, 8 s in
  the lobby. A dead line is noticed after 10 s of silence. The game of the
  others continues; the returning client catches up.
- After that the player is removed as if they had left.
- A player lost while loading left the original game waiting forever
  (`0x452920` counts "loaded" events, `0x51`). The host now reports in the
  player's place, so the others start.

## Finding games

Clients ask once a second by broadcast on every adapter, `255.255.255.255`,
multicast `239.253.47.14`, loopback, and the addresses in
`savegames\an-net.ini`. The list shows `Name  (players/maximum)` and refreshes
by itself; full and running games are hidden. For networks that block
broadcasts (VPN, guest WLAN) enter the host:

```ini
[Network]
Hosts=192.168.1.20 my-host.example
; Recent= is written by the game: the last hosts joined
Trace=0
; 1 (or the environment variable AN_NET_TRACE=1): Bin\AN-net.log
```

There is no encryption or login; it is meant for a LAN or a VPN.

## Tests

`sh tools/test_annet.sh` (loopback) and `--lan` (network namespaces on a
bridge with 15±5 ms delay and 2 % loss): discovery, join, full game, 3000
messages in each direction in order, forced connection drops, chat, leaving,
host quitting.

Not tested: real Windows, real hardware networks, long matches, saved
multiplayer games.
