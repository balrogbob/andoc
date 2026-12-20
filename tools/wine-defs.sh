#!/bin/sh
# Regenerates runtime/windows/lib/*.def from the PE DLLs that Wine ships.
#
#   tools/wine-defs.sh [WINE_DLL_DIR]
#
# WINE_DLL_DIR defaults to /usr/lib/x86_64-linux-gnu/wine/x86_64-windows (the
# Debian/Ubuntu wine64 package). Needs tools/dllexports (built by `make tools`).
# DLLs that Wine does not ship are skipped with a note.
set -e
here=$(cd "$(dirname "$0")" && pwd)
dir=${1:-/usr/lib/x86_64-linux-gnu/wine/x86_64-windows}
out="$here/../runtime/windows/lib"
tool="$here/dllexports"
[ -x "$tool" ] || { echo "wine-defs.sh: build $tool first (make tools)" >&2; exit 1; }
mkdir -p "$out"
for d in ucrtbase kernel32 user32 gdi32 advapi32 shell32 shcore ole32 oleaut32 combase \
         rpcrt4 ws2_32 wsock32 mswsock comdlg32 comctl32 winmm imm32 shlwapi msvcrt \
         ntdll bcrypt crypt32 dwmapi uxtheme version winspool.drv secur32 iphlpapi \
         dbghelp psapi setupapi cfgmgr32 opengl32 dsound dinput8 xinput1_4 xinput1_3 \
         d3d9 d3d11 d3d12 dxgi d3dcompiler_47 dwrite d2d1 gdiplus msimg32 netapi32 \
         wtsapi32 powrprof wininet winhttp wldap32 urlmon propsys vcruntime140 msvcp140; do
  f="$dir/$d"
  case "$d" in *.*) ;; *) f="$f.dll" ;; esac
  if [ ! -f "$f" ]; then echo "skipped $d (not in $dir)" >&2; continue; fi
  b=$(basename "$f")
  name=${b%.*}
  "$tool" "$f" "$out/$name.def"
  # winspool.drv: the import library name is winspool.drv
  echo "$name.def: $(grep -vc '^LIBRARY\|^EXPORTS' "$out/$name.def") exports"
done
