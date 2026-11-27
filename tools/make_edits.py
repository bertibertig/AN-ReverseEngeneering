#!/usr/bin/env python3
"""Write common/edits.json: the changes of patch_widescreen.py as plain bytes.

windows/patch.ps1 applies them, so that Windows needs no Python. The file
holds new bytes only (file offset and value); the executables they belong to
are identified by SHA-256.

    python3 tools/make_edits.py --gold DvGeUpd303.exe --flexbox FLEXBOX/bin/dvge.exe
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path

import patch_resolution as pr
import patch_widescreen as pw

ROOT = Path(__file__).resolve().parent.parent
IMPORTS = {
    "audio": (pw.AUDIO_IMPORT_NAME, pw.AUDIO_PROXY_NAME),
    "debug": (pw.TRACE_IMPORT_NAME, pw.TRACE_PROXY_NAME),
    "view": (pw.VIEW_IMPORT_NAME, pw.VIEW_PROXY_NAME),
    "net": (pw.NET_IMPORT_NAME, pw.NET_PROXY_NAME),
}


def differences(old: bytes, new: bytes) -> list[list]:
    result, index = [], 0
    while index < len(old):
        if old[index] == new[index]:
            index += 1
            continue
        end = index
        while end < len(old) and old[end : end + 4] != new[end : end + 4]:
            end += 1
        result.append([index, bytes(new[index:end]).hex()])
        index = end
    return result


def edits(original: bytes) -> dict:
    build = pr.identify(original)
    data = bytearray(original)
    pr.apply_resolution_patch(data)
    result = {
        "name": build.name,
        "executable": build.executable,
        "sha256": build.sha256,
        "size": len(original),
        "base": differences(original, data),
    }
    for feature, (old, new) in IMPORTS.items():
        renamed = bytearray(original)
        pr.replace_import_dll(renamed, old, new)
        result[feature] = differences(original, renamed)
    return result


def document(sources: list[Path]) -> str:
    builds = []
    for source in sources:
        data = source.read_bytes()
        builds.append(edits(pr.embedded_executable(data) or data))
    return json.dumps({"updater": {"offset": pr.UPDATER_OFFSET, "size": pr.UPDATER_SIZE}, "builds": builds},
                      indent=1) + "\n"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--gog", type=Path, default=ROOT / pr.DEFAULT_SOURCE)
    parser.add_argument("--gold", type=Path, required=True, help="DvGeUpd303.exe or dvge.exe 3.03")
    parser.add_argument("--flexbox", type=Path, required=True, help="dvge.exe of the Flexbox release")
    parser.add_argument("--output", type=Path, default=ROOT / "common/edits.json")
    args = parser.parse_args()
    args.output.write_text(document([args.gog, args.gold, args.flexbox]))
    print(f"Wrote {args.output}")


if __name__ == "__main__":
    main()
