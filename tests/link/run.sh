#!/bin/sh
# run.sh - tests for src/link.c. Builds ldtest, links the scenarios with
# andoc's linker and checks the results against the host toolchain.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
W=${W:-/tmp/claude-0/s/278981791589/scratchpad/linktest}
mkdir -p "$W"
cd "$ROOT/tests/link"
cc -std=c11 -Wall -Wno-switch -I"$ROOT/src" -o "$W/ldtest" ldtest.c stubs.c \
  "$ROOT/src/link.c" "$ROOT/src/elf_read.c" "$ROOT/src/elf_write.c" \
  "$ROOT/src/util.c" "$ROOT/src/obj.c" "$ROOT/src/target.c"
LD="$W/ldtest"
fail=0
check() { if [ "$1" = "$2" ]; then echo "PASS $3"; else echo "FAIL $3: got [$1] want [$2]"; fail=1; fi; }

# ---- x86_64 -------------------------------------------------------------
cc -c -fPIC lib.c -o "$W/lib.o"
$LD -shared -soname libtest.so -o "$W/libtest.so" "$W/lib.o"
cc main.c -L"$W" -ltest -o "$W/main1"
cc -c -fPIC lib.c -o "$W/ref.o"
mkdir -p "$W/ref" && cc -shared -Wl,-soname,libtest.so -o "$W/ref/libtest.so" "$W/ref.o"
cc main.c -L"$W/ref" -ltest -o "$W/main_ref"
want=$(LD_LIBRARY_PATH="$W/ref" "$W/main_ref" 2>/dev/null)
got=$(LD_LIBRARY_PATH="$W" "$W/main1" 2>/dev/null)
check "$got" "$want" "scenario1 x86_64 shared library"
readelf -d -r --dyn-syms -l "$W/libtest.so" > "$W/s1.txt"
if grep -q TEXTREL "$W/s1.txt"; then echo "FAIL scenario1: TEXTREL present"; fail=1; else echo "PASS scenario1 no TEXTREL"; fi
grep -q HASH "$W/s1.txt" && grep -q GNU_HASH "$W/s1.txt" && echo "PASS scenario1 HASH and GNU_HASH" || { echo "FAIL scenario1 hash tables"; fail=1; }

# scenario 2: same library from an archive
mkdir -p "$W/arch" && rm -f "$W/arch/libtest.a"
ar rcs "$W/arch/libtest.a" "$W/lib.o"
cc -c -fPIC anchor.c -o "$W/anchor.o"
$LD -shared -soname libtest.so -o "$W/arch/libtest.so" "$W/anchor.o" "$W/arch/libtest.a"
cc main.c -L"$W/arch" -ltest -o "$W/main2"
got2=$(LD_LIBRARY_PATH="$W/arch" "$W/main2" 2>/dev/null)
check "$got2" "$want" "scenario2 x86_64 archive"

# scenario 3: PIE executable linked against glibc
CRT=$(dirname "$(cc -print-file-name=Scrt1.o)")
cc -c -fPIC exe.c -o "$W/exe.o"
$LD -dynamic-linker /lib64/ld-linux-x86-64.so.2 -o "$W/pie" \
  "$CRT/Scrt1.o" "$CRT/crti.o" "$W/exe.o" "$CRT/crtn.o" -L"$CRT" -lc
got3=$("$W/pie")
check "$got3" "exe = 43" "scenario3 x86_64 PIE executable"

# scenario 4: CPython extension module
cc -c -fPIC -I/usr/include/python3.13 spam.c -o "$W/spam.o"
$LD -shared -o "$W/spam.cpython-313-x86_64-linux-gnu.so" "$W/spam.o"
got4=$(cd "$W" && python3.13 -c 'import spam; print(spam.add(2, 3), spam.name())')
check "$got4" "5 spam" "scenario4 CPython extension"

# ---- aarch64 (scenarios 1 and 2 under qemu) ---------------------------
Q="qemu-aarch64 -L /usr/aarch64-linux-gnu"
mkdir -p "$W/a64"
aarch64-linux-gnu-gcc -c -fPIC lib.c -o "$W/a64/lib.o"
$LD -shared -soname libtest.so -o "$W/a64/libtest.so" "$W/a64/lib.o"
aarch64-linux-gnu-gcc main.c -L"$W/a64" -ltest -o "$W/a64/main"
gota=$(LD_LIBRARY_PATH="$W/a64" $Q "$W/a64/main" 2>/dev/null)
check "$gota" "$want" "scenario1 aarch64 shared library"
mkdir -p "$W/a64arch" && rm -f "$W/a64arch/libtest.a"
ar rcs "$W/a64arch/libtest.a" "$W/a64/lib.o"
aarch64-linux-gnu-gcc -c -fPIC anchor.c -o "$W/a64arch/anchor.o"
$LD -shared -soname libtest.so -o "$W/a64arch/libtest.so" "$W/a64arch/anchor.o" "$W/a64arch/libtest.a"
aarch64-linux-gnu-gcc main.c -L"$W/a64arch" -ltest -o "$W/a64arch/main"
gotb=$(LD_LIBRARY_PATH="$W/a64arch" $Q "$W/a64arch/main" 2>/dev/null)
check "$gotb" "$want" "scenario2 aarch64 archive"

exit $fail
