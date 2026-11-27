#!/usr/bin/env python3
"""Generate the address tables GOG AN.exe -> Gold 3.03 / Flexbox dvge.exe.

All sources of this repository use the addresses of the GOG AN.exe. This
script collects every address they mention, finds the same instruction or
variable in the other executable by matching the two disassemblies (runs of
instructions that are equal except for addresses) and writes the table:
common/addresses.h (Gold 3.03, DvGeUpd303.exe) and common/addresses_flexbox.h
(the Flexbox release's dvge.exe of March 2001). It needs the executables and
llvm-objdump; the results are committed.

    python3 tools/make_addresses.py --gold dvge303.exe --flexbox flexbox/dvge.exe
"""

from __future__ import annotations

import argparse
import bisect
import collections
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCES = ("view/anview.c", "net/annet.c", "net/players.c", "tools/patch_resolution.py")
RUN = 8
LOW, HIGH = 0x401000, 0x540000

# Places whose surroundings differ too much for the matching; found by hand.
BY_HAND = {
    "gold": {0x483E80: 0x48EE82},  # sprintf(name, "INTERFACE%d", width) of a new game
    "flexbox": {
        0x483E80: 0x48F142,  # the same; equal to Gold 3.03 around it
        # net/players.c: other registers or code around these, same bytes here
        0x459B9D: 0x45FB33,  # slot array 0x4b50c8
        0x45E3DD: 0x46452A,  # slot array 0x4b50c8
        0x465495: 0x46B9D6,  # cmp esi, 2
        0x485944: 0x491288,  # mov eax, 0x55555556 (start positions)
        0x485CAE: 0x49251C,  # push nation size
        0x4B536C: 0x4C2490,  # path buffer of the race files (votes went elsewhere)
    },
}
TARGETS = {
    "gold": ("common/addresses.h", "Gold 3.03 dvge.exe"),
    "flexbox": ("common/addresses_flexbox.h", "Flexbox dvge.exe (March 2001)"),
}


def disassemble(path: Path) -> list[tuple[int, str, list[int]]]:
    text = subprocess.run(
        ["llvm-objdump", "-d", "--no-show-raw-insn", str(path)], capture_output=True, text=True, check=True
    ).stdout
    result = []
    for line in text.splitlines():
        match = re.match(r"\s*([0-9a-f]+):\s+(\S.*)", line)
        if not match:
            continue
        code = re.sub(r"\s+", " ", re.sub(r"<[^>]*>", "", match[2].split("#")[0]).strip())
        references: list[int] = []

        def mask(m: re.Match[str]) -> str:
            value = int(m[1], 16)
            if LOW <= value < HIGH:
                references.append(value)
                return "@"
            return m[0]

        result.append((int(match[1], 16), re.sub(r"\$?0x([0-9a-f]{6})\b", mask, code), references))
    return result


def grams(code: list[tuple[int, str, list[int]]]) -> dict[tuple[str, ...], list[int]]:
    result = collections.defaultdict(list)
    for index in range(len(code) - RUN):
        result[tuple(entry[1] for entry in code[index : index + RUN])].append(index)
    return result


def match(old: list, new: list) -> tuple[dict[int, int], dict[int, collections.Counter]]:
    old_grams, new_grams = grams(old), grams(new)
    votes: dict[int, collections.Counter] = {}
    for key, places in old_grams.items():
        if len(places) == 1 and len(new_grams.get(key, ())) == 1:
            for k in range(RUN):
                votes.setdefault(places[0] + k, collections.Counter())[new_grams[key][0] + k] += 1
    pairs = {i: counter.most_common(1)[0][0] for i, counter in votes.items()}
    for step in (1, -1):
        for i in sorted(pairs, reverse=step < 0):
            a, b = i + step, pairs[i] + step
            while (0 <= a < len(old) and 0 <= b < len(new) and a not in pairs and old[a][1] == new[b][1]
                   and old[a][1] != "nop"):
                pairs[a] = b
                a, b = a + step, b + step
    data: dict[int, collections.Counter] = collections.defaultdict(collections.Counter)
    for i, j in pairs.items():
        if len(old[i][2]) == len(new[j][2]):
            for x, y in zip(old[i][2], new[j][2]):
                data[x][y] += 1
    return {old[i][0]: new[j][0] for i, j in pairs.items()}, data


def hex_bytes(text: str) -> list[int | None]:
    """The bytes of a patch string of net/players.c; None for '*'/'@' values."""
    result: list[int | None] = []
    text = text.replace(" ", "")
    i = 0
    while i < len(text):
        if text[i] in "*@":
            result += [None] * 4
            i += 1
        else:
            result.append(int(text[i : i + 2], 16))
            i += 2
    return result


def pattern_addresses(text: str) -> set[int]:
    """Addresses inside the byte patterns of net/players.c: absolute values and
    the targets of call/jmp rel32 in the bytes a patch expects at a place."""
    found: set[int] = set()
    for pattern in re.findall(r'"([0-9a-f*@ ]{4,})"', text):
        data = hex_bytes(pattern)
        for i in range(len(data) - 3):
            window = data[i : i + 4]
            if None not in window:
                value = int.from_bytes(bytes(window), "little")
                if LOW <= value < HIGH:
                    found.add(value)
    for site, pattern in re.findall(r'\b0x0*(4[0-9a-f]{5}),\s*"([0-9a-f ]+)"', text):
        data, at = hex_bytes(pattern), int(site, 16)
        for i in range(len(data) - 4):
            if data[i] in (0xE8, 0xE9):
                target = (at + i + 5 + int.from_bytes(bytes(data[i + 1 : i + 5]), "little", signed=True)) & 0xFFFFFFFF
                if LOW <= target < HIGH:
                    found.add(target)
    return found


# The nation object of the Gold Edition's Flexbox dvge.exe is 0x34 bytes bigger
# (net/players.c); its fields from 0x25c on move by that much.
SHIFTS = {"flexbox": 0x34}


def shifted(text: str, shift: int) -> str:
    def move(m: re.Match[str]) -> str:
        value = int(m[1], 16)
        if 0x25C <= value <= 0x280:
            return f"{m[0][: -len(m[1])]}{value + shift:x}"
        if 0x25C <= 0x100000000 - value <= 0x280:
            return f"{m[0][: -len(m[1])]}{value - shift:x}"
        return m[0]

    return re.sub(r"0x([0-9a-f]+)", move, text) if shift else text


def between(gog: list, target: list, code: dict[int, int], inside: int, reach: int = 64,
            shift: int = 0) -> int | None:
    """The instruction gog[inside] in the target, found between the nearest
    matched instructions around it (at most `reach` instructions away) as the
    only instruction with the same masked text there."""
    starts = [entry[0] for entry in target]
    before = next((i for i in range(inside - 1, max(inside - reach, -1), -1) if gog[i][0] in code), None)
    after = next((i for i in range(inside + 1, min(inside + reach, len(gog))) if gog[i][0] in code), None)
    if before is None or after is None:
        return None
    low = bisect.bisect_left(starts, code[gog[before][0]])
    high = bisect.bisect_left(starts, code[gog[after][0]])
    if not 0 < high - low < 4 * reach:
        return None
    # The same text and, as the matching would have it, the same neighbours.
    text = [shifted(gog[inside + k][1], shift) for k in (-1, 0, 1)]
    candidates = [j for j in range(low + 1, high) if target[j][1] == text[1]]
    if len(candidates) > 1:
        candidates = [j for j in candidates if target[j - 1][1] == text[0] or target[j + 1][1] == text[2]]
    return target[candidates[0]][0] if len(candidates) == 1 else None


def check_patterns(source: str, table: dict[int, int], referenced: set[int]) -> None:
    """net/players.c ports every 4 literal bytes of a pattern that are an
    address of the table: such a run that is no address would be changed."""
    for pattern in re.findall(r'"([0-9a-f*@ ]{4,})"', source):
        data = hex_bytes(pattern)
        for i in range(len(data) - 3):
            window = data[i : i + 4]
            if None not in window:
                value = int.from_bytes(bytes(window), "little")
                if value in table and value not in referenced:
                    raise SystemExit(f"pattern {pattern!r}: bytes {i}-{i + 3} look like the address 0x{value:x}")


def table_for(gog: list, target: list, by_hand: dict[int, int], wanted: set[int],
              shift: int = 0) -> tuple[dict, list]:
    code, data = match(gog, target)
    starts = [entry[0] for entry in gog]
    table, missing = {}, []
    for address in sorted(wanted):
        inside = bisect.bisect_right(starts, address) - 1
        in_code = 0 <= inside < len(gog) - 1 and address < starts[inside + 1]
        if in_code and starts[inside] not in code:
            found = between(gog, target, code, inside, shift=shift)
            if found is not None:
                code[starts[inside]] = found
        if address in by_hand:
            table[address] = by_hand[address]
        elif address in code:
            table[address] = code[address]
        elif address not in data and in_code and starts[inside] in code:
            # A place inside an instruction (an operand): same offset.
            table[address] = code[starts[inside]] + address - starts[inside]
        elif address in data:
            best, count = data[address].most_common(1)[0]
            table[address] = best
            if count * 5 < sum(data[address].values()) * 4:
                print(f"uncertain: 0x{address:x} -> {data[address].most_common(3)}")
        else:
            missing.append(address)
    return table, missing


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--gog", type=Path, default=ROOT / "Alien Nations/Bin/AN.exe")
    parser.add_argument("--gold", type=Path, help="dvge.exe 3.03")
    parser.add_argument("--flexbox", type=Path, help="dvge.exe of the Flexbox release")
    args = parser.parse_args()
    if not (args.gold or args.flexbox):
        parser.error("give --gold and/or --flexbox")
    gog = disassemble(args.gog)
    # Values in the byte patterns count only if the GOG code uses them as an
    # address; other byte runs only look like one (0x45c707 in "7407c745").
    referenced = {value for entry in gog for value in entry[2]}
    wanted: set[int] = set()
    patterns = ""
    for name in SOURCES:
        if (ROOT / name).exists():
            source = (ROOT / name).read_text()
            # Addresses of the Flexbox dvge.exe itself (net/players.c)
            source = re.sub(r"g_flexbox_code\[\] = \{.*?\n\};", "", source, flags=re.S)
            source = re.sub(r"FLEXBOX_ADDRESS\(0x[0-9a-f]+\)", "", source)
            for text in re.findall(r"\b0x0*(4[0-9a-fA-F]{5})\b", source):
                wanted.add(int(text, 16))
            if name.endswith("players.c"):
                patterns = source
                wanted |= pattern_addresses(source) & referenced
    for key, path in (("gold", args.gold), ("flexbox", args.flexbox)):
        if path is None:
            continue
        output, title = TARGETS[key]
        table, missing = table_for(gog, disassemble(path), BY_HAND[key], wanted, SHIFTS.get(key, 0))
        lines = [
            f"/* Generated by tools/make_addresses.py. GOG AN.exe -> {title}. */",
            *(f"{{ 0x{a:08x}, 0x{b:08x} }}," for a, b in table.items()),
        ]
        (ROOT / output).write_text("\n".join(lines) + "\n")
        check_patterns(patterns, table, referenced)
        print(f"{output}: {len(table)} addresses; without a counterpart: "
              f"{', '.join(hex(a) for a in missing) or 'none'}")


if __name__ == "__main__":
    main()
