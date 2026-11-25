# Gold Edition (dvge.exe)

| Executable | Date | State |
|---|---|---|
| `DvGeUpd303.exe` → dvge.exe 3.03 | Jan 2000, timestamp 388ee965 | plain, supported |
| `DVGE.EXE` on the Gold CD (Nov 2000) | timestamp 39ef2831 | SecuROM sections, **not** supported, not touched |

The updater contains dvge.exe uncompressed (offset 0x9044, 794624 bytes); the
patchers take `DvGeUpd303.exe` as source and cut it out. It refuses to
install itself over the newer executable of the Nov 2000 CD, so it has to be
passed to the patch script.

- Same engine as the GOG AN.exe. `tools/make_addresses.py` matches both
  disassemblies; `common/addresses.h` is the result. Sources use GOG
  addresses, `AT()` / `Build.at()` translate them.
- INI: `%WINDIR%\DieVölkerGold.ini` (ö = 0xF6), same format.
- `Data`: dv.* as in GOG plus Addon.*; object types up to id 67 per race.
- Music: CD audio tracks 2-11, no OGG files and no Vorbis DLLs.
  `tools/extract_cd_music.py` (or the patch scripts) writes `music\TrackNN.wav`
  from a CUE/IMG image and oggmm.dll plays those.
- GOG and Gold do not see each other's network games (protocol number): the
  object types differ.

## CD check of 3.03

At start 0x00416680 opens `<CDSearchPath>DATA\TUTORIALS.GDB` and wants a file
of at least 0x1d4c0000 bytes (an oversized dummy file on the original CD). If
it is missing, the flag 0x004bd428 is set and every game start crashes on
purpose at 0x0048ed9d (`memset(NULL, 0, 1000)`); the menus work. The Nov 2000
CD does not have that file any more (its own EXE uses SecuROM instead), so
3.03 plus the data of that CD reaches the menus but starts no game - patched
or not. The check is copy protection and is left alone.

## Tested (Proton, headless, 2026-11-25)

Patched 3.03 with all DLLs: intro, menus, all resolutions in the graphics
options. In-game: not testable here because of the CD check.
