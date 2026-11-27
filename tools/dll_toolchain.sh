# Shared by build_oggmm.sh and build_antrace.sh (sourced, POSIX sh).
# Picks the compiler for the game's proxy DLLs:
#
#   clang  clang + lld with the Wine headers and import libraries
#          (imports only kernel32/user32/winmm; the original setup)
#   mingw  i686-w64-mingw32-gcc (mingw-w64); needs no Wine at all. Linked
#          without any C runtime (-nostdlib, DllMain as entry point), like
#          the clang build, so the DLLs also load on Windows XP
#
# AN_DLL_TOOLCHAIN=clang|mingw forces one; the default (auto) prefers clang
# when the Wine headers are installed and falls back to mingw-w64.
#
# Provides: dll_toolchain (clang|mingw) and
#   build_dll OUTPUT DEFFILE "CFLAGS" SOURCE... -- LIB...
#   build_exe OUTPUT "CFLAGS" SOURCE... -- LIB...   (console program, see below)
# where LIB is a plain DLL name (kernel32, user32, winmm).

dll_repo="$(cd "$(dirname "$0")/.." && pwd)"

have_clang_wine() {
  command -v clang >/dev/null 2>&1 && command -v ld.lld >/dev/null 2>&1 &&
    (. "$dll_repo/tools/wine_paths.sh") >/dev/null 2>&1
}

case "${AN_DLL_TOOLCHAIN:-auto}" in
  clang) dll_toolchain=clang ;;
  mingw) dll_toolchain=mingw ;;
  auto)
    if have_clang_wine; then
      dll_toolchain=clang
    elif command -v i686-w64-mingw32-gcc >/dev/null 2>&1; then
      dll_toolchain=mingw
    else
      echo "no DLL toolchain: install clang + lld + Wine development files, or mingw-w64 (i686-w64-mingw32-gcc)" >&2
      exit 3
    fi ;;
  *) echo "AN_DLL_TOOLCHAIN must be clang, mingw or auto" >&2; exit 2 ;;
esac
if [ "$dll_toolchain" = clang ]; then
  . "$dll_repo/tools/wine_paths.sh"
elif ! command -v i686-w64-mingw32-gcc >/dev/null 2>&1; then
  echo "i686-w64-mingw32-gcc not found (mingw-w64)" >&2
  exit 3
fi

build_dll() {
  out="$1"; def="$2"; cflags="$3"; shift 3
  sources=""
  while [ $# -gt 0 ] && [ "$1" != "--" ]; do
    sources="$sources $1"; shift
  done
  [ $# -gt 0 ] && shift
  libs="$*"
  if [ "$dll_toolchain" = clang ]; then
    lib_files=""
    for lib in $libs; do lib_files="$lib_files $wine_libdir/lib$lib.a"; done
    # shellcheck disable=SC2086
    clang $cflags --target=i686-windows-gnu -march=i686 -shared \
      -o "$out" $sources "$def" \
      -I"$wine_include" \
      -isystem /usr/include \
      -isystem "$compiler_include" \
      -L"$wine_libdir" \
      -fuse-ld=lld \
      -Wall -Wextra -Wno-unused-parameter \
      -nostdlib \
      -Wl,--major-os-version,5,--minor-os-version,1 \
      -Wl,--major-subsystem-version,5,--minor-subsystem-version,1 \
      "$wine_libdir"/libwinecrt0.a $lib_files
  else
    lib_flags=""
    for lib in $libs; do lib_flags="$lib_flags -l$lib"; done
    # The sources define the winmm/msvfw32 functions they forward, which
    # mingw's headers declare as dllimport; that is intended here.
    # shellcheck disable=SC2086
    # No C runtime: the Universal CRT (mingw's default on some systems) is
    # missing on Windows XP, and the sources need none. libgcc only supplies
    # compiler helpers (64-bit division).
    i686-w64-mingw32-gcc $cflags -shared -O2 \
      -o "$out" $sources "$def" \
      -Wall -Wextra -Wno-unused-parameter -Wno-attributes -Wno-unknown-pragmas \
      -nostdlib -fno-builtin -fno-tree-loop-distribute-patterns -Wl,-e,_DllMain@12 \
      -Wl,--enable-stdcall-fixup \
      -Wl,--major-os-version,5,--minor-os-version,1 \
      -Wl,--major-subsystem-version,5,--minor-subsystem-version,1 \
      $lib_flags -lgcc
  fi
}

# build_exe OUTPUT "CFLAGS" SOURCE... -- LIB...
# A console program without C runtime; entry point: void __stdcall entry(void).
build_exe() {
  out="$1"; cflags="$2"; shift 2
  sources=""
  while [ $# -gt 0 ] && [ "$1" != "--" ]; do
    sources="$sources $1"; shift
  done
  [ $# -gt 0 ] && shift
  libs="$*"
  if [ "$dll_toolchain" = clang ]; then
    lib_files=""
    for lib in $libs; do lib_files="$lib_files $wine_libdir/lib$lib.a"; done
    # shellcheck disable=SC2086
    clang $cflags --target=i686-windows-gnu -march=i686 -mconsole -s \
      -o "$out" $sources \
      -I"$wine_include" \
      -isystem /usr/include \
      -isystem "$compiler_include" \
      -fuse-ld=lld \
      -Wall -Wextra -Wno-unused-parameter \
      -nostdlib -Wl,--entry,_entry@0 \
      -Wl,--major-os-version,5,--minor-os-version,1 \
      -Wl,--major-subsystem-version,5,--minor-subsystem-version,1 \
      $lib_files
  else
    lib_flags=""
    for lib in $libs; do lib_flags="$lib_flags -l$lib"; done
    # shellcheck disable=SC2086
    i686-w64-mingw32-gcc $cflags -mconsole -O2 -s \
      -o "$out" $sources \
      -Wall -Wextra -Wno-unused-parameter \
      -nostdlib -fno-builtin -fno-tree-loop-distribute-patterns -Wl,-e,_entry@0 \
      -Wl,--major-os-version,5,--minor-os-version,1 \
      -Wl,--major-subsystem-version,5,--minor-subsystem-version,1 \
      $lib_flags -lgcc
  fi
}
