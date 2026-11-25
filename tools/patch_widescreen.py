#!/usr/bin/env python3
"""Create the widescreen patch for AN.exe or dvge.exe (Gold 3.03), optionally with the proxy DLLs.

The code changes are those of patch_resolution.py (native layout at
1680x1050, 1920x1080 and 1920x1200);
this script adds the import changes for the OGG music, the crash logger and
the native hooks.
"""

from __future__ import annotations

import argparse
import hashlib
from pathlib import Path

from patch_resolution import (
    DEFAULT_SOURCE,
    GOG,
    MODE_CYCLE,
    PatchError,
    apply_resolution_patch,
    identify,
    load_original,
    replace_import_dll,
    write_output,
)


AUDIO_IMPORT_NAME = b"WINMM.dll"
AUDIO_PROXY_NAME = b"oggmm.dll"
TRACE_IMPORT_NAME = b"MSVFW32.dll"
TRACE_PROXY_NAME = b"antrace.dll"
NET_IMPORT_NAME = b"DPLAYX.dll"
NET_PROXY_NAME = b"annet.dll"
VIEW_IMPORT_NAME = b"DDRAW.dll"
VIEW_PROXY_NAME = b"anvid.dll"
NATIVE_IMPORT_NAME = b"comdlg32.dll"
NATIVE_PROXY_NAME = b"anhook.dll"


def patch(
    source: Path, output: Path, audio_proxy: bool = False, debug_trace: bool = False, native_hooks: bool = False,
    view: bool = False, net: bool = False,
) -> None:
    data = load_original(source, output)
    build = identify(data)
    if native_hooks and build is not GOG:
        raise PatchError("the native hooks exist for the GOG AN.exe only")
    apply_resolution_patch(data)
    if audio_proxy:
        replace_import_dll(data, AUDIO_IMPORT_NAME, AUDIO_PROXY_NAME)
    if debug_trace:
        replace_import_dll(data, TRACE_IMPORT_NAME, TRACE_PROXY_NAME)
    if view:
        replace_import_dll(data, VIEW_IMPORT_NAME, VIEW_PROXY_NAME)
    if net:
        replace_import_dll(data, NET_IMPORT_NAME, NET_PROXY_NAME)
    if native_hooks:
        replace_import_dll(data, NATIVE_IMPORT_NAME, NATIVE_PROXY_NAME)

    write_output(output, data)
    print(f"Wrote {output}")
    print(f"Original SHA-256: {build.sha256} ({build.name})")
    print(f"Patched SHA-256:  {hashlib.sha256(data).hexdigest()}")
    print(f"Resolution cycle: {MODE_CYCLE}")
    if audio_proxy:
        print("Redbook audio: WINMM.dll -> oggmm.dll proxy")
    if debug_trace:
        print("Crash tracing: MSVFW32.dll -> antrace.dll")
    if view:
        print("UI scale and zoom: DDRAW.dll -> anvid.dll")
    if net:
        print("TCP multiplayer: DPLAYX.dll -> annet.dll")
    if native_hooks:
        print("Native hooks: comdlg32.dll -> anhook.dll")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--source",
        type=Path,
        default=DEFAULT_SOURCE,
        help="Original executable",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="Patched executable output",
    )
    parser.add_argument(
        "--audio",
        action="store_true",
        help="Route the game's MCI Redbook calls through patches/oggmm.dll",
    )
    parser.add_argument(
        "--debug",
        action="store_true",
        help="Install the antrace.dll unhandled-exception logger",
    )
    parser.add_argument(
        "--view",
        action="store_true",
        help="Load patches/anvid.dll (UI scale and closer map zoom)",
    )
    parser.add_argument(
        "--net",
        action="store_true",
        help="Load patches/annet.dll (multiplayer over TCP instead of DirectPlay)",
    )
    parser.add_argument(
        "--native",
        action="store_true",
        help="Load patches/anhook.dll (reimplemented functions) instead of comdlg32.dll",
    )
    args = parser.parse_args()
    output = args.output
    if output is None and args.view:
        output = Path(
            "patches/AN-widescreen-view"
            + ("-net" if args.net else "")
            + ("-native" if args.native else "")
            + ("-debug" if args.debug else "")
            + ("-ogg" if args.audio else "")
            + ".exe"
        )
    if output is None and args.net:
        output = Path(
            "patches/AN-widescreen-net"
            + ("-native" if args.native else "")
            + ("-debug" if args.debug else "")
            + ("-ogg" if args.audio else "")
            + ".exe"
        )
    if output is None and args.native:
        output = Path(
            "patches/AN-widescreen-native"
            + ("-debug" if args.debug else "")
            + ("-ogg" if args.audio else "")
            + "-1920x1080.exe"
        )
    if output is None:
        output = Path(
            "patches/AN-widescreen-debug-ogg-1920x1080.exe"
            if args.debug and args.audio
            else "patches/AN-widescreen-debug-1920x1080.exe"
            if args.debug
            else "patches/AN-widescreen-ogg-1920x1080.exe"
            if args.audio
            else "patches/AN-widescreen-1920x1080.exe"
        )
    try:
        patch(args.source, output, args.audio, args.debug, args.native, args.view, args.net)
    except PatchError as error:
        raise SystemExit(f"error: {error}") from None


if __name__ == "__main__":
    main()
