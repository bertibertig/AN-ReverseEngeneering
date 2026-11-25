#!/usr/bin/env python3
"""Create a non-destructive AN.exe resolution-toggle patch.

The original game cycles between 800x600 and 1024x768 in the routine at
0x0042b0f0. This patch adds 1920x1080 as the third state. It writes a small
replacement routine into unused zero-filled .text padding and redirects the
original routine entry there.
"""

from __future__ import annotations

import argparse
import hashlib
import struct
from pathlib import Path


ORIGINAL_SHA256 = "d58e6b895944915cd6f8ced82f70f7c516f07ac92d567b369afe4982b6d5e060"
IMAGE_BASE = 0x00400000
PATCH_SITE_VA = 0x0042B0F0
PATCH_SITE_FILE_OFFSET = PATCH_SITE_VA - IMAGE_BASE
CAVE_VA = 0x004A4690
CAVE_FILE_OFFSET = CAVE_VA - IMAGE_BASE
MODE_SELECTOR_VA = 0x0048CBE0
CONTINUE_VA = 0x0042B12C
LABEL_PATCH_SITE_VA = 0x0042B15A
LABEL_PATCH_SITE_FILE_OFFSET = LABEL_PATCH_SITE_VA - IMAGE_BASE
LABEL_CONTINUE_VA = 0x0042B186
EXPECTED_LABEL_SITE = bytes.fromhex("81 3d a4 f3 4a 00 20")
LABEL_HELPER_OFFSET = 0

EXPECTED_SITE = bytes.fromhex("a1 a4 f3 4a 00")


def rel32(source_va: int, instruction_size: int, target_va: int) -> bytes:
    displacement = target_va - (source_va + instruction_size)
    return struct.pack("<i", displacement)


def build_routine() -> bytes:
    """Assemble the small x86 routine used by the patch."""

    global LABEL_HELPER_OFFSET
    code = bytearray()
    labels: dict[str, int] = {}
    fixups: list[tuple[int, int, str]] = []

    def emit(data: bytes) -> None:
        code.extend(data)

    def label(name: str) -> None:
        labels[name] = len(code)

    def short_jump(opcode: int, target: str) -> None:
        fixups.append((len(code) + 1, 1, target))
        emit(bytes((opcode, 0)))

    # Keep the original function's saved-register and local-value setup.
    emit(bytes.fromhex("a1 a4 f3 4a 00 53 55 56 57"))
    emit(bytes.fromhex("bb db 01 00 00 bd 7c 01 00 00"))

    # Cycle 800x600 -> 1024x768 -> 1920x1080 -> 800x600.
    emit(bytes.fromhex("3d 20 03 00 00"))
    short_jump(0x74, "mode_1024")
    emit(bytes.fromhex("3d 00 04 00 00"))
    short_jump(0x74, "mode_1920")
    emit(bytes.fromhex("be 20 03 00 00 bf 58 02 00 00"))
    short_jump(0xeb, "mode_check")

    label("mode_1024")
    emit(bytes.fromhex("be 00 04 00 00 bf 00 03 00 00"))
    short_jump(0xeb, "mode_check")

    label("mode_1920")
    emit(bytes.fromhex("be 80 07 00 00 bf 38 04 00 00"))

    label("mode_check")
    emit(bytes.fromhex("a0 3c 39 4b 00 50 56"))
    call_va = CAVE_VA + len(code)
    emit(b"\xe8" + rel32(call_va, 5, MODE_SELECTOR_VA))
    emit(bytes.fromhex("83 c4 08"))
    jump_va = CAVE_VA + len(code)
    emit(b"\xe9" + rel32(jump_va, 5, CONTINUE_VA))

    for offset, size, target in fixups:
        if size != 1:
            raise AssertionError("unexpected fixup size")
        displacement = labels[target] - (offset + 1)
        if not -128 <= displacement <= 127:
            raise AssertionError(f"short jump out of range: {target}")
        code[offset] = displacement & 0xFF

    # The original option label branch only has entries for 800x600 and
    # 1024x768. Append a third branch in the same code cave and redirect the
    # original branch to it from the patcher.
    LABEL_HELPER_OFFSET = len(code)
    helper = bytearray()
    helper_labels: dict[str, int] = {}
    helper_fixups: list[tuple[int, int, str]] = []
    string_fixup = 0

    def helper_emit(data: bytes) -> None:
        helper.extend(data)

    def helper_label(name: str) -> None:
        helper_labels[name] = len(helper)

    def helper_jcc(opcode: int, target: str) -> None:
        helper_fixups.append((len(helper) + 2, 4, target))
        helper_emit(bytes((0x0f, opcode, 0, 0, 0, 0)))

    def helper_jump(target_va: int) -> None:
        source_va = CAVE_VA + LABEL_HELPER_OFFSET + len(helper)
        helper_emit(b"\xe9" + rel32(source_va, 5, target_va))

    helper_emit(bytes.fromhex("a1 a4 f3 4a 00 3d 80 07 00 00"))
    helper_jcc(0x84, "mode_1080")
    helper_emit(bytes.fromhex("3d 20 03 00 00"))
    helper_jcc(0x85, "mode_1024_label")
    helper_emit(bytes.fromhex("8b 15 08 39 4b 00 8b 42 04 8b b8 88 04 00 00"))
    helper_jump(LABEL_CONTINUE_VA)

    helper_label("mode_1024_label")
    helper_emit(bytes.fromhex("8b 0d 08 39 4b 00 8b 51 04 8b ba 8c 04 00 00"))
    helper_jump(LABEL_CONTINUE_VA)

    helper_label("mode_1080")
    helper_emit(b"\xbf\x00\x00\x00\x00")
    string_fixup = len(helper) - 4
    helper_jump(LABEL_CONTINUE_VA)

    helper_label("label_string")
    string_va = CAVE_VA + LABEL_HELPER_OFFSET + len(helper)
    helper.extend(b"1920 x 1080\x00")
    struct.pack_into("<I", helper, string_fixup, string_va)

    for offset, size, target in helper_fixups:
        displacement = helper_labels[target] - (offset + size)
        helper[offset : offset + size] = struct.pack("<i", displacement)

    code.extend(helper)

    return bytes(code)


def label_helper_va() -> int:
    if LABEL_HELPER_OFFSET == 0:
        build_routine()
    return CAVE_VA + LABEL_HELPER_OFFSET


def patch(source: Path, output: Path) -> None:
    data = bytearray(source.read_bytes())
    digest = hashlib.sha256(data).hexdigest()
    if digest != ORIGINAL_SHA256:
        raise SystemExit(
            f"Refusing to patch unexpected input SHA-256: {digest}\n"
            f"Expected: {ORIGINAL_SHA256}"
        )

    if data[PATCH_SITE_FILE_OFFSET : PATCH_SITE_FILE_OFFSET + len(EXPECTED_SITE)] != EXPECTED_SITE:
        raise SystemExit("Refusing to patch: resolution routine bytes do not match the expected AN.exe build")
    if data[LABEL_PATCH_SITE_FILE_OFFSET : LABEL_PATCH_SITE_FILE_OFFSET + len(EXPECTED_LABEL_SITE)] != EXPECTED_LABEL_SITE:
        raise SystemExit("Refusing to patch: resolution label bytes do not match the expected AN.exe build")

    routine = build_routine()
    cave = data[CAVE_FILE_OFFSET : CAVE_FILE_OFFSET + len(routine)]
    if any(cave):
        raise SystemExit("Refusing to patch: planned code cave is not zero-filled")

    jump = b"\xe9" + rel32(PATCH_SITE_VA, 5, CAVE_VA)
    label_jump = b"\xe9" + rel32(LABEL_PATCH_SITE_VA, 5, label_helper_va()) + b"\x90\x90"
    data[CAVE_FILE_OFFSET : CAVE_FILE_OFFSET + len(routine)] = routine
    data[PATCH_SITE_FILE_OFFSET : PATCH_SITE_FILE_OFFSET + len(jump)] = jump
    data[LABEL_PATCH_SITE_FILE_OFFSET : LABEL_PATCH_SITE_FILE_OFFSET + len(label_jump)] = label_jump

    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(data)
    print(f"Wrote {output}")
    print(f"Original SHA-256: {digest}")
    print(f"Patched SHA-256:  {hashlib.sha256(data).hexdigest()}")
    print("Resolution cycle: 800x600 -> 1024x768 -> 1920x1080 -> 800x600")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--source",
        type=Path,
        default=Path("Alien Nations/Bin/AN.exe"),
        help="Original executable",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=Path("patches/AN-resolution-1920x1080.exe"),
        help="Patched executable output",
    )
    args = parser.parse_args()
    patch(args.source, args.output)


if __name__ == "__main__":
    main()
