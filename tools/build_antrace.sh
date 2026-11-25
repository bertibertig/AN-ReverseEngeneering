#!/bin/sh
set -eu

output="${1:-patches/antrace.dll}"
gcc_include="$(gcc -print-file-name=include)"
mkdir -p "$(dirname "$output")"

clang --target=i686-windows-gnu -shared \
  -o "$output" \
  debug/antrace.c debug/antrace.def \
  -I/usr/include/wine/windows \
  -isystem /usr/include \
  -isystem "$gcc_include" \
  -L/usr/lib/wine/i386-windows \
  -fuse-ld=lld \
  -nostdlib \
  -Wl,--major-os-version,5,--minor-os-version,1 \
  -Wl,--major-subsystem-version,5,--minor-subsystem-version,1 \
  /usr/lib/wine/i386-windows/libwinecrt0.a \
  /usr/lib/wine/i386-windows/libkernel32.a

file "$output"
