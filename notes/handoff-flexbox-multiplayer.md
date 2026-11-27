# Handoff: Flexbox multiplayer and six players (2026-11-27)

Goal of the user: multiplayer with up to 6 players in the patched Flexbox Gold
Edition (`dvge.exe` 2001, timestamp 0x3aae5706), with world sizes that are big
enough for 6 players. Committed so far: cf445a2 (Flexbox patched, edition
switch) and ba16b69 (checklist). Nothing below is committed or pushed.

## Uncommitted work in the tree

- `net/players.c`: six players ported to Flexbox.
  - All game addresses go through `AT()`.
  - `FLEX(gog, flexbox)`.
  - Nation object shift +0x34 (`nation()`, `g_nation_shift`).
  - Ported patch bytes (`port_value`, `assemble_ported`).
  - Override table `g_flexbox_code`.
  - `add_city_flexbox` (4 args, 20-byte list nodes).
  - `inventions_file()` (ao.idb/dv.idb).
  - Graphics 0x44 per category.
  - Result: "six players: 196 patches".
  - The `trace("stub %p: %s", ...)` byte dump in `stub()` (line ~167) is debug output; remove it or keep it quiet.
- `common/anbuild.h`: `an_search`, `an_lookup`, and `an_at` (reports missing addresses).
- `tools/make_addresses.py`:
  - also scans the patterns in `players.c` (absolute values, rel32 targets; only referenced ones);
  - `check_patterns()`;
  - Flexbox literals stripped;
  - `between()` fallback with the +0x34 shift;
  - more BY_HAND entries.
  - Tables regenerated: GOG 269 entries, Flexbox 301.
- `debug/antrace.c`: the crash log also lists code addresses found on the stack.
- `net/annet.c` (**bug fix, also for Gold 3.03**):
  - `take_terrain()` read the map object with the GOG layout.
  - Both Gold builds have 5 more bytes in front (tiles +0x0e instead of +0x09, edge length +0x1a instead of +0x15).
  - On Flexbox with "Addon: ja" that read a garbage pointer, and the host crashed at game start.
  - Verified by side-by-side disassembly (GOG 0x433f0a `0x15(%eax)` = Flexbox 0x437f1a `0x1a(%eax)`, Gold 3.03 0x43867a likewise).
- `sh tools/test_annet.sh` and `python3 tools/selftest.py` pass with these changes.

## Test results (Flexbox, 2 instances, Xvfb, null sink)

- **Fixed:** 2-player game, Addon "ja", 1920x1080 (fully patched `dvge-patched.exe` + new annet.dll):
  - starts on host and client, no crash;
  - "terrain of link 0 is the same" (checksum 184dcc92 on both).
- **6-player lobby works:**
  - max 6;
  - same race twice;
  - "Alle Spieler komplett!".
- **Under plain Wine in Xvfb at 1920x1080:**
  - the minimap is white and the panel is drawn wrong, menus are green/doubled;
  - cause: Wine cannot switch the display mode there;
  - **under GE-Proton 11-12 the host panel and minimap are correct**.
  - The user noticed the white minimap: tell them it was the test setup, not the game.
- **Open bug, client panel in multiplayer:**
  - the client (Amazons) gets the stone frame of the Pimmons with Amazon parts on top, plus a white area at the top right of the icon column;
  - under Proton too, and also with an EXE that has only annet.dll (no resolution/view patch) and with six players off;
  - single player Amazons looks right (bamboo frame);
  - Hypothesis: the panel background is chosen by a race value that is wrong (race 0 or the host's) for a client in Flexbox multiplayer.
  - Next test (it was running when the session ended): host Amazons, client Sajiki (`HR=400 RS=1 sh game.sh 2` with the Proton environment below). See whether the client frame follows the host's race or always Pimmons. Then find where the panel graphic is chosen. Also check whether GOG has the same problem in this harness.

## Six players: still to do

1. **Start positions with Addon "ja":**
   - Flexbox `find_positions` (0x491080, GOG 0x485770) jumps to its own add-on path at 0x49131c when `world(0x4c0c4c)+0xa50 > 0`.
   - The players.c tweaks (more tries 0x4910d8/0x4910e2, distance 0x491288) only cover the non-addon path.
   - The earlier 6-player run looped on "map attempt N: 0 start positions for 6 players".
   - Port the tweak to the add-on path, or check what limits it (e.g. `cmpl $0x7d0` / `cmpl $0x3` around 0x491405..0x491418).
2. **World sizes for 6 players (user request):**
   - GOG has "1024" after 512 (players.c: 0x42d78e `83f80a`→`83f80b`, label stub at 0x42d858).
   - Flexbox shows names (klein/mittel/...), not numbers. Check the Flexbox world-size menu (names, max value) and offer a size large enough for 6 players. "Mittel" is 256 (65536 tiles).
3. Test 2-6 players under Proton: start, own cities, same terrain, no DESYNC.
   - The user suggests cheats for testing (https://www.mogelpower.de/cheats/Die-Voelker_PC_1445.html).
   - Especially MAGICEYE to see the other players' positions, if it works in multiplayer.
4. Afterwards:
   - update docs (notes/players.md Flexbox section, notes/gold.md, README);
   - add PLAYTEST.md items with hashes;
   - commit;
   - rebuild the Gold package (`tools/make_gold_package.sh`) with the new DLLs;
   - update memory `gold-flexbox-package.md`;
   - offer push/release (only when asked).

## Test harness (scratchpad, may be gone after a reboot)

`/tmp/claude-1000/-home-brk--claude-spares-spare-gh4fQN/61cffaf9-6a0f-4f81-941a-383024531dd5/scratchpad/mp/`

- `mp.sh`, with these commands:
  - `setup LAST [FIRST]`
  - `start I` (Wine; `XS=1920x1080` for the screen size)
  - `pstart I` (GE-Proton 11-12, 1920x1080, own prefix `ppfxI`)
  - `stop` / `pstop`
  - `click I X Y` (800x600 menu coordinates; with Proton set `OX=240 SC=1.8`)
  - `key`, `type`, `shot I NAME`, `log I`
- Every instance has its own game dir `gI` (symlinks to the installed test package in `scratchpad/home/.local/share/die-voelker-gold`, own `bin/annet.dll`, `savegames/dv.cfg` at 1920x1080) and its own Xvfb `:8I`.
- Audio always goes into the private null sink `mp_null`. **Never use a nonexistent sink**: that falls back to the speakers.
- `game.sh N`:
  - host "Host" plus N-1 clients via `join.sh`;
  - `HR` = host race x (160 Pimmons, 400 Amazons, 640 Sajiki);
  - `RS` shifts the client races;
  - `WP="550,305 ..."` clicks in the host's world parameters (550,305 toggles Addon);
  - Proton: `export START=pstart STOP=pstop OX=240 SC=1.8 W=45`.
- DLLs:
  - `annet-new.dll`: fixed, six players on;
  - `annet-nosix.dll`: fixed, six players off;
  - `annet-ph.dll`: test page heap, env `AN_PAGEHEAP=1`, source `pageheap.c`; it hooks the HeapAlloc/Free/ReAlloc/Size IAT entries of dvge.exe and catches overflow, use-after-free and double free.
- `mp/dvge-netonly.exe`: Flexbox with only annet.dll + antrace.dll imports (no resolution patch). With it, remove `dv.cfg` (it asks for 1920x1080).
- Tools: `rev.py EXE ADDR...` (Flexbox → GOG address); `side.py EXE GOGADDR...` (side-by-side bytes, env B/A for context); `gog.asm`/`flex.asm` disassemblies.

## Lessons

- The crash log's "code on the stack" also lists stale return addresses.
  - Check the registers first: EBX=0x811c9dc5 (FNV basis) pointed straight at annet's `take_terrain`.
- For heap corruption, the page heap above finds the culprit quickly. Under Wine 11, `WINEDEBUG=warn+heap` finds nothing.
