#!/bin/sh
# Builds the winmm.dll variant of oggmm.dll: OGG/WAV music for an executable
# that is not patched (the Gold CD's DVGE.EXE). Put it next to the EXE; under
# Wine/Proton set WINEDLLOVERRIDES=winmm=n,b. Toolchain: tools/dll_toolchain.sh.
set -eu

output="${1:-patches/winmm.dll}"
case "$output" in /*) ;; *) output="$PWD/$output" ;; esac
repo="$(cd "$(dirname "$0")/.." && pwd)"
. "$repo/tools/dll_toolchain.sh"
cd "$repo"
flags="-DOGGMM_AS_WINMM"
if [ "${AN_OGGMM_TRACE:-0}" = "1" ]; then
  flags="$flags -DAN_OGGMM_TRACE"
fi
mkdir -p "$(dirname "$output")"

# Imports no winmm: the WinMM API is forwarded at run time (winmm_proxy.c).
build_dll "$output" audio/winmm.def "$flags" audio/oggmm.c audio/winmm_proxy.c -- kernel32 user32

if command -v file >/dev/null 2>&1; then file "$output"; else echo "built $output"; fi
