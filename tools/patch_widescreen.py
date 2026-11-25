#!/usr/bin/env python3
"""Create the resolution plus centralized UI-scaling patch for AN.exe."""

from __future__ import annotations

import argparse
import hashlib
import struct
from pathlib import Path

from patch_resolution import (
    DEFAULT_SOURCE,
    PatchError,
    check_paths,
    map_code_caves,
    replace_import_dll,
    write_output,
    CAVE_FILE_OFFSET,
    CAVE_VA,
    CONTINUE_VA,
    EXPECTED_SITE,
    EXPECTED_LABEL_SITE,
    IMAGE_BASE,
    LABEL_PATCH_SITE_FILE_OFFSET,
    LABEL_PATCH_SITE_VA,
    MODE_SELECTOR_VA,
    ORIGINAL_SHA256,
    PATCH_SITE_FILE_OFFSET,
    PATCH_SITE_VA,
    apply_mode_switch_fix,
    build_routine,
    label_helper_va,
    rel32,
)


UI_PATCH_SITE_VA = 0x0048B500
UI_PATCH_SITE_FILE_OFFSET = UI_PATCH_SITE_VA - IMAGE_BASE
UI_CAVE_VA = 0x004A4800
UI_CAVE_FILE_OFFSET = UI_CAVE_VA - IMAGE_BASE
UI_CONTINUE_VA = 0x0048B507
EXPECTED_UI_SITE = bytes.fromhex("8b 44 24 04 83 c1 18")
BACKGROUND_PATCH_SITE_VA = 0x00421C4A
BACKGROUND_PATCH_SITE_FILE_OFFSET = BACKGROUND_PATCH_SITE_VA - IMAGE_BASE
BACKGROUND_CAVE_VA = 0x004A4A00
BACKGROUND_CAVE_FILE_OFFSET = BACKGROUND_CAVE_VA - IMAGE_BASE
BACKGROUND_CONTINUE_VA = 0x00421C4F
EXPECTED_BACKGROUND_SITE = bytes.fromhex("8b c6 5f 5e 5d")
RESOLUTION_APPLY_SITE_VA = 0x0042B142
RESOLUTION_APPLY_SITE_FILE_OFFSET = RESOLUTION_APPLY_SITE_VA - IMAGE_BASE
EXPECTED_RESOLUTION_APPLY_SITE = bytes.fromhex("e8 e9 b8 05 00")
STARTUP_WIDTH_SITE_VA = 0x00487311
STARTUP_WIDTH_SITE_FILE_OFFSET = STARTUP_WIDTH_SITE_VA - IMAGE_BASE
EXPECTED_STARTUP_WIDTH_SITE = bytes.fromhex("89 1d a4 f3 4a 00")
STARTUP_HEIGHT_SITE_VA = 0x00487317
STARTUP_HEIGHT_SITE_FILE_OFFSET = STARTUP_HEIGHT_SITE_VA - IMAGE_BASE
EXPECTED_STARTUP_HEIGHT_SITE = bytes.fromhex("89 35 a8 f3 4a 00")
STARTUP_WIDTH_SITE2_VA = 0x004873A7
STARTUP_WIDTH_SITE2_FILE_OFFSET = STARTUP_WIDTH_SITE2_VA - IMAGE_BASE
EXPECTED_STARTUP_WIDTH_SITE2 = bytes.fromhex("89 1d a4 f3 4a 00")
STARTUP_HEIGHT_SITE2_VA = 0x004873AD
STARTUP_HEIGHT_SITE2_FILE_OFFSET = STARTUP_HEIGHT_SITE2_VA - IMAGE_BASE
EXPECTED_STARTUP_HEIGHT_SITE2 = bytes.fromhex("89 35 a8 f3 4a 00")
AUDIO_IMPORT_NAME = b"WINMM.dll"
AUDIO_PROXY_NAME = b"oggmm.dll"
TRACE_IMPORT_NAME = b"MSVFW32.dll"
TRACE_PROXY_NAME = b"antrace.dll"
NATIVE_IMPORT_NAME = b"comdlg32.dll"
NATIVE_PROXY_NAME = b"anhook.dll"


class CodeBuilder:
    def __init__(self, base_va: int):
        self.base_va = base_va
        self.code = bytearray()
        self.labels: dict[str, int] = {}
        self.fixups: list[tuple[int, str]] = []
        self.near_fixups: list[tuple[int, str]] = []

    def emit(self, data: bytes) -> None:
        self.code.extend(data)

    def label(self, name: str) -> None:
        self.labels[name] = len(self.code)

    def short_jump(self, opcode: int, target: str) -> None:
        self.fixups.append((len(self.code) + 1, target))
        self.emit(bytes((opcode, 0)))

    def near_jump(self, opcode: int, target: str) -> None:
        self.near_fixups.append((len(self.code) + 2, target))
        self.emit(bytes((0x0f, opcode, 0, 0, 0, 0)))

    def finish(self) -> bytes:
        for offset, target in self.fixups:
            displacement = self.labels[target] - (offset + 1)
            if not -128 <= displacement <= 127:
                raise AssertionError(f"short jump out of range: {target}")
            self.code[offset] = displacement & 0xFF
        for offset, target in self.near_fixups:
            displacement = self.labels[target] - (offset + 4)
            self.code[offset : offset + 4] = struct.pack("<i", displacement)
        return bytes(self.code)


def build_ui_scaler() -> bytes:
    """Build a wrapper around the common final UI rectangle setter.

    Coordinates are transformed using the largest uniform scale that fits the
    active display. The top-level screen receives the letterbox offset; child
    containers inherit it through their parent and only receive scaling.
    """

    builder = CodeBuilder(UI_CAVE_VA)
    emit = builder.emit

    # Save caller state. The original function will execute after the wrapper
    # restores the registers and recreates its first two instructions.
    emit(bytes.fromhex("55 89 e5 50 52 51 53 56 57"))

    # Scale only during gameplay.  The main-menu/game-session pointer is null
    # while the fixed 800x600 menu is active, including the menu shown over a
    # paused game; the original game restores the selected mode on exit.
    emit(bytes.fromhex("8b 0d 1c 3b 4b 00 85 c9"))
    builder.near_jump(0x84, "restore")

    # Use the dimensions of the currently active DirectDraw surface rather
    # than the user's selected dimensions. Menu rebuilds can retain the
    # selection while their active surface is still 800x600.
    emit(bytes.fromhex("8b 0d b0 56 4b 00 85 c9"))
    builder.near_jump(0x84, "restore")
    emit(bytes.fromhex("8b 41 10 85 c0"))
    builder.near_jump(0x84, "restore")
    emit(bytes.fromhex("3d 20 03 00 00"))
    builder.short_jump(0x75, "scale")
    emit(bytes.fromhex("8b 41 14 85 c0"))
    builder.near_jump(0x84, "restore")
    emit(bytes.fromhex("3d 58 02 00 00"))
    builder.near_jump(0x84, "restore")

    builder.label("scale")

    # scale = min(screen_width / 800, screen_height / 600), in 16.16 form.
    emit(bytes.fromhex("8b 41 10 c1 e0 10 05 1f 03 00 00 31 d2 b9 20 03 00 00 f7 f1 89 c6"))
    emit(bytes.fromhex("8b 0d b0 56 4b 00 8b 41 14 c1 e0 10 05 57 02 00 00 31 d2 b9 58 02 00 00 f7 f1"))
    emit(bytes.fromhex("39 f0"))
    builder.short_jump(0x7d, "keep_width_scale")
    emit(bytes.fromhex("89 c6"))
    builder.label("keep_width_scale")

    # offset_x = (screen_width - scaled_width) / 2.
    emit(bytes.fromhex("b8 20 03 00 00 0f af c6 05 00 80 00 00 c1 f8 10 8b 0d b0 56 4b 00 8b 79 10 29 c7 d1 ff"))
    # offset_y = (screen_height - scaled_height) / 2.
    emit(bytes.fromhex("b8 58 02 00 00 0f af c6 05 00 80 00 00 c1 f8 10 8b 0d b0 56 4b 00 8b 59 14 29 c3 d1 fb"))

    # Only top-level screens receive the letterbox offset. The original this
    # pointer was saved at [ebp-0xc], and its parent lives at +0x10.
    emit(bytes.fromhex("8b 4d f4 8b 49 10 3b 0d e4 56 4b 00"))
    builder.short_jump(0x74, "keep_offsets")
    emit(bytes.fromhex("31 ff 31 db"))
    builder.label("keep_offsets")

    # Transform the rectangle in the caller-provided RECT-like four integers.
    emit(bytes.fromhex("8b 45 08 8b 08 0f af ce c1 f9 10 01 f9 89 08"))
    emit(bytes.fromhex("8b 48 04 0f af ce c1 f9 10 01 d9 89 48 04"))
    emit(bytes.fromhex("8b 48 08 0f af ce c1 f9 10 01 f9 89 48 08"))
    emit(bytes.fromhex("8b 48 0c 0f af ce c1 f9 10 01 d9 89 48 0c"))

    builder.label("restore")
    emit(bytes.fromhex("5f 5e 5b 59 5a 58 89 ec 5d"))

    # Recreate the original first two instructions overwritten by the entry
    # jump, then continue at the first untouched original instruction.
    emit(bytes.fromhex("8b 44 24 04 83 c1 18"))
    jump_va = UI_CAVE_VA + len(builder.code)
    emit(b"\xe9" + rel32(jump_va, 5, UI_CONTINUE_VA))
    return builder.finish()


def build_background_scaler() -> bytes:
    """Scale the derived rectangle used by map/background containers."""

    builder = CodeBuilder(BACKGROUND_CAVE_VA)
    emit = builder.emit

    # The hook runs at the original epilogue after FUN_00421b10 has initialized
    # its fields. Save only the callee-saved registers used by the scaler;
    # ESI remains the original `this` pointer.
    emit(bytes.fromhex("53 57 55"))

    # Only gameplay containers are scaled. The menu/session pointer is null in
    # the fixed-resolution menu states.
    emit(bytes.fromhex("8b 0d 1c 3b 4b 00 85 c9"))
    builder.near_jump(0x84, "restore")

    # Read the active DirectDraw surface dimensions.
    emit(bytes.fromhex("8b 0d b0 56 4b 00 85 c9"))
    builder.near_jump(0x84, "restore")
    emit(bytes.fromhex("8b 41 10 85 c0"))
    builder.near_jump(0x84, "restore")
    emit(bytes.fromhex("3d 20 03 00 00"))
    builder.short_jump(0x75, "scale")
    emit(bytes.fromhex("8b 41 14 85 c0"))
    builder.near_jump(0x84, "restore")
    emit(bytes.fromhex("3d 58 02 00 00"))
    builder.near_jump(0x84, "restore")
    builder.label("scale")

    # scale = min(active_width / 800, active_height / 600), in 16.16 form.
    emit(bytes.fromhex("8b 41 10 c1 e0 10 05 1f 03 00 00 31 d2 b9 20 03 00 00 f7 f1 89 c3"))
    emit(bytes.fromhex("8b 0d b0 56 4b 00 8b 41 14 c1 e0 10 05 57 02 00 00 31 d2 b9 58 02 00 00 f7 f1"))
    emit(bytes.fromhex("39 d8"))
    builder.short_jump(0x7d, "keep_width_scale")
    emit(bytes.fromhex("89 c3"))
    builder.label("keep_width_scale")

    # Compute centered offsets from the active surface.
    emit(bytes.fromhex("b8 20 03 00 00 0f af c3 05 00 80 00 00 c1 f8 10 8b 0d b0 56 4b 00 8b 79 10 29 c7 d1 ff"))
    emit(bytes.fromhex("b8 58 02 00 00 0f af c3 05 00 80 00 00 c1 f8 10 8b 0d b0 56 4b 00 8b 69 14 29 c5 d1 fd"))

    # Keep offsets relative to the parent container; only a root gets bars.
    emit(bytes.fromhex("8b 4e 10 3b 0d e4 56 4b 00"))
    builder.short_jump(0x74, "keep_offsets")
    emit(bytes.fromhex("31 ff 31 ed"))
    builder.label("keep_offsets")

    # Transform the derived rectangle at this+0x40.
    emit(bytes.fromhex("8d 4e 40 8b 01 0f af c3 c1 f8 10 01 f8 89 01"))
    emit(bytes.fromhex("8b 41 04 0f af c3 c1 f8 10 01 e8 89 41 04"))
    emit(bytes.fromhex("8b 41 08 0f af c3 c1 f8 10 01 f8 89 41 08"))
    emit(bytes.fromhex("8b 41 0c 0f af c3 c1 f8 10 01 e8 89 41 0c"))

    builder.label("restore")
    emit(bytes.fromhex("5d 5f 5b 8b c6 5f 5e 5d"))
    jump_va = BACKGROUND_CAVE_VA + len(builder.code)
    emit(b"\xe9" + rel32(jump_va, 5, BACKGROUND_CONTINUE_VA))
    return builder.finish()


def patch(
    source: Path, output: Path, audio_proxy: bool = False, debug_trace: bool = False, native_hooks: bool = False
) -> None:
    check_paths(source, output)
    data = bytearray(source.read_bytes())
    digest = hashlib.sha256(data).hexdigest()
    if digest != ORIGINAL_SHA256:
        raise PatchError(
            f"Refusing to patch unexpected input SHA-256: {digest}\n"
            f"Expected: {ORIGINAL_SHA256}"
        )

    if data[PATCH_SITE_FILE_OFFSET : PATCH_SITE_FILE_OFFSET + len(EXPECTED_SITE)] != EXPECTED_SITE:
        raise PatchError("Refusing to patch: resolution routine bytes do not match the expected AN.exe build")
    if data[LABEL_PATCH_SITE_FILE_OFFSET : LABEL_PATCH_SITE_FILE_OFFSET + len(EXPECTED_LABEL_SITE)] != EXPECTED_LABEL_SITE:
        raise PatchError("Refusing to patch: resolution label bytes do not match the expected AN.exe build")
    if data[UI_PATCH_SITE_FILE_OFFSET : UI_PATCH_SITE_FILE_OFFSET + len(EXPECTED_UI_SITE)] != EXPECTED_UI_SITE:
        raise PatchError("Refusing to patch: UI constructor bytes do not match the expected AN.exe build")
    if (
        data[BACKGROUND_PATCH_SITE_FILE_OFFSET : BACKGROUND_PATCH_SITE_FILE_OFFSET + len(EXPECTED_BACKGROUND_SITE)]
        != EXPECTED_BACKGROUND_SITE
    ):
        raise PatchError("Refusing to patch: background container bytes do not match the expected AN.exe build")
    if (
        data[
            RESOLUTION_APPLY_SITE_FILE_OFFSET : RESOLUTION_APPLY_SITE_FILE_OFFSET
            + len(EXPECTED_RESOLUTION_APPLY_SITE)
        ]
        != EXPECTED_RESOLUTION_APPLY_SITE
    ):
        raise PatchError("Refusing to patch: resolution-apply bytes do not match the expected AN.exe build")
    for offset, expected, description in (
        (STARTUP_WIDTH_SITE_FILE_OFFSET, EXPECTED_STARTUP_WIDTH_SITE, "startup width"),
        (STARTUP_HEIGHT_SITE_FILE_OFFSET, EXPECTED_STARTUP_HEIGHT_SITE, "startup height"),
        (STARTUP_WIDTH_SITE2_FILE_OFFSET, EXPECTED_STARTUP_WIDTH_SITE2, "startup width second write"),
        (STARTUP_HEIGHT_SITE2_FILE_OFFSET, EXPECTED_STARTUP_HEIGHT_SITE2, "startup height second write"),
    ):
        if data[offset : offset + len(expected)] != expected:
            raise PatchError(f"Refusing to patch: {description} bytes do not match the expected AN.exe build")
    resolution_routine = build_routine()
    ui_routine = build_ui_scaler()
    background_routine = build_background_scaler()
    for offset, routine in (
        (CAVE_FILE_OFFSET, resolution_routine),
        (UI_CAVE_FILE_OFFSET, ui_routine),
        (BACKGROUND_CAVE_FILE_OFFSET, background_routine),
    ):
        if any(data[offset : offset + len(routine)]):
            raise PatchError("Refusing to patch: planned code cave is not zero-filled")
    map_code_caves(
        data,
        [
            (CAVE_VA, len(resolution_routine)),
            (UI_CAVE_VA, len(ui_routine)),
            (BACKGROUND_CAVE_VA, len(background_routine)),
        ],
    )

    resolution_jump = b"\xe9" + rel32(PATCH_SITE_VA, 5, CAVE_VA)
    label_jump = b"\xe9" + rel32(LABEL_PATCH_SITE_VA, 5, label_helper_va()) + b"\x90\x90"
    ui_jump = b"\xe9" + rel32(UI_PATCH_SITE_VA, 5, UI_CAVE_VA) + b"\x90\x90"
    # Exactly the 5 replaced bytes (mov eax,esi; pop edi; pop esi; pop ebp):
    # the cave continues at 0x421C4F with the original `pop ebx` and
    # `mov fs:[0], ecx`. Padding here would turn those into NOPs plus a write
    # to address 0 (crash when the mission list or a map container is built).
    background_jump = b"\xe9" + rel32(BACKGROUND_PATCH_SITE_VA, 5, BACKGROUND_CAVE_VA)
    assert len(background_jump) == len(EXPECTED_BACKGROUND_SITE)
    defer_resolution_jump = b"\x90" * len(EXPECTED_RESOLUTION_APPLY_SITE)
    preserve_saved_width = b"\x90" * len(EXPECTED_STARTUP_WIDTH_SITE)
    preserve_saved_height = b"\x90" * len(EXPECTED_STARTUP_HEIGHT_SITE)
    data[CAVE_FILE_OFFSET : CAVE_FILE_OFFSET + len(resolution_routine)] = resolution_routine
    data[UI_CAVE_FILE_OFFSET : UI_CAVE_FILE_OFFSET + len(ui_routine)] = ui_routine
    data[BACKGROUND_CAVE_FILE_OFFSET : BACKGROUND_CAVE_FILE_OFFSET + len(background_routine)] = background_routine
    data[PATCH_SITE_FILE_OFFSET : PATCH_SITE_FILE_OFFSET + len(resolution_jump)] = resolution_jump
    data[LABEL_PATCH_SITE_FILE_OFFSET : LABEL_PATCH_SITE_FILE_OFFSET + len(label_jump)] = label_jump
    data[UI_PATCH_SITE_FILE_OFFSET : UI_PATCH_SITE_FILE_OFFSET + len(ui_jump)] = ui_jump
    data[BACKGROUND_PATCH_SITE_FILE_OFFSET : BACKGROUND_PATCH_SITE_FILE_OFFSET + len(background_jump)] = background_jump
    data[
        RESOLUTION_APPLY_SITE_FILE_OFFSET : RESOLUTION_APPLY_SITE_FILE_OFFSET
        + len(defer_resolution_jump)
    ] = defer_resolution_jump
    data[STARTUP_WIDTH_SITE_FILE_OFFSET : STARTUP_WIDTH_SITE_FILE_OFFSET + len(preserve_saved_width)] = preserve_saved_width
    data[STARTUP_HEIGHT_SITE_FILE_OFFSET : STARTUP_HEIGHT_SITE_FILE_OFFSET + len(preserve_saved_height)] = preserve_saved_height
    data[STARTUP_WIDTH_SITE2_FILE_OFFSET : STARTUP_WIDTH_SITE2_FILE_OFFSET + len(preserve_saved_width)] = preserve_saved_width
    data[STARTUP_HEIGHT_SITE2_FILE_OFFSET : STARTUP_HEIGHT_SITE2_FILE_OFFSET + len(preserve_saved_height)] = preserve_saved_height
    apply_mode_switch_fix(data)
    if audio_proxy:
        replace_import_dll(data, AUDIO_IMPORT_NAME, AUDIO_PROXY_NAME)
    if debug_trace:
        replace_import_dll(data, TRACE_IMPORT_NAME, TRACE_PROXY_NAME)
    if native_hooks:
        replace_import_dll(data, NATIVE_IMPORT_NAME, NATIVE_PROXY_NAME)

    write_output(output, data)
    print(f"Wrote {output}")
    print(f"Original SHA-256: {digest}")
    print(f"Patched SHA-256:  {hashlib.sha256(data).hexdigest()}")
    print("Resolution cycle: 800x600 -> 1024x768 -> 1920x1080 -> 800x600")
    print("UI scaling: uniform 4:3 scale with centered letterboxing")
    if audio_proxy:
        print("Redbook audio: WINMM.dll -> oggmm.dll proxy")
    if debug_trace:
        print("Crash tracing: MSVFW32.dll -> antrace.dll")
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
        "--native",
        action="store_true",
        help="Load patches/anhook.dll (reimplemented functions) instead of comdlg32.dll",
    )
    args = parser.parse_args()
    output = args.output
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
        patch(args.source, output, args.audio, args.debug, args.native)
    except PatchError as error:
        raise SystemExit(f"error: {error}") from None


if __name__ == "__main__":
    main()
