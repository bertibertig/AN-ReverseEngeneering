#!/bin/sh
# Builds anrip.exe (CD image audio tracks -> TrackNN.wav), a console program
# without C runtime for Windows XP and later. Toolchain: see
# tools/dll_toolchain.sh.
set -eu

output="${1:-patches/anrip.exe}"
case "$output" in /*) ;; *) output="$PWD/$output" ;; esac
repo="$(cd "$(dirname "$0")/.." && pwd)"
. "$repo/tools/dll_toolchain.sh"
cd "$repo"
mkdir -p "$(dirname "$output")"

build_exe "$output" "-O2 -fno-builtin" audio/anrip.c -- kernel32 user32 shell32

if command -v file >/dev/null 2>&1; then file "$output"; else echo "built $output"; fi
