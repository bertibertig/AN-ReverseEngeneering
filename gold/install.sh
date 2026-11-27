#!/bin/sh
# Installs Die Völker - Gold Edition from this package (Linux, Proton or Wine).
#
#   sh install.sh               install (or update) and add a menu entry
#   sh install.sh --uninstall   remove it again (savegames are copied first)
#   sh install.sh --purge       remove it including the savegames
#
# The game goes to ~/.local/share/die-voelker-gold/game, the launcher to
# ~/.local/bin/die-voelker-gold. No CD is needed: this is the Flexbox release
# (2001), which has no copy protection, with the music of the Gold CD as OGG.
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
data_home="${XDG_DATA_HOME:-$HOME/.local/share}"
home="${DVG_HOME:-$data_home/die-voelker-gold}"
bin_dir="$HOME/.local/bin"
launcher="$bin_dir/die-voelker-gold"
desktop="$data_home/applications/die-voelker-gold.desktop"
icon="$data_home/icons/hicolor/48x48/apps/die-voelker-gold.png"

say() { printf '%s\n' "$*"; }
die() { printf 'error: %s\n' "$*" >&2; exit 1; }

keep_savegames() {
  saves="$home/game/savegames"
  if [ -d "$saves" ] && [ -n "$(ls -A "$saves" 2>/dev/null)" ]; then
    backup="$data_home/die-voelker-gold-savegames-$(date +%Y%m%d-%H%M%S)"
    cp -r "$saves" "$backup"
    say "Savegames copied to $backup"
  fi
}

case "${1:-}" in
  --uninstall|--purge)
    [ "$1" = --purge ] || keep_savegames
    rm -rf -- "$home" "$launcher" "$desktop" "$icon"
    say "Removed Die Völker Gold."
    exit 0 ;;
  -h|--help) sed -n '2,11p' "$0"; exit 0 ;;
  "") ;;
  *) die "unknown option: $1" ;;
esac

[ -f "$here/game/bin/dvge.exe" ] || die "no game/bin/dvge.exe next to this script"
if [ -f "$here/SHA256SUMS" ] && command -v sha256sum >/dev/null 2>&1; then
  say "Checking the package..."
  (cd "$here" && sha256sum --quiet -c SHA256SUMS) || die "package files are damaged"
fi

# An update keeps savegames and settings.
saves=""
if [ -d "$home/game/savegames" ]; then
  saves="$(mktemp -d)"
  cp -r "$home/game/savegames/." "$saves/"
fi
rm -rf "$home/game"
mkdir -p "$home"
say "Copying the game to $home/game ..."
cp -r "$here/game" "$home/game"
if [ -n "$saves" ]; then
  cp -r "$saves/." "$home/game/savegames/"
  rm -rf "$saves"
fi
chmod -R u+w "$home/game"

mkdir -p "$bin_dir" "$(dirname "$desktop")"
install -m 755 "$here/die-voelker-gold" "$launcher"
if [ -f "$here/die-voelker-gold.png" ]; then
  mkdir -p "$(dirname "$icon")"
  cp "$here/die-voelker-gold.png" "$icon"
fi
cat >"$desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=Die Völker Gold Edition
Comment=Aufbaustrategie (1999/2001)
Exec=$launcher
Icon=die-voelker-gold
Categories=Game;StrategyGame;
Terminal=false
DESKTOP

if proton="$(sh "$launcher" --find-proton 2>/dev/null)"; then
  say "Runner: Proton ($proton)"
elif command -v wine >/dev/null 2>&1; then
  say "Runner: Wine (no Proton found)"
else
  say "Warning: neither Proton nor Wine found; install GE-Proton or Wine before starting."
fi
case ":$PATH:" in *":$bin_dir:"*) ;; *) say "Note: $bin_dir is not in PATH; start with $launcher" ;; esac
say "Done. Start with: die-voelker-gold (or from the application menu)"
