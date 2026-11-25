#!/bin/sh
set -eu

output="${1:-patches/oggmm.dll}"
case "$output" in /*) ;; *) output="$PWD/$output" ;; esac
repo="$(cd "$(dirname "$0")/.." && pwd)"
. "$repo/tools/wine_paths.sh"
cd "$repo"
trace_flags=""
if [ "${AN_OGGMM_TRACE:-0}" = "1" ]; then
  trace_flags="-DAN_OGGMM_TRACE"
fi
mkdir -p "$(dirname "$output")"

clang $trace_flags --target=i686-windows-gnu -shared \
  -o "$output" \
  audio/oggmm.c audio/oggmm.def \
  -I"$wine_include" \
  -isystem /usr/include \
  -isystem "$compiler_include" \
  -L"$wine_libdir" \
  -fuse-ld=lld \
  -Wall -Wextra -Wno-unused-parameter \
  -nostdlib \
  -Wl,--major-os-version,5,--minor-os-version,1 \
  -Wl,--major-subsystem-version,5,--minor-subsystem-version,1 \
  "$wine_libdir"/libwinecrt0.a \
  "$wine_libdir"/libkernel32.a \
  "$wine_libdir"/libuser32.a \
  "$wine_libdir"/libwinmm.a

if command -v file >/dev/null 2>&1; then file "$output"; else echo "built $output"; fi
