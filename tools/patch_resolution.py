#!/usr/bin/env python3
"""Create a non-destructive AN.exe (GOG) or dvge.exe (Gold 3.03) resolution-toggle patch.

The original game cycles between 800x600 and 1024x768 in the routine at
0x0042b0f0. This patch adds 16:9 and 16:10
modes from 1280x720 to 3840x2160 (MODES). It
writes a small replacement routine into unused zero-filled .text padding and
redirects the original routine entry there.

All addresses in this file are those of the GOG AN.exe; Build.at() translates
them for the Gold Edition (common/addresses.h).
"""

from __future__ import annotations

import argparse
import hashlib
import struct
import re
from pathlib import Path


ORIGINAL_SHA256 = "d58e6b895944915cd6f8ced82f70f7c516f07ac92d567b369afe4982b6d5e060"
IMAGE_BASE = 0x00400000
PATCH_SITE_VA = 0x0042B0F0
CAVE_VA = 0x004A4690
MODE_SELECTOR_VA = 0x0048CBE0
CONTINUE_VA = 0x0042B12C
LABEL_PATCH_SITE_VA = 0x0042B15A
LABEL_NEXT_VA = 0x0042B164
LABEL_CONTINUE_VA = 0x0042B186
EXPECTED_LABEL_SITE = bytes.fromhex("81 3d a4 f3 4a 00 20 03 00 00")

# Cycle order. The first two are the game's own modes and keep their labels;
# the others are only offered if the display has them. Two modes share the
# width 1920, so a mode is always identified by width and height.
MODES = (
    (800, 600), (1024, 768), (1280, 720), (1680, 1050), (1920, 1080), (1920, 1200), (2560, 1440), (3840, 2160),
)
ORIGINAL_MODES = 2
MODE_ENTRY_SIZE = 16  # dword height<<16 | width, then the label
# The option's text box cuts "1920 x 1080" off on the left.
MODE_LABELS = tuple(f"{width}x{height}" for width, height in MODES)
MODE_CYCLE = " -> ".join(MODE_LABELS + MODE_LABELS[:1])
# The graphics settings screen picks the label it opens with separately.
INITIAL_LABEL_SITE_VA = 0x0042B644
INITIAL_LABEL_NEXT_VA = 0x0042B649
INITIAL_LABEL_DONE_VA = 0x0042B66F

EXPECTED_SITE = bytes.fromhex("a1 a4 f3 4a 00")
GOLD_SHA256 = "ad6ca88a10ffde9bb0f8d8d8b816ed77d7a613691eeb0b30ba7117fb98786256"
# dvge.exe of the Flexbox release (JoWooD 2003 CD, March 2001 build): no CD check.
FLEXBOX_SHA256 = "101651ec1a01b0074e20ebed2e7e318a97d1c245fd94d5135098b58990895252"
UPDATER_OFFSET = 0x9044  # of dvge.exe inside DvGeUpd303.exe
UPDATER_SIZE = 794624
# Globals whose addresses appear inside patched instructions.
PATCHED_GLOBALS = (0x004AF3A4, 0x004AF3A8, 0x004B5708, 0x004B393C, 0x004B3878)
DEFAULT_SOURCE = Path("Alien Nations/Bin/AN.exe")


class PatchError(Exception):
    """A refusal to patch; reported without a traceback."""


class Build:
    """One supported executable."""

    def __init__(self, name: str, executable: str, sha256: str, cave: int, addresses: dict[int, int] | None):
        self.name = name
        self.executable = executable  # file name in the game's Bin folder
        self.sha256 = sha256
        self.addresses = addresses
        self.caves = {CAVE_VA: cave, PANEL_CAVE_VA: cave + PANEL_CAVE_VA - CAVE_VA}

    def at(self, va: int) -> int:
        if va in self.caves:
            return self.caves[va]
        return va if self.addresses is None else self.addresses[va]

    def code(self, text: str | bytes) -> bytes:
        """Bytes of GOG instructions with the addresses of this build."""
        data = bytes.fromhex(text) if isinstance(text, str) else text
        for va in PATCHED_GLOBALS:
            data = data.replace(struct.pack("<I", va), struct.pack("<I", self.at(va)))
        return data


def gold_addresses(name: str = "addresses.h") -> dict[int, int]:
    header = Path(__file__).resolve().parent.parent / "common" / name
    pairs = re.findall(r"\{ (0x[0-9a-f]+), (0x[0-9a-f]+) \}", header.read_text())
    return {int(a, 16): int(b, 16) for a, b in pairs}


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
    if output.resolve().parent == source.resolve().parent and output.name.lower() in ("an.exe", "dvge.exe"):
        raise PatchError("refusing to write over the game executable next to the original executable")


def write_output(output: Path, data: bytes | bytearray) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_name(output.name + ".tmp")
    temporary.write_bytes(data)
    temporary.replace(output)


def rel32(source_va: int, instruction_size: int, target_va: int) -> bytes:
    displacement = target_va - (source_va + instruction_size)
    return struct.pack("<i", displacement)


def mode_table() -> bytes:
    table = bytearray()
    for (width, height), text in zip(MODES, MODE_LABELS):
        entry = struct.pack("<I", height << 16 | width) + text.encode("ascii") + b"\x00"
        if len(entry) > MODE_ENTRY_SIZE:
            raise AssertionError(f"mode label too long: {text}")
        table += entry.ljust(MODE_ENTRY_SIZE, b"\x00")
    return bytes(table)


def build_resolution_cave(build: Build | None = None) -> tuple[bytes, dict[str, int]]:
    """Return the cave with the cycle, the labels and the mode table.

    The dictionary holds the addresses of the hook targets.
    """

    build = build or GOG
    cave = build.at(CAVE_VA)
    table = mode_table()
    table_end = cave + len(table)
    original_end = cave + ORIGINAL_MODES * MODE_ENTRY_SIZE
    code = bytearray(table)
    labels: dict[str, int] = {}
    fixups: list[tuple[int, int, str]] = []

    def emit(data: str) -> None:
        code.extend(build.code(data))

    def emit_address(opcode: str, address: int) -> None:
        emit(opcode)
        code.extend(struct.pack("<I", address))

    def label(name: str) -> None:
        labels[name] = len(code)

    def short_jump(opcode: int, target: str) -> None:
        fixups.append((len(code) + 1, 1, target))
        code.extend((opcode, 0))

    def call(target: str) -> None:
        fixups.append((len(code) + 1, 4, target))
        emit("e8 00 00 00 00")

    def far(opcode: int, target_va: int) -> None:  # call/jmp to the original code
        code.extend(bytes((opcode,)) + rel32(cave + len(code), 5, build.at(target_va)))

    # edx = entry of the current mode, or the end of the table.
    label("lookup")
    emit("a1 a8 f3 4a 00 c1 e0 10")  # mov eax, [height]; shl eax, 16
    emit("66 a1 a4 f3 4a 00")  # mov ax, [width]
    emit_address("ba", cave)  # mov edx, table
    label("lookup_next")
    emit("39 02")  # cmp [edx], eax
    short_jump(0x74, "lookup_done")
    emit("83 c2 10")  # add edx, 16
    emit_address("81 fa", table_end)
    short_jump(0x72, "lookup_next")
    label("lookup_done")
    emit("c3")

    # Cycle. Keep the original function's saved-register and local-value setup.
    label("cycle")
    emit("53 55 56 57 bb db 01 00 00 bd 7c 01 00 00")
    call("lookup")
    label("advance")
    emit("83 c2 10")  # add edx, 16
    emit_address("81 fa", table_end)
    short_jump(0x72, "candidate")
    emit_address("ba", cave)  # wrap around to 800x600
    label("candidate")
    emit_address("81 fa", original_end)
    short_jump(0x72, "accept")

    # The game's own check (MODE_SELECTOR_VA) always succeeds because it falls
    # back to the default device, so look for the mode with 15/16 bit in the
    # enumerated modes and skip it if it is missing. Device: next at +0, mode
    # list at +0x344. Mode: next at +0, width/height/depth words at
    # +0xa8/+0xaa/+0xac.
    emit("8b 32")  # mov esi, [edx]
    emit("a1 08 57 4b 00")  # mov eax, [0x4b5708]
    label("device")
    emit("85 c0")
    short_jump(0x74, "advance")
    emit("8b 88 44 03 00 00")  # mov ecx, [eax+0x344]
    label("mode")
    emit("85 c9")
    short_jump(0x74, "next_device")
    emit("39 b1 a8 00 00 00")  # cmp [ecx+0xa8], esi
    short_jump(0x75, "next_mode")
    emit("66 83 b9 ac 00 00 00 10")  # cmp word [ecx+0xac], 16
    short_jump(0x74, "accept")
    emit("66 83 b9 ac 00 00 00 0f")
    short_jump(0x74, "accept")
    label("next_mode")
    emit("8b 09")
    short_jump(0xEB, "mode")
    label("next_device")
    emit("8b 00")
    short_jump(0xEB, "device")

    label("accept")
    emit("0f b7 32 0f b7 7a 02")  # movzx esi, word [edx]; movzx edi, word [edx+2]
    emit("a0 3c 39 4b 00 50 56")
    far(0xE8, MODE_SELECTOR_VA)
    emit("83 c4 08")
    far(0xE9, CONTINUE_VA)

    # Label after a click; replaces cmp dword [0x4af3a4], 800. The game's own
    # modes go back to the original code with the flags of that comparison.
    label("label")
    call("custom_label")
    short_jump(0x72, "label_custom")
    emit("81 3d a4 f3 4a 00 20 03 00 00")
    far(0xE9, LABEL_NEXT_VA)
    label("label_custom")
    far(0xE9, LABEL_CONTINUE_VA)

    # Label when the graphics settings open; replaces mov eax, [0x4af3a4].
    label("initial_label")
    call("custom_label")
    short_jump(0x72, "initial_custom")
    code.extend(build.code(EXPECTED_SITE))
    far(0xE9, INITIAL_LABEL_NEXT_VA)
    label("initial_custom")
    far(0xE9, INITIAL_LABEL_DONE_VA)

    # edi = label and carry set for an added mode, else carry clear.
    label("custom_label")
    call("lookup")
    emit_address("81 fa", original_end)
    short_jump(0x72, "own_mode")
    emit("8d 7a 04")  # lea edi, [edx+4]
    emit_address("81 fa", table_end)  # carry if below the end
    emit("c3")
    label("own_mode")
    emit("f8 c3")  # clc; ret

    for offset, size, target in fixups:
        displacement = labels[target] - (offset + size)
        if size == 1:
            if not -128 <= displacement <= 127:
                raise AssertionError(f"short jump out of range: {target}")
            code[offset] = displacement & 0xFF
        else:
            struct.pack_into("<i", code, offset, displacement)
    if cave + len(code) > build.at(PANEL_CAVE_VA):
        raise AssertionError("resolution cave runs into the panel cave")
    return bytes(code), {name: cave + offset for name, offset in labels.items()}


# The gameplay transition (0x00484149) switches the display only for one
# hard-coded mode: `if (width == 1024) initialize_graphics_resolution(1024,
# 768, 16)`. Any other saved width kept the 800x600 menu mode while the
# layout code already used the saved width, so 1920x1080 overflowed the
# 800-pixel frame buffer (crash at 0x00433ba5). These sites turn the checks
# into `width != 800` and pass the saved width/height instead of 1024x768.
# The return-from-menu path (0x004298d6) rebuilds the layout for the same
# condition.
MODE_SWITCH_SITES = (  # ?? = any byte, stays as it is
    # (va, original bytes, patched bytes, description)
    (0x00484158, "3d 00 04 00 00 74 1f", "3d 20 03 00 00 75 1f",
     "transition: switch when width != 800"),
    (0x00484173, "3d 00 04 00 00 75 1e", "3d 20 03 00 00 74 1e",
     "transition: skip only when width == 800"),
    (0x0048417E, "53 6a 10 68 00 03 00 00 68 00 04 00 00",
     "53 6a 10 ff 35 a8 f3 4a 00 50 90 90 90",
     "transition: initialize_graphics_resolution(width, [0x4af3a8], 16)"),
    (0x004298D6, "81 f9 00 04 00 00 74 ??", "81 f9 20 03 00 00 75 ??",
     "menu return: rebuild layout when width != 800"),
)


# Side panel art. The panel (192 x screen height, class 0x004a61c8) loads the
# sprite "INTERFACE%d" % width, and interface.gd only has INTERFACE800 and
# INTERFACE1024 (192x600 and 192x768). Panels taller than 600 rows use
# 1024, and the panel's draw method paints the 768-pixel sprite in parts: rows
# 0..SPLIT, then the CHUNK rows above SPLIT as often as needed, then the rest
# of the sprite, starting far enough above SPLIT to end at the bottom edge.
# Heights 1050, 1080 and 1200 jump back by 156+126, 156+156 and 156+156+120
# rows. The draw call takes a destination and a source rectangle and stretches
# between them, so both always have the same size. The repeated rows (447..603)
# are plain wall, tree trunk or spider web in the art of all three races;
# longer repetitions would cut into the Amazons' branches.
PANEL_CAVE_VA = 0x004A4800
PANEL_SPRITE_WIDTH = 1024
PANEL_SPRITE_HEIGHT = 768
PANEL_SPLIT = 603
PANEL_CHUNK = 156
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


def build_panel_routine(build: Build | None = None) -> tuple[bytes, list[int]]:
    """Return the panel cave and the addresses of its sprite-name helpers."""

    build = build or GOG
    cave = build.at(PANEL_CAVE_VA)
    back = build.at(PANEL_DRAW_CONTINUE_VA)
    code = bytearray()
    # On entry: esi = canvas, eax = sprite, rectangle (l, t, r, b) at [esp+0xc].
    code += bytes.fromhex("89 c3")  # mov ebx, eax (as in the original)
    code += bytes.fromhex("8b 44 24 18 2b 44 24 10")  # eax = b - t
    code += b"\x2d" + struct.pack("<I", PANEL_SPRITE_HEIGHT)  # sub eax, 768
    code += bytes.fromhex("3d") + struct.pack("<i", 600 - PANEL_SPRITE_HEIGHT)  # cmp eax, 600 - 768
    code += bytes.fromhex("7f 00")  # jg scaled
    tall_fixup = len(code) - 1
    # Original call: panel of 600 rows with its own sprite.
    code += bytes.fromhex("8b 16 8d 44 24 0c 6a 00 50 8d 4c 24 14 53 51 8b ce ff 52 24")
    code += b"\xe9" + rel32(cave + len(code), 5, back)
    code[tall_fixup] = len(code) - (tall_fixup + 1)
    # Build two rectangles: [esp] = destination, [esp+0x10] = source. The
    # original rectangle (panel coordinates) is at 0xc + 8 + 0x20 = [esp+0x34].
    # ebp = rows still missing, edi = next destination row.
    code += bytes.fromhex("55 57 8b e8 83 ec 20")  # push ebp; push edi; mov ebp, eax; sub esp, 0x20

    def load(field: int) -> None:  # mov eax, [original + field]
        code.extend((0x8B, 0x44, 0x24, 0x34 + 4 * field))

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

    def add(value: int) -> None:  # add eax, value
        code.extend(b"\x05" + struct.pack("<i", value))

    # First part: rows t .. t + SPLIT, 1:1.
    horizontal()
    load(1)
    store(0x04)
    store(0x14)
    add(PANEL_SPLIT)
    store(0x0C)
    store(0x1C)
    code += bytes.fromhex("8b f8")  # mov edi, eax
    draw()
    # Repeat CHUNK rows while more than CHUNK rows are missing.
    loop = len(code)
    code += b"\x81\xfd" + struct.pack("<I", PANEL_CHUNK)  # cmp ebp, CHUNK
    code += bytes.fromhex("7e 00")  # jle last
    last_fixup = len(code) - 1
    horizontal()
    load(1)
    add(PANEL_SPLIT)
    store(0x1C)
    add(-PANEL_CHUNK)
    store(0x14)
    code += bytes.fromhex("8b c7")  # mov eax, edi
    store(0x04)
    add(PANEL_CHUNK)
    store(0x0C)
    code += bytes.fromhex("8b f8")  # mov edi, eax
    draw()
    code += b"\x81\xed" + struct.pack("<I", PANEL_CHUNK)  # sub ebp, CHUNK
    code += b"\xeb" + struct.pack("<b", loop - (len(code) + 2))
    code[last_fixup] = len(code) - (last_fixup + 1)
    # Last part: the missing rows above SPLIT and everything below it.
    horizontal()
    load(1)
    add(PANEL_SPRITE_HEIGHT)
    store(0x1C)
    add(PANEL_SPLIT - PANEL_SPRITE_HEIGHT)
    code += bytes.fromhex("2b c5")  # sub eax, ebp
    store(0x14)
    code += bytes.fromhex("8b c7")  # mov eax, edi
    store(0x04)
    load(3)
    store(0x0C)
    draw()
    code += bytes.fromhex("83 c4 20 5f 5d")  # add esp, 0x20; pop edi; pop ebp
    code += b"\xe9" + rel32(cave + len(code), 5, back)

    helpers = []
    for _, _, register in PANEL_NAME_SITES:
        helpers.append(cave + len(code))
        code += bytes((0xB8 | register,)) + struct.pack("<I", PANEL_SPRITE_WIDTH)  # mov reg, 1024
        code += build.code("81 3d 78 38 4b 00 58 02 00 00")  # cmp [0x4b3878], 600 (panel height)
        code += bytes.fromhex("77 05")  # ja
        code += bytes((0xB8 | register,)) + struct.pack("<I", 800)
        code += b"\xc3"
    return bytes(code), helpers


# The option callback toggles "resolution changed" (0x4b3b37). With three
# modes two clicks can end on a different mode with the flag cleared
# (1024 -> 1920 -> 800: the menu return did not rebuild the layout), so set
# the flag instead: mov cl, 1; nop instead of sete cl.
CHANGED_FLAG_SITE_VA = 0x0042B151
EXPECTED_CHANGED_FLAG_SITE = bytes.fromhex("0f 94 c1")
CHANGED_FLAG_PATCH = bytes.fromhex("b1 01 90")


GOG = Build("GOG", "AN.exe", ORIGINAL_SHA256, CAVE_VA, None)
GOLD = Build("Gold Edition 3.03", "dvge.exe", GOLD_SHA256, 0x004B1160, gold_addresses())
FLEXBOX = Build("Gold Edition Flexbox", "dvge.exe", FLEXBOX_SHA256, 0x004B19A0, gold_addresses("addresses_flexbox.h"))
BUILDS = (GOG, GOLD, FLEXBOX)


def resolution_edits(
    build: Build = GOG, data: bytes | bytearray | None = None
) -> list[tuple[int, bytes, bytes, str]]:
    """Every code edit of the resolution patch: (va, original, patched, description).

    data (the original executable) fills in the bytes that are kept as they are.
    """

    routine, targets = build_resolution_cave(build)
    panel, name_helpers = build_panel_routine(build)
    at = build.at
    edits = [
        (at(CAVE_VA), bytes(len(routine)), routine, "resolution cave"),
        (at(PANEL_CAVE_VA), bytes(len(panel)), panel, "side panel cave"),
    ]

    def jump(va: int, original: bytes, target: int, description: str, opcode: bytes = b"\xe9") -> None:
        original = build.code(original)
        code = (opcode + rel32(at(va), 5, target)).ljust(len(original), b"\x90")
        edits.append((at(va), original, code, description))

    jump(PATCH_SITE_VA, EXPECTED_SITE, targets["cycle"], "resolution routine")
    jump(LABEL_PATCH_SITE_VA, EXPECTED_LABEL_SITE, targets["label"], "resolution label")
    jump(INITIAL_LABEL_SITE_VA, EXPECTED_SITE, targets["initial_label"], "initial label")
    edits.append((at(CHANGED_FLAG_SITE_VA), EXPECTED_CHANGED_FLAG_SITE, CHANGED_FLAG_PATCH,
                  "resolution-changed flag"))
    jump(PANEL_DRAW_SITE_VA, EXPECTED_PANEL_DRAW_SITE, at(PANEL_CAVE_VA), "side panel draw")
    for (va, original, _), helper in zip(PANEL_NAME_SITES, name_helpers):
        jump(va, original, helper, "side panel sprite name", b"\xe8")
    for va, original, patched, description in MODE_SWITCH_SITES:
        kept = 0 if data is None else data[at(va) - IMAGE_BASE + len(original.split()) - 1]
        edits.append((at(va), build.code(original.replace("??", f"{kept:02x}")),
                      build.code(patched.replace("??", f"{kept:02x}")), description))
    return edits


def embedded_executable(data: bytes) -> bytes | None:
    """The dvge.exe inside the official updater DvGeUpd303.exe."""

    inner = data[UPDATER_OFFSET : UPDATER_OFFSET + UPDATER_SIZE]
    return inner if hashlib.sha256(inner).hexdigest() == GOLD_SHA256 else None


def identify(data: bytes | bytearray) -> Build:
    digest = hashlib.sha256(data).hexdigest()
    for build in BUILDS:
        if digest == build.sha256:
            return build
    raise PatchError(
        f"Refusing to patch unexpected input SHA-256: {digest}\n"
        "Supported: " + ", ".join(f"{b.name} {b.executable} ({b.sha256})" for b in BUILDS)
        + "\nGold Edition: pass the official update DvGeUpd303.exe (version 3.03) as source;"
        " the executable on the CD is copy-protected."
    )


def load_original(source: Path, output: Path) -> bytearray:
    check_paths(source, output)
    data = source.read_bytes()
    data = bytearray(embedded_executable(data) or data)
    identify(data)
    return data


def apply_resolution_patch(data: bytearray) -> None:
    build = identify(data)
    edits = resolution_edits(build, data)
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
    build = identify(data)
    apply_resolution_patch(data)
    write_output(output, data)
    print(f"Wrote {output}")
    print(f"Original SHA-256: {build.sha256} ({build.name})")
    print(f"Patched SHA-256:  {hashlib.sha256(data).hexdigest()}")
    print(f"Resolution cycle: {MODE_CYCLE}")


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
