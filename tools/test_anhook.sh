#!/bin/sh
# Tests for native/anhook.dll (incremental reimplementation host).
#
#   sh tools/test_anhook.sh [path/to/Alien Nations]
#       Equivalence harness: every reimplemented function against the
#       original machine code from the local AN.exe (millions of inputs).
#
#   sh tools/test_anhook.sh --game [seconds] [path/to/Alien Nations]
#       In-game smoke test: AN-native-ogg.exe + anhook.dll (AN_HOOK_VERIFY=1)
#       + oggmm.dll run for the given time (default 60 s) on a private Xvfb
#       display; audio goes into a private null sink.  Checks AN-hook.log
#       (hooks installed, hooks called, no mismatches) and saves a
#       screenshot of the display as AN-hook-screen.png in the current
#       directory.
#
# Uses $WINEPREFIX if set, otherwise a temporary prefix (created with
# wineboot, which takes a moment).  Nothing is written into the game folder.
set -eu

mode=equivalence
seconds=60
if [ "${1:-}" = "--game" ]; then
  mode=game
  shift
  case "${1:-}" in [0-9]*) seconds="$1"; shift ;; esac
fi
game_dir="${1:-Alien Nations}"
if [ ! -f "$game_dir/Bin/AN.exe" ]; then
  echo "game folder with Bin/AN.exe not found: $game_dir" >&2
  exit 2
fi
game_dir="$(cd "$game_dir" && pwd)"
repo="$(cd "$(dirname "$0")/.." && pwd)"
. "$repo/tools/wine_paths.sh"

run_dir="$(mktemp -d "${TMPDIR:-/tmp}/anhook-test.XXXXXX")"
sink_module=""
xvfb_pid=""
own_prefix=""
cleanup() {
  if [ -n "${WINEPREFIX:-}" ]; then wineserver -k 2>/dev/null || true; fi
  if [ -n "$xvfb_pid" ]; then kill "$xvfb_pid" 2>/dev/null || true; fi
  if [ -n "$sink_module" ]; then pactl unload-module "$sink_module" 2>/dev/null || true; fi
  rm -rf "$run_dir"
}
trap cleanup EXIT

export WINEDLLOVERRIDES="mscoree=;mshtml=;winemenubuilder.exe=d"
export WINEDEBUG="${WINEDEBUG:--all}"
if [ -z "${WINEPREFIX:-}" ]; then
  own_prefix=1
  export WINEPREFIX="$run_dir/prefix"
fi

winpath() { printf 'Z:%s' "$1" | tr '/' '\\'; }

sh "$repo/tools/build_anhook.sh" "$run_dir/anhook.dll" >/dev/null

if [ "$mode" = equivalence ]; then
  # Console test: keep Wine off the user's desktop.
  unset DISPLAY WAYLAND_DISPLAY
  clang --target=i686-windows-gnu -O2 \
    -o "$run_dir/test_equivalence.exe" \
    "$repo/native/test_equivalence.c" "$repo/native/re/map_grid.c" "$repo/native/re/ui_rect.c" \
    -I"$repo/native" \
    -I"$wine_include" \
    -isystem /usr/include \
    -isystem "$compiler_include" \
    -fuse-ld=lld \
    -Wall -Wextra \
    -nostdlib \
    -Wl,--entry,_test_entry@4 \
    "$wine_libdir"/libwinecrt0.a \
    "$wine_libdir"/libkernel32.a \
    "$wine_libdir"/libuser32.a
  status=0
  wine "$run_dir/test_equivalence.exe" "$(winpath "$game_dir/Bin/AN.exe")" || status=$?
  echo "exit status: $status"
  exit "$status"
fi

# ---- in-game smoke test ----
for tool in Xvfb pactl import; do
  command -v "$tool" >/dev/null 2>&1 || { echo "$tool not found" >&2; exit 2; }
done

sink_name="an_anhook_test_$$"
sink_module="$(pactl load-module module-null-sink "sink_name=$sink_name" \
  "sink_properties=device.description=AN-anhook-test")"
export PULSE_SINK="$sink_name"

unset WAYLAND_DISPLAY
display_number="${AN_TEST_DISPLAY:-90}"
while [ -e "/tmp/.X11-unix/X$display_number" ]; do display_number=$((display_number + 1)); done
Xvfb ":$display_number" -screen 0 1024x768x24 -nolisten tcp >/dev/null 2>&1 &
xvfb_pid=$!
export DISPLAY=":$display_number"
sleep 1

# Game copy made of symlinks; savegames and logs stay in the run directory.
game="$run_dir/game"
mkdir -p "$game/Bin" "$game/savegames"
for entry in "$game_dir"/*; do
  case "$(basename "$entry")" in Bin|savegames) continue ;; esac
  ln -s "$entry" "$game/$(basename "$entry")"
done
for entry in "$game_dir"/Bin/*; do
  case "$(basename "$entry")" in *.log) continue ;; esac
  ln -s "$entry" "$game/Bin/$(basename "$entry")"
done
python3 "$repo/tools/patch_native.py" --audio --source "$game_dir/Bin/AN.exe" \
  --output "$game/Bin/AN-native-ogg.exe" >/dev/null
cp "$run_dir/anhook.dll" "$game/Bin/anhook.dll"
sh "$repo/tools/build_oggmm.sh" "$game/Bin/oggmm.dll" >/dev/null

if [ ! -f "$WINEPREFIX/system.reg" ]; then
  wineboot -i >/dev/null 2>&1 || true
  wineserver -w || true
fi
printf '[SearchPaths]\r\nHDDSearchPath=%s\\\r\nCDSearchPath=%s\\\r\n' \
  "$(winpath "$game")" "$(winpath "$game")" >"$WINEPREFIX/drive_c/windows/AlienNations_usa.ini"

echo "running AN-native-ogg.exe for $seconds s on $DISPLAY (audio -> null sink)"
# Skip the intro video with one Escape press (xdotool, if installed).
if command -v xdotool >/dev/null 2>&1 && [ "$seconds" -gt 25 ]; then
  (sleep 20; xdotool key Escape 2>/dev/null || true) &
fi
(cd "$game/Bin" && AN_HOOK_VERIFY="${AN_HOOK_VERIFY:-1}" timeout "$seconds" wine AN-native-ogg.exe \
  >"$run_dir/wine.log" 2>&1) || true
import -window root -display "$DISPLAY" "$PWD/AN-hook-screen.png" 2>/dev/null || true
wineserver -k 2>/dev/null || true
sleep 1

log="$game/Bin/AN-hook.log"
if [ ! -f "$log" ]; then
  echo "FAIL no AN-hook.log written (anhook.dll not loaded?)"
  tail -20 "$run_dir/wine.log"
  exit 1
fi
cat "$log"
failures=0
grep -Eq '^([1-9][0-9]*) of \1 hooks installed' "$log" && echo "PASS hook installed" || { echo "FAIL hook not installed"; failures=$((failures + 1)); }
grep -q 'ui_set_rect call 1:' "$log" && echo "PASS reimplemented function called by the game" \
  || { echo "FAIL reimplemented function never called"; failures=$((failures + 1)); }
grep -q 'MISMATCH' "$log" && { echo "FAIL results differ from the original"; failures=$((failures + 1)); } \
  || echo "PASS no mismatch against the original code"
if [ -f "$game/Bin/AN-oggmm.log" ]; then grep -m3 'PLAY' "$game/Bin/AN-oggmm.log" || true; fi
echo "screenshot: $PWD/AN-hook-screen.png"
echo "failures: $failures"
exit "$failures"
