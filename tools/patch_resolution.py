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
DEFAULT_SOURCE = Path("Alien Nations/Bin/AN.exe")


class PatchError(Exception):
    """A refusal to patch; reported without a traceback."""


def pe_header_offsets(data: bytes | bytearray) -> tuple[int, int, int]:
    """Return (optional header offset, section table offset, section count)."""

    if data[:2] != b"MZ":
        raise PatchError("input is not a PE executable")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe : pe + 4] != b"PE\x00\x00":
        raise PatchError("input is not a PE executable")
    section_count = struct.unpack_from("<H", data, pe + 6)[0]
    optional_size = struct.unpack_from("<H", data, pe + 20)[0]
    optional = pe + 24
    return optional, optional + optional_size, section_count


def pe_sections(data: bytes | bytearray) -> list[dict[str, int | str]]:
    _, table, count = pe_header_offsets(data)
    sections = []
    for index in range(count):
        offset = table + 40 * index
        name, virtual_size, rva, raw_size, raw_pointer = struct.unpack_from("<8sIIII", data, offset)
        sections.append(
            {
                "name": name.rstrip(b"\x00").decode("ascii", "replace"),
                "header": offset,
                "virtual_size": virtual_size,
                "rva": rva,
                "raw_size": raw_size,
                "raw_pointer": raw_pointer,
            }
        )
    return sections


def rva_to_offset(data: bytes | bytearray, rva: int) -> int:
    for section in pe_sections(data):
        start = int(section["rva"])
        if start <= rva < start + max(int(section["virtual_size"]), int(section["raw_size"])):
            return int(section["raw_pointer"]) + rva - start
    raise PatchError(f"RVA 0x{rva:x} is outside every section")


def map_code_caves(data: bytearray, cave_ranges: list[tuple[int, int]]) -> None:
    """Make sure the loader maps the code caves as part of .text.

    The caves live in the zero padding after the end of .text (VirtualSize
    0xa368a, raw size 0xa4000). Windows maps a section only up to its
    VirtualSize and zero-fills the rest of the page, so code placed there
    would read as zeros. Wine maps the whole page, which hid the problem.
    Extend VirtualSize to cover the caves; SizeOfImage is unchanged because
    .text still ends before the next page-aligned section.
    """

    text = next((s for s in pe_sections(data) if s["name"] == ".text"), None)
    if text is None:
        raise PatchError("no .text section")
    rva = int(text["rva"])
    if int(text["raw_pointer"]) != rva:
        raise PatchError(".text file offsets do not equal its RVAs; patch offsets would be wrong")
    end = max(va + size - IMAGE_BASE for va, size in cave_ranges)
    for va, size in cave_ranges:
        if not (rva <= va - IMAGE_BASE and va - IMAGE_BASE + size <= rva + int(text["raw_size"])):
            raise PatchError(f"code cave 0x{va:x} is not inside the raw .text data")
    for (va_a, size_a), (va_b, size_b) in zip(sorted(cave_ranges), sorted(cave_ranges)[1:]):
        if va_a + size_a > va_b:
            raise PatchError(f"code caves 0x{va_a:x} and 0x{va_b:x} overlap")
    needed = (end - rva + 15) & ~15
    next_rva = min((int(s["rva"]) for s in pe_sections(data) if int(s["rva"]) > rva), default=None)
    if needed > int(text["raw_size"]) or (next_rva is not None and rva + needed > next_rva):
        raise PatchError("code caves do not fit before the next section")
    if needed > int(text["virtual_size"]):
        struct.pack_into("<I", data, int(text["header"]) + 8, needed)


def replace_import_dll(data: bytearray, old_name: bytes, new_name: bytes) -> None:
    """Rename one imported DLL in place, through the import directory."""

    if len(new_name) > len(old_name):
        raise PatchError(f"{new_name!r} is longer than {old_name!r}")
    optional, _, _ = pe_header_offsets(data)
    import_rva, import_size = struct.unpack_from("<II", data, optional + 96 + 8)
    descriptor = rva_to_offset(data, import_rva)
    matches = []
    while True:
        original_thunk, _, _, name_rva, first_thunk = struct.unpack_from("<IIIII", data, descriptor)
        if original_thunk == 0 and name_rva == 0 and first_thunk == 0:
            break
        name_offset = rva_to_offset(data, name_rva)
        end = data.index(b"\x00", name_offset)
        if bytes(data[name_offset:end]).lower() == old_name.lower():
            matches.append(name_offset)
        descriptor += 20
    if len(matches) != 1:
        raise PatchError(f"expected exactly one {old_name.decode()} import descriptor, found {len(matches)}")
    offset = matches[0]
    padded = new_name + b"\x00" * (len(old_name) - len(new_name) + 1)
    data[offset : offset + len(padded)] = padded


def check_paths(source: Path, output: Path) -> None:
    if not source.is_file():
        raise PatchError(f"source executable not found: {source}")
    if output.exists() and output.resolve() == source.resolve():
        raise PatchError("output path is the source executable; refusing to overwrite the original game file")
    if output.resolve().parent == source.resolve().parent and output.name.lower() == "an.exe":
        raise PatchError("refusing to write AN.exe next to the original executable")


def write_output(output: Path, data: bytes | bytearray) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_name(output.name + ".tmp")
    temporary.write_bytes(data)
    temporary.replace(output)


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


# The gameplay transition (0x00484149) switches the display only for one
# hard-coded mode: `if (width == 1024) initialize_graphics_resolution(1024,
# 768, 16)`. Any other saved width kept the 800x600 menu mode while the
# layout code already used the saved width, so 1920x1080 overflowed the
# 800-pixel frame buffer (crash at 0x00433ba5). These sites turn the checks
# into `width != 800` and pass the saved width/height instead of 1024x768.
# The return-from-menu path (0x004298d6) rebuilds the layout for the same
# condition.
MODE_SWITCH_SITES = (
    # (va, original bytes, patched bytes, description)
    (0x00484158, "3d 00 04 00 00 74 1f", "3d 20 03 00 00 75 1f",
     "transition: switch when width != 800"),
    (0x00484173, "3d 00 04 00 00 75 1e", "3d 20 03 00 00 74 1e",
     "transition: skip only when width == 800"),
    (0x0048417E, "53 6a 10 68 00 03 00 00 68 00 04 00 00",
     "53 6a 10 ff 35 a8 f3 4a 00 50 90 90 90",
     "transition: initialize_graphics_resolution(width, [0x4af3a8], 16)"),
    (0x004298D6, "81 f9 00 04 00 00 74 16", "81 f9 20 03 00 00 75 16",
     "menu return: rebuild layout when width != 800"),
)


def mode_switch_ranges() -> list[tuple[int, int]]:
    """File ranges changed by apply_mode_switch_fix (for the self-test)."""
    return [(va - IMAGE_BASE, va - IMAGE_BASE + len(bytes.fromhex(new))) for va, _, new, _ in MODE_SWITCH_SITES]


def apply_mode_switch_fix(data: bytearray) -> None:
    for va, original, patched, description in MODE_SWITCH_SITES:
        offset = va - IMAGE_BASE
        old, new = bytes.fromhex(original), bytes.fromhex(patched)
        assert len(old) == len(new), description
        if data[offset : offset + len(old)] != old:
            raise PatchError(f"Refusing to patch: unexpected bytes at 0x{va:08x} ({description})")
    for va, original, patched, _ in MODE_SWITCH_SITES:
        offset = va - IMAGE_BASE
        new = bytes.fromhex(patched)
        data[offset : offset + len(new)] = new


def patch(source: Path, output: Path) -> None:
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

    routine = build_routine()
    cave = data[CAVE_FILE_OFFSET : CAVE_FILE_OFFSET + len(routine)]
    if any(cave):
        raise PatchError("Refusing to patch: planned code cave is not zero-filled")
    map_code_caves(data, [(CAVE_VA, len(routine))])

    jump = b"\xe9" + rel32(PATCH_SITE_VA, 5, CAVE_VA)
    label_jump = b"\xe9" + rel32(LABEL_PATCH_SITE_VA, 5, label_helper_va()) + b"\x90\x90"
    data[CAVE_FILE_OFFSET : CAVE_FILE_OFFSET + len(routine)] = routine
    data[PATCH_SITE_FILE_OFFSET : PATCH_SITE_FILE_OFFSET + len(jump)] = jump
    data[LABEL_PATCH_SITE_FILE_OFFSET : LABEL_PATCH_SITE_FILE_OFFSET + len(label_jump)] = label_jump
    apply_mode_switch_fix(data)

    write_output(output, data)
    print(f"Wrote {output}")
    print(f"Original SHA-256: {digest}")
    print(f"Patched SHA-256:  {hashlib.sha256(data).hexdigest()}")
    print("Resolution cycle: 800x600 -> 1024x768 -> 1920x1080 -> 800x600")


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
        default=Path("patches/AN-resolution-1920x1080.exe"),
        help="Patched executable output",
    )
    args = parser.parse_args()
    try:
        patch(args.source, args.output)
    except PatchError as error:
        raise SystemExit(f"error: {error}") from None


if __name__ == "__main__":
    main()
