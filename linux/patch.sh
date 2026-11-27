#!/bin/sh
# Patches an installed Alien Nations / Die Völker (GOG) or Die Völker Gold
# Edition (update 3.03, or the Flexbox release) in place, to be played with Proton:
#
#   sh linux/patch.sh [options] GAME_DIR
#   GAME_DIR/play-proton.sh
#
# Original files are not changed. (linux/install.sh makes a separate
# installation with menu entry instead; GOG only.)
set -eu

usage() {
  cat <<'EOF'
Usage: patch.sh [options] GAME_DIR

GAME_DIR is the installed game (the folder with Bin/ and Data/).

Options:
  --edition X     auto (default: finds out which version is installed, by
                  SHA-256), gog, gold (update 3.03) or flexbox (the Gold
                  Edition's Flexbox release, dvge.exe of March 2001, needs no
                  CD); anything else than auto accepts only that version.
  --update FILE   Gold: the official update DvGeUpd303.exe (or dvge.exe 3.03).
                  The executable on the Gold CD is copy-protected and cannot
                  be patched.
  --cue FILE      Gold: CUE sheet of the CD image; its audio tracks are copied
                  to Bin/music.
  --dll-dir DIR   Use prebuilt oggmm.dll, anvid.dll, annet.dll and antrace.dll
                  (default: the folder dll next to this script, else build them).
  --proton DIR    Proton to use (default: newest GE-Proton, else Valve's Proton).
  --uninstall     Remove what this script created (savegames, settings and the
                  Proton prefix stay).
  -h, --help      Show this help.
EOF
}

die() { printf 'error: %s\n' "$*" >&2; exit 1; }
say() { printf '%s\n' "$*"; }

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/.." && pwd)"
update=""; cue=""; dll_dir=""; proton=""; uninstall=0; game=""; edition=auto
while [ $# -gt 0 ]; do
  case "$1" in
    --update|--cue|--dll-dir|--proton|--edition)
      [ $# -gt 1 ] || die "$1 needs a value"
      case "$1" in
        --update) update="$2" ;;
        --cue) cue="$2" ;;
        --dll-dir) dll_dir="$2" ;;
        --proton) proton="$2" ;;
        --edition) edition="$2" ;;
      esac
      shift ;;
    --uninstall) uninstall=1 ;;
    -h|--help) usage; exit 0 ;;
    -*) usage >&2; die "unknown option: $1" ;;
    *) [ -z "$game" ] || die "only one game directory may be given"; game="$1" ;;
  esac
  shift
done
[ -n "$game" ] || { usage >&2; die "the game directory is required"; }
case "$edition" in auto|gog|gold|flexbox) ;; *) die "--edition must be auto, gog, gold or flexbox" ;; esac
[ -d "$game" ] || die "not a directory: $game"
game="$(cd "$game" && pwd)"

# Case-insensitive: installers of the time write BIN, Bin or bin.
entry() {
  find "$1" -mindepth 1 -maxdepth 1 -iname "$2" 2>/dev/null | sort | head -n 1
}
bin="$(entry "$game" Bin)"
[ -n "$bin" ] || die "no Bin folder in $game"

if [ "$uninstall" = 1 ]; then
  for name in AN-patched.exe AN-patched-debug.exe dvge-patched.exe dvge-patched-debug.exe \
              oggmm.dll anvid.dll annet.dll antrace.dll; do
    if [ -f "$bin/$name" ]; then rm -f -- "$bin/$name"; say "Removed $bin/$name"; fi
  done
  if [ -f "$game/play-proton.sh" ]; then
    rm -f -- "$game/play-proton.sh"
    say "Removed $game/play-proton.sh"
  fi
  exit 0
fi

command -v python3 >/dev/null 2>&1 || die "python3 is required"
patcher="$repo/tools/patch_widescreen.py"
[ -f "$patcher" ] || patcher="$here/tools/patch_widescreen.py"
[ -f "$patcher" ] || die "tools/patch_widescreen.py not found"
tools="$(dirname "$patcher")"

# ---- the executable: first one that the patcher accepts ----
source=""
stem=""
name=""
for candidate in "$update" "$(entry "$bin" AN.exe)" "$(entry "$bin" dvge.exe)" \
                 "$(entry "$game" DvGeUpd303.exe)" "$here/DvGeUpd303.exe"; do
  [ -n "$candidate" ] && [ -f "$candidate" ] || continue
  if found_build="$(python3 -I - "$candidate" "$tools" "$edition" <<'EOF'
import sys
sys.path.insert(0, sys.argv[2])
import patch_resolution as pr
EDITIONS = {"auto": None, "gog": pr.GOG, "gold": pr.GOLD, "flexbox": pr.FLEXBOX}
data = open(sys.argv[1], "rb").read()
try:
    build = pr.identify(pr.embedded_executable(data) or data)
except pr.PatchError as error:
    print(f"{sys.argv[1]}: not supported", file=sys.stderr)
    sys.exit(1)
wanted = EDITIONS[sys.argv[3]]
if wanted is not None and build is not wanted:
    print(f"{sys.argv[1]}: {build.name}, not --edition {sys.argv[3]}", file=sys.stderr)
    sys.exit(1)
print(build.executable.rsplit(".", 1)[0] + "|" + build.name)
EOF
  )"; then
    source="$candidate"
    stem="${found_build%%|*}"
    name="${found_build#*|}"
    break
  fi
  [ "$candidate" != "$update" ] || die "$update is not a supported executable"
done
[ -n "$source" ] || die "no supported executable: the GOG AN.exe, dvge.exe 3.03 of the Gold Edition (pass DvGeUpd303.exe with --update), or the dvge.exe of its Flexbox release"
say "Found $name: $source"

# ---- Proton ----
launcher="$here/alien-nations"
[ -f "$launcher" ] || launcher="$here/linux/alien-nations"
find_proton() { AN_PROTON="$proton" sh "$launcher" --find-proton; }
if [ -n "$proton" ]; then
  [ -f "$proton/proton" ] || die "not a Proton installation (no proton script): $proton"
  proton="$(cd "$proton" && pwd)"
fi
found="$(find_proton)" || die "no Proton found (install GE-Proton or Valve's Proton, or pass --proton DIR)"
say "Proton: $found"

# ---- DLLs ----
if [ -z "$dll_dir" ] && [ -f "$here/dll/annet.dll" ]; then dll_dir="$here/dll"; fi
if [ -n "$dll_dir" ]; then
  for dll in oggmm.dll anvid.dll annet.dll antrace.dll; do
    [ -f "$dll_dir/$dll" ] || die "$dll not found in $dll_dir"
    cp "$dll_dir/$dll" "$bin/$dll"
  done
else
  for name in oggmm anvid annet antrace; do
    sh "$tools/build_$name.sh" "$bin/$name.dll" >/dev/null ||
      die "cannot build $name.dll; install mingw-w64 or pass --dll-dir"
  done
fi

python3 "$patcher" --view --net --audio --source "$source" --output "$bin/$stem-patched.exe" >/dev/null
python3 "$patcher" --view --net --audio --debug --source "$source" --output "$bin/$stem-patched-debug.exe" >/dev/null
[ -n "$(entry "$game" savegames)" ] || mkdir "$game/savegames"
say "Wrote $bin/$stem-patched.exe and $stem-patched-debug.exe"

if [ -n "$cue" ]; then
  python3 "$tools/extract_cd_music.py" "$cue" "$bin/music"
elif [ -z "$(entry "$bin" music)" ]; then
  say "Note: no Bin/music folder; the game will be without music (Gold: pass --cue CD01.cue)"
fi

# ---- start script ----
quote() { printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"; }
{
  echo '#!/bin/sh'
  echo '# Starts the patched game with Proton (written by linux/patch.sh).'
  echo '#   play-proton.sh [--debug]'
  echo 'set -eu'
  printf 'bin=%s\n' "$(quote "$bin")"
  printf 'game=%s\n' "$(quote "$game")"
  printf 'stem=%s\n' "$stem"
  printf 'proton="${AN_PROTON:-%s}"\n' "$found"
  cat <<'EOF'
exe="$stem-patched.exe"
if [ "${1:-}" = --debug ]; then
  exe="$stem-patched-debug.exe"
  export AN_OGGMM_TRACE=1 AN_NET_TRACE=1
fi
if [ ! -f "$proton/proton" ]; then
  # That version is gone: take the newest one that is left.
  for root in "${XDG_DATA_HOME:-$HOME/.local/share}/Steam" "$HOME/.steam/root" "$HOME/.steam/steam"; do
    newest="$(ls -d "$root"/compatibilitytools.d/GE-Proton* "$root"/steamapps/common/Proton* 2>/dev/null | sort -V | tail -n 1)"
    if [ -n "$newest" ] && [ -f "$newest/proton" ]; then proton="$newest"; break; fi
  done
fi
[ -f "$proton/proton" ] || { echo "Proton not found; set AN_PROTON to its folder" >&2; exit 1; }
prefix="${AN_PREFIX:-${XDG_DATA_HOME:-$HOME/.local/share}/alien-nations/proton-prefix}"
export WINEPREFIX="$prefix"
export WINEDLLOVERRIDES="mscoree=;mshtml=;winemenubuilder.exe=d${WINEDLLOVERRIDES:+;$WINEDLLOVERRIDES}"
export WINEDEBUG="${WINEDEBUG:--all}"
mkdir -p "$prefix"
# Prefix layout shared by umu-run and a plain "proton run".
[ -e "$prefix/pfx" ] || ln -s . "$prefix/pfx"
run() {
  if command -v umu-run >/dev/null 2>&1; then
    GAMEID="${GAMEID:-umu-0}" PROTONPATH="$proton" umu-run "$@"
  else
    steam="$HOME/.steam/root"
    [ -d "$steam" ] || steam="${XDG_DATA_HOME:-$HOME/.local/share}/Steam"
    STEAM_COMPAT_DATA_PATH="$prefix" STEAM_COMPAT_CLIENT_INSTALL_PATH="$steam" \
      "$proton/proton" waitforexitandrun "$@"
  fi
}
if [ ! -f "$prefix/system.reg" ]; then
  echo "Creating the Proton prefix (this takes a moment)..."
  (unset DISPLAY WAYLAND_DISPLAY; run wineboot -u >/dev/null 2>&1) || true
fi
[ -d "$prefix/drive_c/windows" ] || { echo "Proton prefix setup failed: $prefix" >&2; exit 1; }
# Search paths of the game, as its installer would write them.
path="Z:$(printf '%s' "$game" | tr '/' '\\')\\"
for ini in AlienNations_usa.ini DieVölkerGold.ini; do
  printf '[SearchPaths]\r\nHDDSearchPath=%s\r\nCDSearchPath=%s\r\n' "$path" "${AN_CD_PATH:-$path}" \
    >"$prefix/drive_c/windows/$ini"
done
cd "$bin"
run "$exe"
EOF
} >"$game/play-proton.sh"
chmod 755 "$game/play-proton.sh"
say "Done. Start with: $game/play-proton.sh"
if [ "$name" = "Gold Edition Flexbox" ]; then
  say "Flexbox release: no CD needed. Its videos stay on the CD (GAME/DATA/*.AVI) unless"
  say "you copy them into the game's data folder."
fi
if [ "$name" = "Gold Edition 3.03" ]; then
  say "Gold 3.03 checks for its original CD when a game starts (this patch does not change"
  say "that). Set AN_CD_PATH='D:\\' if the CD is available as a drive of the Proton prefix."
fi
