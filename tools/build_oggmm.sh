#!/bin/sh
set -eu

output="${1:-patches/oggmm.dll}"
gcc_include="$(gcc -print-file-name=include)"
trace_flags=""
if [ "${AN_OGGMM_TRACE:-0}" = "1" ]; then
  trace_flags="-DAN_OGGMM_TRACE"
fi
mkdir -p "$(dirname "$output")"

clang $trace_flags --target=i686-windows-gnu -shared \
  -o "$output" \
  audio/oggmm.c audio/oggmm.def \
  -I/usr/include/wine/windows \
  -isystem /usr/include \
  -isystem "$gcc_include" \
  -L/usr/lib/wine/i386-windows \
  -fuse-ld=lld \
  -Wall -Wextra -Wno-unused-parameter \
  -nostdlib \
  -Wl,--major-os-version,5,--minor-os-version,1 \
  -Wl,--major-subsystem-version,5,--minor-subsystem-version,1 \
  /usr/lib/wine/i386-windows/libwinecrt0.a \
  /usr/lib/wine/i386-windows/libkernel32.a \
  /usr/lib/wine/i386-windows/libuser32.a \
  /usr/lib/wine/i386-windows/libwinmm.a

file "$output"
