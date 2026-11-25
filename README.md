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
cycle `800x600 -> 1024x768 -> 1920x1080 -> 800x600`. The patcher validates the
input SHA-256 and the patch-site bytes, refuses to patch a different
executable build, and refuses to overwrite the source executable. See
`notes/resolution.md` for the reverse-engineering evidence and current
limitations.

For the resolution patch plus centralized UI scaling, use:

```sh
python3 tools/patch_widescreen.py
```

This writes `patches/AN-widescreen-1920x1080.exe`. It keeps the original 4:3
layout proportional and centers it in wider modes instead of stretching it.
The main menu and in-game menu remain 800x600; the selected mode is applied
when returning to gameplay.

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

## Linux (Wine package)

Alien Nations is closed source, so "Linux port" here means a reproducible
Wine setup: an installer that builds the patched executable from your own
GOG copy, a launcher, a desktop entry and an icon. Nothing is downloaded and
no game file is part of this repository.

```sh
sh linux/install.sh --check                         # dependencies only
sh linux/install.sh "$HOME/GOG Games/Alien Nations"  # install
alien-nations                                       # or start from the app menu
sh linux/install.sh --uninstall                     # remove (keeps savegames)
```

What the installer does:

- checks Wine, 32-bit (i386) Wine support, Wine's PulseAudio/PipeWire
  driver and its libraries, python3, and clang/lld + Wine headers for the
  DLL build; prints package names for Arch, Debian/Ubuntu and Fedora;
- verifies the GOG `AN.exe` (SHA-256) before changing anything;
- copies the game to `~/.local/share/alien-nations/game` (`--link` symlinks
  it instead; the GOG folder is never modified);
- builds `AN-patched.exe` (widescreen + OGG music) and
  `AN-patched-debug.exe` (plus crash logger), and `oggmm.dll`/`antrace.dll`
  from this repository (`--dll-dir DIR` uses prebuilt ones instead);
- creates its own Wine prefix in `~/.local/share/alien-nations/prefix`: a
  win32 prefix where Wine supports it, otherwise a 64-bit (WoW64) prefix –
  current Arch Wine (11.x) is WoW64-only. Wine Mono/Gecko are disabled
  (`mscoree`, `mshtml`), so no install prompt or download appears, and
  `winemenubuilder` is disabled, so Wine adds no file associations or menu
  entries of its own;
- writes `C:\windows\AlienNations_usa.ini` with `HDDSearchPath` and
  `CDSearchPath` pointing to the game copy (`Z:\...\`); the game creates
  `savegames\an.cfg` itself on first start;
- installs `~/.local/bin/alien-nations`,
  `~/.local/share/applications/alien-nations.desktop` and an icon extracted
  from the GOG `goggame-*.ico`.

Launcher options: `--debug` (crash logger + music trace, logs copied to
`~/.local/share/alien-nations/logs`), `--desktop[=WxH]` (Wine virtual
desktop, a fallback if the 16-bit 800x600 mode switch misbehaves),
`--winecfg`. Defaults can be set in
`~/.local/share/alien-nations/launcher.conf` (`AN_DESKTOP=1920x1080`,
`AN_DEBUG=1`).

Uninstall removes only the prefix, the game copy, launcher, desktop entry and
icon. Savegames are copied to `~/.local/share/alien-nations-savegames-DATE`
first unless `--purge` is given.

Optional, not done by the installer (third-party software, at your own
choice): a DirectDraw wrapper such as cnc-ddraw can scale the game's
fixed-size modes on high-resolution screens; install it into the prefix
yourself if you want it.

## Self-tests

```sh
python3 tools/selftest.py        # all patch variants (needs local AN.exe)
sh tools/test_oggmm.sh           # oggmm.dll MCI/mixer harness under Wine
sh tools/test_oggmm.sh --volume  # measures the music volume scaling
sh tools/test_anhook.sh          # reimplemented functions vs. original code
sh tools/test_anhook.sh --game   # anhook.dll in the running game (Xvfb, silent)
```

`tools/test_oggmm.sh` plays into a temporary PulseAudio/PipeWire null sink,
so the tests are silent; `AN_TEST_AUDIBLE=1` uses the normal output.

The code caves of all patches lie in the zero padding behind the end of
`.text`. The patchers extend the `.text` VirtualSize so the Windows loader
maps them (Wine maps the whole page anyway, which hid this until now).

## Native port (proof of concept)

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
