#!/bin/sh
# Prepares a release: checks the tree, builds the packages locally, writes
# the release notes into an annotated tag and pushes it. The tag starts
# .github/workflows/release.yml, which builds and publishes the release.
#
#   sh tools/release.sh VERSION [--notes FILE] [--dry-run] [--yes]
#
#   VERSION     X.Y, X.Y.Z or with suffix (1.2-rc1 = pre-release); "v" optional
#   --notes F   release notes (Markdown) from F; otherwise a draft from the
#               commits since the last tag is opened in $EDITOR
#   --dry-run   check, build and show the notes; no tag, no push
#   --yes       push without asking
set -eu

usage() { sed -n '2,13p' "$0" | sed 's/^# \{0,1\}//'; exit 2; }

version="" notes_file="" dry=0 yes=0
while [ $# -gt 0 ]; do
  case "$1" in
    --notes) [ $# -ge 2 ] || usage; notes_file="$2"; shift ;;
    --dry-run) dry=1 ;;
    --yes) yes=1 ;;
    -h|--help) usage ;;
    -*) echo "unknown option: $1" >&2; usage ;;
    *) [ -z "$version" ] || usage; version="$1" ;;
  esac
  shift
done
[ -n "$version" ] || usage
tag="v${version#v}"
echo "$tag" | grep -Eq '^v[0-9]+\.[0-9]+(\.[0-9]+)?(-[0-9A-Za-z.]+)?$' ||
  { echo "version must be X.Y, X.Y.Z or X.Y.Z-suffix: $version" >&2; exit 2; }
[ -z "$notes_file" ] || [ -f "$notes_file" ] || { echo "notes file not found: $notes_file" >&2; exit 2; }

repo="$(cd "$(dirname "$0")/.." && pwd)"
cd "$repo"
die() { echo "release: $*" >&2; exit 1; }

branch="$(git symbolic-ref --short HEAD 2>/dev/null || echo detached)"
[ "$branch" = main ] || die "not on main (on $branch)"
[ -z "$(git status --porcelain --untracked-files=no)" ] || die "uncommitted changes; commit or stash them first"
git fetch --quiet --tags origin main
[ "$(git rev-parse HEAD)" = "$(git rev-parse origin/main)" ] ||
  die "main differs from origin/main; push or pull first"
if git rev-parse -q --verify "refs/tags/$tag" >/dev/null; then die "tag $tag exists already"; fi

echo "== building packages"
AN_DLL_TOOLCHAIN="${AN_DLL_TOOLCHAIN:-mingw}" AN_VERSION="$tag" sh tools/make_package.sh

work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
notes="$work/notes.md"
if [ -n "$notes_file" ]; then
  cp "$notes_file" "$notes"
else
  last="$(git describe --tags --abbrev=0 2>/dev/null || true)"
  range="${last:+$last..}HEAD"
  {
    echo "## Changes${last:+ since $last}"
    echo
    # Checklist commits only update PLAYTEST.md.
    git log --no-merges --reverse --format='- %s' "$range" | grep -v '^- Checklist:' || true
    echo
    echo "## Installation"
    echo
    echo "- Windows 7/10/11: unpack alien-nations-patch-$tag-windows.zip, run patch.cmd."
    echo "- Windows XP: unpack alien-nations-patch-$tag-windows-xp.zip, run patch-xp.cmd."
    echo "- Linux/Proton: unpack alien-nations-patch-$tag-linux.tar.gz, run sh patch.sh GAME_DIR."
    echo
    echo "No game files are included; the patch needs an installed game (GOG or Gold 3.03)."
  } >"$notes"
  if [ "$dry" = 0 ] && [ -t 0 ]; then
    "${VISUAL:-${EDITOR:-vi}}" "$notes"
  fi
fi
[ -s "$notes" ] || die "release notes are empty"

echo "== release notes for $tag"
cat "$notes"
echo "=="
if [ "$dry" = 1 ]; then
  echo "dry run: no tag created"
  exit 0
fi

if [ "$yes" = 0 ]; then
  printf 'Tag %s at %s and push it? [y/N] ' "$tag" "$(git rev-parse --short HEAD)"
  read -r answer
  case "$answer" in y|Y|yes|j|J|ja) ;; *) echo "aborted"; exit 1 ;; esac
fi

# verbatim: keep Markdown headings (# lines) in the tag message.
{ echo "Alien Nations patch $tag"; echo; cat "$notes"; } >"$work/message"
git tag -a --cleanup=verbatim -F "$work/message" "$tag"
git push origin "refs/tags/$tag"
echo "pushed $tag; the Release workflow builds and publishes it:"
echo "  gh run watch \$(gh run list --workflow release.yml --limit 1 --json databaseId -q '.[0].databaseId')"
