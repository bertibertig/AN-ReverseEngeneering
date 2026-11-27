#!/bin/sh
# Build oggmm.dll plus its test harness and run the harness under Wine.
#
# Needs a local game install (default: "Alien Nations/Bin") for the Vorbis
# DLLs and music/TrackNN.ogg, and a working Wine audio output.
#
#   sh tools/test_oggmm.sh [--volume] [--winmm] [path/to/Alien Nations/Bin]
#
# The music is played into a private PulseAudio/PipeWire null sink, so
# nothing is audible; set AN_TEST_AUDIBLE=1 to use the normal output.
# --volume plays Track03 at 100 % and then 25 % mixer volume, records the
# null sink and checks the level ratio. --winmm tests the winmm.dll build
# (tools/build_winmm.sh), loaded as winmm.dll with WINEDLLOVERRIDES=winmm=n,b.
set -eu

mode=harness
variant=oggmm
while [ $# -gt 0 ]; do
  case "$1" in
    --volume) mode=volume; shift ;;
    --winmm) variant=winmm; shift ;;
    *) break ;;
  esac
done

bin_dir="${1:-Alien Nations/Bin}"
if [ ! -d "$bin_dir/music" ]; then
  echo "game Bin directory with music/ not found: $bin_dir" >&2
  exit 2
fi
bin_dir="$(cd "$bin_dir" && pwd)"

run_dir="$(mktemp -d "${TMPDIR:-/tmp}/oggmm-test.XXXXXX")"
sink_module=""
recorder=""
cleanup() {
  if [ -n "$recorder" ]; then kill "$recorder" 2>/dev/null || true; fi
  if [ -n "$sink_module" ]; then pactl unload-module "$sink_module" 2>/dev/null || true; fi
  rm -rf "$run_dir"
}
trap cleanup EXIT

if [ "${AN_TEST_AUDIBLE:-0}" != "1" ]; then
  if ! command -v pactl >/dev/null 2>&1; then
    echo "pactl not found; set AN_TEST_AUDIBLE=1 to test with audible output" >&2
    exit 2
  fi
  sink_name="an_oggmm_test_$$"
  sink_module="$(pactl load-module module-null-sink "sink_name=$sink_name" \
    "sink_properties=device.description=AN-oggmm-test")"
  export PULSE_SINK="$sink_name"
elif [ "$mode" = volume ]; then
  echo "--volume needs the null sink (unset AN_TEST_AUDIBLE)" >&2
  exit 2
fi

AN_OGGMM_TRACE="${AN_OGGMM_TRACE:-1}" sh "tools/build_$variant.sh" "$run_dir/$variant.dll" >/dev/null
export AN_TEST_DLL="$variant.dll"
if [ "$variant" = winmm ]; then
  export WINEDLLOVERRIDES="winmm=n,b${WINEDLLOVERRIDES:+;$WINEDLLOVERRIDES}"
fi

. "$(cd "$(dirname "$0")" && pwd)/wine_paths.sh"
clang --target=i686-windows-gnu -mwindows \
  -o "$run_dir/test_oggmm.exe" \
  audio/test_oggmm.c \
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

for dll in libogg-0.dll libvorbis-0.dll libvorbisfile-3.dll; do
  ln -s "$bin_dir/$dll" "$run_dir/$dll"
done
ln -s "$bin_dir/music" "$run_dir/music"

status=0
if [ "$mode" = volume ]; then
  parec --device="$sink_name.monitor" --format=s16le --rate=48000 --channels=2 \
    --raw "$run_dir/capture.raw" &
  recorder=$!
  (cd "$run_dir" && WINEDEBUG="${WINEDEBUG:--all}" wine test_oggmm.exe volume) || status=$?
  sleep 1
  kill "$recorder" 2>/dev/null || true
  wait "$recorder" 2>/dev/null || true
  recorder=""
  python3 -I - "$run_dir/capture.raw" <<'EOF' || status=$?
import array, math, sys
samples = array.array("h", open(sys.argv[1], "rb").read())
window = 4800 * 2  # 0.1 s of stereo frames at 48 kHz
levels = []
for i in range(0, len(samples) - window + 1, window):
    block = samples[i:i + window]
    levels.append(math.sqrt(sum(x * x for x in block) / window))
# Split into two runs of sound separated by silence.
runs, current = [], []
for level in levels:
    if level > 20:
        current.append(level)
    elif current:
        runs.append(current)
        current = []
if current:
    runs.append(current)
runs = [r for r in runs if len(r) >= 10]
if len(runs) != 2:
    print(f"FAIL expected two sound passages in the capture, found {len(runs)}")
    sys.exit(1)
energy = [math.sqrt(sum(l * l for l in r) / len(r)) for r in runs]
ratio = energy[1] / energy[0]
print(f"full {energy[0]:.0f}  quarter {energy[1]:.0f}  ratio {ratio:.3f}")
ok = 0.2 < ratio < 0.3
print("PASS mixer volume 25 % scales the music to a quarter" if ok else "FAIL volume ratio outside 0.2-0.3")
sys.exit(0 if ok else 1)
EOF
else
  (cd "$run_dir" && WINEDEBUG="${WINEDEBUG:--all}" wine test_oggmm.exe) || status=$?
fi
if [ -f "$run_dir/AN-oggmm.log" ] && [ "${AN_OGGMM_SHOW_LOG:-0}" = "1" ]; then
  cat "$run_dir/AN-oggmm.log"
fi
echo "exit status: $status"
exit "$status"
