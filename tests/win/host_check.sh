#!/bin/sh
# andoc as a native Windows program: paths with backslashes and drive letters,
# and x86_64-windows as the default target. On Windows it checks <repo>/andoc;
# elsewhere it builds andoc.exe with mingw-w64 and runs it under Wine
# (tests/win/wine.sh). Needs the runtime (make rt). Prints "host_check: OK".
#
# Environment: ANDOC (an andoc.exe to check instead), MINGW_CC.
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out="$root/tests/out/win/host"
rm -rf "${out:?}"
mkdir -p "$out/inc/sub" "$out/other/d" || exit 1
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*|Windows_NT)
    andoc=${ANDOC:-$root/andoc} run=
    winout=$(cygpath -w "$out") ;;
  *)
    run="sh $here/wine.sh" andoc=${ANDOC:-$out/andoc.exe}
    winout=$(printf 'Z:%s' "$out" | tr / '\\')
    if [ -z "$ANDOC" ]; then
      cc=${MINGW_CC:-x86_64-w64-mingw32-gcc}
      command -v "$cc" >/dev/null || { echo "host_check: SKIPPED ($cc not found)"; exit 0; }
      # Several compilers at once, one object each.
      printf '%s\n' "$root"/src/*.c | xargs -P 4 -I{} sh -c \
        'o='"$out"'/$(basename "$1" .c).obj; '"$cc"' -std=c11 -O1 -w -fno-common -I'"$root"'/src -c "$1" -o "$o"' _ {} &&
        "$cc" -static -o "$andoc" "$out"/*.obj -lm || { echo "host_check: cannot build andoc.exe"; exit 1; }
    fi ;;
esac
ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$root}
export ANDOC_RESOURCE_DIR
cd "$out" || exit 1
fail=0
ok() { echo "host_check: $1 ok"; }
bad() { echo "host_check: $1: FAILED"; cat log 2>/dev/null; fail=1; }
# try NAME ARGS...: andoc must succeed.
try() { n=$1; shift; if $run "$andoc" "$@" >log 2>&1; then ok "$n"; else bad "$n"; fi; }
# has NAME TEXT ARGS...: andoc must succeed and print TEXT.
has() {
  n=$1 t=$2; shift 2
  if $run "$andoc" "$@" >log 2>&1 && grep -qF -- "$t" log; then ok "$n"; else bad "$n"; fi
}

# Quote includes beside the source, however the path is written.
printf '#include "q.h"\n#include "sub/r.h"\nint f(void) { return Q + R; }\n' > inc/a.c
echo '#define Q 1' > inc/q.h
printf '#include "s.h"\n' > inc/sub/r.h
echo '#define R 2' > inc/sub/s.h
try "include, slash" -c inc/a.c -o a.o
try "include, backslash" -c 'inc\a.c' -o a.o
try "include, mixed" -c '.\inc/a.c' -o a.o
try "include, drive letter" -c "$winout\\inc\\a.c" -o a.o
try "include, drive letter and slashes" -c "$(printf %s "$winout" | tr '\\' /)/inc/a.c" -o a.o

# Absolute names in directives, never searched for in the -I directories.
w=$(printf %s "$winout" | tr '\\' /)
printf '#include "%s/inc/q.h"\n#include <%s\\inc\\sub\\s.h>\nint f(void) { return Q + R; }\n' "$w" "$winout" > abs.c
try "absolute includes" -Iother -c abs.c -o abs.o
printf 'char x[] = {\n#embed "%s/inc/q.h"\n};\n' "$w" > embed.c
try "absolute embed" -std=c23 -c embed.c -o embed.o

# -I with a trailing backslash, -include and __FILE_NAME__.
echo '#define D 4' > other/d/d.h
printf '#include <d.h>\nint d = D;\nconst char *n = __FILE_NAME__;\n' > inc/b.c
has "-I with a backslash" 'int d = 4;' '-Iother\d\' -E 'inc\b.c'
has "__FILE_NAME__" 'n = "b.c";' '-Iother\d' -E 'inc\b.c'

# The default target, and the names of linked files.
has "default target" x86_64-windows -dumpmachine
has "_WIN32 by default" '#define _WIN32 1' -dM -E inc/q.h
has "other targets" '#define __linux__ 1' --target=aarch64-linux-gnu -dM -E inc/q.h
has "bare aarch64 is Linux" '#define __linux__ 1' --target=aarch64 -dM -E inc/q.h
mkdir -p out.d
echo '__declspec(dllexport) int three(void) { return 3; }' > lib.c
printf '#include <stdio.h>\nint main(void) { puts("hello"); return 0; }\n' > hello.c
try "link a DLL" -shared lib.c -o 'out.d\lib'
[ -f out.d/lib.dll ] && [ "$(head -c 2 out.d/lib.dll)" = MZ ] && ok "lib.dll" || bad "lib.dll"
try "link a program" -O2 hello.c -o 'out.d\hello'
if [ "$($run out.d/hello.exe 2>log | tr -d '\r')" = hello ]; then ok "hello.exe"; else bad "hello.exe"; fi

[ $fail -eq 0 ] && echo "host_check: OK"
exit $fail
