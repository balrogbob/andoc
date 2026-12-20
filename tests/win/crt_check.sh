#!/bin/sh
# crt_check.sh - tests the Windows C library headers (include/windows) and the
# runtime (runtime/windows, runtime/emutls.c) by building the test programs in
# tests/win/crt with mingw-w64's gcc and running them under Wine
# (tests/win/wine.sh).
#
# mingw's gcc is only the test compiler: the headers and the runtime are
# andoc's. Its libc headers are not used, except stdint.h, which andoc's
# stdint.h reaches through include_next. The runtime is built into an archive
# and linked the way LINK links a program, so a member is pulled only when it
# is referenced. The ucrt, msvcrt and kernel32 import libraries come from mingw
# for this test link only.
#
# Prints "crt_check: OK" when every program passes. Each test's stdout is
# compared with tests/win/crt/<test>.expected when that file exists.
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
cc=${MINGW_CC:-x86_64-w64-mingw32-gcc}
ar=${MINGW_AR:-x86_64-w64-mingw32-ar}
command -v "$cc" >/dev/null 2>&1 || { echo "crt_check: no $cc" >&2; exit 127; }
gi=$("$cc" -print-file-name=include)
out="$here/../out/win/crt"
mkdir -p "$out"
cflags="-std=c11 -O1 -Wall -Wno-format -Wno-unused-function -Wno-unused-variable"
cflags="$cflags -fno-strict-aliasing -nostdinc -isystem $root/include -isystem $root/include/windows"
cflags="$cflags -isystem $gi -isystem /usr/x86_64-w64-mingw32/include"
# Import libraries are built from the DLLs' export lists (Wine's copies), so the
# link uses exactly the names those DLLs export, as LINK will with its .def
# files. The runtime archive goes before them. vcruntime140 is not in Wine, so
# _setjmp is taken from msvcrt.dll (Wine's msvcrt exports it).
wdll=${WINE_DLL_DIR:-/usr/lib/x86_64-linux-gnu/wine/x86_64-windows}
dlltool=${MINGW_DLLTOOL:-x86_64-w64-mingw32-dlltool}
objdump=${MINGW_OBJDUMP:-x86_64-w64-mingw32-objdump}
mkdir -p "$out/implibs"
for dll in ucrtbase kernel32 user32 gdi32 msvcrt; do
  def="$out/implibs/$dll.def"
  { echo "LIBRARY $dll.dll"; echo EXPORTS
    "$objdump" -p "$wdll/$dll.dll" | awk '/\[ *[0-9]+\] /{print $NF}' | grep -v '^RVA$' \
      | sed 's/^.*\.//'   # a forwarded export is written module.name: keep the name
  } >"$def"
  "$dlltool" -d "$def" -l "$out/implibs/lib$dll.a" -D "$dll.dll" || { echo "crt_check: dlltool failed for $dll"; exit 1; }
done
ldflags="-nostdlib -nostartfiles -Wl,--disable-runtime-pseudo-reloc"
libs="-L$out/implibs -lucrtbase -lmsvcrt -lkernel32 -luser32 -lgdi32 -lgcc"

# The runtime archive: every runtime object, emutls included.
rtobjs=""
for src in "$root"/runtime/windows/*.c "$root/runtime/emutls.c"; do
  obj="$out/rt_$(basename "$src" .c).o"
  "$cc" $cflags -c "$src" -o "$obj" 2>"$out/rt.build" || { cat "$out/rt.build"; echo "crt_check: runtime build failed"; exit 1; }
  rtobjs="$rtobjs $obj"
done
rm -f "$out/libandoc_rt_test.a"
"$ar" rcs "$out/libandoc_rt_test.a" $rtobjs

fail=0
for t in t_win t_stdio t_libc t_tls; do
  src="$here/crt/$t.c"
  exe="$out/$t.exe"
  if ! "$cc" $cflags "$src" "$here/crt/arrays.c" -o "$exe" -e mainCRTStartup \
        $ldflags "$out/libandoc_rt_test.a" $libs 2>"$out/$t.build"; then
    echo "crt_check: $t: build failed"; cat "$out/$t.build"; fail=1; continue
  fi
  # The window test needs an X display: under xvfb-run when there is none.
  runner=""
  if [ "$t" = t_win ] && [ -z "$DISPLAY" ] && command -v xvfb-run >/dev/null 2>&1; then
    runner="xvfb-run -a"
  fi
  ANDOC_CRT_TEST=yes $runner sh "$here/wine.sh" "$exe" "first arg" second \
      >"$out/$t.out" 2>"$out/$t.err"
  status=$?
  if [ "$status" -ne 0 ]; then
    echo "crt_check: $t: exit status $status"; cat "$out/$t.out"; fail=1; continue
  fi
  if [ -f "$here/crt/$t.expected" ]; then
    if ! diff -u "$here/crt/$t.expected" "$out/$t.out" >"$out/$t.diff"; then
      echo "crt_check: $t: output differs"; cat "$out/$t.diff"; fail=1; continue
    fi
  fi
  echo "crt_check: $t ok"
done

# The GUI entry: WinMainCRTStartup, with the command line split as the runtime
# does (argv[0] removed). The GUI program writes its arguments to a file.
exe="$out/t_gui.exe"
if "$cc" $cflags "$here/crt/t_gui.c" "$here/crt/arrays.c" -o "$exe" -e WinMainCRTStartup -mwindows \
      $ldflags "$out/libandoc_rt_test.a" $libs 2>"$out/t_gui.build"; then
  rm -f "$out/crt_gui_test.tmp"
  (cd "$out" && sh "$here/wine.sh" "$exe" "my prog" a "b c" >/dev/null 2>&1)
  got=$(cat "$out/crt_gui_test.tmp" 2>/dev/null)
  # argv[0] is dropped; the rest is the command line as Wine rebuilt it. The show
  # command is SW_SHOWDEFAULT (10) when the STARTUPINFO has no show flag.
  ok=0
  printf '%s' "$got" | grep -Fq 'cmd=["my prog" a "b c"]' && printf '%s' "$got" | grep -Eq 'show=(1|10)$' && ok=1
  if [ "$ok" = 1 ]; then
    echo "crt_check: t_gui ok"
  else
    echo "crt_check: t_gui: got [$got]"; fail=1
  fi
else
  cat "$out/t_gui.build"; echo "crt_check: t_gui: build failed"; fail=1
fi

if [ $fail -eq 0 ]; then echo "crt_check: OK"; else echo "crt_check: FAILED"; exit 1; fi
