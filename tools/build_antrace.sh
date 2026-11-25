#!/bin/sh
# Builds antrace.dll (crash logger). Toolchain: see tools/dll_toolchain.sh.
set -eu

output="${1:-patches/antrace.dll}"
case "$output" in /*) ;; *) output="$PWD/$output" ;; esac
repo="$(cd "$(dirname "$0")/.." && pwd)"
. "$repo/tools/dll_toolchain.sh"
cd "$repo"
mkdir -p "$(dirname "$output")"

build_dll "$output" debug/antrace.def "" debug/antrace.c -- kernel32

if command -v file >/dev/null 2>&1; then file "$output"; else echo "built $output"; fi
