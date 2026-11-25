#!/usr/bin/env python3
"""Create an AN.exe that loads anhook.dll, the incremental reimplementation host.

The only change to the executable is the name of one import descriptor:
comdlg32.dll (used for PrintDlgA only) becomes anhook.dll, which forwards
PrintDlgA to the system comdlg32.dll.  All code replacement happens at run
time inside anhook.dll, which checks every hook site byte for byte first.
See notes/native-port.md.

Optionally the same executable also routes WINMM through oggmm.dll (--audio)
and MSVFW32 through antrace.dll (--debug).  For the widescreen build use
`tools/patch_widescreen.py --native` instead.
"""

from __future__ import annotations

import argparse
import hashlib
from pathlib import Path

from patch_resolution import (
    DEFAULT_SOURCE,
    ORIGINAL_SHA256,
    PatchError,
    check_paths,
    replace_import_dll,
    write_output,
)

HOOK_IMPORT_NAME = b"comdlg32.dll"
HOOK_PROXY_NAME = b"anhook.dll"
AUDIO_IMPORT_NAME = b"WINMM.dll"
AUDIO_PROXY_NAME = b"oggmm.dll"
TRACE_IMPORT_NAME = b"MSVFW32.dll"
TRACE_PROXY_NAME = b"antrace.dll"


def apply_native_import(data: bytearray) -> None:
    replace_import_dll(data, HOOK_IMPORT_NAME, HOOK_PROXY_NAME)


def patch(source: Path, output: Path, audio_proxy: bool = False, debug_trace: bool = False) -> None:
    check_paths(source, output)
    data = bytearray(source.read_bytes())
    digest = hashlib.sha256(data).hexdigest()
    if digest != ORIGINAL_SHA256:
        raise PatchError(
            f"Refusing to patch unexpected input SHA-256: {digest}\n"
            f"Expected: {ORIGINAL_SHA256}"
        )
    apply_native_import(data)
    if audio_proxy:
        replace_import_dll(data, AUDIO_IMPORT_NAME, AUDIO_PROXY_NAME)
    if debug_trace:
        replace_import_dll(data, TRACE_IMPORT_NAME, TRACE_PROXY_NAME)
    write_output(output, data)
    print(f"Wrote {output}")
    print(f"Original SHA-256: {digest}")
    print(f"Patched SHA-256:  {hashlib.sha256(data).hexdigest()}")
    print("Native hooks: comdlg32.dll -> anhook.dll")
    if audio_proxy:
        print("Redbook audio: WINMM.dll -> oggmm.dll proxy")
    if debug_trace:
        print("Crash logging: MSVFW32.dll -> antrace.dll proxy")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--source", type=Path, default=DEFAULT_SOURCE, help="Original executable")
    parser.add_argument("--output", type=Path, default=None, help="Patched executable output")
    parser.add_argument("--audio", action="store_true", help="Also import oggmm.dll instead of WINMM.dll")
    parser.add_argument("--debug", action="store_true", help="Also import antrace.dll instead of MSVFW32.dll")
    args = parser.parse_args()
    suffix = ("-debug" if args.debug else "") + ("-ogg" if args.audio else "")
    output = args.output or Path(f"patches/AN-native{suffix}.exe")
    try:
        patch(args.source, output, args.audio, args.debug)
    except PatchError as error:
        raise SystemExit(f"error: {error}") from None


if __name__ == "__main__":
    main()
