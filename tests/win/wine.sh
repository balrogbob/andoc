#!/bin/sh
# Runs a Windows x86_64 program under Wine for tests: tests/win/wine.sh prog.exe [args]
# Exit status is the program's. Uses a private prefix under tests/out/ and, on
# hosts where Wine 9.0 aborts at startup, the shim in wine-freeshim.c.
here=$(cd "$(dirname "$0")" && pwd)
out="$here/../out/win"
mkdir -p "$out"
wine=${WINE:-$(command -v wine64 || echo /usr/lib/wine/wine64)}
[ -x "$wine" ] || { echo "wine.sh: no wine64 found (install wine64)" >&2; exit 127; }
shim="$out/wine-freeshim.so"
if [ ! -f "$shim" ] || [ "$here/wine-freeshim.c" -nt "$shim" ]; then
  ${HOSTCC:-cc} -shared -fPIC -O2 "$here/wine-freeshim.c" -o "$shim" -ldl || exit 127
fi
export WINEPREFIX="${WINEPREFIX:-$out/prefix}" WINEDEBUG="${WINEDEBUG:--all}"
LD_PRELOAD="$shim${LD_PRELOAD:+:$LD_PRELOAD}" exec "$wine" "$@"
