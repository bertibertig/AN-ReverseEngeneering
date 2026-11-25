# Shared by the DLL build scripts (sourced, POSIX sh).
# Finds the Wine Windows headers and the 32-bit PE import libraries.
# Override with WINE_INCLUDE=... and WINE_LIBDIR=... if detection fails.

find_wine_include() {
  if [ -n "${WINE_INCLUDE:-}" ]; then
    printf '%s\n' "$WINE_INCLUDE"
    return 0
  fi
  for candidate in /usr/include/wine/windows /usr/include/wine/wine/windows \
                   /usr/local/include/wine/windows /opt/wine*/include/wine/windows; do
    if [ -f "$candidate/windows.h" ]; then
      printf '%s\n' "$candidate"
      return 0
    fi
  done
  return 1
}

find_wine_libdir() {
  if [ -n "${WINE_LIBDIR:-}" ]; then
    printf '%s\n' "$WINE_LIBDIR"
    return 0
  fi
  for candidate in /usr/lib/wine/i386-windows /usr/lib32/wine/i386-windows \
                   /usr/lib/i386-linux-gnu/wine/i386-windows \
                   /usr/lib/x86_64-linux-gnu/wine/i386-windows \
                   /usr/lib64/wine/i386-windows /usr/local/lib/wine/i386-windows \
                   /opt/wine*/lib/wine/i386-windows /opt/wine*/lib64/wine/i386-windows; do
    if [ -f "$candidate/libkernel32.a" ] && [ -f "$candidate/libwinecrt0.a" ]; then
      printf '%s\n' "$candidate"
      return 0
    fi
  done
  return 1
}

wine_include="$(find_wine_include)" || {
  echo "Wine Windows headers (windows.h) not found; install the Wine development package or set WINE_INCLUDE" >&2
  exit 3
}
wine_libdir="$(find_wine_libdir)" || {
  echo "Wine 32-bit import libraries (i386-windows/libkernel32.a) not found; install the Wine development package or set WINE_LIBDIR" >&2
  exit 3
}
compiler_include="$(clang -print-resource-dir)/include"
