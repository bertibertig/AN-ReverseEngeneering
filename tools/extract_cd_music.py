#!/usr/bin/env python3
"""Write the audio tracks of a CD image (CUE + IMG/BIN) as TrackNN.wav.

For the Gold Edition, whose music is on the CD:

    python3 tools/extract_cd_music.py CD01.cue "<game>/Bin/music"

oggmm.dll plays TrackNN.ogg or, if that is missing, TrackNN.wav.
"""

from __future__ import annotations

import argparse
import re
import struct
from pathlib import Path

SECTOR = 2352


def read_cue(cue: Path) -> tuple[Path, list[tuple[int, str, int]]]:
    image, tracks, number, kind = None, [], 0, ""
    for line in cue.read_text(errors="replace").splitlines():
        if match := re.match(r'\s*FILE\s+"(.+)"', line):
            if image is not None:
                raise SystemExit("error: CUE sheets with several files are not supported")
            image = cue.parent / match[1]
        elif match := re.match(r"\s*TRACK\s+(\d+)\s+(\S+)", line):
            number, kind = int(match[1]), match[2]
        elif match := re.match(r"\s*INDEX\s+0*1\s+(\d+):(\d+):(\d+)", line):
            minutes, seconds, frames = map(int, match.groups())
            tracks.append((number, kind, (minutes * 60 + seconds) * 75 + frames))
    if image is None or not image.is_file():
        raise SystemExit(f"error: image of {cue} not found")
    return image, tracks


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("cue", type=Path)
    parser.add_argument("output", type=Path, help="folder for TrackNN.wav")
    args = parser.parse_args()
    if not args.cue.is_file():
        raise SystemExit(f"error: not found: {args.cue}")
    image, tracks = read_cue(args.cue)
    total = image.stat().st_size // SECTOR
    args.output.mkdir(parents=True, exist_ok=True)
    with image.open("rb") as source:
        for index, (number, kind, start) in enumerate(tracks):
            if kind != "AUDIO":
                continue
            end = tracks[index + 1][2] if index + 1 < len(tracks) else total
            size = (min(end, total) - start) * SECTOR
            if size <= 0:
                continue
            path = args.output / f"Track{number:02d}.wav"
            with path.open("wb") as target:
                target.write(b"RIFF" + struct.pack("<I", 36 + size) + b"WAVEfmt "
                             + struct.pack("<IHHIIHH", 16, 1, 2, 44100, 176400, 4, 16)
                             + b"data" + struct.pack("<I", size))
                source.seek(start * SECTOR)
                left = size
                while left:
                    block = source.read(min(left, 1 << 20))
                    if not block:
                        break
                    target.write(block)
                    left -= len(block)
            print(f"{path} ({size // 176400} s)")


if __name__ == "__main__":
    main()
