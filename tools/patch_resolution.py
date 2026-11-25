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
CAVE_VA = 0x004A4690
MODE_SELECTOR_VA = 0x0048CBE0
CONTINUE_VA = 0x0042B12C
LABEL_PATCH_SITE_VA = 0x0042B15A
LABEL_CONTINUE_VA = 0x0042B186
EXPECTED_LABEL_SITE = bytes.fromhex("81 3d a4 f3 4a 00 20")
LABEL_HELPER_OFFSET = 0

# The option's text box cuts "1920 x 1080" off on the left.
MODE_LABEL = b"1920x1080\x00"
# The graphics settings screen picks the label it opens with separately.
INITIAL_LABEL_CAVE_VA = 0x004A4A00
INITIAL_LABEL_SITE_VA = 0x0042B644
INITIAL_LABEL_NEXT_VA = 0x0042B649
INITIAL_LABEL_DONE_VA = 0x0042B66F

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
    label("mode_800")
    emit(bytes.fromhex("be 20 03 00 00 bf 58 02 00 00"))
    short_jump(0xeb, "mode_check")

    label("mode_1024")
    emit(bytes.fromhex("be 00 04 00 00 bf 00 03 00 00"))
    short_jump(0xeb, "mode_check")

    # The game's own check (MODE_SELECTOR_VA) always succeeds because it falls
    # back to the default device, so look for 1920x1080 with 15/16 bit in the
    # enumerated modes; without it, wrap around to 800x600. Device: next at
    # +0, mode list at +0x344. Mode: next at +0, width/height/depth words at
    # +0xa8/+0xaa/+0xac.
    label("mode_1920")
    emit(bytes.fromhex("a1 08 57 4b 00"))  # mov eax, [0x4b5708]
    label("device")
    emit(bytes.fromhex("85 c0"))
    short_jump(0x74, "mode_800")
    emit(bytes.fromhex("8b 88 44 03 00 00"))  # mov ecx, [eax+0x344]
    label("mode")
    emit(bytes.fromhex("85 c9"))
    short_jump(0x74, "next_device")
    emit(bytes.fromhex("81 b9 a8 00 00 00 80 07 38 04"))  # cmp dword [ecx+0xa8], 1080<<16 | 1920
    short_jump(0x75, "next_mode")
    emit(bytes.fromhex("66 83 b9 ac 00 00 00 10"))  # cmp word [ecx+0xac], 16
    short_jump(0x74, "found_1920")
    emit(bytes.fromhex("66 83 b9 ac 00 00 00 0f"))
    short_jump(0x74, "found_1920")
    label("next_mode")
    emit(bytes.fromhex("8b 09"))
    short_jump(0xEB, "mode")
    label("next_device")
    emit(bytes.fromhex("8b 00"))
    short_jump(0xEB, "device")

    label("found_1920")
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
    helper.extend(MODE_LABEL)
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


# Side panel art. The panel (192 x screen height, class 0x004a61c8) loads the
# sprite "INTERFACE%d" % width, and interface.gd only has INTERFACE800 and
# INTERFACE1024 (192x600 and 192x768). For wider modes the name falls back to
# 1024, and the panel's draw method paints the 768-pixel sprite in three parts:
# rows 0..SPLIT, then half of the missing height repeated from just above
# SPLIT, then the rest of the sprite starting at the same row, so it ends at the
# bottom edge. The draw call takes a destination and a source rectangle and
# stretches between them, so both always have the same size. The repeated rows
# (447..603 at height 1080) are plain wall, tree trunk or spider web in the art
# of all three races; a single repetition of 312 rows would cut into the
# Amazons' branches.
PANEL_CAVE_VA = 0x004A4800
PANEL_SPRITE_WIDTH = 1024
PANEL_SPRITE_HEIGHT = 768
PANEL_SPLIT = 603
PANEL_DRAW_SITE_VA = 0x0042497B
PANEL_DRAW_CONTINUE_VA = 0x00424991
EXPECTED_PANEL_DRAW_SITE = bytes.fromhex(
    "8b 16"  # mov edx, [esi]           (esi = canvas)
    "8b d8"  # mov ebx, eax             (eax = sprite)
    "8d 44 24 0c"  # lea eax, [esp+0xc] (panel rectangle)
    "6a 00 50 8d 4c 24 14 53 51 8b ce ff 52 24"  # canvas->draw(&dest, sprite, &source, 0)
)
# sprintf(name, "INTERFACE%d", [0x4af3a4]): new game and return from the menu
PANEL_NAME_SITES = (
    # (va, original bytes, register: 0 = eax, 2 = edx)
    (0x00483E80, bytes.fromhex("8b 15 a4 f3 4a 00"), 2),
    (0x0042992A, bytes.fromhex("a1 a4 f3 4a 00"), 0),
)


def build_panel_routine() -> tuple[bytes, list[int]]:
    """Return the panel cave and the addresses of its sprite-name helpers."""

    code = bytearray()
    # On entry: esi = canvas, eax = sprite, rectangle (l, t, r, b) at [esp+0xc].
    code += bytes.fromhex("89 c3")  # mov ebx, eax (as in the original)
    code += bytes.fromhex("8b 44 24 18 2b 44 24 10")  # eax = b - t
    code += b"\x2d" + struct.pack("<I", PANEL_SPRITE_HEIGHT)  # sub eax, 768
    code += bytes.fromhex("7f 00")  # jg tall
    tall_fixup = len(code) - 1
    # Original call: the panel is not taller than the sprite.
    code += bytes.fromhex("8b 16 8d 44 24 0c 6a 00 50 8d 4c 24 14 53 51 8b ce ff 52 24")
    code += b"\xe9" + rel32(PANEL_CAVE_VA + len(code), 5, PANEL_DRAW_CONTINUE_VA)
    code[tall_fixup] = len(code) - (tall_fixup + 1)
    # Build two rectangles: [esp] = destination, [esp+0x10] = source. The
    # original rectangle (panel coordinates) is at 0xc + 4 + 0x20 = [esp+0x30].
    code += bytes.fromhex("55 8b e8 83 ec 20")  # push ebp; mov ebp, eax; sub esp, 0x20

    def load(field: int) -> None:  # mov eax, [original + field]
        code.extend((0x8B, 0x44, 0x24, 0x30 + 4 * field))

    def store(offset: int) -> None:  # mov [esp + offset], eax
        code.extend((0x89, 0x44, 0x24, offset))

    def draw() -> None:
        code.extend(bytes.fromhex(
            "8b 16 8d 44 24 10 6a 00 50"  # mov edx,[esi]; lea eax,[esp+0x10]; push 0; push eax
            "8d 4c 24 08 53 51 8b ce ff 52 24"  # lea ecx,[esp+8]; push sprite, dest; call
        ))

    def horizontal() -> None:
        for field in (0, 2):
            load(field)
            store(4 * field)
            store(0x10 + 4 * field)

    add_split = b"\x05" + struct.pack("<I", PANEL_SPLIT)  # add eax, PANEL_SPLIT
    sub_half = bytes.fromhex("2b c5")  # sub eax, ebp
    add_half = bytes.fromhex("03 c5")  # add eax, ebp
    code += bytes.fromhex("d1 ed")  # shr ebp, 1: half of the missing height
    # 1: rows t .. t + SPLIT, 1:1.
    horizontal()
    load(1)
    store(0x04)
    store(0x14)
    code += add_split
    store(0x0C)
    store(0x1C)
    draw()
    # 2: destination t + SPLIT .. + half, source half higher.
    horizontal()
    load(1)
    code += add_split
    store(0x04)
    store(0x1C)
    code += sub_half
    store(0x14)
    load(1)
    code += add_split + add_half
    store(0x0C)
    draw()
    # 3: destination t + SPLIT + half .. b, source 2 * half higher.
    horizontal()
    load(1)
    code += add_split + add_half
    store(0x04)
    code += sub_half + sub_half
    store(0x14)
    load(3)
    store(0x0C)
    code += sub_half + sub_half
    store(0x1C)
    draw()
    code += bytes.fromhex("83 c4 20 5d")  # add esp, 0x20; pop ebp
    code += b"\xe9" + rel32(PANEL_CAVE_VA + len(code), 5, PANEL_DRAW_CONTINUE_VA)

    helpers = []
    for _, original, register in PANEL_NAME_SITES:
        helpers.append(PANEL_CAVE_VA + len(code))
        code += original  # mov reg, [0x4af3a4]
        compare = bytes((0x81, 0xF8 | register))  # cmp reg, imm32
        code += compare + struct.pack("<I", PANEL_SPRITE_WIDTH)
        code += bytes.fromhex("76 05")  # jbe: 800 and 1024 have their own art
        code += bytes((0xB8 | register,)) + struct.pack("<I", PANEL_SPRITE_WIDTH)
        code += b"\xc3"
    return bytes(code), helpers


def build_initial_label() -> bytes:
    code = bytearray(EXPECTED_SITE)  # mov eax, [0x4af3a4]
    code += bytes.fromhex("3d 80 07 00 00 74 05")  # cmp eax, 1920; je +5
    code += b"\xe9" + rel32(INITIAL_LABEL_CAVE_VA + len(code), 5, INITIAL_LABEL_NEXT_VA)
    code += b"\xbf" + struct.pack("<I", INITIAL_LABEL_CAVE_VA + len(code) + 10)  # mov edi, label
    code += b"\xe9" + rel32(INITIAL_LABEL_CAVE_VA + len(code), 5, INITIAL_LABEL_DONE_VA)
    return bytes(code) + MODE_LABEL


# The option callback toggles "resolution changed" (0x4b3b37). With three
# modes two clicks can end on a different mode with the flag cleared
# (1024 -> 1920 -> 800: the menu return did not rebuild the layout), so set
# the flag instead: mov cl, 1; nop instead of sete cl.
CHANGED_FLAG_SITE_VA = 0x0042B151
EXPECTED_CHANGED_FLAG_SITE = bytes.fromhex("0f 94 c1")
CHANGED_FLAG_PATCH = bytes.fromhex("b1 01 90")


def resolution_edits() -> list[tuple[int, bytes, bytes, str]]:
    """Every code edit of the resolution patch: (va, original, patched, description)."""

    routine = build_routine()
    initial_label = build_initial_label()
    panel, name_helpers = build_panel_routine()
    edits = [
        (CAVE_VA, bytes(len(routine)), routine, "resolution cave"),
        (PANEL_CAVE_VA, bytes(len(panel)), panel, "side panel cave"),
        (PATCH_SITE_VA, EXPECTED_SITE, b"\xe9" + rel32(PATCH_SITE_VA, 5, CAVE_VA), "resolution routine"),
        (LABEL_PATCH_SITE_VA, EXPECTED_LABEL_SITE,
         b"\xe9" + rel32(LABEL_PATCH_SITE_VA, 5, label_helper_va()) + b"\x90\x90", "resolution label"),
        (INITIAL_LABEL_CAVE_VA, bytes(len(initial_label)), initial_label, "initial label cave"),
        (INITIAL_LABEL_SITE_VA, EXPECTED_SITE,
         b"\xe9" + rel32(INITIAL_LABEL_SITE_VA, 5, INITIAL_LABEL_CAVE_VA), "initial label"),
        (CHANGED_FLAG_SITE_VA, EXPECTED_CHANGED_FLAG_SITE, CHANGED_FLAG_PATCH, "resolution-changed flag"),
        (PANEL_DRAW_SITE_VA, EXPECTED_PANEL_DRAW_SITE,
         (b"\xe9" + rel32(PANEL_DRAW_SITE_VA, 5, PANEL_CAVE_VA)).ljust(len(EXPECTED_PANEL_DRAW_SITE), b"\x90"),
         "side panel draw"),
    ]
    for (va, original, _), helper in zip(PANEL_NAME_SITES, name_helpers):
        call = (b"\xe8" + rel32(va, 5, helper)).ljust(len(original), b"\x90")
        edits.append((va, original, call, "side panel sprite name"))
    for va, original, patched, description in MODE_SWITCH_SITES:
        edits.append((va, bytes.fromhex(original), bytes.fromhex(patched), description))
    return edits


def load_original(source: Path, output: Path) -> bytearray:
    check_paths(source, output)
    data = bytearray(source.read_bytes())
    digest = hashlib.sha256(data).hexdigest()
    if digest != ORIGINAL_SHA256:
        raise PatchError(
            f"Refusing to patch unexpected input SHA-256: {digest}\n"
            f"Expected: {ORIGINAL_SHA256}"
        )
    return data


def apply_resolution_patch(data: bytearray) -> None:
    edits = resolution_edits()
    for va, original, patched, description in edits:
        offset = va - IMAGE_BASE
        assert len(original) == len(patched), description
        if data[offset : offset + len(original)] != original:
            raise PatchError(f"Refusing to patch: unexpected bytes at 0x{va:08x} ({description})")
    map_code_caves(data, [(va, len(new)) for va, _, new, name in edits if name.endswith("cave")])
    for va, _, patched, _ in edits:
        data[va - IMAGE_BASE : va - IMAGE_BASE + len(patched)] = patched


def patch(source: Path, output: Path) -> None:
    data = load_original(source, output)
    apply_resolution_patch(data)
    write_output(output, data)
    print(f"Wrote {output}")
    print(f"Original SHA-256: {ORIGINAL_SHA256}")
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
