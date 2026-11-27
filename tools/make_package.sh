#!/bin/sh
# Builds the patch packages for players (no game file inside):
#   dist/alien-nations-patch-windows.zip   patch.ps1, patch-xp.js, rip-music.cmd,
#                                          flexbox-music.cmd, anrip.exe,
#                                          edits.json, dll/
#   dist/alien-nations-patch-linux.tar.gz  patch.sh, tools/, common/, gold/, dll/
# Both contain a VERSION file (AN_VERSION, else git describe).
# The DLLs are built with mingw-w64 unless AN_DLL_TOOLCHAIN says otherwise.
set -eu

repo="$(cd "$(dirname "$0")/.." && pwd)"
cd "$repo"
export AN_DLL_TOOLCHAIN="${AN_DLL_TOOLCHAIN:-mingw}"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/dll" dist
for name in oggmm anvid annet antrace winmm; do
  sh "tools/build_$name.sh" "$work/dll/$name.dll" >/dev/null
done
sh tools/build_anrip.sh "$work/anrip.exe" >/dev/null

win="$work/alien-nations-patch-windows"
mkdir -p "$win"
cp -R "$work/dll" windows/patch.ps1 windows/patch.cmd windows/patch-xp.js windows/patch-xp.cmd \
  windows/rip-music.cmd windows/flexbox-music.cmd "$work/anrip.exe" common/edits.json "$win/"

lin="$work/alien-nations-patch-linux"
mkdir -p "$lin/tools" "$lin/common"
cp -R "$work/dll" linux/patch.sh linux/alien-nations "$lin/"
cp tools/patch_resolution.py tools/patch_widescreen.py tools/extract_cd_music.py \
  tools/make_gold_package.sh "$lin/tools/"
# Gold without CD: tools/make_gold_package.sh builds the install package from
# your own Flexbox and Gold CD images (with dll/winmm.dll).
cp -R gold "$lin/gold"
cp common/addresses.h "$lin/common/"

# VERSION in both packages: AN_VERSION (set by the release workflow), else git.
version="${AN_VERSION:-$(git describe --tags --always --dirty 2>/dev/null || echo unknown)}"
printf '%s\n' "$version" >"$win/VERSION"
printf '%s\n' "$version" >"$lin/VERSION"

rm -f dist/alien-nations-patch-windows.zip dist/alien-nations-patch-linux.tar.gz
python3 -c 'import shutil,sys; shutil.make_archive(sys.argv[1], "zip", sys.argv[2], sys.argv[3])' \
  dist/alien-nations-patch-windows "$work" alien-nations-patch-windows
tar -C "$work" -czf dist/alien-nations-patch-linux.tar.gz alien-nations-patch-linux
ls -l dist
