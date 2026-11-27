# Redbook Audio Investigation

## Original path

`AN.exe` uses the WinMM MCI `cdaudio` device for music. It imports
`mciSendCommandA` from `WINMM.dll`; every call site lies in the CD-audio
controller object (`0x00430f60`–`0x00431f47`, a 0x44-byte object stored in
`DAT_004b3920`).

`Data/CDAudio.ini` maps the original Redbook tracks as follows:

```text
MENU=2
FIRST=3
LAST=11
```

The GOG release includes `Track02.ogg` through `Track11.ogg` and the Vorbis
runtime DLLs, but `AN.exe` does not import any Vorbis library and contains no
OGG/Vorbis strings. The supplied `goggame-1207658717.dll` is a Games Explorer
metadata DLL, not an audio bridge.

## How the game drives the CD (Ghidra, 2026-11-25)

| Function | Role |
| --- | --- |
| `FUN_00430f60` | Constructor: start = track 1, end = track 1, flags 0. |
| `FUN_00431250` | Sets the mode flags at `+0x3c`; startup passes `3`. |
| `FUN_00431040` | `MCI_OPEN` (`MCI_OPEN_TYPE|TYPE_ID|WAIT`, type `0x204` = cdaudio), then `MCI_SET` time format `MCI_FORMAT_TMSF`; opens mixer 0 and looks up the `SRC_COMPACTDISC` line and its `VOLUME` control. |
| `FUN_004318e0` | Stores the notify window (`DAT_004b56d4`) in `+0x34` and sets `MCI_NOTIFY` in `+0x38`. |
| `FUN_004315e0` | Remembers the play range end: track `LAST` plus its `MCI_STATUS_LENGTH` (MSF). |
| `FUN_00431490` / `FUN_00431530` | Plays `FIRST..LAST` (game) or `MENU..MENU` (menu). |
| `FUN_00431260` | `MCI_PLAY` with `MCI_FROM|MCI_TO|MCI_NOTIFY`; positions are TMSF with frames = 0, the end is "length of the last track" in whole seconds. `MCI_TO` is only sent when the track is `<= MCI_STATUS_NUMBER_OF_TRACKS`. |
| `FUN_00431730` | Pause. Because bit 0 of `+0x3c` is set, it reads `MCI_STATUS_POSITION` (TMSF), stores it and sends `MCI_STOP`. |
| `FUN_00431810` | Resume: plays from the stored TMSF position to the range end. |
| `FUN_00431a60` | Music volume (0–100 %) written to the CD mixer control. Volume 0 pauses the music (bit 1 of `+0x3c`). Called from `load_display_config` (`0x0040dc5c`), so the game restores the volume from `an.cfg` itself. |
| `FUN_00431e20` / `FUN_00431e90` | `MCI_STATUS_MODE` == `MCI_MODE_PLAY` / paused flag. |
| `FUN_00430fa0` | Shutdown: stop, close, restore the original mixer volume. |

The window procedure `FUN_0048a6a0` handles:

- `MM_MCINOTIFY` (`0x3b9`) with `wParam == MCI_NOTIFY_SUCCESSFUL`: calls
  `FUN_004315d0`, which replays the stored range. **This is how the music
  loops**; without a notification the music stops after the range.
  Other notify codes are ignored.
- `WM_ACTIVATEAPP` (`0x1c`): pause on deactivate, resume on activate.

All seven mixer imports are used only by this controller.

## Which music plays when

Defaults in `AN.exe` (`0x004af3b0`–`0x004af3b8`) equal `CDAudio.ini`:
MENU = 2, FIRST = 3, LAST = 11. The OGG files use the CD track numbers
(`Track02.ogg` = CD track 2; track 1 is the data track), so the proxy maps
track N to `music\TrackNN.ogg` without any offset.

| Situation | Code | Request | Result |
| --- | --- | --- | --- |
| Main menu | `FUN_0042eb20` → `FUN_00431670`/`FUN_00431530` | range `2:00:00` – end of 2 | Track02, looped via notify |
| Opening the menu during a game | `FUN_0042eb20` | if `MCI_MODE_PLAY`: save TMSF position to `DAT_004b3c50`, then menu range | game position kept, Track02 plays |
| New game | `0x0040e990` sets `DAT_004b3c50 = FIRST`; `FUN_00483da0` → `FUN_00431490` | `3:00:00` – end of 11 | Track03 → Track11 in order, then back to Track03 |
| Closing the menu | `0x0042ee42`/`0x0042ee57` | range FIRST..LAST, play from `DAT_004b3c50` to `DAT_004b3c40` (end of 11) | game music resumes where it was |
| Loading a savegame | `FUN_0040ce90` (`0x0040d3f7`/`0x0040d40d`) | track read from the save – end of 11 | stored track, then onward, loop FIRST..LAST |
| Saving | `0x0040ce10` | writes `DAT_004b3c50` (track) | — |
| Music option on/off | `0x0042a6e0` | on: replay stored range (re-open and play MENU if the device is closed); off: `MCI_STOP` | — |

The end position is always "length of LAST" in whole seconds. The proxy
treats an end within one second of a track's end as the full track, so the
last fraction of Track11 is not cut off.

## Compatibility proxy

`audio/oggmm.c` and `audio/oggmm.def` build `patches/oggmm.dll`, a 32-bit PE
proxy that the patched executable imports instead of `WINMM.dll`:

- Exports all 20 WinMM functions `AN.exe` imports. The 12 timer/mmio
  functions are forwarders to `winmm.*`; because the proxy is called
  `oggmm.dll` the forwarders resolve to the system `winmm.dll`, never to
  itself.
- Emulates the MCI `cdaudio` device: TMSF, MSF and millisecond time formats;
  `MCI_PLAY` ranges with `MCI_FROM`/`MCI_TO` across several tracks; seeking
  inside a track (`ov_pcm_seek`); `MCI_STOP`, `MCI_PAUSE`/`MCI_RESUME`,
  `MCI_SEEK`, `MCI_STATUS` (length, position, mode, tracks, current track,
  track type), `MCI_GETDEVCAPS`, `MCI_WAIT` on play.
- Sends `MM_MCINOTIFY` to the callback window: `SUCCESSFUL` at the natural end
  of a range, `ABORTED` on stop/seek/close, `SUPERSEDED` when a new play
  replaces a notifying one, `FAILURE` when nothing could be played (no
  `SUCCESSFUL`, so a broken audio device cannot cause a replay loop).
- Emulates a mixer with one destination and a `CD Audio` source line that has
  a `VOLUME` control (0–65535). The value scales the decoded PCM, so the
  in-game music slider works on systems without a CD line and does not touch
  the system or wave volume.
- Reports 11 tracks (track 1 is the CD's data track). Track lengths come from
  the OGG files; tracks are found by scanning `music\TrackNN.ogg` next to the
  DLL. Missing tracks are skipped; a play request without any file returns
  `MCIERR_OUTOFRANGE`/`MCIERR_HARDWARE` instead of looping.
- Loads `libvorbisfile-3.dll` from the DLL's directory first.
- `MCI_OPEN` of any other device type is passed to the real
  `winmm.dll!mciSendCommandA` (loaded from the system directory), as are
  commands for other device IDs.
- Streams through 8 × 16 KiB `waveOut` buffers from a decode thread. The MCI
  side never holds a lock the decode thread needs, so stop/close can join it.
- Built as a PE32 DLL with Windows XP 5.1 OS/subsystem metadata importing only
  `kernel32`, `user32` and `winmm`.

### Bugs fixed in the proxy (2026-11-25)

- `ov_read` was called with `sizeof(pcm)` (4 bytes) and a single buffer, so
  audio was produced 4 bytes per `waveOutWrite` with a wait after each.
- `vorbis_info` was declared with a non-existent `vendor` field, so channels
  and rate were read from the wrong offsets.
- `MCI_PLAY` checked `MCI_TRACK` instead of `MCI_FROM`, ignored `MCI_TO` and
  played exactly one track; TMSF was not supported at all.
- No `MM_MCINOTIFY`, so the game never restarted the music.
- No seeking, so the game's pause emulation restarted the track.
- `MCI_STATUS_NUMBER_OF_TRACKS` returned 10, which made the game drop `MCI_TO`.
- Mixer calls went to the real mixer, which on current Windows/Wine has no
  CD line, so the music volume slider did nothing.

### winmm.dll build (unchanged executables)

`tools/build_winmm.sh` compiles `oggmm.c` with `-DOGGMM_AS_WINMM` together
with `audio/winmm_proxy.c` into a DLL named `winmm.dll`. It is put next to an
executable that is not patched (the Flexbox `dvge.exe` of the Gold package).
Windows loads it from the program folder (winmm is no KnownDLL); Wine and
Proton need `WINEDLLOVERRIDES=winmm=n,b`.

Every module of the process that imports winmm.dll (ddraw, msvfw32, dsound)
then binds to it, so it exports the whole WinMM API (211 names: Wine's
exports plus the Windows-only WOW32/gfx/`*32Message` ones,
`tools/make_winmm_proxy.py` → `audio/winmm_exports.h`, `audio/winmm.def`).
The eight MCI/mixer functions are oggmm's; every other export is a
`jmp [pointer]` into the system winmm.dll, loaded by its full path from the
system directory in `DllMain` (SysWOW64 for a 32-bit process). The DLL
imports no WinMM itself: oggmm's own waveOut calls go through the same
thunks. `sh tools/test_oggmm.sh --winmm` runs the harness against it, loaded
as winmm.dll, plus checks that forwarded calls reach the system DLL.

Build the proxy with:

```sh
sh tools/build_oggmm.sh
```

Generate the combined widescreen and audio executable with:

```sh
python3 tools/patch_widescreen.py --audio \
  --output patches/AN-widescreen-ogg-1920x1080.exe
```

For a real game run, place both the generated executable and `oggmm.dll` in
the same `Alien Nations/Bin` directory as the original Vorbis DLLs and
`music/` directory. The original `AN.exe` is not modified.

## Validation

`tools/test_oggmm.sh` builds the proxy (trace build) and
`audio/test_oggmm.c`, links the local game's Vorbis DLLs and music into a
temporary directory and runs the harness under Wine. It replays the game's
call sequence and checks 52 results, including:

- open by type ID, `MCI_SET` TMSF, 11 tracks, track lengths;
- notify `SUCCESSFUL` at the end of a range given as whole seconds, and a
  replay from the notify handler (loop);
- a range that crosses from track 2 into track 3;
- the game's pause emulation: TMSF position → `MCI_STOP` (`ABORTED`) → play
  from the saved position continues inside the track;
- `SUPERSEDED`, native pause/resume with frozen position, play from data
  track 1, seek, close;
- the game's music flow: menu → Track02, new game → Track03, in-game menu
  → Track02, closing the menu resumes Track03 at the saved position, savegame
  load resumes the stored track;
- mixer: CD line, volume control, set/get round trip, unknown line rejected.

Result on 2026-11-25 (Wine 11.21, Linux): 52/52 passed.

`sh tools/test_oggmm.sh --volume` records the null sink while the same
Track03 passage plays at 100 % and at 25 % mixer volume: measured level ratio
0.250.

All tests play into a temporary PulseAudio/PipeWire null sink, so nothing is
audible on the user's output.

In-game smoke test (Wine 11.21, isolated `WINEPREFIX` with
`AlienNations_usa.ini`, headless Xvfb, audio into a null sink):
`AN-widescreen-ogg-1920x1080.exe` + `oggmm.dll` start, play the intro and
reach the main menu. The proxy log shows the expected sequence `MCI_OPEN` →
`MCI_SET` TMSF → `MCI_STOP` → `MCI_STATUS` → mixer volume → `MCI_PLAY`
track 2 to track 2 (menu music), and the decoder starts without errors.

Not verified yet (no Windows/Proton machine; no interactive game session):

- in-game music after starting a match, the loop after the last track, the
  in-game music slider and pause on Alt-Tab inside the real game;
- real Windows 10/11 (forwarders to the system `winmm.dll`, DLL search
  order), Proton, and other Wine versions.

The patched executable itself retains the original Windows 4.0 PE metadata.
The supplied Vorbis DLLs also target Windows 4.0 and use the XP-compatible
MSVCRT/import set. The game still depends on working DirectX 6-era
DirectDraw/DirectSound components, so those are separate platform
requirements.
