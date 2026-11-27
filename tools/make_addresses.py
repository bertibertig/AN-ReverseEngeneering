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
import collections
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCES = ("view/anview.c", "net/annet.c", "tools/patch_resolution.py")
RUN = 8
LOW, HIGH = 0x401000, 0x540000

# Places whose surroundings differ too much for the matching; found by hand.
BY_HAND = {
    "gold": {0x483E80: 0x48EE82},  # sprintf(name, "INTERFACE%d", width) of a new game
    "flexbox": {0x483E80: 0x48F142},  # the same; equal to Gold 3.03 around it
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


def table_for(gog: list, target: list, by_hand: dict[int, int], wanted: set[int]) -> tuple[dict, list]:
    code, data = match(gog, target)
    table, missing = {}, []
    for address in sorted(wanted):
        if address in by_hand:
            table[address] = by_hand[address]
        elif address in code:
            table[address] = code[address]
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
    wanted: set[int] = set()
    for name in SOURCES:
        if (ROOT / name).exists():
            for text in re.findall(r"\b0x0*(4[0-9a-fA-F]{5})\b", (ROOT / name).read_text()):
                wanted.add(int(text, 16))
    gog = disassemble(args.gog)
    for key, path in (("gold", args.gold), ("flexbox", args.flexbox)):
        if path is None:
            continue
        output, title = TARGETS[key]
        table, missing = table_for(gog, disassemble(path), BY_HAND[key], wanted)
        lines = [
            f"/* Generated by tools/make_addresses.py. GOG AN.exe -> {title}. */",
            *(f"{{ 0x{a:08x}, 0x{b:08x} }}," for a, b in table.items()),
        ]
        (ROOT / output).write_text("\n".join(lines) + "\n")
        print(f"{output}: {len(table)} addresses; without a counterpart: "
              f"{', '.join(hex(a) for a in missing) or 'none'}")


if __name__ == "__main__":
    main()
