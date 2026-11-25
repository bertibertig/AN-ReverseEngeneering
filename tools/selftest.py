#!/usr/bin/env python3
"""Self-test for the AN.exe patch generators.

Needs a local, unmodified AN.exe (default: "Alien Nations/Bin/AN.exe"); no
game file is stored in the repository. Run from the repository root:

    python3 tools/selftest.py [--source path/to/AN.exe]

Checks every patch variant for determinism, that only the intended bytes
change, that the code caves are mapped by the loader (inside .text
VirtualSize), that the import renames went through the import directory, and
that bad inputs are refused without touching the original executable.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))



import make_edits  # noqa: E402
import patch_resolution as pr  # noqa: E402

failures = 0
BUILD = pr.GOG


def check(condition: bool, name: str, detail: str = "") -> None:
    global failures
    print(f"{'PASS' if condition else 'FAIL'} {name}{': ' + detail if detail and not condition else ''}")
    if not condition:
        failures += 1


def run(script: str, *arguments: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(TOOLS / script), *arguments],
        capture_output=True,
        text=True,
        check=False,
    )


def imported_dlls(data: bytes) -> list[str]:
    optional, _, _ = pr.pe_header_offsets(data)
    import_rva = struct.unpack_from("<I", data, optional + 104)[0]
    descriptor = pr.rva_to_offset(data, import_rva)
    names = []
    while True:
        original_thunk, _, _, name_rva, first_thunk = struct.unpack_from("<IIIII", data, descriptor)
        if original_thunk == 0 and name_rva == 0 and first_thunk == 0:
            return names
        offset = pr.rva_to_offset(data, name_rva)
        names.append(data[offset : data.index(b"\x00", offset)].decode("ascii"))
        descriptor += 20


def changed_ranges(original: bytes, patched: bytes) -> list[tuple[int, int]]:
    ranges: list[tuple[int, int]] = []
    start = None
    for index, (a, b) in enumerate(zip(original, patched)):
        if a != b and start is None:
            start = index
        elif a == b and start is not None:
            ranges.append((start, index))
            start = None
    if start is not None:
        ranges.append((start, len(original)))
    return ranges


def import_name_ranges(original: bytes, audio: bool, debug: bool, native: bool, view: bool = False,
                       net: bool = False) -> list[tuple[int, int]]:
    ranges = []
    for enabled, name in ((audio, b"WINMM.dll\x00"), (debug, b"MSVFW32.dll\x00"), (native, b"comdlg32.dll\x00"),
                          (view, b"DDRAW.dll\x00"), (net, b"DPLAYX.dll\x00")):
        if enabled:
            offset = original.index(name)
            ranges.append((offset, offset + len(name)))
    return ranges


def check_imports(patched: bytes, name: str, audio: bool, debug: bool, native: bool,
                  view: bool = False, net: bool = False) -> None:
    dlls = [d.lower() for d in imported_dlls(patched)]
    check(("oggmm.dll" in dlls) == audio and ("winmm.dll" in dlls) != audio, f"{name}: WinMM import as expected")
    check(("antrace.dll" in dlls) == debug and ("msvfw32.dll" in dlls) != debug, f"{name}: MSVFW32 import as expected")
    check(("anhook.dll" in dlls) == native and ("comdlg32.dll" in dlls) != native,
          f"{name}: comdlg32 import as expected")
    check(("anvid.dll" in dlls) == view and ("ddraw.dll" in dlls) != view, f"{name}: DDRAW import as expected")
    check(("annet.dll" in dlls) == net and ("dplayx.dll" in dlls) != net, f"{name}: DPLAYX import as expected")


def check_native_variant(original: bytes, patched: bytes, name: str, audio: bool, debug: bool) -> None:
    """patch_native.py changes nothing but import DLL names."""
    ranges = changed_ranges(original, patched)
    permitted = {o for start, end in import_name_ranges(original, audio, debug, True) for o in range(start, end)}
    stray = [r for r in ranges if any(offset not in permitted for offset in range(*r))]
    check(len(original) == len(patched), f"{name}: size unchanged")
    check(not stray, f"{name}: only import names changed", ", ".join(f"0x{a:x}-0x{b:x}" for a, b in stray))
    check_imports(patched, name, audio, debug, True)


def allowed_ranges(original: bytes, audio: bool, debug: bool,
                   native: bool = False, view: bool = False, net: bool = False) -> list[tuple[int, int]]:
    text = next(s for s in pr.pe_sections(original) if s["name"] == ".text")
    header = int(text["header"]) + 8
    allowed = [(header, header + 4)]
    for va, _, new, _ in pr.resolution_edits(BUILD, original):
        allowed.append((va - pr.IMAGE_BASE, va - pr.IMAGE_BASE + len(new)))
    allowed += import_name_ranges(original, audio, debug, native, view, net)
    return allowed


def jump_target(data: bytes, va: int) -> int:
    offset = va - pr.IMAGE_BASE
    if data[offset] != 0xE9:
        return -1
    return va + 5 + struct.unpack_from("<i", data, offset + 1)[0]


def check_variant(original: bytes, patched: bytes, name: str, audio: bool, debug: bool,
                  native: bool = False, view: bool = False, net: bool = False) -> None:
    ranges = changed_ranges(original, patched)
    allowed = allowed_ranges(original, audio, debug, native, view, net)
    permitted = {offset for start, end in allowed for offset in range(start, end)}
    stray = [r for r in ranges if any(offset not in permitted for offset in range(*r))]
    check(len(original) == len(patched), f"{name}: size unchanged")
    check(not stray, f"{name}: only intended bytes changed", ", ".join(f"0x{a:x}-0x{b:x}" for a, b in stray))

    text = next(s for s in pr.pe_sections(patched) if s["name"] == ".text")
    text_end = pr.IMAGE_BASE + int(text["rva"]) + int(text["virtual_size"])
    caves = [(va, len(new)) for va, _, new, what in pr.resolution_edits(BUILD, original) if what.endswith("cave")]
    check(all(va + size <= text_end for va, size in caves), f"{name}: caves inside .text VirtualSize",
          f".text ends at 0x{text_end:x}")
    check(int(text["virtual_size"]) <= int(text["raw_size"]), f"{name}: VirtualSize within raw data")

    _, targets = pr.build_resolution_cave(BUILD)
    check(jump_target(patched, BUILD.at(pr.PATCH_SITE_VA)) == targets["cycle"], f"{name}: resolution hook targets cave")
    check(jump_target(patched, BUILD.at(pr.LABEL_PATCH_SITE_VA)) == targets["label"], f"{name}: label hook targets helper")
    check(jump_target(patched, BUILD.at(pr.INITIAL_LABEL_SITE_VA)) == targets["initial_label"],
          f"{name}: initial label hook targets cave")
    for va, _, expected, description in pr.resolution_edits(BUILD, original):
        offset = va - pr.IMAGE_BASE
        check(patched[offset:offset + len(expected)] == expected, f"{name}: 0x{va:08x} {description}")
    check(jump_target(patched, BUILD.at(pr.PANEL_DRAW_SITE_VA)) == BUILD.at(pr.PANEL_CAVE_VA), f"{name}: panel hook targets cave")
    # The hook replaces whole instructions; the code after it is untouched.
    panel_end = BUILD.at(pr.PANEL_DRAW_SITE_VA) + len(pr.EXPECTED_PANEL_DRAW_SITE)
    check(panel_end == BUILD.at(pr.PANEL_DRAW_CONTINUE_VA), f"{name}: panel hook ends at its return address")
    for va in (panel_end, BUILD.at(pr.CONTINUE_VA)):
        offset = va - pr.IMAGE_BASE
        check(patched[offset:offset + 16] == original[offset:offset + 16],
              f"{name}: return address 0x{va:x} keeps the original code")

    check_imports(patched, name, audio, debug, native, view, net)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--source", type=Path, default=pr.DEFAULT_SOURCE, help="Unmodified AN.exe (GOG), or the Gold Edition's DvGeUpd303.exe / dvge.exe 3.03")
    args = parser.parse_args()
    source = args.source.resolve()
    if not source.is_file():
        print(f"AN.exe not found: {source}", file=sys.stderr)
        return 2
    source_digest = hashlib.sha256(source.read_bytes()).hexdigest()
    original = source.read_bytes()
    original = pr.embedded_executable(original) or original
    global BUILD
    try:
        BUILD = pr.identify(original)
    except pr.PatchError as error:
        check(False, "source is a supported build", str(error))
        return failures
    print(f"Build: {BUILD.name}")

    stored = json.loads((TOOLS.parent / "common/edits.json").read_text())["builds"]
    check(make_edits.edits(original) in stored, "common/edits.json is up to date (tools/make_edits.py)")

    with tempfile.TemporaryDirectory(prefix="an-selftest-") as temp:
        work = Path(temp)
        variants = [
            ("resolution", "patch_resolution.py", [], False, False),
            ("widescreen", "patch_widescreen.py", [], False, False),
            ("widescreen --audio", "patch_widescreen.py", ["--audio"], True, False),
            ("widescreen --debug", "patch_widescreen.py", ["--debug"], False, True),
            ("widescreen --debug --audio", "patch_widescreen.py", ["--debug", "--audio"], True, True),
            ("widescreen --native --audio", "patch_widescreen.py", ["--native", "--audio"], True, False),
            ("widescreen --view --audio", "patch_widescreen.py", ["--view", "--audio"], True, False),
            ("widescreen --view --debug --audio", "patch_widescreen.py", ["--view", "--debug", "--audio"], True, True),
            ("widescreen --net", "patch_widescreen.py", ["--net"], False, False),
            ("widescreen --view --net --debug --audio", "patch_widescreen.py",
             ["--view", "--net", "--debug", "--audio"], True, True),
            ("native", "patch_native.py", [], False, False),
            ("native --audio", "patch_native.py", ["--audio"], True, False),
            ("native --debug --audio", "patch_native.py", ["--debug", "--audio"], True, True),
        ]
        scripts = ["patch_resolution.py", "patch_widescreen.py", "patch_native.py"]
        if BUILD is not pr.GOG:  # the reimplemented functions are GOG only
            scripts.remove("patch_native.py")
        for name, script, extra, audio, debug in variants:
            if script not in scripts or (BUILD is not pr.GOG and "--native" in extra):
                continue
            first = work / f"{name.replace(' ', '_')}-1.exe"
            second = work / "nested" / "missing" / f"{name.replace(' ', '_')}-2.exe"
            result_a = run(script, "--source", str(source), "--output", str(first), *extra)
            result_b = run(script, "--source", str(source), "--output", str(second), *extra)
            check(result_a.returncode == 0, f"{name}: generator succeeds", result_a.stderr.strip())
            check(result_b.returncode == 0, f"{name}: creates missing output directories", result_b.stderr.strip())
            if result_a.returncode or result_b.returncode:
                continue
            patched = first.read_bytes()
            check(patched == second.read_bytes(), f"{name}: deterministic output")
            if script == "patch_native.py":
                check_native_variant(original, patched, name, audio, debug)
            else:
                check_variant(original, patched, name, audio, debug, "--native" in extra,
                              "--view" in extra, "--net" in extra)

        # Error handling.
        wrong = work / "wrong.exe"
        wrong.write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
        for script in scripts:
            result = run(script, "--source", str(wrong), "--output", str(work / "out.exe"))
            check(result.returncode != 0 and "unexpected input SHA-256" in result.stderr
                  and "Traceback" not in result.stderr, f"{script}: wrong input hash refused")
            result = run(script, "--source", str(work / "missing.exe"), "--output", str(work / "out.exe"))
            check(result.returncode != 0 and "not found" in result.stderr and "Traceback" not in result.stderr,
                  f"{script}: missing source reported")
            copy = work / "copy.exe"
            shutil.copyfile(source, copy)
            result = run(script, "--source", str(copy), "--output", str(copy))
            check(result.returncode != 0 and copy.read_bytes() == source.read_bytes(),
                  f"{script}: output == source refused, input untouched")
        check(not (work / "out.exe").exists(), "no output written for refused inputs")

    check(hashlib.sha256(source.read_bytes()).hexdigest() == source_digest, "original executable unchanged")
    print(f"{failures} failure(s)")
    return failures


if __name__ == "__main__":
    raise SystemExit(main())
