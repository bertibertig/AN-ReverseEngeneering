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

## Self-tests

```sh
python3 tools/selftest.py        # all patch variants (needs local AN.exe)
sh tools/test_oggmm.sh           # oggmm.dll MCI/mixer harness under Wine
sh tools/test_oggmm.sh --volume  # measures the music volume scaling
```

`tools/test_oggmm.sh` plays into a temporary PulseAudio/PipeWire null sink,
so the tests are silent; `AN_TEST_AUDIBLE=1` uses the normal output.

The code caves of all patches lie in the zero padding behind the end of
`.text`. The patchers extend the `.text` VirtualSize so the Windows loader
maps them (Wine maps the whole page anyway, which hid this until now).

## MCP status

The configured GhidraMCP bridge expects the Ghidra plugin HTTP server at
`http://127.0.0.1:8080/`. With the `AN.exe` CodeBrowser active, the endpoint
and MCP handshake work. See `notes/mcp-status.md` for setup details and
current runtime limitations.

## Scope

This is an offline reverse-engineering workspace. The original game files are
not modified by the setup or analysis import.
