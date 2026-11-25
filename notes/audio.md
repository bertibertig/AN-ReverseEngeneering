# Redbook Audio Investigation

## Original path

`AN.exe` uses the WinMM MCI `cdaudio` device for music. It imports
`mciSendCommandA` from `WINMM.dll`; the relevant open/play/status/stop calls
are handled by the audio object around `0x00430f60` and `0x00431040`.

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

## Compatibility proxy

`audio/oggmm.c` and `audio/oggmm.def` build `patches/oggmm.dll`, a 32-bit PE
proxy that:

- Forwards the other WinMM imports used by the game to Wine's `winmm.dll`.
- Implements the MCI commands used by the game's Redbook controller.
- Maps tracks 2 through 11 to `music/Track02.ogg` through `Track11.ogg`.
- Decodes through the supplied `libvorbisfile-3.dll` at runtime.
- Sends decoded 16-bit PCM through `waveOut`, which Wine can route to Linux
  audio.
- Is built as a PE32 DLL with Windows XP 5.1 OS/subsystem metadata and only
  XP-era `kernel32`/`winmm` imports.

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

A standalone Wine harness successfully opened the proxy, queried the duration
of track 2 (`1:32` in MCI MSF format), started playback, and reported MCI play
mode. The full game directory supplied here is missing part of the original
GOG runtime configuration, so end-to-end in-game music validation still
requires a complete installed runtime.

The patched executable itself retains the original Windows 4.0 PE metadata.
The supplied Vorbis DLLs also target Windows 4.0 and use the XP-compatible
MSVCRT/import set. The game still depends on working DirectX 6-era
DirectDraw/DirectSound components and an XP audio device/driver, so those are
separate platform requirements.
