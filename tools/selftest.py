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
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))

import patch_resolution as pr  # noqa: E402
import patch_widescreen as pw  # noqa: E402

failures = 0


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


def import_name_ranges(original: bytes, audio: bool, debug: bool, native: bool) -> list[tuple[int, int]]:
    ranges = []
    for enabled, name in ((audio, b"WINMM.dll\x00"), (debug, b"MSVFW32.dll\x00"), (native, b"comdlg32.dll\x00")):
        if enabled:
            offset = original.index(name)
            ranges.append((offset, offset + len(name)))
    return ranges


def check_imports(patched: bytes, name: str, audio: bool, debug: bool, native: bool) -> None:
    dlls = [d.lower() for d in imported_dlls(patched)]
    check(("oggmm.dll" in dlls) == audio and ("winmm.dll" in dlls) != audio, f"{name}: WinMM import as expected")
    check(("antrace.dll" in dlls) == debug and ("msvfw32.dll" in dlls) != debug, f"{name}: MSVFW32 import as expected")
    check(("anhook.dll" in dlls) == native and ("comdlg32.dll" in dlls) != native,
          f"{name}: comdlg32 import as expected")


def check_native_variant(original: bytes, patched: bytes, name: str, audio: bool, debug: bool) -> None:
    """patch_native.py changes nothing but import DLL names."""
    ranges = changed_ranges(original, patched)
    permitted = {o for start, end in import_name_ranges(original, audio, debug, True) for o in range(start, end)}
    stray = [r for r in ranges if any(offset not in permitted for offset in range(*r))]
    check(len(original) == len(patched), f"{name}: size unchanged")
    check(not stray, f"{name}: only import names changed", ", ".join(f"0x{a:x}-0x{b:x}" for a, b in stray))
    check_imports(patched, name, audio, debug, True)


def allowed_ranges(original: bytes, audio: bool, debug: bool, widescreen: bool,
                   native: bool = False) -> list[tuple[int, int]]:
    text = next(s for s in pr.pe_sections(original) if s["name"] == ".text")
    header = int(text["header"]) + 8
    allowed = [
        (header, header + 4),
        (pr.PATCH_SITE_FILE_OFFSET, pr.PATCH_SITE_FILE_OFFSET + 5),
        (pr.LABEL_PATCH_SITE_FILE_OFFSET, pr.LABEL_PATCH_SITE_FILE_OFFSET + 7),
        (pr.CAVE_FILE_OFFSET, pr.CAVE_FILE_OFFSET + len(pr.build_routine())),
    ]
    allowed += pr.mode_switch_ranges()
    if widescreen:
        allowed += [
            (pw.UI_PATCH_SITE_FILE_OFFSET, pw.UI_PATCH_SITE_FILE_OFFSET + 7),
            (pw.UI_CAVE_FILE_OFFSET, pw.UI_CAVE_FILE_OFFSET + len(pw.build_ui_scaler())),
            (pw.BACKGROUND_PATCH_SITE_FILE_OFFSET,
             pw.BACKGROUND_PATCH_SITE_FILE_OFFSET + len(pw.EXPECTED_BACKGROUND_SITE)),
            (pw.BACKGROUND_CAVE_FILE_OFFSET, pw.BACKGROUND_CAVE_FILE_OFFSET + len(pw.build_background_scaler())),
            (pw.RESOLUTION_APPLY_SITE_FILE_OFFSET, pw.RESOLUTION_APPLY_SITE_FILE_OFFSET + 5),
            (pw.STARTUP_WIDTH_SITE_FILE_OFFSET, pw.STARTUP_WIDTH_SITE_FILE_OFFSET + 6),
            (pw.STARTUP_HEIGHT_SITE_FILE_OFFSET, pw.STARTUP_HEIGHT_SITE_FILE_OFFSET + 6),
            (pw.STARTUP_WIDTH_SITE2_FILE_OFFSET, pw.STARTUP_WIDTH_SITE2_FILE_OFFSET + 6),
            (pw.STARTUP_HEIGHT_SITE2_FILE_OFFSET, pw.STARTUP_HEIGHT_SITE2_FILE_OFFSET + 6),
        ]
    allowed += import_name_ranges(original, audio, debug, native)
    return allowed


def jump_target(data: bytes, va: int) -> int:
    offset = va - pr.IMAGE_BASE
    if data[offset] != 0xE9:
        return -1
    return va + 5 + struct.unpack_from("<i", data, offset + 1)[0]


def check_variant(original: bytes, patched: bytes, name: str, audio: bool, debug: bool, widescreen: bool,
                  native: bool = False) -> None:
    ranges = changed_ranges(original, patched)
    allowed = allowed_ranges(original, audio, debug, widescreen, native)
    permitted = {offset for start, end in allowed for offset in range(start, end)}
    stray = [r for r in ranges if any(offset not in permitted for offset in range(*r))]
    check(len(original) == len(patched), f"{name}: size unchanged")
    check(not stray, f"{name}: only intended bytes changed", ", ".join(f"0x{a:x}-0x{b:x}" for a, b in stray))

    text = next(s for s in pr.pe_sections(patched) if s["name"] == ".text")
    text_end = pr.IMAGE_BASE + int(text["rva"]) + int(text["virtual_size"])
    caves = [(pr.CAVE_VA, len(pr.build_routine()))]
    if widescreen:
        caves += [
            (pw.UI_CAVE_VA, len(pw.build_ui_scaler())),
            (pw.BACKGROUND_CAVE_VA, len(pw.build_background_scaler())),
        ]
    check(all(va + size <= text_end for va, size in caves), f"{name}: caves inside .text VirtualSize",
          f".text ends at 0x{text_end:x}")
    check(int(text["virtual_size"]) <= int(text["raw_size"]), f"{name}: VirtualSize within raw data")

    check(jump_target(patched, pr.PATCH_SITE_VA) == pr.CAVE_VA, f"{name}: resolution hook targets cave")
    check(jump_target(patched, pr.LABEL_PATCH_SITE_VA) == pr.label_helper_va(), f"{name}: label hook targets helper")
    for va, _, new_bytes, description in pr.MODE_SWITCH_SITES:
        expected = bytes.fromhex(new_bytes)
        offset = va - pr.IMAGE_BASE
        check(patched[offset:offset + len(expected)] == expected, f"{name}: mode switch fix ({description})")
    if widescreen:
        check(jump_target(patched, pw.UI_PATCH_SITE_VA) == pw.UI_CAVE_VA, f"{name}: UI hook targets cave")
        check(jump_target(patched, pw.BACKGROUND_PATCH_SITE_VA) == pw.BACKGROUND_CAVE_VA,
              f"{name}: background hook targets cave")
        ui_end = pw.UI_CAVE_VA + len(pw.build_ui_scaler()) - 5
        bg_end = pw.BACKGROUND_CAVE_VA + len(pw.build_background_scaler()) - 5
        check(jump_target(patched, ui_end) == pw.UI_CONTINUE_VA, f"{name}: UI cave returns to original code")
        check(jump_target(patched, bg_end) == pw.BACKGROUND_CONTINUE_VA,
              f"{name}: background cave returns to original code")
        # The code a cave returns to must be the original code: a hook jump
        # longer than the bytes it replaces would clobber it.
        for label, continue_va in (("UI", pw.UI_CONTINUE_VA), ("background", pw.BACKGROUND_CONTINUE_VA)):
            offset = continue_va - pr.IMAGE_BASE
            check(patched[offset:offset + 16] == original[offset:offset + 16],
                  f"{name}: {label} return address 0x{continue_va:x} keeps the original code")

    check_imports(patched, name, audio, debug, native)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--source", type=Path, default=pr.DEFAULT_SOURCE, help="Unmodified AN.exe")
    args = parser.parse_args()
    source = args.source.resolve()
    if not source.is_file():
        print(f"AN.exe not found: {source}", file=sys.stderr)
        return 2
    original = source.read_bytes()
    original_digest = hashlib.sha256(original).hexdigest()
    check(original_digest == pr.ORIGINAL_SHA256, "source is the supported AN.exe build")
    if failures:
        return failures

    with tempfile.TemporaryDirectory(prefix="an-selftest-") as temp:
        work = Path(temp)
        variants = [
            ("resolution", "patch_resolution.py", [], False, False, False),
            ("widescreen", "patch_widescreen.py", [], False, False, True),
            ("widescreen --audio", "patch_widescreen.py", ["--audio"], True, False, True),
            ("widescreen --debug", "patch_widescreen.py", ["--debug"], False, True, True),
            ("widescreen --debug --audio", "patch_widescreen.py", ["--debug", "--audio"], True, True, True),
            ("widescreen --native --audio", "patch_widescreen.py", ["--native", "--audio"], True, False, True),
            ("native", "patch_native.py", [], False, False, False),
            ("native --audio", "patch_native.py", ["--audio"], True, False, False),
            ("native --debug --audio", "patch_native.py", ["--debug", "--audio"], True, True, False),
        ]
        for name, script, extra, audio, debug, widescreen in variants:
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
                check_variant(original, patched, name, audio, debug, widescreen, "--native" in extra)

        # Error handling.
        wrong = work / "wrong.exe"
        wrong.write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
        for script in ("patch_resolution.py", "patch_widescreen.py", "patch_native.py"):
            result = run(script, "--source", str(wrong), "--output", str(work / "out.exe"))
            check(result.returncode != 0 and "unexpected input SHA-256" in result.stderr
                  and "Traceback" not in result.stderr, f"{script}: wrong input hash refused")
            result = run(script, "--source", str(work / "missing.exe"), "--output", str(work / "out.exe"))
            check(result.returncode != 0 and "not found" in result.stderr and "Traceback" not in result.stderr,
                  f"{script}: missing source reported")
            copy = work / "copy.exe"
            shutil.copyfile(source, copy)
            result = run(script, "--source", str(copy), "--output", str(copy))
            check(result.returncode != 0 and copy.read_bytes() == original,
                  f"{script}: output == source refused, input untouched")
        check(not (work / "out.exe").exists(), "no output written for refused inputs")

    check(hashlib.sha256(source.read_bytes()).hexdigest() == original_digest, "original AN.exe unchanged")
    print(f"{failures} failure(s)")
    return failures


if __name__ == "__main__":
    raise SystemExit(main())
