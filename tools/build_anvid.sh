#!/bin/sh
# Builds anvid.dll (map zoom and UI scale). Toolchain: see tools/dll_toolchain.sh.
set -eu

output="${1:-patches/anvid.dll}"
case "$output" in /*) ;; *) output="$PWD/$output" ;; esac
repo="$(cd "$(dirname "$0")/.." && pwd)"
. "$repo/tools/dll_toolchain.sh"
cd "$repo"
mkdir -p "$(dirname "$output")"

build_dll "$output" view/anview.def "-O2 -msse2 -fno-builtin" view/anview.c -- kernel32 user32

if command -v file >/dev/null 2>&1; then file "$output"; else echo "built $output"; fi
