#!/bin/sh
# Builds oggmm.dll (OGG Redbook proxy). Toolchain: see tools/dll_toolchain.sh.
set -eu

output="${1:-patches/oggmm.dll}"
case "$output" in /*) ;; *) output="$PWD/$output" ;; esac
repo="$(cd "$(dirname "$0")/.." && pwd)"
. "$repo/tools/dll_toolchain.sh"
cd "$repo"
trace_flags=""
if [ "${AN_OGGMM_TRACE:-0}" = "1" ]; then
  trace_flags="-DAN_OGGMM_TRACE"
fi
mkdir -p "$(dirname "$output")"

build_dll "$output" audio/oggmm.def "$trace_flags" audio/oggmm.c -- kernel32 user32 winmm

if command -v file >/dev/null 2>&1; then file "$output"; else echo "built $output"; fi
