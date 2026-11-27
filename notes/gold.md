# Gold Edition (dvge.exe)

| Executable | Date | State |
|---|---|---|
| `DvGeUpd303.exe` → dvge.exe 3.03 | Jan 2000, timestamp 388ee965 | plain, supported |
| `DVGE.EXE` on the Gold CD (Nov 2000) | timestamp 39ef2831 | SecuROM sections, **not** supported, not touched |
| `dvge.exe` of the Flexbox release (JoWooD 2003 CD, `setup.msi`) | Mar 2001, 798720 bytes, sha256 101651ec… | plain, **no CD check**; runs unchanged (not patched yet) |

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

## Flexbox release (2026-11-27)

The JoWooD "Flexbox" CD (2003) installs Die Völker Gold Edition v3.0 with an
MSI (`setup\setup.msi`, Wise for Windows Installer) to `JoWooD\DVGE`
(`bin\dvge.exe`, `data\`, `savegames\`). Same data as the Gold CD
(add-on campaigns included), same INI (`DieVölkerGold.ini`, `HDDSearchPath`,
`CDSearchPath`); the videos stay on the CD in `GAME\DATA`.

Its `dvge.exe` (timestamp 2001-03-13) has only `.text .rdata .data .rsrc`,
no SecuROM, and no `DATA\TUTORIALS.GDB` check: the publisher's own
unprotected release. Tested under Wine and GE-Proton with no CD path at all
(`CDSearchPath` = the game folder, videos copied there): menus, add-on
campaign "Zeit der Veränderung" loads and plays. The Flexbox CD has no audio
tracks; the music comes from the Gold CD (same recordings as the GOG OGGs,
lengths equal to 0.04 s).

`tools/make_gold_package.sh` builds a local install package from both images
(`gold/`: `install.sh`, `install.ps1`/`install.cmd`, launcher
`die-voelker-gold`): the MSI unpacked with `msiexec /a` under Wine, videos
copied to `data\`, music as `bin\music\TrackNN.ogg` and the `winmm.dll`
build of oggmm next to the unchanged EXE (`notes/audio.md`). The package
holds game files and stays in `dist/` (not in Git).

Under plain Wine the first start must wait for `wineserver -w` after
`wineboot` with no `DISPLAY`: otherwise Wine's desktop process runs without a
display driver, DirectDraw creates no surface and the game crashes at
0x00495437 (NULL surface).

Not done: the widescreen/view/net patches for this EXE (address map
GOG → Flexbox with `tools/make_addresses.py`, like for 3.03).
