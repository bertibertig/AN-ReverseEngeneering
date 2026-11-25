#!/bin/sh
# Alien Nations (Die Völker) for Linux: install the GOG version into its own
# Proton (or Wine) prefix with the widescreen/OGG-music patches, a launcher,
# a desktop entry and an icon.
#
#   sh linux/install.sh [options] /path/to/GOG/Alien\ Nations
#   sh linux/install.sh --uninstall [--purge]
#
# Nothing is downloaded and no game file is part of this repository: the
# game files come from the user's own GOG installation.
set -eu

usage() {
  cat <<'EOF'
Usage: install.sh [options] GOG_GAME_DIR
       install.sh --uninstall [--purge]

GOG_GAME_DIR is the installed GOG game folder (the one containing Bin/ and
Data/), e.g. "~/GOG Games/Alien Nations".

Options:
  --runner R      proton (default when a Proton installation is found) or
                  wine (the system Wine).
  --proton DIR    Proton to use (default: newest GE-Proton in Steam's
                  compatibilitytools.d, else Valve's Proton). The launcher
                  falls back to the newest one if DIR disappears.
  --link          Symlink the game data instead of copying it (saves ~285 MB,
                  but the GOG folder must stay where it is).
  --dll-dir DIR   Use prebuilt oggmm.dll, anvid.dll, annet.dll and antrace.dll from DIR instead of
                  building them (for systems without mingw-w64 or
                  clang/lld/Wine headers).
  --check         Only check the dependencies.
  --uninstall     Remove the prefix, the installed game copy, launcher,
                  desktop entry and icon. Savegames are kept in a backup
                  folder unless --purge is given.
  --purge         With --uninstall: delete the savegames as well.
  -h, --help      Show this help.

Environment: XDG_DATA_HOME (default ~/.local/share) and AN_BIN_DIR (launcher
location, default ~/.local/bin) choose the install locations.
EOF
}

repo="$(cd "$(dirname "$0")/.." && pwd)"
data_home="${XDG_DATA_HOME:-$HOME/.local/share}"
base="$data_home/alien-nations"
game="$base/game"
logs="$base/logs"
bin_dir="${AN_BIN_DIR:-$HOME/.local/bin}"
launcher="$bin_dir/alien-nations"
desktop_file="$data_home/applications/alien-nations.desktop"
icon_file="$data_home/icons/hicolor/256x256/apps/alien-nations.png"

say() { printf '%s\n' "$*"; }
warn() { printf 'warning: %s\n' "$*" >&2; }
die() { printf 'error: %s\n' "$*" >&2; exit 1; }

distro_hint() {
  id=""
  if [ -r /etc/os-release ]; then
    id="$(. /etc/os-release; printf '%s %s' "${ID:-}" "${ID_LIKE:-}")"
  fi
  case "$id" in
    *arch*)
      say "  Arch:   sudo pacman -S --needed python mingw-w64-gcc umu-launcher   (Proton)"
      say "          sudo pacman -S --needed wine python clang lld              (system Wine)" ;;
    *debian*|*ubuntu*)
      say "  Debian/Ubuntu: sudo dpkg --add-architecture i386 && sudo apt update"
      say "                 sudo apt install wine wine32:i386 libwine-dev python3 clang lld" ;;
    *fedora*|*rhel*)
      say "  Fedora: sudo dnf install wine wine-core.i686 wine-pulseaudio.i686 wine-devel python3 clang lld" ;;
    *)
      say "  Arch:   sudo pacman -S --needed wine python clang lld"
      say "  Debian/Ubuntu: sudo dpkg --add-architecture i386; sudo apt install wine wine32:i386 libwine-dev python3 clang lld"
      say "  Fedora: sudo dnf install wine wine-core.i686 wine-pulseaudio.i686 wine-devel python3 clang lld" ;;
  esac
}

# Directory with Wine's 32-bit PE DLLs (i386-windows), or empty.
find_wine_pe32() {
  for candidate in /usr/lib/wine/i386-windows /usr/lib32/wine/i386-windows \
                   /usr/lib/i386-linux-gnu/wine/i386-windows \
                   /usr/lib/x86_64-linux-gnu/wine/i386-windows \
                   /usr/lib64/wine/i386-windows /usr/local/lib/wine/i386-windows \
                   /opt/wine*/lib/wine/i386-windows /opt/wine*/lib64/wine/i386-windows; do
    if [ -f "$candidate/kernel32.dll" ]; then
      printf '%s\n' "$candidate"
      return 0
    fi
  done
  return 1
}

# Unix side of winepulse used by 32-bit programs: i386-unix (classic
# multilib Wine) or x86_64-unix (WoW64 Wine).
find_winepulse_unix() {
  pe32="$1"
  winelib="$(dirname "$pe32")"
  for candidate in "$winelib/i386-unix/winepulse.so" "$winelib/x86_64-unix/winepulse.so" \
                   "$(dirname "$winelib")/../lib64/wine/x86_64-unix/winepulse.so" \
                   /usr/lib/wine/x86_64-unix/winepulse.so /usr/lib64/wine/x86_64-unix/winepulse.so \
                   /usr/lib/x86_64-linux-gnu/wine/x86_64-unix/winepulse.so; do
    if [ -f "$candidate" ]; then
      printf '%s\n' "$candidate"
      return 0
    fi
  done
  return 1
}

can_build_dlls=0
proton=""
check_dependencies() {
  missing=0
  say "Checking dependencies (runner: $runner)..."
  if ! command -v python3 >/dev/null 2>&1; then
    say "  MISSING python3"
    missing=1
  else
    say "  ok      python3"
  fi
  if [ "$runner" = proton ]; then
    check_proton || missing=1
  else
    check_wine || missing=1
  fi
  check_toolchain
  if [ "$missing" = 1 ]; then
    say ""
    say "Install the missing packages, for example:"
    distro_hint
    return 1
  fi
  return 0
}

check_proton() {
  proton_missing=0
  if proton="$(find_proton)"; then
    say "  ok      Proton: $proton ($(cut -d' ' -f2 "$proton/version" 2>/dev/null))"
  else
    say "  MISSING Proton (GE-Proton in ~/.local/share/Steam/compatibilitytools.d, or"
    say "          Valve's Proton installed through Steam); pass --proton DIR or use --runner wine"
    proton_missing=1
  fi
  if command -v umu-run >/dev/null 2>&1; then
    say "  ok      umu-run: Proton runs in the Steam Linux Runtime"
  else
    say "  info    umu-run not found: Proton is started directly, without the Steam"
    say "          Linux Runtime (works for GE-Proton; umu-launcher is recommended)"
  fi
  if command -v pactl >/dev/null 2>&1 && ! pactl info >/dev/null 2>&1; then
    warn "no PulseAudio/PipeWire server reachable right now; the game will be silent until one runs"
  fi
  return "$proton_missing"
}

check_toolchain() {
  can_build_dlls=0
  # Same order as tools/dll_toolchain.sh (AN_DLL_TOOLCHAIN=auto).
  if command -v clang >/dev/null 2>&1 && command -v ld.lld >/dev/null 2>&1 &&
     (. "$repo/tools/wine_paths.sh") >/dev/null 2>&1; then
    can_build_dlls=1
    say "  ok      clang, lld and Wine headers for building the DLLs"
  elif command -v i686-w64-mingw32-gcc >/dev/null 2>&1; then
    can_build_dlls=1
    say "  ok      mingw-w64 for building the DLLs"
  else
    say "  info    cannot build the DLLs here (needs mingw-w64, or clang + lld + Wine"
    say "          headers); use --dll-dir with DLLs built elsewhere from this repository"
  fi
}

check_wine() {
  missing=0
  for tool in wine wineboot wineserver; do
    if command -v "$tool" >/dev/null 2>&1; then
      say "  ok      $tool"
    else
      say "  MISSING $tool"
      missing=1
    fi
  done
  if command -v wine >/dev/null 2>&1; then
    version="$(wine --version 2>/dev/null || true)"
    say "  info    $version"
    major="$(printf '%s' "$version" | sed -n 's/^wine-\([0-9]*\).*/\1/p')"
    if [ -n "$major" ] && [ "$major" -lt 7 ]; then
      warn "Wine $major is old; Wine 8 or newer is recommended"
    fi
  fi

  pe32="$(find_wine_pe32 || true)"
  if [ -n "$pe32" ]; then
    say "  ok      32-bit Windows support ($pe32)"
  else
    say "  MISSING 32-bit Windows support of Wine (i386-windows/kernel32.dll)"
    missing=1
  fi

  if [ -n "$pe32" ]; then
    # Up to Wine 10 the PE side is winepulse.drv; Wine 11 folded the audio
    # drivers into mmdevapi.dll. The Unix side is winepulse.so in both cases.
    if { [ -f "$pe32/winepulse.drv" ] || [ -f "$pe32/mmdevapi.dll" ]; } &&
       pulse_unix="$(find_winepulse_unix "$pe32")"; then
      # Wine's own ntdll.so is resolved at run time; only libpulse matters.
      if command -v ldd >/dev/null 2>&1 && ldd "$pulse_unix" 2>/dev/null | grep -v "ntdll.so" | grep -q "not found"; then
        say "  MISSING libraries for Wine's PulseAudio driver:"
        ldd "$pulse_unix" | grep -v "ntdll.so" | grep "not found" | sed 's/^/          /'
        say "          (32-bit libpulse for classic multilib Wine, e.g. lib32-libpulse / libpulse0:i386 / pulseaudio-libs.i686)"
        missing=1
      else
        say "  ok      Wine PulseAudio/PipeWire driver ($pulse_unix)"
      fi
    else
      say "  MISSING Wine PulseAudio driver (winepulse) - music and sound would be silent"
      say "          (Fedora: wine-pulseaudio.i686; Debian: part of wine32:i386)"
      missing=1
    fi
    for dll in ddraw.dll dsound.dll msvfw32.dll ir50_32.dll; do
      if [ ! -f "$pe32/$dll" ]; then
        say "  MISSING Wine 32-bit $dll"
        missing=1
      fi
    done
  fi
  if command -v pactl >/dev/null 2>&1; then
    if pactl info >/dev/null 2>&1; then
      say "  ok      PulseAudio/PipeWire server reachable"
    else
      warn "no PulseAudio/PipeWire server reachable right now; the game will be silent until one runs"
    fi
  fi
  return "$missing"
}

find_proton() {
  AN_PROTON="$proton_arg" XDG_DATA_HOME="$data_home" sh "$repo/linux/alien-nations" --find-proton
}

# Extract the largest PNG from the GOG .ico (no external tools needed); fall
# back to ImageMagick or icotool for BMP-only icons.
make_icon() {
  ico="$1"
  out="$2"
  mkdir -p "$(dirname "$out")"
  if python3 -I - "$ico" "$out" <<'EOF'
import struct, sys
data = open(sys.argv[1], "rb").read()
reserved, kind, count = struct.unpack_from("<HHH", data, 0)
if reserved != 0 or kind != 1:
    sys.exit(1)
best = None
for index in range(count):
    width, height, _, _, _, _, size, offset = struct.unpack_from("<BBBBHHII", data, 6 + 16 * index)
    blob = data[offset:offset + size]
    if blob.startswith(b"\x89PNG"):
        pixels = (width or 256) * (height or 256)
        if best is None or pixels > best[0]:
            best = (pixels, blob)
if best is None:
    sys.exit(1)
open(sys.argv[2], "wb").write(best[1])
EOF
  then
    return 0
  fi
  if command -v magick >/dev/null 2>&1; then
    magick "$ico[0]" "$out" && return 0
  elif command -v convert >/dev/null 2>&1; then
    convert "$ico[0]" "$out" && return 0
  elif command -v icotool >/dev/null 2>&1; then
    icotool -x -i 1 -o "$out" "$ico" && return 0
  fi
  return 1
}

# Stops processes still running in the game's prefixes.
stop_prefixes() {
  if [ -d "$base/prefix" ] && command -v wineserver >/dev/null 2>&1; then
    WINEPREFIX="$base/prefix" wineserver -k 2>/dev/null || true
  fi
  if [ -d "$base/proton-prefix" ]; then
    used="$(sed -n 's/^AN_PROTON="\(.*\)"$/\1/p' "$base/runner.conf" 2>/dev/null || true)"
    if [ -n "$used" ] && [ -x "$used/files/bin/wineserver" ]; then
      WINEPREFIX="$base/proton-prefix" "$used/files/bin/wineserver" -k 2>/dev/null || true
    fi
  fi
}

uninstall() {
  purge="$1"
  if [ -d "$base" ]; then
    stop_prefixes
    if [ "$purge" != 1 ] && [ -d "$game/savegames" ] && [ -n "$(ls -A "$game/savegames" 2>/dev/null)" ]; then
      backup="$data_home/alien-nations-savegames-$(date +%Y%m%d-%H%M%S)"
      cp -a "$game/savegames" "$backup"
      say "Savegames kept in $backup"
    fi
    # Only our own directory; symlinks to the GOG folder are removed, not followed.
    rm -rf -- "$base"
    say "Removed $base"
  fi
  for file in "$launcher" "$desktop_file" "$icon_file"; do
    if [ -e "$file" ] || [ -L "$file" ]; then
      rm -f -- "$file"
      say "Removed $file"
    fi
  done
  if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$data_home/applications" >/dev/null 2>&1 || true
  fi
  say "Alien Nations was uninstalled. Your GOG folder was not touched."
}

# ---- argument parsing ----
mode=install
runner=""
proton_arg=""
link=0
purge=0
dll_dir=""
source_dir=""
while [ $# -gt 0 ]; do
  case "$1" in
    --runner) shift; [ $# -gt 0 ] || die "--runner needs proton or wine"; runner="$1" ;;
    --runner=*) runner="${1#--runner=}" ;;
    --proton) shift; [ $# -gt 0 ] || die "--proton needs a directory"; proton_arg="$1" ;;
    --link) link=1 ;;
    --dll-dir) shift; [ $# -gt 0 ] || die "--dll-dir needs a directory"; dll_dir="$1" ;;
    --check) mode=check ;;
    --uninstall) mode=uninstall ;;
    --purge) purge=1 ;;
    -h|--help) usage; exit 0 ;;
    -*) usage >&2; die "unknown option: $1" ;;
    *) [ -z "$source_dir" ] || die "only one game directory may be given"; source_dir="$1" ;;
  esac
  shift
done

if [ -n "$proton_arg" ]; then
  [ -f "$proton_arg/proton" ] || die "not a Proton installation (no proton script): $proton_arg"
  proton_arg="$(cd "$proton_arg" && pwd)"
fi
if [ -z "$runner" ]; then
  if find_proton >/dev/null 2>&1; then runner=proton; else runner=wine; fi
fi
case "$runner" in
  proton|wine) ;;
  *) die "--runner must be proton or wine" ;;
esac

case "$mode" in
  uninstall) uninstall "$purge"; exit 0 ;;
  check) check_dependencies; exit $? ;;
esac

[ -n "$source_dir" ] || { usage >&2; die "the GOG game directory is required"; }
[ -d "$source_dir" ] || die "not a directory: $source_dir"
source_dir="$(cd "$source_dir" && pwd)"
if [ ! -f "$source_dir/Bin/AN.exe" ] && [ -f "$source_dir/AN.exe" ] && [ -d "$source_dir/../Data" ]; then
  source_dir="$(cd "$source_dir/.." && pwd)"
fi
[ -f "$source_dir/Bin/AN.exe" ] || die "Bin/AN.exe not found in $source_dir (expected the GOG game folder)"
[ -d "$source_dir/Data" ] || die "Data/ not found in $source_dir"
[ -d "$source_dir/Bin/music" ] || warn "Bin/music not found: the game will run without music"
case "$source_dir" in
  "$base"|"$base"/*) die "the game directory must be the original GOG folder, not $base" ;;
esac

check_dependencies || die "dependencies are missing (see above)"
if [ -n "$dll_dir" ]; then
  for dll in oggmm.dll anvid.dll annet.dll antrace.dll; do
    [ -f "$dll_dir/$dll" ] || die "$dll not found in $dll_dir"
  done
elif [ "$can_build_dlls" != 1 ]; then
  die "cannot build the DLLs here; install mingw-w64 or pass --dll-dir with prebuilt DLLs"
fi

# Verify the executable before touching anything.
python3 -I - "$source_dir/Bin/AN.exe" "$repo/tools" <<'EOF' || die "AN.exe is not the supported GOG build (see message above)"
import hashlib, sys
sys.path.insert(0, sys.argv[2])
import patch_resolution
digest = hashlib.sha256(open(sys.argv[1], "rb").read()).hexdigest()
if digest != patch_resolution.ORIGINAL_SHA256:
    print(f"unsupported AN.exe SHA-256 {digest}; expected {patch_resolution.ORIGINAL_SHA256}", file=sys.stderr)
    sys.exit(1)
EOF

say ""
say "Installing into $base"
stop_prefixes
mkdir -p "$base" "$logs"

# ---- game files ----
if [ -d "$game" ]; then
  if [ -d "$game/savegames" ]; then
    mv "$game/savegames" "$base/savegames.keep"
  fi
  rm -rf -- "$game"
fi
mkdir -p "$game/Bin"
if [ "$link" = 1 ]; then
  for entry in "$source_dir"/* "$source_dir"/Bin/*; do
    name="$(basename "$entry")"
    case "$entry" in
      "$source_dir/Bin") continue ;;
      "$source_dir"/Bin/*) ln -s "$entry" "$game/Bin/$name" ;;
      *) ln -s "$entry" "$game/$name" ;;
    esac
  done
  say "Linked the game files from $source_dir"
else
  for entry in "$source_dir"/*; do
    [ "$(basename "$entry")" = Bin ] && continue
    cp -a "$entry" "$game/"
  done
  cp -a "$source_dir/Bin/." "$game/Bin/"
  say "Copied the game files from $source_dir"
fi
if [ -d "$base/savegames.keep" ]; then
  rm -rf -- "$game/savegames"
  mv "$base/savegames.keep" "$game/savegames"
  say "Kept the existing savegames"
else
  # A symlinked savegames folder would write into the GOG folder; use our own
  # copy instead. A copied folder (copy mode) is kept as it is.
  if [ -L "$game/savegames" ]; then
    target="$(readlink -f "$game/savegames")"
    rm -f -- "$game/savegames"
    if [ -d "$target" ]; then
      cp -a "$target" "$game/savegames"
    fi
  fi
  mkdir -p "$game/savegames"
fi

# ---- patched executable and DLLs ----
python3 "$repo/tools/patch_widescreen.py" --view --net --audio \
  --source "$source_dir/Bin/AN.exe" --output "$game/Bin/AN-patched.exe" >/dev/null
python3 "$repo/tools/patch_widescreen.py" --view --net --audio --debug \
  --source "$source_dir/Bin/AN.exe" --output "$game/Bin/AN-patched-debug.exe" >/dev/null
if [ -n "$dll_dir" ]; then
  cp "$dll_dir/oggmm.dll" "$dll_dir/anvid.dll" "$dll_dir/annet.dll" "$dll_dir/antrace.dll" "$game/Bin/"
else
  sh "$repo/tools/build_oggmm.sh" "$game/Bin/oggmm.dll" >/dev/null
  sh "$repo/tools/build_anvid.sh" "$game/Bin/anvid.dll" >/dev/null
  sh "$repo/tools/build_annet.sh" "$game/Bin/annet.dll" >/dev/null
  sh "$repo/tools/build_antrace.sh" "$game/Bin/antrace.dll" >/dev/null
fi
say "Built AN-patched.exe (widescreen, UI scale/zoom, TCP multiplayer, OGG music) and the proxy DLLs"

# ---- prefix ----
# Wine Mono/Gecko are not needed; disabling them also avoids install prompts
# and downloads during wineboot. winemenubuilder is disabled so Wine does not
# add file associations, MIME types and menu entries to the user's desktop.
export WINEDLLOVERRIDES="mscoree=;mshtml=;winemenubuilder.exe=d"
export WINEDEBUG=-all
if [ "$runner" = proton ]; then
  prefix="$base/proton-prefix"
  mkdir -p "$prefix"
  # umu-run and a plain "proton run" both find the prefix through pfx.
  [ -e "$prefix/pfx" ] || ln -s . "$prefix/pfx"
  if [ ! -f "$prefix/system.reg" ]; then
    say "Creating the Proton prefix with $(basename "$proton") (this takes a moment)..."
    (
      unset DISPLAY WAYLAND_DISPLAY
      export WINEPREFIX="$prefix"
      if command -v umu-run >/dev/null 2>&1; then
        GAMEID=umu-0 PROTONPATH="$proton" umu-run wineboot -u
      else
        steam_root="$HOME/.steam/root"
        [ -d "$steam_root" ] || steam_root="$data_home/Steam"
        STEAM_COMPAT_DATA_PATH="$prefix" STEAM_COMPAT_CLIENT_INSTALL_PATH="$steam_root" \
          "$proton/proton" run wineboot -u
      fi
    ) >"$logs/prefix.log" 2>&1 || die "Proton prefix setup failed, see $logs/prefix.log"
    say "Created the Proton prefix"
  fi
  {
    echo "AN_RUNNER=proton"
    printf 'AN_PROTON="%s"\n' "$proton"
  } >"$base/runner.conf"
else
  prefix="$base/prefix"
  if [ ! -f "$prefix/system.reg" ]; then
    say "Creating the Wine prefix (this takes a moment)..."
    arch=win32
    if ! WINEPREFIX="$prefix" WINEARCH=win32 wineboot -i >"$logs/wineboot.log" 2>&1 ||
       [ ! -f "$prefix/system.reg" ]; then
      # WoW64-only Wine (e.g. Arch's wine 9+) cannot create win32 prefixes;
      # it runs 32-bit programs in a 64-bit prefix instead.
      rm -rf -- "$prefix"
      arch=win64
      WINEPREFIX="$prefix" WINEARCH=win64 wineboot -i >>"$logs/wineboot.log" 2>&1 ||
        die "wineboot failed, see $logs/wineboot.log"
    fi
    WINEPREFIX="$prefix" wineserver -w || true
    say "Created a $arch Wine prefix"
  fi
  echo "AN_RUNNER=wine" >"$base/runner.conf"
fi
[ -d "$prefix/drive_c/windows" ] || die "prefix is incomplete: $prefix"

# Search paths of the game (the launcher rewrites this file on every start):
# Wine maps the Unix root to Z:.
windows_path="Z:$(printf '%s' "$game" | tr '/' '\\')\\"
printf '[SearchPaths]\r\nHDDSearchPath=%s\r\nCDSearchPath=%s\r\n' "$windows_path" "$windows_path" \
  >"$prefix/drive_c/windows/AlienNations_usa.ini"
say "Wrote C:\\windows\\AlienNations_usa.ini"

# ---- launcher, desktop entry, icon ----
mkdir -p "$bin_dir" "$(dirname "$desktop_file")"
cp "$repo/linux/alien-nations" "$launcher"
chmod 755 "$launcher"
icon_value=alien-nations
ico="$(ls "$source_dir"/goggame-*.ico 2>/dev/null | head -n 1 || true)"
if [ -n "$ico" ] && make_icon "$ico" "$icon_file"; then
  icon_value="$icon_file"
else
  warn "could not create an icon from the GOG .ico"
fi
runner_name=Wine
[ "$runner" = proton ] && runner_name=Proton
cat >"$desktop_file" <<EOF
[Desktop Entry]
Type=Application
Version=1.0
Name=Alien Nations
Name[de]=Die Völker
GenericName=Strategy game
Comment=Alien Nations (GOG) with widescreen and OGG music patches, running in $runner_name
Comment[de]=Die Völker (GOG) mit Widescreen- und OGG-Musik-Patch unter $runner_name
Exec="$launcher"
Icon=$icon_value
Terminal=false
Categories=Game;StrategyGame;
StartupNotify=true
StartupWMClass=an-patched.exe
EOF
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database "$(dirname "$desktop_file")" >/dev/null 2>&1 || true
fi

cat >"$base/install-info.txt" <<EOF
source=$source_dir
mode=$([ "$link" = 1 ] && echo link || echo copy)
runner=$runner
repository=$repo
installed=$(date -Iseconds)
EOF

say ""
say "Done. Start the game from the application menu (Alien Nations) or with:"
say "  $launcher"
case ":$PATH:" in
  *":$bin_dir:"*) ;;
  *) say "(Note: $bin_dir is not in your PATH.)" ;;
esac
say "Options: alien-nations --help"
say ""
say "Steam (optional, e.g. Steam Deck/Big Picture): add a non-Steam game with"
say "  Target:         \"$game/Bin/AN-patched.exe\""
say "  Start in:       \"$game/Bin/\""
say "  Launch options: $launcher --steam %command%"
say "and choose Proton or GE-Proton under Properties > Compatibility."
