#!/bin/sh
# In-game test under Proton (umu-run), silent and off-screen.
#
#   sh tools/test_proton.sh [options] [path/to/Alien Nations]
#
# Options:
#   --variant ogg|view|net|widescreen|resolution|original
#                                       EXE to run (default ogg: widescreen +
#                                       OGG music + crash logger)
#   --start tutorial|menu               tutorial: click Einspielermodus ->
#                                       Einführung -> first mission after the
#                                       intro (default);
#                                       menu: stay in the main menu
#   --seconds N                         run time (default 100)
#   --proton DIR                        Proton to use (default: newest found)
#   --mode WxH                          preset the game's saved resolution in
#                                       savegames\an.cfg (e.g. 1920x1080; needs an
#                                       an.cfg from an earlier --keep run)
#   --screen WxH                        Xvfb screen size (default 800x600)
#   --keep DIR                          keep prefix/results in DIR (reused on
#                                       the next run; saves the prefix setup)
#
# Runs the game on a private 800x600 Xvfb display, sends its audio into a
# private PulseAudio/PipeWire null sink and records that sink. Reports the
# music level per 5 s window, the CD tracks the game requested (oggmm trace),
# which OGG track is audible (cross-correlation with the music files, if
# ffmpeg and numpy are installed), a crash log if one was written, and
# screenshots every 15 s. Nothing is
# written into the game folder (the test game copy is made of symlinks).
set -eu

repo="$(cd "$(dirname "$0")/.." && pwd)"
variant=ogg
start=tutorial
seconds=100
proton=""
keep=""
mode=""
screen=800x600
game_dir=""
while [ $# -gt 0 ]; do
  case "$1" in
    --variant) shift; variant="$1" ;;
    --start) shift; start="$1" ;;
    --seconds) shift; seconds="$1" ;;
    --proton) shift; proton="$1" ;;
    --keep) shift; keep="$1" ;;
    --mode) shift; mode="$1" ;;
    --screen) shift; screen="$1" ;;
    -h|--help) sed -n '2,22p' "$0"; exit 0 ;;
    -*) echo "unknown option: $1" >&2; exit 2 ;;
    *) game_dir="$1" ;;
  esac
  shift
done
game_dir="${game_dir:-$repo/Alien Nations}"
[ -f "$game_dir/Bin/AN.exe" ] || { echo "game folder with Bin/AN.exe not found: $game_dir" >&2; exit 2; }
game_dir="$(cd "$game_dir" && pwd)"
for tool in umu-run Xvfb pactl parec xdotool import python3; do
  command -v "$tool" >/dev/null 2>&1 || { echo "$tool not found" >&2; exit 2; }
done
if [ -z "$proton" ]; then
  proton="$(sh "$repo/linux/alien-nations" --find-proton)" || { echo "no Proton found" >&2; exit 2; }
fi

if [ -n "$keep" ]; then
  mkdir -p "$keep"
  run_dir="$(cd "$keep" && pwd)"
else
  run_dir="$(mktemp -d "${TMPDIR:-/tmp}/an-proton-test.XXXXXX")"
fi
sink_module=""
xvfb_pid=""
rec_pid=""
cleanup() {
  [ -n "$rec_pid" ] && kill "$rec_pid" 2>/dev/null || true
  WINEPREFIX="$run_dir/prefix" "$proton/files/bin/wineserver" -k 2>/dev/null || true
  [ -n "$xvfb_pid" ] && kill "$xvfb_pid" 2>/dev/null || true
  [ -n "$sink_module" ] && pactl unload-module "$sink_module" 2>/dev/null || true
  [ -z "$keep" ] && rm -rf "$run_dir"
  return 0
}
trap cleanup EXIT INT TERM

# ---- game copy (symlinks) and EXE ----
game="$run_dir/game"
rm -rf "$game"
# Savegames (and an.cfg) live in the run directory, so --keep runs share them.
mkdir -p "$game/Bin" "$run_dir/savegames"
ln -s "$run_dir/savegames" "$game/savegames"
if [ -n "$mode" ]; then
  [ -f "$run_dir/savegames/an.cfg" ] || { echo "--mode needs an an.cfg from an earlier --keep run" >&2; exit 2; }
  python3 -I - "$run_dir/savegames/an.cfg" "$mode" <<'EOF'
import struct, sys
path, mode = sys.argv[1], sys.argv[2]
width, height = (int(v) for v in mode.split("x"))
data = bytearray(open(path, "rb").read())
# load_display_config (0x0040db20) reads width (0x4af3a4) and height
# (0x4af3a8) as consecutive 32-bit values, followed by one more 4-byte field.
modes = [(800, 600), (1024, 768), (1280, 720), (1680, 1050), (1920, 1080), (1920, 1200), (2560, 1440), (3840, 2160)]
hits = [i for i in range(len(data) - 7) if struct.unpack_from("<II", data, i) in modes]
if len(hits) != 1:
    sys.exit(f"cannot locate the resolution in an.cfg ({len(hits)} candidates)")
struct.pack_into("<II", data, hits[0], width, height)
open(path, "wb").write(data)
print(f"an.cfg: resolution set to {width}x{height} at offset {hits[0]}")
EOF
fi
for entry in "$game_dir"/*; do
  case "$(basename "$entry")" in Bin|savegames) continue ;; esac
  ln -s "$entry" "$game/$(basename "$entry")"
done
for entry in "$game_dir"/Bin/*; do
  case "$(basename "$entry")" in *.log|AN-*.exe|oggmm.dll|antrace.dll|anhook.dll|anvid.dll|annet.dll) continue ;; esac
  ln -s "$entry" "$game/Bin/$(basename "$entry")"
done
case "$variant" in
  ogg)
    exe=AN-test.exe
    python3 "$repo/tools/patch_widescreen.py" --audio --debug --source "$game_dir/Bin/AN.exe" \
      --output "$game/Bin/$exe" >/dev/null
    sh "$repo/tools/build_oggmm.sh" "$game/Bin/oggmm.dll" >/dev/null 2>&1
    sh "$repo/tools/build_antrace.sh" "$game/Bin/antrace.dll" >/dev/null 2>&1 ;;
  view|net)
    exe=AN-test.exe
    net=
    [ "$variant" = view ] || { net=--net; sh "$repo/tools/build_annet.sh" "$game/Bin/annet.dll" >/dev/null 2>&1; }
    python3 "$repo/tools/patch_widescreen.py" --audio --debug --view $net --source "$game_dir/Bin/AN.exe" \
      --output "$game/Bin/$exe" >/dev/null
    sh "$repo/tools/build_oggmm.sh" "$game/Bin/oggmm.dll" >/dev/null 2>&1
    sh "$repo/tools/build_anvid.sh" "$game/Bin/anvid.dll" >/dev/null 2>&1
    sh "$repo/tools/build_antrace.sh" "$game/Bin/antrace.dll" >/dev/null 2>&1 ;;
  widescreen)
    exe=AN-test.exe
    python3 "$repo/tools/patch_widescreen.py" --debug --source "$game_dir/Bin/AN.exe" \
      --output "$game/Bin/$exe" >/dev/null
    sh "$repo/tools/build_antrace.sh" "$game/Bin/antrace.dll" >/dev/null 2>&1 ;;
  resolution)
    exe=AN-test.exe
    python3 "$repo/tools/patch_resolution.py" --source "$game_dir/Bin/AN.exe" \
      --output "$game/Bin/$exe" >/dev/null ;;
  original)
    exe=AN.exe ;;
  *) echo "unknown variant: $variant" >&2; exit 2 ;;
esac

# ---- Proton prefix ----
export WINEPREFIX="$run_dir/prefix" GAMEID=umu-0 PROTONPATH="$proton" AN_OGGMM_TRACE=1
export WINEDEBUG="${WINEDEBUG:--all}"
unset WAYLAND_DISPLAY
if [ ! -f "$WINEPREFIX/system.reg" ]; then
  echo "creating Proton prefix with $(cat "$proton/version" 2>/dev/null || basename "$proton")"
  (unset DISPLAY; umu-run wineboot -u >"$run_dir/wineboot.log" 2>&1) || { echo "prefix setup failed" >&2; exit 1; }
fi
winpath="Z:$(printf '%s' "$game" | tr '/' '\\')\\"
printf '[SearchPaths]\r\nHDDSearchPath=%s\r\nCDSearchPath=%s\r\n' "$winpath" "$winpath" \
  >"$WINEPREFIX/drive_c/windows/AlienNations_usa.ini"

# ---- private display and audio sink ----
sink_name="an_proton_test_$$"
sink_module="$(pactl load-module module-null-sink "sink_name=$sink_name" \
  "sink_properties=device.description=AN-proton-test")"
export PULSE_SINK="$sink_name"
display_number="${AN_TEST_DISPLAY:-93}"
while [ -e "/tmp/.X11-unix/X$display_number" ]; do display_number=$((display_number + 1)); done
Xvfb ":$display_number" -screen 0 "${screen}x24" -nolisten tcp >/dev/null 2>&1 &
xvfb_pid=$!
export DISPLAY=":$display_number"
sleep 1
parec --device="$sink_name.monitor" --format=s16le --rate=48000 --channels=2 --raw \
  >"$run_dir/audio.raw" &
rec_pid=$!

rm -f "$run_dir"/screen-*.png "$run_dir"/click-*.png "$run_dir/AN-oggmm.log" "$run_dir/AN-crash.log"
(
  # Menu coordinates are given in 800x600; Proton scales the 800x600 menu
  # to the screen, keeping the aspect ratio (centered).
  click() {
    set -- $(python3 -I -c "import sys
w, h = map(int, sys.argv[1].split('x')); x, y = int(sys.argv[2]), int(sys.argv[3])
s = min(w / 800, h / 600)
print(round((w - 800 * s) / 2 + x * s), round((h - 600 * s) / 2 + y * s))" "$screen" "$1" "$2")
    xdotool mousemove "$1" "$2" click 1 2>/dev/null || true
  }
  sleep 22; xdotool key Escape 2>/dev/null || true     # skip the intro video
  if [ "$start" = tutorial ]; then
    sleep 10; click 400 273        # Einspielermodus
    sleep 5;  click 394 339        # Einführung
    sleep 5;  click 391 338        # Einführung in die Steuerung
    sleep 6;  click 518 480        # OK in the briefing
  fi
  # Extra clicks in screen pixels after the start sequence, for mouse tests:
  # AN_TEST_CLICKS="x,y key:Return wheel:up:x,y wheel:ctrl-up:x,y ..." (one every 6 s, screenshot click-N.png
  # 3 s after each).
  if [ -n "${AN_TEST_CLICKS:-}" ]; then
    sleep 15
    n=1
    for pos in $AN_TEST_CLICKS; do
      case "$pos" in
        wheel:*) # wheel:DIRECTION:X,Y (up/down, one notch)
          at="${pos##*:}"; case "$pos" in wheel:up:*) b=4 ;; *) b=5 ;; esac
          case "$pos" in wheel:ctrl*) xdotool keydown ctrl; case "$pos" in *up:*) b=4 ;; esac ;; esac
          xdotool mousemove "${at%,*}" "${at#*,}" click "$b" 2>/dev/null || true
          case "$pos" in wheel:ctrl*) xdotool keyup ctrl ;; esac ;;
        key:*) xdotool key "${pos#key:}" 2>/dev/null || true ;;
        *) xdotool mousemove "${pos%,*}" "${pos#*,}" click 1 2>/dev/null || true ;;
      esac
      sleep 3; import -window root "$run_dir/click-$n.png" 2>/dev/null || true
      sleep 3; n=$((n + 1))
    done
  fi
) &
(
  t=15
  while [ "$t" -lt "$seconds" ]; do
    sleep 15; import -window root "$run_dir/screen-$(printf '%03d' "$t").png" 2>/dev/null || true
    t=$((t + 15))
  done
) &

echo "running $exe ($variant, start=$start) for $seconds s under $(basename "$proton")"
cd "$game/Bin"
status=0
timeout "$seconds" umu-run "$exe" >"$run_dir/run.log" 2>&1 || status=$?
kill "$rec_pid" 2>/dev/null || true
rec_pid=""
sleep 1

echo "music level per 5 s (RMS of 16-bit samples; 0 = silence):"
python3 -I - "$run_dir/audio.raw" <<'EOF'
import array, math, sys
data = array.array("h", open(sys.argv[1], "rb").read())
window = 48000 * 2 * 5
for start in range(0, len(data), window):
    chunk = data[start:start + window]
    if len(chunk) < 1000:
        break
    rms = math.sqrt(sum(x * x for x in chunk) / len(chunk))
    print(f"  {start // (48000 * 2):3d} s  rms {rms:7.0f}  {'#' * min(40, int(rms / 250))}")
EOF
if [ -f "$game/Bin/AN-oggmm.log" ]; then
  echo "CD tracks requested (oggmm trace):"
  grep -E '^play (from|to) track' "$game/Bin/AN-oggmm.log" | sed 's/^/  /' || echo "  none"
  cp "$game/Bin/AN-oggmm.log" "$run_dir/AN-oggmm.log"
fi
# Which music is actually audible: correlate 10 s of the recording with the
# OGG tracks (needs ffmpeg and numpy; skipped otherwise). The menu plays
# Track02, the first mission starts with Track03.
music_ok=1
if [ "$variant" = ogg ] && command -v ffmpeg >/dev/null 2>&1 && python3 -c 'import numpy' 2>/dev/null; then
  for track in 02 03 04; do
    ffmpeg -v error -y -i "$game_dir/Bin/music/Track$track.ogg" -t 150 -ac 1 -ar 8000 \
      -f s16le "$run_dir/track$track.raw" || true
  done
  ffmpeg -v error -y -f s16le -ar 48000 -ac 2 -i "$run_dir/audio.raw" -ac 1 -ar 8000 \
    -f s16le "$run_dir/rec8k.raw"
  expect_end=02
  [ "$start" = tutorial ] && expect_end=03
  echo "music identified by cross-correlation (1.0 = identical):"
  python3 -I - "$run_dir" "$expect_end" <<'EOF' || music_ok=0
import sys
import numpy as np
run_dir, expect_end = sys.argv[1], sys.argv[2]
rate = 8000
rec = np.fromfile(f"{run_dir}/rec8k.raw", np.int16).astype(float)
tracks = {t: np.fromfile(f"{run_dir}/track{t}.raw", np.int16).astype(float) for t in ("02", "03", "04")}

def correlate(segment, reference):
    size = len(segment) + len(reference)
    corr = np.fft.irfft(np.fft.rfft(reference, size) * np.conj(np.fft.rfft(segment, size)), size)
    corr = corr[: len(reference) - len(segment) + 1]
    energy = np.concatenate([[0], np.cumsum(reference ** 2)])
    norm = np.sqrt(energy[len(segment):] - energy[: -len(segment)]) * np.linalg.norm(segment) + 1e-9
    return float(np.max(corr / norm))

ok = True
for label, start, expected in (("menu", 30, "02"), ("end", len(rec) // rate - 12, expect_end)):
    segment = rec[start * rate:(start + 10) * rate]
    if len(segment) < 10 * rate or not segment.any():
        print(f"  {label}: no audio at {start} s")
        ok = False
        continue
    scores = {t: correlate(segment, ref) for t, ref in tracks.items()}
    best = max(scores, key=scores.get)
    good = best == expected and scores[best] > 0.5
    ok &= good
    listing = "  ".join(f"Track{t} {v:.2f}" for t, v in scores.items())
    print(f"  {label} ({start}-{start + 10} s): {listing}  -> {'ok' if good else 'expected Track' + expected}")
sys.exit(0 if ok else 1)
EOF
fi
crashed=0
if [ -f "$game/Bin/AN-crash.log" ]; then
  crashed=1
  echo "CRASH (AN-crash.log):"
  sed -n '1,4p' "$game/Bin/AN-crash.log" | sed 's/^/  /'
  cp "$game/Bin/AN-crash.log" "$run_dir/AN-crash.log"
fi
if [ "$status" = 124 ]; then
  echo "game still running after $seconds s (ok)"
else
  echo "game exited early with status $status"
fi
[ -n "$keep" ] && echo "results: $run_dir (screen-*.png, audio.raw, run.log)"
[ "$crashed" = 0 ] && [ "$music_ok" = 1 ]
