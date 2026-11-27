#!/bin/sh
# Tests anrip.exe under Wine with generated CD images (no game files):
# one image (compared with tools/extract_cd_music.py), one file per track
# with MOTOROLA and WAVE, CloneCD, a path with umlauts, and error cases.
#   sh tools/test_anrip.sh
set -eu

repo="$(cd "$(dirname "$0")/.." && pwd)"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
export WINEPREFIX="$work/prefix" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml="
sh "$repo/tools/build_anrip.sh" "$work/anrip.exe" >/dev/null
wineboot -i >/dev/null 2>&1 || true

python3 -I - "$work" <<'EOF'
import os, struct, sys
from pathlib import Path
work = Path(sys.argv[1])
SECTOR = 2352
def data(seed, sectors):
    return bytes((seed * 7 + i * 13 + (i >> 9)) & 255 for i in range(sectors * SECTOR))
def msf(sector):
    return f"{sector // 4500:02d}:{sector // 75 % 60:02d}:{sector % 75:02d}"
# One image: data track, audio 2 (with pregap of 3), audio 3.
one = work / "one"; one.mkdir()
tracks = [data(1, 40), data(2, 30), data(3, 25)]
(one / "CD01.img").write_bytes(b"".join(tracks))
(one / "CD01.cue").write_text(
    'FILE "CD01.img" BINARY\r\n  TRACK 01 MODE1/2352\r\n    INDEX 01 00:00:00\r\n'
    f'  TRACK 02 AUDIO\r\n    INDEX 00 {msf(37)}\r\n    INDEX 01 {msf(40)}\r\n'
    f'  TRACK 03 AUDIO\r\n    INDEX 01 {msf(70)}\r\n')
# One file per track: MOTOROLA and WAVE, in a folder with umlauts.
many = work / "Die Völker"; many.mkdir()
(many / "Track 01.bin").write_bytes(data(4, 10))
(many / "Track 02.bin").write_bytes(data(5, 12)[::-1])
wav = data(6, 8)
(many / "Track 03.wav").write_bytes(b"RIFF" + struct.pack("<I", 36 + len(wav)) + b"WAVEfmt " +
    struct.pack("<IHHIIHH", 16, 1, 2, 44100, 176400, 4, 16) + b"data" + struct.pack("<I", len(wav)) + wav)
(many / "Völker.cue").write_bytes(
    ('FILE "Track 01.bin" BINARY\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n'
     'FILE "Track 02.bin" MOTOROLA\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n'
     'FILE "Track 03.wav" WAVE\n  TRACK 03 AUDIO\n    INDEX 01 00:00:00\n').encode("cp1252"))
# CloneCD.
ccd = work / "ccd"; ccd.mkdir()
(ccd / "Gold.img").write_bytes(data(7, 20) + data(8, 15))
(ccd / "Gold.ccd").write_text("[CloneCD]\r\nVersion=3\r\n[TRACK 1]\r\nMODE=1\r\nINDEX 1=0\r\n"
                              "[TRACK 2]\r\nMODE=0\r\nINDEX 0=18\r\nINDEX 1=20\r\n")
(work / "bad.cue").write_text('FILE "missing.img" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n')
(work / "data.cue").write_text('FILE "CD01.img" BINARY\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n')
EOF

failures=0
check() {
  if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; failures=$((failures + 1)); fi
}
# Exit status of anrip itself, output without CR.
rip() { wine "$work/anrip.exe" "$@" >"$work/raw" 2>/dev/null && rc=0 || rc=$?; tr -d '\r' <"$work/raw"; return "$rc"; }

rip "$work/one/CD01.cue" "$work/out-one" >"$work/log" && status=0 || status=$?
check "$status" "one image: exit 0"
python3 -I "$repo/tools/extract_cd_music.py" "$work/one/CD01.cue" "$work/ref-one" >/dev/null
for n in 02 03; do
  if cmp -s "$work/out-one/Track$n.wav" "$work/ref-one/Track$n.wav"; then status=0; else status=1; fi
  check "$status" "one image: Track$n.wav equals extract_cd_music.py"
done
if [ -e "$work/out-one/Track01.wav" ]; then status=1; else status=0; fi
check "$status" "one image: no data track"

rip "$work/Die Völker/Völker.cue" "$work/Die Völker/music" >"$work/log" && status=0 || status=$?
check "$status" "one file per track, umlauts: exit 0"
python3 -I - "$work" <<'EOF' && status=0 || status=$?
import sys
from pathlib import Path
work = Path(sys.argv[1]) / "Die Völker"
two = (work / "music/Track02.wav").read_bytes()
raw = (work / "Track 02.bin").read_bytes()
swapped = bytes(b for i in range(0, len(raw), 2) for b in (raw[i + 1], raw[i]))
ok = two[:4] == b"RIFF" and two[44:] == swapped and len(two) == 44 + len(raw)
ok = ok and (work / "music/Track03.wav").read_bytes() == (work / "Track 03.wav").read_bytes()
ok = ok and not (work / "music/Track01.wav").exists()
sys.exit(0 if ok else 1)
EOF
check "$status" "MOTOROLA swapped, WAVE copied"

rip "$work/ccd/Gold.ccd" "$work/out-ccd" >"$work/log" && status=0 || status=$?
check "$status" "CloneCD: exit 0"
python3 -I -c '
import sys; from pathlib import Path
w = Path(sys.argv[1]); t = (w / "out-ccd/Track02.wav").read_bytes()
sys.exit(0 if t[44:] == (w / "ccd/Gold.img").read_bytes()[20 * 2352:] else 1)' "$work" && status=0 || status=$?
check "$status" "CloneCD: Track02.wav from sector 20"

rip "$work/bad.cue" "$work/out-bad" >"$work/log" && status=0 || status=$?
if [ "$status" = 1 ] && grep -q "image not found" "$work/log"; then status=0; else status=1; fi
check "$status" "missing image: error"
rip "$work/data.cue" "$work/out-data" >"$work/log" && status=0 || status=$?
if [ "$status" = 1 ]; then status=0; else status=1; fi
check "$status" "no audio tracks: error"
rip >"$work/log" && status=0 || status=$?
if [ "$status" = 2 ] && grep -q Usage "$work/log"; then status=0; else status=1; fi
check "$status" "usage"

echo "$failures failure(s)"
[ "$failures" = 0 ]
