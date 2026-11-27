#!/bin/sh
# Builds the patch packages for players (no game file inside):
#   dist/alien-nations-patch-windows.zip     Windows 7/10/11: patch.cmd/patch.ps1
#   dist/alien-nations-patch-windows-xp.zip  Windows XP: patch-xp.cmd/patch-xp.js
#     both with rip-music.cmd, flexbox-music.cmd, anrip.exe, patch-xp.js
#     (the music scripts use it), edits.json, dll/
#   dist/alien-nations-patch-linux.tar.gz    patch.sh, tools/, common/, gold/, dll/
# All contain a VERSION file (AN_VERSION, else git describe).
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

# Shared by both Windows packages: the DLLs, the music scripts and what they use.
win="$work/alien-nations-patch-windows"
xp="$work/alien-nations-patch-windows-xp"
for dir in "$win" "$xp"; do
  mkdir -p "$dir"
  cp -R "$work/dll" windows/patch-xp.js windows/rip-music.cmd windows/flexbox-music.cmd \
    "$work/anrip.exe" common/edits.json "$dir/"
done
cp windows/patch.ps1 windows/patch.cmd "$win/"
cp windows/patch-xp.cmd "$xp/"

lin="$work/alien-nations-patch-linux"
mkdir -p "$lin/tools" "$lin/common"
cp -R "$work/dll" linux/patch.sh linux/alien-nations "$lin/"
cp tools/patch_resolution.py tools/patch_widescreen.py tools/extract_cd_music.py \
  tools/make_gold_package.sh "$lin/tools/"
# Gold without CD: tools/make_gold_package.sh builds the install package from
# your own Flexbox and Gold CD images (with dll/winmm.dll).
cp -R gold "$lin/gold"
cp common/addresses.h common/addresses_flexbox.h "$lin/common/"

# VERSION in both packages: AN_VERSION (set by the release workflow), else git.
version="${AN_VERSION:-$(git describe --tags --always --dirty 2>/dev/null || echo unknown)}"
for dir in "$win" "$xp" "$lin"; do printf '%s\n' "$version" >"$dir/VERSION"; done

rm -f dist/alien-nations-patch-windows.zip dist/alien-nations-patch-windows-xp.zip \
  dist/alien-nations-patch-linux.tar.gz
for name in alien-nations-patch-windows alien-nations-patch-windows-xp; do
  python3 -c 'import shutil,sys; shutil.make_archive(sys.argv[1], "zip", sys.argv[2], sys.argv[3])' \
    "dist/$name" "$work" "$name"
done
tar -C "$work" -czf dist/alien-nations-patch-linux.tar.gz alien-nations-patch-linux
ls -l dist
