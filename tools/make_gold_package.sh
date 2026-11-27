#!/bin/sh
# Builds a local install package of Die Völker - Gold Edition that runs
# without a CD, from your own discs:
#
#   sh tools/make_gold_package.sh --flexbox FLEXBOX.cue --music GOLD.cue \
#        --vorbis "Alien Nations/Bin" [--out dist/die-voelker-gold]
#
#   --flexbox CUE  image of the Flexbox CD (JoWooD 2003, setup.msi; its
#                  dvge.exe of March 2001 has no copy protection). The game
#                  files come from an administrative install of its MSI
#                  (Wine), the videos from the CD's GAME\DATA.
#   --music CUE    image of the Gold Edition CD with the audio tracks 2-11
#                  (the Flexbox CD has none); encoded to bin\music\TrackNN.ogg.
#   --vorbis DIR   folder with libogg-0.dll, libvorbis-0.dll and
#                  libvorbisfile-3.dll (the GOG Bin folder has them).
#   --out DIR      package folder (default dist/die-voelker-gold), also
#                  packed as DIR.tar.gz and DIR.zip.
#
# dvge.exe stays unchanged. winmm.dll (tools/build_winmm.sh) next to it plays
# the OGG files when the game asks for CD audio. The package contains
# copyrighted game files: it is for your own use and stays out of Git (dist/).
#
# Needs: python3, wine (msiexec), 7z, ffmpeg with libvorbis, and a DLL
# toolchain unless dll/winmm.dll is there (release package); optional:
# wrestool + icotool (menu icon), zip.
set -eu

repo="$(cd "$(dirname "$0")/.." && pwd)"
flexbox=""; music=""; vorbis=""; out="$repo/dist/die-voelker-gold"
while [ $# -gt 0 ]; do
  case "$1" in
    --flexbox|--music|--vorbis|--out)
      [ $# -gt 1 ] || { echo "$1 needs a value" >&2; exit 2; }
      case "$1" in
        --flexbox) flexbox="$2" ;; --music) music="$2" ;;
        --vorbis) vorbis="$2" ;; --out) out="$2" ;;
      esac
      shift ;;
    -h|--help) sed -n '2,27p' "$0"; exit 0 ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
  esac
  shift
done
die() { printf 'error: %s\n' "$*" >&2; exit 1; }
[ -f "$flexbox" ] || die "--flexbox: CUE of the Flexbox CD required"
[ -f "$music" ] || die "--music: CUE of the Gold CD (audio tracks) required"
for dll in libogg-0.dll libvorbis-0.dll libvorbisfile-3.dll; do
  [ -f "$vorbis/$dll" ] || die "--vorbis: $dll not found in '$vorbis'"
done
for tool in python3 wine wineserver 7z ffmpeg; do
  command -v "$tool" >/dev/null 2>&1 || die "$tool not found"
done
ffmpeg -hide_banner -encoders 2>/dev/null | grep -q libvorbis || die "ffmpeg has no libvorbis encoder"
case "$out" in /*) ;; *) out="$PWD/$out" ;; esac

work="$(mktemp -d "${TMPDIR:-/tmp}/dvg-package.XXXXXX")"
trap 'wineserver -k >/dev/null 2>&1 || true; rm -rf "$work"' EXIT
export WINEPREFIX="$work/prefix" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winemenubuilder.exe=d"
export WINEARCH=win64

echo "Reading the Flexbox CD ..."
# Data track (MODE1/2352 or MODE1/2048) -> ISO -> files.
python3 -I - "$flexbox" "$work/flexbox.iso" <<'EOF'
import re, sys
from pathlib import Path
cue = Path(sys.argv[1])
text = cue.read_text(errors="replace")
image = cue.parent / re.search(r'FILE\s+"([^"]+)"', text)[1]
mode = re.search(r"TRACK\s+0*1\s+(MODE1/2352|MODE1/2048)", text)
if not mode:
    sys.exit(f"{cue}: track 1 is not a MODE1 data track")
size = 2352 if mode[1].endswith("2352") else 2048
with open(image, "rb") as source, open(sys.argv[2], "wb") as target:
    while True:
        sector = source.read(size)
        if len(sector) < size:
            break
        target.write(sector[16:2064] if size == 2352 else sector)
EOF
7z x -y -o"$work/cd" "$work/flexbox.iso" setup/setup.msi game >/dev/null
rm -f "$work/flexbox.iso"
[ -f "$work/cd/setup/setup.msi" ] || die "no setup/setup.msi on that CD (not the Flexbox release?)"

echo "Unpacking setup.msi (Wine) ..."
wineboot -i >/dev/null 2>&1 || true
target="Z:$(printf '%s' "$work/msi" | tr '/' '\\')"
(cd "$work/cd/setup" && wine msiexec /a setup.msi /qn "TARGETDIR=$target" >/dev/null 2>&1) ||
  die "msiexec /a failed"
installed="$(find "$work/msi" -type f -ipath '*/bin/dvge.exe' | head -n 1)"
[ -n "$installed" ] || die "setup.msi contained no bin/dvge.exe"
root="$(dirname "$(dirname "$installed")")"

rm -rf "$out"
mkdir -p "$out"
cp -r "$root" "$out/game"
game="$out/game"
data="$(find "$game" -mindepth 1 -maxdepth 1 -type d -iname data)"
bin="$(find "$game" -mindepth 1 -maxdepth 1 -type d -iname bin)"
[ -n "$data" ] && [ -n "$bin" ] || die "unexpected layout in setup.msi"
mkdir -p "$game/savegames"
# The videos are only on the CD (CDSearchPath); copy them next to the data.
for video in "$work"/cd/game/data/*; do
  [ -f "$video" ] || continue
  case "$video" in
    *.avi|*.AVI) cp "$video" "$data/$(basename "$video" | tr 'A-Z' 'a-z')" ;;
  esac
done
ls "$data"/intro.avi >/dev/null 2>&1 || die "no intro video in GAME/DATA of the Flexbox CD"
# Release name and checksum of the executable, for the record.
exe_sha="$(sha256sum "$bin/dvge.exe" | cut -d' ' -f1)"

echo "Encoding the music of the Gold CD ..."
python3 "$repo/tools/extract_cd_music.py" "$music" "$work/wav" >/dev/null
mkdir -p "$bin/music"
count=0
for wav in "$work"/wav/Track*.wav; do
  [ -f "$wav" ] || continue
  ffmpeg -v error -y -i "$wav" -c:a libvorbis -q:a 6 "$bin/music/$(basename "$wav" .wav).ogg"
  count=$((count + 1))
done
[ "$count" -gt 0 ] || die "no audio tracks on the Gold CD image"

# The proxy DLLs: prebuilt in a release package (dll/), else built here.
# winmm.dll gives the unchanged dvge.exe its music; the patched one imports
# oggmm.dll instead and uses the other DLLs for its features.
for name in winmm oggmm anvid annet antrace; do
  if [ -f "$repo/dll/$name.dll" ]; then
    cp "$repo/dll/$name.dll" "$bin/$name.dll"
  else
    echo "Building $name.dll ..."
    sh "$repo/tools/build_$name.sh" "$bin/$name.dll" >/dev/null
  fi
done
echo "Patching dvge.exe (widescreen, UI scale and zoom, TCP multiplayer, music) ..."
python3 "$repo/tools/patch_widescreen.py" --view --net --audio \
  --source "$bin/dvge.exe" --output "$bin/dvge-patched.exe" >/dev/null ||
  die "cannot patch this dvge.exe (not the Flexbox release?)"
python3 "$repo/tools/patch_widescreen.py" --view --net --audio --debug \
  --source "$bin/dvge.exe" --output "$bin/dvge-patched-debug.exe" >/dev/null
for dll in libogg-0.dll libvorbis-0.dll libvorbisfile-3.dll; do
  cp "$vorbis/$dll" "$bin/$dll"
done

for file in install.sh install.ps1 install.cmd die-voelker-gold; do
  cp "$repo/gold/$file" "$out/$file"
done
chmod 755 "$out/install.sh" "$out/die-voelker-gold"
cp "$repo/gold/README.txt" "$out/README.txt"
if command -v wrestool >/dev/null 2>&1 && command -v icotool >/dev/null 2>&1; then
  wrestool -x -t 14 "$bin/dvge.exe" -o "$work/dvge.ico" 2>/dev/null &&
    icotool -x -w 48 -o "$out/die-voelker-gold.png" "$work/dvge.ico" 2>/dev/null ||
    icotool -x -i 1 -o "$out/die-voelker-gold.png" "$work/dvge.ico" 2>/dev/null || true
fi
{
  echo "Die Voelker - Gold Edition, Flexbox release (dvge.exe sha256 $exe_sha)"
  echo "Music: $count tracks from the Gold CD as OGG (q6); winmm.dll from $(cat "$repo/VERSION" 2>/dev/null || git -C "$repo" rev-parse --short HEAD 2>/dev/null || echo unknown)"
  echo "Built $(date -u +%Y-%m-%dT%H:%M:%SZ)"
} >"$out/VERSION"
(cd "$out" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum >SHA256SUMS)

parent="$(dirname "$out")"; name="$(basename "$out")"
rm -f "$out.tar.gz" "$out.zip"
tar -C "$parent" -czf "$out.tar.gz" "$name"
if command -v zip >/dev/null 2>&1; then
  (cd "$parent" && zip -qr "$out.zip" "$name")
else
  7z a -tzip "$out.zip" "$out" >/dev/null
fi
echo "Package: $out ($(du -sh "$out" | cut -f1))"
echo "         $out.tar.gz, $out.zip"
