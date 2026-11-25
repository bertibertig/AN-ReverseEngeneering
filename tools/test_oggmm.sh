#!/bin/sh
# Build oggmm.dll plus its test harness and run the harness under Wine.
#
# Needs a local game install (default: "Alien Nations/Bin") for the Vorbis
# DLLs and music/TrackNN.ogg, and a working Wine audio output.
#
#   sh tools/test_oggmm.sh [path/to/Alien Nations/Bin]
set -eu

bin_dir="${1:-Alien Nations/Bin}"
if [ ! -d "$bin_dir/music" ]; then
  echo "game Bin directory with music/ not found: $bin_dir" >&2
  exit 2
fi
bin_dir="$(cd "$bin_dir" && pwd)"

run_dir="$(mktemp -d "${TMPDIR:-/tmp}/oggmm-test.XXXXXX")"
trap 'rm -rf "$run_dir"' EXIT

AN_OGGMM_TRACE="${AN_OGGMM_TRACE:-1}" sh tools/build_oggmm.sh "$run_dir/oggmm.dll" >/dev/null

gcc_include="$(gcc -print-file-name=include)"
clang --target=i686-windows-gnu -mwindows \
  -o "$run_dir/test_oggmm.exe" \
  audio/test_oggmm.c \
  -I/usr/include/wine/windows \
  -isystem /usr/include \
  -isystem "$gcc_include" \
  -fuse-ld=lld \
  -Wall -Wextra \
  -nostdlib \
  -Wl,--entry,_test_entry@4 \
  /usr/lib/wine/i386-windows/libwinecrt0.a \
  /usr/lib/wine/i386-windows/libkernel32.a \
  /usr/lib/wine/i386-windows/libuser32.a

for dll in libogg-0.dll libvorbis-0.dll libvorbisfile-3.dll; do
  ln -s "$bin_dir/$dll" "$run_dir/$dll"
done
ln -s "$bin_dir/music" "$run_dir/music"

status=0
(cd "$run_dir" && WINEDEBUG="${WINEDEBUG:--all}" wine test_oggmm.exe) || status=$?
if [ -f "$run_dir/AN-oggmm.log" ] && [ "${AN_OGGMM_SHOW_LOG:-0}" = "1" ]; then
  cat "$run_dir/AN-oggmm.log"
fi
echo "harness exit status: $status"
exit "$status"
