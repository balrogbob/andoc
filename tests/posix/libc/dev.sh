#!/bin/sh
# Host-side development build of the C library (no Windows needed): compiles
# runtime/posix/libc_*.c and a test program against include/posix with the
# host gcc, renaming every symbol the library defines to px_<name> so it can
# coexist with glibc in one executable.
#   tests/posix/libc/dev.sh test.c [-o exe] [extra gcc args]
# Output: the executable (default: tests/out/posix-libc/<name>.dev).
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
out=$root/tests/out/posix-libc
mkdir -p "$out/obj"
CF="-std=gnu11 -O1 -g -w -nostdinc -fno-builtin -fno-tree-loop-distribute-patterns -fno-stack-protector -I$root/include -I$root/include/posix"
objs=""
rebuild=0
for f in "$root"/runtime/posix/libc_*.c; do
  b=$(basename "$f" .c)
  o=$out/obj/$b.o
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ "$root/runtime/posix/libc_internal.h" -nt "$o" ]; then
    gcc $CF -c "$f" -o "$o"
    rebuild=1
  fi
  objs="$objs $o"
done
if [ $rebuild = 1 ] || [ ! -f "$out/libc_dev.o" ]; then
  ld -r $objs -o "$out/libc_all.o"
  nm -g --defined-only "$out/libc_all.o" | awk '$2 ~ /^[TDBRVW]$/ {print $3" px_"$3}' | grep -v '^__px_' > "$out/rename.txt" || true
  objcopy --redefine-syms="$out/rename.txt" "$out/libc_all.o" "$out/libc_dev.o"
fi
src=$1; shift
name=$(basename "$src" .c)
exe=$out/$name.dev
if [ "$1" = "-o" ]; then exe=$2; shift 2; fi
gcc $CF -c "$src" -o "$out/$name.o"
objcopy --redefine-syms="$out/rename.txt" --redefine-sym main=test_main "$out/$name.o" "$out/$name.t.o"
cat > "$out/dev_main.c" <<'EOM'
extern int test_main(int, char **, char **);
extern void px_exit(int);
int main(int c, char **v, char **e) { px_exit(test_main(c, v, e)); return 0; }
EOM
gcc -O1 -g -w -c "$out/dev_main.c" -o "$out/dev_main.o"
gcc -o "$exe" "$out/$name.t.o" "$out/libc_dev.o" "$out/dev_main.o" -lm "$@"
