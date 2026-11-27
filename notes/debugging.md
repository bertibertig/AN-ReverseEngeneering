# Crash Diagnostics

The diagnostic build replaces the executable's `MSVFW32.dll` import with
`antrace.dll`. The proxy forwards `ICOpen` and `ICClose` to the real
`msvfw32.dll` and installs an unhandled-exception handler. It does not change
the game's video behavior.

Build and generate the audio diagnostic executable with:

```sh
sh tools/build_antrace.sh
python3 tools/patch_widescreen.py --debug --audio \
  --output patches/AN-widescreen-debug-ogg-1920x1080.exe
```

Place these files together in the game's `Bin` directory:

- `AN-widescreen-debug-ogg-1920x1080.exe`
- `antrace.dll`
- `oggmm.dll` when testing audio

For audio-specific tracing, set `AN_OGGMM_TRACE=1` in the environment of the
game (the Linux launcher does this for `--debug`); the normal `oggmm.dll` then
writes `AN-oggmm.log` beside itself. Alternatively build a proxy with tracing
always enabled and use it under the name `oggmm.dll`:

```sh
AN_OGGMM_TRACE=1 sh tools/build_oggmm.sh patches/oggmm-trace.dll
cp patches/oggmm-trace.dll "Alien Nations/Bin/oggmm.dll"
```

This writes `AN-oggmm.log` beside the proxy and records MCI commands,
Vorbis-open/decode failures, and `waveOut` errors.

After a crash, inspect `AN-crash.log`. The `EIP` value can be mapped to the
Ghidra listing or the corresponding patched executable. The diagnostic DLL is
also built as a PE32 Windows XP 5.1 DLL.

## Hints from the Flexbox multiplayer work (2026-11-27)

- The crash log's "code on the stack" also lists stale return addresses;
  look at the registers first (EBX=0x811c9dc5, the FNV basis, pointed straight
  at annet's terrain checksum).
- Heap corruption: a page heap that hooks the HeapAlloc/Free/ReAlloc/Size IAT
  entries of the game finds the culprit quickly (overflow, use after free,
  double free). Under Wine 11, `WINEDEBUG=warn+heap` finds nothing.
- Reading memory of a running game under Proton: `ptrace_scope=1` blocks
  `/proc/PID/mem`, but a small Win32 program run with the same prefix
  (`WINEPREFIX=.../pfx files/bin/wine peek.exe`) can `ReadProcessMemory` it.
