# Alien Nations Reverse Engineering

This workspace contains a local analysis project for the GOG release of
Alien Nations (Die Völker), with the primary executable at
`Alien Nations/Bin/AN.exe`.

## Contents

- `Alien Nations/Bin/AN.exe`: original 32-bit Intel PE executable.
- `Alien Nations/Data/`: game data, maps, databases, scripts, and media.
- `ghidra-project/`: local Ghidra project database. It is intentionally
  ignored by Git because Ghidra stores generated state and lock files there.
- `notes/`: analysis notes and investigation checklists.
- `PLAYTEST.md`: what to check when playing a patched build (Playtest-Prüfliste).

Only own sources are tracked in Git. The game files (`Alien Nations/`) are
copyrighted and, like the Ghidra project, generated patches and DLLs, are
excluded by `.gitignore`.

## Ghidra project

The project name is `AlienNations` and the imported program is `AN.exe`.
Open `ghidra-project` in Ghidra's project manager, then open the program from
the project tree.

To recreate or refresh the import from a shell:

```sh
/opt/ghidra/support/analyzeHeadless ghidra-project AlienNations \
  -import "Alien Nations/Bin/AN.exe" \
  -overwrite
```

## Resolution patch

The first executable patch is generated, rather than applied over the source
binary:

```sh
python3 tools/patch_resolution.py
```

This writes `patches/AN-resolution-1920x1080.exe` and adds the resolution
cycle `800x600 -> 1024x768 -> 1280x720 -> 1680x1050 -> 1920x1080 -> 1920x1200 ->
2560x1440 -> 3840x2160 -> 800x600`
(modes the display does not have are skipped). The patcher validates the
input SHA-256 and the patch-site bytes, refuses to patch a different
executable build, and refuses to overwrite the source executable. See
`notes/resolution.md` for the reverse-engineering evidence and current
limitations.

`tools/patch_widescreen.py` makes the same code changes and can also load the
proxy DLLs (OGG music, crash logger):

```sh
python3 tools/patch_widescreen.py
```

This writes `patches/AN-widescreen-1920x1080.exe`. At the added
resolutions the game shows
more of the world at its original pixel size; the side panel is extended to
the full height. Menus remain 800x600.

To also route Redbook music through the supplied OGG tracks:

```sh
sh tools/build_oggmm.sh
python3 tools/patch_widescreen.py --audio \
  --output patches/AN-widescreen-ogg-1920x1080.exe
```

The audio build produces `patches/oggmm.dll`. The generated executable and
proxy DLL must be placed together in `Alien Nations/Bin` alongside the
existing Vorbis DLLs and `music/` directory. See `notes/audio.md` for the MCI
mapping and validation details.

For UI scale and a closer map zoom, add `--view` and put `anvid.dll` beside the
executable (`linux/install.sh` does both):

```sh
sh tools/build_anvid.sh
python3 tools/patch_widescreen.py --view --audio
```

| Control (in a running game, above 800x600) | Effect |
| --- | --- |
| Mouse wheel over the map | zoom, 100-300 % beyond the game's own closest step |
| Ctrl + Page Up / Page Down | zoom |
| Ctrl + wheel, Ctrl + plus / minus | UI scale 100-300 % |

Both are limited by the resolution and saved in `savegames\an-view.ini`. See
`notes/view.md` for details and limits.

For LAN multiplayer over TCP instead of DirectPlay, add `--net` and put
`annet.dll` beside the executable (`linux/install.sh` does both):

```sh
sh tools/build_annet.sh
python3 tools/patch_widescreen.py --view --net --audio
```

Games in the network appear in the list by themselves; interrupted connections
resume without losing anything. All players need the patched game, and the host
must be reachable on TCP and UDP ports 47630-47637. See `notes/multiplayer.md`.

With `annet.dll` (GOG version and the Flexbox Gold Edition) a multiplayer
game takes up to six players, and every race can be played twice. The world
size menu also offers 1024 x 1024 after small, medium and large ("1024" in the
GOG version, "riesig" in the Flexbox one), in single player too. Single
player keeps three nations and the savegame format. See `notes/players.md`.

For crash diagnostics, build the debug variant and place `antrace.dll` beside
the executable:

```sh
sh tools/build_antrace.sh
python3 tools/patch_widescreen.py --debug --audio \
  --output patches/AN-widescreen-debug-ogg-1920x1080.exe
```

Run that variant from the game directory. It writes `AN-crash.log` next to
the executable when Windows raises an unhandled exception, including the
exception address, x86 registers, and a stack sample. The non-audio debug
variant is `patches/AN-widescreen-debug-1920x1080.exe`.

## Linux (Proton package)

Alien Nations is closed source, and a native Linux port is shelved as too
much work (`notes/native-port.md`). On Linux the game runs through
**Proton** (GE-Proton or Valve's Proton); plain Wine still works as a
fallback. Every feature (widescreen, OGG music, crash logger) is a patch of
the Windows executable or a Windows DLL, so it works the same on Windows,
under Proton and under Wine.

The installer builds the patched executable from your own GOG copy and sets
up a launcher, a desktop entry and an icon. No game file is part of this
repository.

```sh
sh linux/install.sh --check                         # dependencies only
sh linux/install.sh "$HOME/GOG Games/Alien Nations"  # install
alien-nations                                       # or start from the app menu
sh linux/install.sh --uninstall                     # remove (keeps savegames)
```

What the installer does:

- picks the runner: **Proton** when one is found (newest `GE-Proton*` in
  Steam's `compatibilitytools.d`, else Valve's Proton from the Steam
  library; `--proton DIR` chooses one), otherwise the system Wine
  (`--runner wine` forces it);
- with Proton it runs the game through `umu-run` (umu-launcher, Steam Linux
  Runtime) when installed, otherwise through `proton run` directly. umu
  downloads the Steam Linux Runtime on first use if it is not there yet;
  the installer itself downloads nothing;
- checks python3, the runner, and a DLL toolchain: clang + lld + Wine
  headers, or **mingw-w64** (`i686-w64-mingw32-gcc`, no Wine needed);
  prints package names for Arch, Debian/Ubuntu and Fedora;
- verifies the GOG `AN.exe` (SHA-256) before changing anything;
- copies the game to `~/.local/share/alien-nations/game` (`--link` symlinks
  it instead; the GOG folder is never modified);
- builds `AN-patched.exe` (widescreen, UI scale/zoom, TCP multiplayer, OGG music) and
  `AN-patched-debug.exe` (plus crash logger), and `oggmm.dll`/`anvid.dll`/`annet.dll`/`antrace.dll`
  from this repository (`--dll-dir DIR` uses prebuilt ones instead);
- creates its own prefix, `~/.local/share/alien-nations/proton-prefix`
  (Proton) or `.../prefix` (Wine; win32 where Wine supports it, otherwise
  WoW64). Wine Mono/Gecko and `winemenubuilder` are disabled, so no install
  prompt, file association or menu entry of Wine's own appears;
- writes `C:\windows\AlienNations_usa.ini` with `HDDSearchPath` and
  `CDSearchPath` pointing to the game copy (`Z:\...\`; the launcher rewrites
  it on every start); the game creates `savegames\an.cfg` itself;
- installs `~/.local/bin/alien-nations`,
  `~/.local/share/applications/alien-nations.desktop` and an icon extracted
  from the GOG `goggame-*.ico`.

Launcher options: `--debug` (crash logger + music trace, logs copied to
`~/.local/share/alien-nations/logs`), `--desktop[=WxH]` (Wine virtual
desktop, a fallback if the 16-bit 800x600 mode switch misbehaves),
`--winecfg`, `--find-proton`. Defaults can be set in
`~/.local/share/alien-nations/launcher.conf` (`AN_DESKTOP=1920x1080`,
`AN_DEBUG=1`, `AN_PROTON=/path/to/GE-Proton…`). If the Proton recorded at
install time is removed (e.g. after a GE-Proton update), the launcher uses
the newest one it finds.

### Steam (Steam Deck, Big Picture)

After installing, add a non-Steam game in Steam and set:

| Field | Value |
| --- | --- |
| Target | `~/.local/share/alien-nations/game/Bin/AN-patched.exe` |
| Start in | `~/.local/share/alien-nations/game/Bin/` |
| Launch options | `~/.local/bin/alien-nations --steam %command%` |
| Properties → Compatibility | Proton or GE-Proton |

(Use full paths; the installer prints them.) Steam keeps its own prefix in
`steamapps/compatdata/<id>`; `--steam` writes the game's search paths into
it before Proton starts, also on the very first start. `--steam --debug
%command%` runs the diagnostic build.

Uninstall removes only the prefixes, the game copy, launcher, desktop entry
and icon. Savegames are copied to
`~/.local/share/alien-nations-savegames-DATE` first unless `--purge` is
given.

Optional, not done by the installer (third-party software, at your own
choice): a DirectDraw wrapper such as cnc-ddraw can scale the game's
fixed-size modes on high-resolution screens; install it into the prefix
yourself if you want it.

## Windows

The same patches work on Windows 10/11. Build on Linux and copy to the game:

```sh
python3 tools/patch_widescreen.py --view --net --audio --output patches/AN-patched.exe
sh tools/build_oggmm.sh            # patches/oggmm.dll
sh tools/build_anvid.sh            # patches/anvid.dll
sh tools/build_annet.sh            # patches/annet.dll
```

Copy `AN-patched.exe`, `oggmm.dll`, `anvid.dll` and `annet.dll` into `Alien Nations\Bin` next to the
GOG files (the original `AN.exe` stays untouched) and start `AN-patched.exe`.
The DLLs build with clang + Wine headers or with mingw-w64
(`AN_DLL_TOOLCHAIN=mingw`). Both link no C runtime and import only kernel32,
user32, winmm and ws2_32, with Windows XP (5.1) in the PE header and without
SSE2, so the same DLLs work from Windows XP to Windows 11.

## Self-tests

```sh
python3 tools/selftest.py        # all patch variants (needs local AN.exe)
sh tools/test_oggmm.sh           # oggmm.dll MCI/mixer harness under Wine
sh tools/test_oggmm.sh --volume  # measures the music volume scaling
sh tools/test_oggmm.sh --winmm   # the winmm.dll build (Gold package)
sh tools/test_annet.sh           # multiplayer transport under Wine (--lan: with delay and loss)
sh tools/test_anrip.sh           # anrip.exe (CD image -> WAV) under Wine
sh tools/test_anhook.sh          # reimplemented functions vs. original code
sh tools/test_anhook.sh --game   # anhook.dll in the running game (Xvfb, silent)
sh tools/test_proton.sh          # Proton: menu -> first mission, music check (silent)
```

`tools/test_proton.sh` runs the widescreen + OGG build under Proton on a
private 800x600 Xvfb display, clicks through to the first tutorial mission,
records the game's audio from a private null sink and identifies the music
by cross-correlation with the OGG files (menu = Track02, mission = Track03;
needs ffmpeg and numpy). It fails on a crash or on wrong/missing music.
`--variant original|widescreen` and `--start menu` narrow problems down.

`tools/test_oggmm.sh` plays into a temporary PulseAudio/PipeWire null sink,
so the tests are silent; `AN_TEST_AUDIBLE=1` uses the normal output.

The code caves of all patches lie in the zero padding behind the end of
`.text`. The patchers extend the `.text` VirtualSize so the Windows loader
maps them (Wine maps the whole page anyway, which hid this until now).

## Patch scripts

Both patch an installed game in place (GOG, Gold Edition with the update
3.03, or the Flexbox release of the Gold Edition), leave the original files
alone and can undo everything. They detect the edition from the executable
(SHA-256); `-Edition Auto|GOG|Gold|Flexbox` / `/edition:gog|gold|flexbox` /
`--edition auto|gog|gold|flexbox` accepts only that one.

- Windows: `windows\patch.ps1` (PowerShell 5.1 or 7, no Python). Run
  `patch.cmd`, or `powershell -ExecutionPolicy Bypass -File patch.ps1
  -GameDir "C:\Games\Alien Nations"`. It applies `common/edits.json`
  (`tools/make_edits.py`).
- Windows XP (and later, without PowerShell): `windows\patch-xp.cmd`, or
  `patch-xp.cmd /gamedir:"C:\Spiele\Alien Nations"`. It runs on the
  Windows Script Host that XP ships with (`patch-xp.js`, JScript 5.6 with
  ADODB.Stream and MSXML) and does the same as `patch.ps1`; options:
  `/edition:gog|gold|flexbox /update:FILE /cue:FILE /dlldir:DIR /nomusic /noview
  /nonet /shortcut /uninstall`. With the original Gold CD in the drive,
  `/nomusic` lets the game play the CD's audio tracks itself.
- Gold music from a CD image: drag the `.cue` (or CloneCD `.ccd`) onto
  `windows\rip-music.cmd`, or `rip-music.cmd D:\CD01.cue [/gamedir:"C:\..."]
  [/update:DvGeUpd303.exe]`. It copies the audio tracks to `Bin\music\TrackNN.wav`
  with `anrip.exe` (Windows XP and later; reads in 1 MiB blocks; CUE with one
  image or one file per track, BINARY/MOTOROLA/WAVE, CloneCD) and then
  patches the Gold game with music, unless a patched `dvge-patched.exe`
  with music is already there. The game folder comes from
  `%WINDIR%\DieVölkerGold.ini` when `/gamedir` is left out. `patch-xp.cmd
  /cue:` uses `anrip.exe` too. Build: `sh tools/build_anrip.sh`; test:
  `sh tools/test_anrip.sh` (Wine, generated images).
  `node tools/test_patch_xp.js [AN.exe]` checks its logic (Wine lacks
  `ADODB.Stream.LoadFromFile` and MSXML `bin.hex`, so the script itself
  cannot run under Wine).
- Linux: `sh linux/patch.sh GAME_DIR`, then `GAME_DIR/play-proton.sh` (Proton,
  through umu-run if installed). `linux/install.sh` remains the way to a
  separate GOG installation with menu entry.
- Gold: `-Update DvGeUpd303.exe -Cue CD01.cue` / `/update:DvGeUpd303.exe
  /cue:CD01.cue` / `--update DvGeUpd303.exe --cue CD01.cue`. See
  `notes/gold.md`, also for the CD check of 3.03.
- `sh tools/make_package.sh` writes packages with prebuilt DLLs to `dist/`.

## Gold Edition without CD (local package)

The Flexbox release of the Gold Edition (JoWooD CD, 2003) has no copy
protection. `tools/make_gold_package.sh` builds an install package from your
own images: the Flexbox game files (add-on included), the videos on the hard
disk, the music of the Gold CD as OGG, and `dvge-patched.exe` with this
project's patches (widescreen, UI scale and zoom, TCP multiplayer, music
through `oggmm.dll`). The unchanged `dvge.exe` stays and plays the music
through `winmm.dll` (the oggmm proxy built as winmm.dll,
`tools/build_winmm.sh`).

```sh
sh tools/make_gold_package.sh --flexbox FLEXBOX/CD01.cue --music GOLD/CD01.cue \
  --vorbis "Alien Nations/Bin"
```

The result, `dist/die-voelker-gold` (plus `.tar.gz` and `.zip`), contains game
files: keep it for yourself. Inside, `install.sh` (Linux: Proton or Wine,
menu entry, launcher `die-voelker-gold`) and `install.cmd` (Windows 7-11,
asks for administrator rights for `%WINDIR%\DieVölkerGold.ini`) install it;
`README.txt` describes both. Shortcuts and launcher start `dvge-patched.exe`;
`die-voelker-gold --original` the unchanged one. See `notes/gold.md`.

The release packages carry what this needs, without game files: the Linux
package has `tools/make_gold_package.sh`, `gold/` and a prebuilt
`dll/winmm.dll`. On Windows, install the Flexbox release from its CD as usual
and drag the `.cue` of the Gold CD image onto `flexbox-music.cmd` (Windows
package): it copies the music to `bin\music\TrackNN.wav` with `anrip.exe` and
`winmm.dll` next to `dvge.exe`. It finds the game through
`DieVölkerGold.ini` and accepts only the Flexbox `dvge.exe`. For the patches
as well, run `patch.cmd` (or `patch-xp.cmd`) on the Flexbox installation, then
drag the `.cue` onto `rip-music.cmd`.

## CI and releases

- `.github/workflows/build.yml` runs on every push to main and every pull
  request. It checks the Python, shell and PowerShell scripts and
  `edits.json`, builds both packages with mingw-w64 (kept as a workflow
  artifact) and runs `tools/test_annet.sh` under Wine in an Arch container.
  The other tests need game files and stay local.
- `sh tools/release.sh 1.0` checks that main is clean and pushed, builds
  the packages, drafts release notes from the commits since the last tag
  (opened in `$EDITOR`; `--notes FILE` to pass your own), then creates and
  pushes the annotated tag `v1.0`. `--dry-run` stops before the tag.
- `.github/workflows/release.yml` runs on the tag. It builds
  `alien-nations-patch-v1.0-{windows.zip,windows-xp.zip,linux.tar.gz}` with a VERSION file
  and `SHA256SUMS`, then publishes the GitHub release with the tag message
  as notes. A tag like `v1.1-rc1` becomes a pre-release; any other is
  marked latest.

## Native port (shelved)

A native Linux port was judged too much work (2026-11-25); the focus is on
features and Proton. The study and the hook DLL stay for reference.

`notes/native-port.md` is the feasibility study for a native Linux port
(inventory, architecture map, options, roadmap, risks). The first step is
`anhook.dll` (`native/`): it replaces original functions of AN.exe with C
code at load time, verified against the original.

```sh
sh tools/build_anhook.sh                     # patches/anhook.dll
python3 tools/patch_native.py --audio        # patches/AN-native-ogg.exe
python3 tools/patch_widescreen.py --native --audio   # widescreen + hooks
```

Put the EXE, `anhook.dll` (and `oggmm.dll` for `--audio`) into
`Alien Nations/Bin`. `AN_HOOK_VERIFY=1` compares every call with the
original code, `AN_HOOK_DISABLE=1` turns all hooks off; see `AN-hook.log`.

## MCP status

The configured GhidraMCP bridge expects the Ghidra plugin HTTP server at
`http://127.0.0.1:8080/`. With the `AN.exe` CodeBrowser active, the endpoint
and MCP handshake work. See `notes/mcp-status.md` for setup details and
current runtime limitations.

## Scope

This is an offline reverse-engineering workspace. The original game files are
not modified by the setup or analysis import.
