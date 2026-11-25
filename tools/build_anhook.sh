#!/bin/sh
# Build native/anhook.dll (incremental reimplementation host, PE32 DLL).
#   sh tools/build_anhook.sh [output.dll]
set -eu

output="${1:-patches/anhook.dll}"
case "$output" in /*) ;; *) output="$PWD/$output" ;; esac
repo="$(cd "$(dirname "$0")/.." && pwd)"
. "$repo/tools/wine_paths.sh"
cd "$repo"
mkdir -p "$(dirname "$output")"

clang --target=i686-windows-gnu -shared -O2 \
  -o "$output" \
  native/anhook.c native/re/map_grid.c native/re/ui_rect.c native/anhook.def \
  -Inative \
  -I"$wine_include" \
  -isystem /usr/include \
  -isystem "$compiler_include" \
  -fuse-ld=lld \
  -Wall -Wextra \
  -nostdlib \
  -Wl,--major-os-version,5,--minor-os-version,1 \
  -Wl,--major-subsystem-version,5,--minor-subsystem-version,1 \
  "$wine_libdir"/libwinecrt0.a \
  "$wine_libdir"/libkernel32.a \
  "$wine_libdir"/libuser32.a

if command -v file >/dev/null 2>&1; then file "$output"; else echo "built $output"; fi
