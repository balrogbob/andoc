#!/bin/sh
# run.sh - tests for src/link.c. Builds ldtest, links the scenarios with
# andoc's linker and checks the results against the host toolchain.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
W=$ROOT/tests/out/link
mkdir -p "$W"
cd "$ROOT/tests/link"
cc -std=c11 -Wall -Wno-switch -I"$ROOT/src" -o "$W/ldtest" ldtest.c stubs.c \
  "$ROOT/src/link.c" "$ROOT/src/link_eh.c" "$ROOT/src/link_str.c" "$ROOT/src/link_icf.c" "$ROOT/src/pe_write.c" "$ROOT/src/elf_read.c" "$ROOT/src/elf_write.c" \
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
PY=${PY:-python3}
PYINC=$($PY -c 'import sysconfig; print(sysconfig.get_paths()["include"])')
PYEXT=$($PY -c 'import sysconfig; print(sysconfig.get_config_var("EXT_SUFFIX"))')
cc -c -fPIC -I"$PYINC" spam.c -o "$W/spam.o"
$LD -shared -o "$W/spam$PYEXT" "$W/spam.o"
got4=$(cd "$W" && $PY -c 'import spam; print(spam.add(2, 3), spam.name())')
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

# ---- regression checks for the linker fixes ----------------------------
CRT=$(dirname "$(cc -print-file-name=Scrt1.o)")
PIEX="-dynamic-linker /lib64/ld-linux-x86-64.so.2"
ACRT=$(dirname "$(aarch64-linux-gnu-gcc -print-file-name=Scrt1.o)")
A64PIE="-dynamic-linker /lib/ld-linux-aarch64.so.1"
# dynamic symbols defined (exported) by an ELF file, sorted
defsyms() {
  readelf --dyn-syms -W "$1" | awk 'NF >= 8 && $1 ~ /^[0-9]+:$/ && $7 != "UND" {print $8}' |
    LC_ALL=C sort | paste -sd' ' -
}
# status "name" "command..." : runs the command and records pass/fail
ok() { if "$@" >/dev/null 2>&1; then echo "PASS $NAME"; else echo "FAIL $NAME"; fail=1; fi; }
rc() { r=0; "$@" >/dev/null 2>&1 || r=$?; echo $r; }

# item 1: version scripts (global/local patterns, named nodes, extern "C", comments)
cc -c -fPIC vs_lib.c -o "$W/vs_lib.o"
$LD -shared -soname libvs1.so --version-script vs1.map -o "$W/libvs1.so" "$W/vs_lib.o"
check "$(defsyms "$W/libvs1.so")" "PyInit_spam" "item1 version script global:PyInit_* exported, local:* hidden"
$LD -shared -soname libvs2.so --version-script vs2.map -o "$W/libvs2.so" "$W/vs_lib.o"
check "$(defsyms "$W/libvs2.so")" "PyInit_spam keep_me" "item1 version script extern C block, comments, exact name wins"

# item 2: undefined weak function call in a PIE, x86_64 and aarch64
cc -c -fPIC weak.c -o "$W/weak.o"
$LD $PIEX -o "$W/weak_pie" "$CRT/Scrt1.o" "$CRT/crti.o" "$W/weak.o" "$CRT/crtn.o" -L"$CRT" -lc
check "$(rc "$W/weak_pie")" "0" "item2 x86_64 PIE: guarded call to undefined weak skipped"
check "$(rc "$W/weak_pie" x)" "139" "item2 x86_64 PIE: unguarded call faults at address 0"
aarch64-linux-gnu-gcc -c -fPIC weak.c -o "$W/a64/weak.o"
$LD $A64PIE -o "$W/a64/weak_pie" "$ACRT/Scrt1.o" "$ACRT/crti.o" "$W/a64/weak.o" "$ACRT/crtn.o" -L"$ACRT" -lc
check "$(rc $Q "$W/a64/weak_pie")" "0" "item2 aarch64 PIE: guarded call to undefined weak skipped"
check "$(rc $Q "$W/a64/weak_pie" x)" "139" "item2 aarch64 PIE: unguarded call faults at address 0"

# item 3: an undefined weak reference must not pull an archive member
cc -c -fPIC wk_def.c -o "$W/wk_def.o" && ar rcs "$W/libwk.a" "$W/wk_def.o"
cc -c -fPIC wk_main.c -o "$W/wk_main.o"
$LD $PIEX -o "$W/wk_weak" "$CRT/Scrt1.o" "$CRT/crti.o" "$W/wk_main.o" "$W/libwk.a" "$CRT/crtn.o" -L"$CRT" -lc
check "$(rc "$W/wk_weak")" "0" "item3 weak reference does not pull archive member"
cc -c -fPIC wk_strong.c -o "$W/wk_strong.o"
$LD $PIEX -o "$W/wk_strong_exe" "$CRT/Scrt1.o" "$CRT/crti.o" "$W/wk_strong.o" "$W/libwk.a" "$CRT/crtn.o" -L"$CRT" -lc
check "$(rc "$W/wk_strong_exe")" "0" "item3 strong reference pulls archive member"

# weak definitions of a file that andoc optimized, replaced by another file's
for o in 0 1 2 3; do
  for a in x86_64 aarch64; do
    "$ROOT/andoc" --target=$a-linux-gnu -O$o -c repl_weak.c -o "$W/repl_$a.o"
  done
  cc repl_strong.c "$W/repl_x86_64.o" -o "$W/repl"
  check "$(rc "$W/repl")" "0" "weak definitions replaced, x86_64 -O$o"
  aarch64-linux-gnu-gcc repl_strong.c "$W/repl_aarch64.o" -o "$W/repl_a64"
  check "$(rc $Q "$W/repl_a64")" "0" "weak definitions replaced, aarch64 -O$o"
done

# item 4: section names of the symbol and string tables
readelf -SW "$W/libtest.so" > "$W/sections.txt"
if grep -qE '\.symtab +SYMTAB' "$W/sections.txt" && grep -qE '\.strtab +STRTAB' "$W/sections.txt" &&
   ! grep -q 'symtab_b' "$W/sections.txt"; then echo "PASS item4 .symtab/.strtab names"; else echo "FAIL item4 section names"; fail=1; fi

# item 5: a conditional branch to a symbol that another object may define goes
# through the PLT, which is near; one straight to a far target is an error, not
# a wrong offset
aarch64-linux-gnu-as far_branch.s -o "$W/a64/far_plt.o"
$LD -shared -soname libfar.so -o "$W/a64/libfar.so" "$W/a64/far_plt.o"
aarch64-linux-gnu-gcc -c -fPIE far_main.c -o "$W/a64/far_main.o"
$LD $A64PIE -o "$W/a64/farexe" "$ACRT/Scrt1.o" "$ACRT/crti.o" "$W/a64/far_main.o" "$ACRT/crtn.o" \
  -L"$ACRT" -lc -L"$W/a64" -lfar
check "$(LD_LIBRARY_PATH="$W/a64" $Q "$W/a64/farexe")" "2 1 2" "item5 conditional branches through the PLT"
aarch64-linux-gnu-as --defsym HIDDEN=1 far_branch.s -o "$W/a64/far.o"
r=0; $LD -shared -o "$W/a64/far.so" "$W/a64/far.o" 2>"$W/a64/far.err" || r=$?
if [ $r -ne 0 ] && grep -q 'out of range' "$W/a64/far.err"; then echo "PASS item5 far conditional branch reported"; else echo "FAIL item5 far branch: $(cat "$W/a64/far.err")"; fail=1; fi

# item 6: RELRO layout (x86_64 and aarch64 outputs)
for f in "$W/libtest.so" "$W/pie" "$W/a64/libtest.so" "$W/a64/main"; do
  [ -f "$f" ] || continue
  if python3 -I check_phdr.py "$f" >"$W/phdr.txt"; then echo "PASS item6 RELRO layout ${f#$W/}"; else echo "FAIL item6 ${f#$W/}: $(cat "$W/phdr.txt")"; fail=1; fi
done

# item 7: C++ COMDAT copies of inline functions (cx_a/cx_b share them)
c++ -c -fPIC cx_a.cc -o "$W/cx_a.o" && c++ -c -fPIC cx_b.cc -o "$W/cx_b.o"
$LD -shared -soname libcx.so -o "$W/libcx.so" "$W/cx_a.o" "$W/cx_b.o"
c++ -c cxl_main.cc -o "$W/cxl_main.o" && c++ -o "$W/cxm" "$W/cxl_main.o" -L"$W" -lcx
check "$(LD_LIBRARY_PATH="$W" "$W/cxm")" "1000 2000" "item7 C++ COMDAT discard links and runs"

# item 8: constructors with equal priority run in link order
files=""
for i in $(seq 0 39); do
  sed "s/NN/$i/g" ctor.c.in > "$W/ctor$i.c"
  cc -c -fPIC "$W/ctor$i.c" -o "$W/ctor$i.o"
  files="$files $W/ctor$i.o"
done
cc -c -fPIC ctor_main.c -o "$W/ctor_main.o"
$LD -shared -soname libctor.so -o "$W/libctor.so" $files
cc -o "$W/ctormain" "$W/ctor_main.o" -Wl,--no-as-needed -L"$W" -lctor
check "$(LD_LIBRARY_PATH="$W" "$W/ctormain")" "$(seq -s' ' 0 39)" "item8 constructor order follows link order"

# item 9: aarch64 TLS, initial-exec in a shared object, local-exec in a PIE
Q="qemu-aarch64 -L /usr/aarch64-linux-gnu"
aarch64-linux-gnu-gcc -c -fPIC -ftls-model=initial-exec tls_lib.c -o "$W/a64/tls_lib.o"
$LD -shared -soname libtlsie.so -o "$W/a64/libtlsie.so" "$W/a64/tls_lib.o"
aarch64-linux-gnu-gcc -c -fPIE -ftls-model=local-exec tls_main.c -o "$W/a64/tls_main.o"
$LD $A64PIE -o "$W/a64/tlsexe" "$ACRT/Scrt1.o" "$ACRT/crti.o" "$W/a64/tls_main.o" "$ACRT/crtn.o" \
  -L"$ACRT" -lc -L"$W/a64" -ltlsie
check "$(LD_LIBRARY_PATH="$W/a64" $Q "$W/a64/tlsexe")" "26 4" "item9 aarch64 TLS initial-exec and local-exec"
python3 -I check_phdr.py "$W/a64/tlsexe" >"$W/phdr.txt" && echo "PASS item6 RELRO layout tlsexe" || { echo "FAIL item6 tlsexe: $(cat "$W/phdr.txt")"; fail=1; }

exit $fail
