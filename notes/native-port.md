# Native Linux port: feasibility study

> **Shelved (2026-11-25):** judged too much work. The project focuses on
> features (patches/DLLs that work on Windows, Proton and Wine) and on
> running the game through Proton; see the README. This study and
> `native/` stay as reference.

Target: `Alien Nations/Bin/AN.exe`, GOG release of Alien Nations / Die Völker,
PE32 i386, SHA-256 `d58e6b895944915cd6f8ced82f70f7c516f07ac92d567b369afe4982b6d5e060`.
Status: 2026-11-25. All numbers come from Ghidra 12.1.2 (default
auto-analysis of the project in `ghidra-project/`, dumped headless with a
read-only script) plus `pefile`/`llvm-objdump`; anything marked *estimate*
is a judgement, not a measurement.

**Short answer:** a native port is realistic, but only as a long-running,
incremental project. The executable is unusually well suited for it (small,
fixed base address, no protection, platform code in a few places), but it
is still about 1,500 game functions and 420 KB of C++ machine code. The
recommended route is an OpenRCT2-style reimplementation through a hook DLL,
**platform-first**: replace DirectDraw/DirectSound/MCI/DirectPlay early,
because that is where the user-visible goals (16:9, audio, TCP LAN) live.
Recommendation and first milestone at the end.

## 1. Inventory

### Executable

| Item | Value |
| --- | --- |
| Linker | MSVC 6.0 (linker version 6.0), timestamp 2000-08-22 10:56:07 UTC (`0x39a25c47`) |
| Image base | `0x00400000`, **no relocation directory** (always loaded at this address) |
| Sections | `.text` VA `0x1000`, VirtualSize `0xa368a` (652 KB); `.rdata` 39 KB; `.data` 33 KB (32 KB file); `.rsrc` 8 KB |
| Entry | `0x00494d24` (CRT `WinMainCRTStartup`) → `WinMain` `0x00486cc0` |
| TLS, packer, overlay | none; `.text` is plain, readable code |

### Functions and code size

| Part | Functions | Code bytes |
| --- | --- | --- |
| Whole `.text` (Ghidra, without 20 import thunks) | 3,031 | 488,956 |
| Game code `0x401000`–`0x490b00` | 1,513 | 423,421 (≈ 413 KB) |
| Statically linked runtime `0x490b00`–`0x4a468a` | 1,518 | 65,535 (≈ 64 KB) |

Game function sizes: median 126 bytes, 295 leaf functions, largest
`0x00411200` (4,906 bytes); 20 functions exceed 1.7 KB (`0x00466020`,
`0x00423940`, `0x0046b490`, `0x0040e970`, `WinMain` `0x00486cc0`, …).
Ghidra did not turn every code region into a function: several call sites
(e.g. `0x00450ae7`, `0x0047a63d`, `0x00457730`) lie outside any function, so
the real count is a little higher. In game code there are 9,501 direct and
2,566 indirect calls (virtual calls and function pointers) and only 348 x87
floating-point instructions — the game is almost entirely integer code.

### Runtime and libraries

- **MSVC 6 C runtime, statically linked**: Ghidra's Function ID recognises
  `_malloc`, `__nh_malloc`, `_strncpy`, `_strcmp`, `_strstr`, `__ftol`,
  `__alldiv`, `__allmul`, `__aulldiv`, `__local_unwind2`,
  `__CxxThrowException@8`, `__CallSettingFrame@12`, `__cfltcvt`, … from
  `0x00493031` (`operator new`) upwards. 385 functions in that range are not
  matched yet, but they sit inside the runtime block and use the runtime's
  imports (heap, environment, locale, `RtlUnwind`).
- **MSVC 6 C++ standard library**: `std::locale`, `basic_filebuf`,
  `basic_istream`/`basic_ostream` (char and `unsigned short`),
  `runtime_error`, `length_error`, `out_of_range` (RTTI names, functions at
  `0x00490b97`–`0x00492389`).
- No other third-party library was found (no zlib, Smacker, Miles, Bink …);
  sprites, fonts (`*.dvf`) and archives are handled by the game's own code.

### C++ and virtual tables

Yes, it is C++ throughout: `__thiscall` members (`this` in ECX), 262
distinct vtables stored by constructors in game code (heuristic: `mov
[reg], imm32` pointing into `.rdata` at a code pointer), C++ exceptions
with SEH frames (`fs:[0]`), and the game's own exception type
`DICK_Exception`. RTTI exists only for thrown types (compiled without
`/GR`), so class names have to be reconstructed by hand. The main loop
dispatches through a "current scene" object (`(*DAT_004b56dc)->vtbl[1]()`),
UI widgets and sound objects are virtual-method based.

### Imports by subsystem

165 imports from 9 DLLs. The striking result is how few game functions call
the platform: the table lists the functions (by address) that reference each
group.

| Subsystem | Imports | Used by |
| --- | --- | --- |
| **Window, message loop, input** (USER32) | `RegisterClassExA`, `CreateWindowExA`, `PeekMessageA`, `TranslateMessage`, `DispatchMessageA`, `WaitMessage`, `DefWindowProcA`, `PostQuitMessage`, `GetKeyState`, `GetCursorPos`, `SetCursor`, `ShowCursor`, `LoadCursorA`, `ClientToScreen`, `MapWindowPoints`, `SetWindowPos`, `GetDoubleClickTime`, … | window `0x0048adf0`, pump `0x0048b040`, main loop `0x0048b120`, WndProc `0x0048a6a0`; cursor/drag code `0x004404a0`–`0x004418c0` |
| Rect helpers (USER32) | `SetRect`, `OffsetRect`, `IntersectRect`, `UnionRect`, `PtInRect`, `CopyRect`, `SetRectEmpty` | ~40 functions; pure math, trivial to replace |
| **Graphics** (DDRAW) | `DirectDrawCreate`, `DirectDrawEnumerateA`, `DirectDrawCreateClipper` | `0x00488170`, `0x00488280` (`initialize_directdraw_surfaces`), `0x0048c640`, `0x0048cb00`, `0x0043ce30`; everything else goes through COM vtables of `IDirectDraw`/surfaces |
| GDI32 | `CreateRectRgn`, `DeleteObject`, `GetStockObject`, `CreateFontIndirectA`, `GetDeviceCaps`, printing (`StartDocA`, …) | regions in `WinMain`; window brush; text rendering uses the game's own `.dvf` fonts |
| **Sound** (DSOUND) | `DirectSoundCreate` (ordinal 1) | only `0x0042f0f0`; sound engine `0x0042efe0`–`0x00430800` (critical sections, 100 ms multimedia-timer callback) |
| **Music** (WINMM MCI + mixer) | `mciSendCommandA`, 7 `mixer*` | CD controller `0x00430f60`–`0x00431f47` (see `notes/audio.md`); replaced by `oggmm.dll` |
| WAV loading (WINMM mmio) | `mmioOpenA`, `mmioDescend`, `mmioRead`, … | `0x004322b0`–`0x00432540` |
| Timers | `timeSetEvent`, `timeKillEvent`, `timeGetTime`, `GetTickCount` | timer object `0x00431f90`–`0x00432200`; `GetTickCount` in 23 functions |
| **Network** (DPLAYX + OLE32) | `DirectPlayLobbyCreateA` (ordinal 4), `CoCreateInstance(CLSID_DirectPlay, IID_IDirectPlay4A)` | lobby `0x0044fa50`, session/menu `0x0042bcd0`, `0x0044f6a0`–`0x0044fbe0`. **No Winsock**: all multiplayer goes through DirectPlay 4 (application GUID `76c168e1-4016-11d1-82e9-0020af2a4267`) |
| **Video** (OLE32 + MSVFW32) | `CoCreateInstance(CLSID_AMMultiMediaStream)` (DirectShow multimedia streaming), `ICOpen('VIDC','CVID')` | intro/cutscenes `0x0043ba80`; `WinMain` refuses to start without a Cinepak codec |
| File I/O (KERNEL32) | `CreateFileA`, `ReadFile` (46 fn), `WriteFile` (37 fn), `SetFilePointer`, `CreateFileMappingA`/`MapViewOfFile` (4 fn), `FindFirstFileA`, `GetFileAttributesA`, `DeleteFileA` | many small per-type read/write helpers `0x00401000`–`0x0040ce00`; memory-mapped data files `0x0043a120`, `0x0043c2d0`, `0x0043c5b0`, `0x00489b60` |
| Configuration | `GetPrivateProfileStringA`/`IntA`, `GetWindowsDirectoryA` | `WinMain` reads `%WINDIR%\AlienNations_usa.ini` and `Data\cdaudio.ini`; `savegames\an.cfg` via `0x0040db20`/`0x0040dce0` |
| Registry | none | — |
| Threads, sync | `InitializeCriticalSection`, `Enter/LeaveCriticalSection` (19 fn, all in the sound engine), `CreateEventA`, `SetEvent`, `WaitForSingleObject` | sound engine and timer; **no `CreateThread`** — the only concurrency is the multimedia-timer callback |
| Memory | `GlobalAlloc`, `HeapAlloc` (CRT), `VirtualAlloc` (CRT) | — |
| Self-modification | no `VirtualProtect`, no writes into `.text`/`.rdata` in game code | — |

### Copy protection

None found. `WinMain` does a "CD check" that is really a data-path search:
it reads `HDDSearchPath`/`CDSearchPath` from `AlienNations_usa.ini`, then
tries drive letters C–Z for `data\intro.avi` relative to `CDSearchPath`
(retry/cancel dialog otherwise). The GOG install satisfies it by pointing
both paths at the game folder. No checksums over the executable, no
encrypted code, no anti-debugging.

## 2. Architecture map

Address ranges are heuristic (the linker keeps the order of the source
files, so neighbouring functions belong together); they are anchored on
imports, strings and the functions already named in the Ghidra project.

| Range | Functions / code | Contents |
| --- | --- | --- |
| `0x401000`–`0x40ce00` | 131 fn, 13 KB | small per-type `ReadFile`/`WriteFile` helpers (object streams) |
| `0x40ce00`–`0x410780` | 38 fn, 12 KB | savegame save `0x0040ce10`/load `0x0040ce90`, `an.cfg` load/save `0x0040db20`/`0x0040dce0`, game setup `0x0040e970` |
| `0x410780`–`0x416000` | 103 fn, 18 KB | mentor speech (`data\sound\mentor\`), text tables from `dv.tdb` (`0x00412d30`) |
| `0x416000`–`0x42ef00` | 206 fn, 60 KB | UI widgets, main/in-game menus (`0x0042eb20`), options (`0x0042a6e0`), multiplayer lobby screens (`0x0042bcd0`) |
| `0x42ef00`–`0x430f60` | 21 fn, 6 KB | DirectSound engine (`0x0042efe0` create, `0x0042f0f0` init, `0x0042fc30` load `sfx\NNN.wav`) |
| `0x430f60`–`0x432600` | 33 fn, 5 KB | CD audio controller, multimedia timer, WAV (mmio) loader |
| `0x432600`–`0x43a100` | 110 fn, 27 KB | 2D rectangles, regions, blitting helpers; map grid helpers (`0x00435630` tile address, `0x00435fe0` wrapped distance) |
| `0x43a100`–`0x43d000` | 43 fn, 10 KB | memory-mapped data files, video playback (`0x0043b9b0`/`0x0043ba80`), clipper |
| `0x43d000`–`0x44f600` | 168 fn, 63 KB | game view: scrolling, cursor, selection, drag (`0x004404a0`), drawing of the world |
| `0x44f600`–`0x450000` | 15 fn, 2 KB | DirectPlay session wrapper |
| `0x450000`–`0x483c00` | 471 fn, 150 KB | simulation and AI: settlers, buildings, economy, pathing (`0x00435fe0` is called from 50 sites here) |
| `0x483c00`–`0x490b00` | 174 fn, 41 KB | platform layer: `apply_game_display_mode` `0x00483da0`, `WinMain` `0x00486cc0`, `initialize_graphics_resolution` `0x00486a30`, DirectDraw `0x00488280`, fonts `0x00488c60`, search paths `0x004891d0`/`0x00489390`/`0x00489610`, WndProc `0x0048a6a0`, window/event queue `0x0048adf0`–`0x0048b5f0`, mode selection `0x0048cbe0` |
| `0x490b00`–`0x4a468a` | 1,518 fn, 64 KB | MSVC 6 CRT and STL |

### Main loop

`WinMain` (`0x00486cc0`) initialises COM, reads the ini files, loads the
text tables, checks DirectShow and Cinepak, searches the data path, creates
the CD-audio object, cursors, fonts, the scene stack, the window
(`0x0048adf0`, 640×480 first), DirectDraw (`initialize_graphics_resolution`),
DirectSound and 69 sound effects (`data\sound\sfx\NNN.wav`), mentor speech, `an.cfg`, then starts the
intro video and enters `0x0048b120`:

```text
loop:
  pump all Windows messages (0x0048b040)
  if the app event queue (0x004b56c8 + 8) is not empty: dispatch events (0x0048b000)
  else if active and a current scene exists: scene->vtbl[1]()   // one frame/tick
  else WaitMessage()
```

Input is already decoupled: the WndProc turns `WM_KEY*`, `WM_CHAR` and
mouse messages into 0x18-byte event objects (key, modifiers from
`GetKeyState`, position) and queues them with `0x0048aef0`; the game only
sees these events. `WM_ACTIVATEAPP` pauses/resumes the CD music,
`MM_MCINOTIFY` loops it.

### How cleanly is it separated?

Good news for a port:

- The platform API is touched by few functions: window/loop/input in about
  10 functions, DirectDraw creation in 5, DirectSound in 1 (plus the COM
  vtable calls in the 21-function sound engine), DirectPlay in about 15,
  video in 1. Everything else talks to the game's own classes.
- One thread; concurrency only through the 100 ms timer callback of the
  sound engine.
- Data files are read through a few helpers (search paths, mapped files).

Harder parts:

- **Global state**: game code references about 700 distinct `.data`
  addresses directly (scene stack `0x004b3968`–`0x004b3974`, CD audio
  `0x004b3920`, sound engine `0x004b3948`, display mode `0x004af3a4`/`a8`,
  quit flag `0x004b3b35`, active flag `0x004b02f8`, …). A reimplementation
  must keep these at their addresses until the last reader is replaced.
- **Virtual dispatch everywhere** (2,566 indirect calls, 262 vtables): a
  reimplemented class must keep the exact object layout and vtable order as
  long as original code still calls into it.
- **DirectDraw surfaces are used directly** (locked and written by the
  renderer): replacing DirectDraw means providing objects with the same COM
  interface first, not just swapping a function.
- Simulation and UI are large (150 KB and 60 KB) with long functions.

What the existing notes already cover: the resolution/UI path
(`notes/resolution.md`: display mode toggle, DirectDraw mode selection,
`set_ui_rectangle`, the UI scaler), music (`notes/audio.md`: the complete CD
controller and music flow, replaced by `oggmm.dll`), crash logging
(`notes/debugging.md`). Not yet covered: renderer and sprite formats,
sound engine, simulation, savegame format, DirectPlay protocol.

## 3. Proof of concept (done)

`native/anhook.c` builds `anhook.dll` (clang `--target=i686-windows-gnu`,
lld, Wine import libraries, no CRT; `tools/build_anhook.sh`).

- **Loading**: `tools/patch_native.py` (or `patch_widescreen.py --native`)
  renames the executable's `comdlg32.dll` import descriptor to
  `anhook.dll`. AN.exe imports only `PrintDlgA` from it, which the DLL
  forwards to the system `comdlg32.dll`. No code byte of the EXE changes.
- **Hooking**: on `DLL_PROCESS_ATTACH` — before any AN.exe code runs — the
  DLL checks image base and PE timestamp, then each hook site by length and
  FNV-1a 64 hash of the original function (`native/re/fingerprint.h`; the
  repository contains no game bytes), and writes `JMP rel32` to the C
  function. A site that does not match is skipped and logged; the game
  then runs the original code.
- **Replaced function**: `0x0048b520`, the UI rectangle setter
  `(x, y, width, height) → left, top, right, bottom` (`__thiscall`, `ret
  0x10`; called by `initialize_graphics_resolution`, the menus, the video
  screen and `apply_game_display_mode`). C code: `native/re/ui_rect.c`.
- A second reimplementation, `0x00435630` (address of map cell `(x, y)` in
  a square power-of-two toroidal grid of 8-byte cells, 28 call sites in
  the simulation), is in `native/re/map_grid.c`; its hook is installed
  only with `AN_HOOK_ALL=1` because the menu never calls it, so it has not
  run inside a match yet.
- `AN_HOOK_VERIFY=1` copies the original function to private executable
  memory and runs both on every call, logging differences to
  `AN-hook.log`. `AN_HOOK_DISABLE=1` installs nothing (A/B with the same
  EXE).

Tests (`tools/test_anhook.sh`):

- **Equivalence** under Wine: both C functions against the original code
  loaded from the local AN.exe — `ui_set_rect` 1,000,100 inputs (edge
  values and random, whole 0x28-byte object compared, so stray writes would
  show), `tile_address` 2,002,197 inputs (all power-of-two geometries with
  edge coordinates, random masks and shifts ≥ 32): **0 differences**. A
  deliberately broken variant is detected (169 differences).
- **In game** (`--game`, Wine 11.21, WoW64 prefix, Xvfb `:90`, audio into a
  private null sink): `AN-native-ogg.exe` + `anhook.dll` + `oggmm.dll`
  start, play the intro, an Escape press skips it, the **main menu
  appears**. Log: `1 of 1 hooks installed`, the game calls the C function
  3 times during start-up (`646×505`, `640×480`, `800×600`), **0
  mismatches** against the original. With `AN_HOOK_ALL=1` both hooks
  install and the menu is reached as well.
- `python3 tools/selftest.py` covers the new patch variants (only the
  import names change).

The hook call is a 5-byte JMP and the C code compiles to practically the
same instructions as the original, so there is no measurable overhead.

## 4. Options

All estimates are for one experienced developer working with Ghidra and
LLM help; *hours of focused work*, not calendar time.

### A. Incremental reimplementation (OpenRCT2 style) — recommended

The original EXE keeps running; function after function moves into our C
(later C++) code via the hook DLL, each verified against the original
(equivalence harness, verify mode, playtests). Once the platform layer is
ours and the share of original code is small, the host flips: a Linux
32-bit program loads the remaining original sections from the user's
AN.exe at `0x400000` (possible because the EXE has no relocations — this
is how OpenRCT2 ran on Linux before its decompilation was complete) and
eventually needs no original code at all; then it can also be built as a
64-bit binary.

- Effort *estimate*: platform layer (window/input, DirectDraw → SDL,
  DirectSound → SDL audio, MCI → existing OGG code, DirectShow video,
  DirectPlay → TCP) 400–700 h; game code ≈ 1,500 functions / 413 KB at an
  average 1–2 h per function including verification → 1,500–3,000 h;
  savegame/format documentation, tests, tooling 300–500 h. **Total
  ≈ 2,200–4,200 h** (1–2 person-years full-time; at 10 h/week, 4–8
  years). The game is playable and improvable at every step.
- Pros: always a working game; each step is testable in isolation;
  user-facing goals can be delivered early; result is readable source.
- Cons: long; requires keeping object layouts and global addresses
  compatible during the transition; C++ classes with vtables need care.

### B. Static recompilation (x86 → C)

Lift all of `.text` mechanically into C that emulates registers and flags,
then compile it for Linux and provide the Windows API underneath.

- Effort *estimate*: there is no mature off-the-shelf recompiler for
  32-bit Windows x86 games; writing/adapting one including complete
  control-flow recovery (2,566 indirect calls, jump tables, SEH unwinding,
  x87) 600–1,200 h, plus the same Windows API layer as option C
  (300–600 h).
- Pros: fast route to "runs natively", faithful behaviour.
- Cons: the output is not maintainable source; 6 players, larger maps and a
  new network layer still need understanding of the original code, i.e.
  the work of option A. Gaps in control-flow recovery cause hard-to-find
  crashes. Does not meet the long-term goals by itself.

### C. Own WinAPI layer (load the original EXE natively)

A Linux i386 program maps AN.exe's sections at `0x400000`, resolves its 165
imports to our own implementations (window/input/timers on SDL, DirectDraw,
DirectSound, DirectPlay, DirectShow as minimal COM objects), sets up a fake
TEB for `fs:[0]` SEH, and jumps to the entry point — a "mini-Wine" for one
game (similar to Tavis Ormandy's `loadlibrary`).

- Effort *estimate*: 400–800 h (the COM interfaces and SEH are most of it).
- Pros: native Linux process quickly; no Wine dependency; doubles as the
  final host of option A.
- Cons: still runs the original x86 code (i386 multilib only, no ARM, no
  64-bit); no progress on game logic; reproduces work Wine already does
  well today.

### Comparison

| | A incremental | B static recompilation | C own WinAPI layer |
| --- | --- | --- | --- |
| Effort to "native Linux binary" | 2,200–4,200 h (full) | 900–1,800 h | 400–800 h |
| Readable/maintainable source | yes | no | no |
| Helps 16:9/UI scaling, 6 players, larger maps | yes, directly | no | no |
| Helps TCP LAN | yes | only with A-style work | partly (own DirectPlay) |
| Playable during the work | always | only at the end | only at the end |
| Reuse in the others | platform layer = C | needs C | becomes A's host |

## 5. Roadmap

The order puts user-visible value first and makes every later step easier.
Every milestone keeps the game playable under Wine **and** Windows
(the hook DLL is an ordinary Win32 DLL), with a PLAYTEST.md entry each.

**M0 — Hook host (done).** `anhook.dll`, fingerprinted hook table, verify
mode, equivalence harness, in-game smoke test.

**M1 — Tooling and naming (≈ 60–100 h).**
- Export Ghidra names/types to a header and a hook-table generator so a
  reimplemented function is one entry plus its C file.
- Equivalence harness for functions with side effects (snapshot `.data`
  and heap objects before/after — the PoC compares whole objects
  already).
- Name the ~700 globals and the main classes (scene, widget, sound object,
  map, settler) in the Ghidra project.
- Replace the CRT entry points the game calls (`malloc`/`free`/`new`,
  string functions, `__ftol`, 64-bit division) with ours — cheap,
  well-defined and removes the first 64 KB.

**M2 — Platform layer inside the Windows process (≈ 400–700 h).**
In this order, each behind the existing interfaces:
1. *Window, loop, input*: `0x0048adf0`/`0x0048b040`/`0x0048b120`/WndProc →
   SDL2 window and event loop feeding the game's own event queue
   (`0x0048aef0`). Gives clean fullscreen/windowed mode, mouse capture,
   and correct mouse coordinates for the 16:9 UI scaler.
2. *Graphics*: our own `IDirectDraw`/`IDirectDrawSurface` objects backed
   by memory; present the 16-bit frame through SDL (texture upload,
   scaling, letterboxing). This replaces the fragile 16-bit DirectDraw
   mode switch and makes any output resolution possible; together with
   the existing UI scaler it is the real 16:9 solution.
3. *Sound*: own `IDirectSound`/buffer objects on SDL audio; music is
   already `oggmm` and moves to the same mixer.
4. *Video*: replace `AMMultiMediaStream` with an own Cinepak/AVI decoder
   (or skip videos at first); removes the DirectShow and codec
   dependency, the most common failure on modern Windows.
5. *Network*: own `IDirectPlay4A`/lobby objects with a plain TCP transport
   (one host, direct connect by address, reconnect handling). This is
   the "stable TCP LAN" goal and also fixes DirectPlay's absence on
   current Windows. The game logic stays untouched; the message
   protocol of the game is captured and documented on the way.

**M3 — Game code, outside in (≈ 1,500–3,000 h).** UI widgets and menus,
data-file loaders and savegame I/O (documenting the formats as we go),
renderer, then simulation and AI. 6 players and larger maps belong here:
they need the player arrays, map allocation (the grid is
power-of-two/toroidal with mask/shift fields, which is promising) and the
savegame/network formats to be understood and reimplemented first. Where
a limit is a plain constant it can be lifted earlier by a hook, but
compatibility with original savegames and multiplayer peers ends there,
so these features should come with a new savegame version.

**M4 — Native host (≈ 200–400 h once M2 is done).** Linux i386 program
that loads the remaining original sections from the user's AN.exe at
`0x400000`, provides the few remaining imports (all platform calls are
already ours after M2), a TEB for SEH, and links the reimplemented code
directly. Remove the last original functions, then build 64-bit.

Milestones M2.1–M2.5 can be shipped one by one in the existing Linux
package, so the Wine package keeps getting better while the port grows.

## 6. Risks

| Risk | Assessment |
| --- | --- |
| Anti-tamper / CD check | None found. The data-path check needs the ini (already handled by `linux/install.sh`). |
| Self-modifying code | None: no `VirtualProtect`, no writes into code. Hooking is safe. |
| Object layouts and vtables | Highest technical risk: a reimplemented class must match size, field offsets and vtable slots while original code still uses it. Mitigation: replace whole classes at once, `_Static_assert` on offsets (as in `native/re/an_types.h`), verify mode. |
| Global state | ~700 globals at fixed addresses; our code must use the originals until every user is replaced. Mitigation: generated header with `extern` definitions at fixed addresses. |
| Timing | Frame/tick pacing via `GetTickCount`/`timeGetTime` and a 100 ms multimedia-timer callback running on another thread (sound engine). The SDL replacement must call it from the same kind of context and keep the critical sections. |
| Determinism (multiplayer) | DirectPlay sessions very likely exchange commands and rely on identical simulation (refuted: the host is authoritative, see `multiplayer.md`). Every reimplemented simulation function must be bit-exact — the equivalence harness is the safety net; x87 use is small (348 instructions). |
| Savegame compatibility | Saves are written field by field through many small `ReadFile`/`WriteFile` helpers (46 and 37 functions use them); format not documented yet. Keep it byte-compatible until M3 is done; new features get a new version. |
| Data formats | `.gd`/`.gdb`/`.dvm`/`.dvf`/`.os`/`.mdb`/`.tdb` are proprietary and not yet documented; only needed when their loaders are reimplemented (late). |
| Video | Cinepak AVI via DirectShow; needs an own decoder (well documented format) or can be skipped. |
| Calling conventions | MSVC `__thiscall`, `__stdcall`, and occasional custom register usage. clang supports thiscall/stdcall on i386 Windows and Linux; odd cases need small assembly thunks. |
| SEH in a native host (M4) | The CRT and C++ exceptions use `fs:[0]`; a Linux host must provide a TEB (Wine/loadlibrary show how) — or the exception-using code is reimplemented before M4. |
| Effort | The dominant risk. Without steady progress the project stalls halfway; the platform-first order makes every stage useful on its own. |

## 7. Legal frame

- The repository contains only own code: the hook DLL, reimplementations,
  tools, notes. No game executable, data, music, decompiler output copied
  verbatim, or original machine code (hook sites are identified by
  length + hash; the existing patchers check short byte sequences of a few
  bytes at their sites).
- Reimplementations are written from the observed behaviour and verified
  against the user's own copy at run time; they are not translations of
  decompiler listings pasted into the source.
- The game data and the original executable always come from the user's
  own GOG installation; tools read them from there and never redistribute
  them. Like OpenRCT2 or OpenTTD, the port is an engine that needs the
  original game files.
- Trademarks ("Alien Nations", "Die Völker") are only used to name what the
  project is compatible with.
- Note: commit `f8bea40` (first PoC version) still contains the 72 bytes
  of the two original functions as comparison tables; they were replaced by
  hashes in `2fb05bf`. If the repository is ever published, rewrite that
  commit (e.g. squash both) before pushing.

## 8. Recommendation

**Go — for the incremental, platform-first reimplementation (option A),
with option C as its final host. No-go for static recompilation** (high
effort for a result that does not serve the long-term goals).

Reasons: the executable is small for a game of its era, has a fixed base
address, no protection and no self-modifying code; the platform API sits in
a handful of functions; input already flows through an own event queue; the
PoC proves the hook mechanism works in the real game with zero
differences. The full port is a multi-year hobby project, but the first
milestones deliver what the user wants regardless of whether the port is
ever finished.

**First milestone after M0: M2.1 + M2.2 — own window/input loop and
DirectDraw-compatible surfaces presented through SDL2, inside the
Windows process.** That replaces the most fragile part on modern systems
(16-bit DirectDraw modes under Wine/Windows), turns the existing 16:9 UI
scaler into a clean scaled presentation with correct mouse coordinates,
and is the largest single block of the platform layer a native binary
needs. Preparation (from M1): name the window/event-queue globals and the
DirectDraw surface usage of the renderer; add a harness that compares
rendered frames with and without the replacement.
