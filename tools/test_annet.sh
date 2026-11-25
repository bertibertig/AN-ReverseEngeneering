#!/bin/sh
# Build annet.dll and its test, and run a host with two clients (and a third
# that is too late) under Wine. Needs no game files. Silent, no window.
#
#   sh tools/test_annet.sh          all on this computer (loopback)
#   sh tools/test_annet.sh --lan    every player in a network namespace of its
#                                   own on a bridge with delay and packet loss
#                                   (needs unprivileged user namespaces, ip, tc)
set -eu
if [ "${1:-}" = --lan ] && [ -z "${AN_TEST_LAN:-}" ]; then
  AN_TEST_LAN=1 exec unshare -Urnm sh "$0" --lan
fi
repo="$(cd "$(dirname "$0")/.." && pwd)"
cd "$repo"
run_dir="$(mktemp -d "${TMPDIR:-/tmp}/annet-test.XXXXXX")"
export WINEPREFIX="$run_dir/prefix" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree=;mshtml=;winemenubuilder.exe=d"
cleanup() {
  for prefix in "$run_dir"/prefix*; do
    WINEPREFIX="$prefix" wineserver -k 2>/dev/null || true
  done
  rm -rf "$run_dir"
}
trap cleanup EXIT INT TERM
unset DISPLAY WAYLAND_DISPLAY

sh tools/build_annet.sh "$run_dir/annet.dll" >/dev/null
. "$repo/tools/wine_paths.sh"
clang --target=i686-windows-gnu -O1 -fno-builtin -o "$run_dir/test_annet.exe" net/test_annet.c \
  -I"$wine_include" -isystem /usr/include -isystem "$compiler_include" \
  -fuse-ld=lld -Wall -Wextra -nostdlib -Wl,--entry,_test_entry@4 -Wl,--subsystem,console \
  "$wine_libdir"/libwinecrt0.a "$wine_libdir"/libkernel32.a "$wine_libdir"/libuser32.a
cd "$run_dir"
wineboot -u >/dev/null 2>&1
[ -n "${AN_NET_TRACE:-}" ] && export AN_NET_TRACE
start() { # role seconds
  if [ -n "${AN_TEST_LAN:-}" ]; then
    cp -a "$run_dir/prefix" "$run_dir/prefix-$1"
    ( export WINEPREFIX="$run_dir/prefix-$1"
      exec ip netns exec "an-$1" timeout "$2" wine test_annet.exe "$1" >"$1.txt" 2>&1 ) &
  else
    timeout "$2" wine test_annet.exe "$1" >"$1.txt" 2>&1 &
  fi
}
if [ -n "${AN_TEST_LAN:-}" ]; then
  wineserver -w
  mount -t tmpfs tmpfs /run
  ip link add br0 type bridge
  ip link set br0 up
  number=1
  for role in host 1 2 late; do
    ip netns add "an-$role"
    ip link add "v$number" type veth peer name eth0 netns "an-$role"
    ip link set "v$number" master br0
    ip link set "v$number" up
    ip -n "an-$role" address add "10.77.0.$number/24" broadcast 10.77.0.255 dev eth0
    ip -n "an-$role" link set eth0 up
    ip -n "an-$role" link set lo up
    tc -n "an-$role" qdisc add dev eth0 root netem delay 15ms 5ms loss 2% ||
      echo "note: no netem, the network is without delay and loss"
    number=$((number + 1))
  done
fi
start host 100; host=$!
sleep 2
start 1 80; c1=$!
start 2 80; c2=$!
sleep 4
start late 30; late=$!
failed=0
for pid in $host $c1 $c2 $late; do wait "$pid" || failed=1; done
cat host.txt 1.txt 2.txt late.txt
[ -f AN-net.log ] && cp AN-net.log "${AN_NET_LOG_COPY:-/dev/null}"
[ "$failed" = 0 ] && echo "annet: all tests passed" || echo "annet: FAILED"
exit "$failed"
