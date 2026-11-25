#!/bin/sh
set -eu

output="${1:-patches/antrace.dll}"
case "$output" in /*) ;; *) output="$PWD/$output" ;; esac
repo="$(cd "$(dirname "$0")/.." && pwd)"
. "$repo/tools/wine_paths.sh"
cd "$repo"
mkdir -p "$(dirname "$output")"

clang --target=i686-windows-gnu -shared \
  -o "$output" \
  debug/antrace.c debug/antrace.def \
  -I"$wine_include" \
  -isystem /usr/include \
  -isystem "$compiler_include" \
  -L"$wine_libdir" \
  -fuse-ld=lld \
  -nostdlib \
  -Wl,--major-os-version,5,--minor-os-version,1 \
  -Wl,--major-subsystem-version,5,--minor-subsystem-version,1 \
  "$wine_libdir"/libwinecrt0.a \
  "$wine_libdir"/libkernel32.a

if command -v file >/dev/null 2>&1; then file "$output"; else echo "built $output"; fi
