#!/bin/sh
# link_check.sh - tests of the PE32+ linker (src/pe_write.c): structure checks
# with mingw's objdump and real runs under Wine. Prints "link_check: OK".
#
# The test objects come from the host gcc as ELF objects (ms_abi on every
# function that talks to Windows), plus a few built by andoc itself, so the
# linker is tested without depending on andoc's own Windows calling convention.
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
HERE="$ROOT/tests/win/link"
W=$ROOT/tests/out/win/link   # emptied below: not taken from the environment
ANDOC=${ANDOC:-$ROOT/andoc}
DEFS="$ROOT/runtime/windows/lib"
WINE="$ROOT/tests/win/wine.sh"
OBJDUMP=${OBJDUMP:-x86_64-w64-mingw32-objdump}
export ANDOC_RESOURCE_DIR="$ROOT"
rm -rf "$W"; mkdir -p "$W"
cd "$W" || exit 1
fail=0
check() { if [ "$1" = "$2" ]; then echo "PASS $3"; else echo "FAIL $3: got [$1] want [$2]"; fail=1; fi; }
has() { if printf '%s\n' "$1" | grep -q -- "$2"; then echo "PASS $3"; else echo "FAIL $3: no [$2] in output"; fail=1; fi; }
hasnt() { if printf '%s\n' "$1" | grep -q -- "$2"; then echo "FAIL $3: unexpected [$2]"; fail=1; else echo "PASS $3"; fi; }

CFLAGS="-O1 -fPIE -fno-stack-protector -mno-red-zone -fno-asynchronous-unwind-tables -ffreestanding -fno-builtin -I$HERE"
gcc_obj() { gcc -c $CFLAGS "$@"; }
ldw() { "$ANDOC" ld --target=x86_64-windows "$@"; }
# run EXE: stdout in $RUN_OUT, exit status in $RUN_RC
# export_names DLL: the export names in table order, one per line
export_names() { $OBJDUMP -p "$1" | awk '/Ordinal\/Name Pointer/{f=1;next} f&&/^$/{exit} f{print $NF}'; }
# (Wine occasionally runs a process that prints nothing and exits 0 when a
# previous wineserver is shutting down: such a run is repeated once.)
run() {
  RUN_OUT=$("$WINE" "$@" 2>/dev/null); RUN_RC=$?
  if [ -z "$RUN_OUT" ] && [ "$RUN_RC" = 0 ]; then RUN_OUT=$("$WINE" "$@" 2>/dev/null); RUN_RC=$?; fi
}

gcc_obj "$HERE/exe1.c" -o exe1.o && gcc_obj "$HERE/ctor_a.c" -o ctor_a.o && gcc_obj "$HERE/ctor_b.c" -o ctor_b.o || exit 1

# ---- 1. a console executable ---------------------------------------------
ldw -o exe1.exe -e start exe1.o ctor_a.o ctor_b.o -L"$DEFS" -lkernel32 || { echo "FAIL link exe1"; exit 1; }
run exe1.exe
want="rodata ok
beta
pre-initialised
bss sum 0
table 12
weak data absent
weak fn absent
init order ABCDE"
check "$RUN_OUT" "$want" "exe1 output (rodata, data, bss, relocated pointers, weak refs, init_array order)"
check "$RUN_RC" 42 "exe1 exit status"

H=$($OBJDUMP -x exe1.exe)
has "$H" "PE32+" "exe1 is PE32+"
has "$H" "ImageBase.*0000000140000000" "exe1 image base"
has "$H" "Subsystem.*(Windows CUI)" "exe1 console subsystem"
has "$H" "HIGH_ENTROPY_VA" "exe1 HIGH_ENTROPY_VA"
has "$H" "DYNAMIC_BASE" "exe1 DYNAMIC_BASE"
has "$H" "NX_COMPAT" "exe1 NX_COMPAT"
has "$H" "TERMINAL_SERVICE_AWARE" "exe1 TERMINAL_SERVER_AWARE"
has "$H" "SectionAlignment.*00001000" "exe1 section alignment"
has "$H" "FileAlignment.*00000200" "exe1 file alignment"
has "$H" "MajorSubsystemVersion.*6" "exe1 subsystem version"
has "$H" "SizeOfStackReserve.*0000000000100000" "exe1 stack reserve 1 MiB"
has "$H" "SizeOfStackCommit.*0000000000001000" "exe1 stack commit 4 KiB"
has "$H" "DLL Name: kernel32.dll" "exe1 imports kernel32.dll"
has "$H" "GetStdHandle" "exe1 imports GetStdHandle"
has "$H" "DIR64" "exe1 has DIR64 base relocations"
for s in .text .rdata .data .bss .idata .reloc; do has "$H" "^ *[0-9]* $s " "exe1 has section $s"; done
hasnt "$H" "^ *[0-9]* .edata " "exe1 has no .edata"
# the checksum field matches the standard algorithm (checked by a tiny script)
python3 - exe1.exe <<'PY' && echo "PASS exe1 PE checksum" || { echo "FAIL exe1 PE checksum"; fail=1; }
import sys, struct
d = bytearray(open(sys.argv[1], 'rb').read())
pe = struct.unpack_from('<I', d, 0x3c)[0]
off = pe + 24 + 64
stored = struct.unpack_from('<I', d, off)[0]
struct.pack_into('<I', d, off, 0)
if len(d) % 2: d += b'\0'
s = 0
for (w,) in struct.iter_unpack('<H', bytes(d)):
    s += w; s = (s & 0xffff) + (s >> 16)
s = ((s & 0xffff) + (s >> 16)) & 0xffff
assert stored == s + len(open(sys.argv[1], 'rb').read()), (stored, s)
PY

# GUI subsystem, stack size, image base, no ASLR flags
ldw -o gui.exe -e start --subsystem windows --stack 0x200000,0x2000 exe1.o ctor_a.o ctor_b.o -L"$DEFS" -lkernel32
H=$($OBJDUMP -x gui.exe)
has "$H" "Subsystem.*(Windows GUI)" "--subsystem windows"
has "$H" "SizeOfStackReserve.*0000000000200000" "--stack reserve"
has "$H" "SizeOfStackCommit.*0000000000002000" "--stack commit"
ldw -o base.exe -e start --image-base=0x150000000 --disable-dynamicbase exe1.o ctor_a.o ctor_b.o -L"$DEFS" -lkernel32
H=$($OBJDUMP -x base.exe)
has "$H" "ImageBase.*0000000150000000" "--image-base"
hasnt "$H" "DYNAMIC_BASE" "--disable-dynamicbase"
run base.exe; check "$RUN_RC" 42 "exe at a custom image base runs"

# ---- 2. entry point selection ---------------------------------------------
gcc_obj "$HERE/winmain.c" -o winmain.o
ldw -o wm.exe winmain.o -L"$DEFS" -lkernel32
run wm.exe; check "$RUN_OUT/$RUN_RC" "gui entry/2" "WinMain defined: WinMainCRTStartup is the entry"
ldw -o wm2.exe -e mainCRTStartup winmain.o -L"$DEFS" -lkernel32
run wm2.exe; check "$RUN_OUT/$RUN_RC" "console entry/1" "-e overrides the entry"

# A startup object that references both main and WinMain: the one the program
# lacks is not an error (it is referenced only from crt0.o)
mkdir -p crt; gcc_obj "$HERE/crt0.c" -o crt/crt0.o; gcc_obj "$HERE/prog_main.c" -o prog_main.o
ldw -o pm.exe crt/crt0.o prog_main.o -L"$DEFS" -lkernel32 -lm -lpthread
run pm.exe; check "$RUN_RC" 21 "crt0.o: references to main/WinMain from the startup object are weak; -lm is accepted"
E=$(ldw -o pm2.exe crt/crt0.o prog_main.o -L"$DEFS" -lkernel32 -lnosuchlib 2>&1); has "$E" "cannot find -lnosuchlib" "a missing -l library is an error"

# ---- 3. DLLs: exports, DllMain, rebasing, generated .def ------------------
gcc_obj -DTAG=1 "$HERE/dll1.c" -o dll1.o; gcc_obj -DTAG=2 "$HERE/dll1.c" -o dll2.o
ldw -shared -o dll1.dll --out-implib dll1.def dll1.o -L"$DEFS" -lkernel32 || { echo "FAIL link dll1"; exit 1; }
ldw -shared -o dll2.dll dll2.o -L"$DEFS" -lkernel32
H=$($OBJDUMP -p dll1.dll)
has "$H" "ImageBase.*0000000180000000" "dll image base"
has "$H" "Export Address Table" "dll has an export directory"
has "$H" "dll_add" "dll exports dll_add"
H=$($OBJDUMP -x dll1.dll)
has "$H" "DLL" "dll is flagged as a DLL"
check "$(export_names dll1.dll | tr '\n' ' ')" "dll_add dll_attaches dll_call dll_counter dll_get " "export names are sorted"
check "$(cat dll1.def)" "LIBRARY dll1.dll
EXPORTS
    dll_add
    dll_attaches
    dll_call
    dll_counter DATA
    dll_get" ".def written by --out-implib"
gcc_obj "$HERE/loader.c" -o loader.o
ldw -o loader.exe -e start loader.o -L"$DEFS" -lkernel32
run loader.exe
want="distinct bases yes
at least one rebased yes
dll1 get 1000
dll2 get 2000
dll1 call 7
dll2 call 7
dll1 add 6
dll2 add 7
dll1 counter 101
dll2 attaches 1"
check "$RUN_OUT" "$want" "two DLLs with one preferred base: both load, pointers fixed up, DllMain ran"

gcc_obj "$HERE/useimp.c" -o useimp.o
ldw -o useimp.exe -e start useimp.o -L. -ldll1 -L"$DEFS" -lkernel32 || { echo "FAIL link useimp"; exit 1; }
run useimp.exe
check "$RUN_OUT" "add 42
counter 101
get 1000" "exe using the generated .def (function thunk, __imp_ data)"
check "$RUN_RC" 3 "useimp exit status"
H=$($OBJDUMP -x useimp.exe)
has "$H" "DLL Name: dll1.dll" "useimp imports dll1.dll"

# a .def given directly is an import list
ldw -o useimp2.exe -e start useimp.o dll1.def "$DEFS/kernel32.def"
run useimp2.exe; check "$RUN_RC" 3 ".def files as direct inputs"

# andoc-compiled DLL (functions without arguments are ABI-neutral): the
# linker exports everything with --export-all-symbols, an exe calls it.
# (always) a function without globals compiles to GOT-free code today
cat > ad0.c <<'EOC'
int ad0_seven(void) { return 7; }
int ad0_loop(void) { int s = 0; for (int i = 0; i < 10; i++) s += i; return s; }
EOC
"$ANDOC" --target=x86_64-windows -O1 -c ad0.c -o ad0.o || { echo "FAIL andoc -c ad0.c"; fail=1; }
ldw -shared -o ad0.dll --export-all-symbols --out-implib ad0.def ad0.o
cat > ad0exe.c <<'EOC'
#include "common.h"
extern int ad0_seven(void), ad0_loop(void);
MS void start(void) { ExitProcess(ad0_seven() + ad0_loop()); }
EOC
gcc_obj ad0exe.c -o ad0exe.o
ldw -o ad0exe.exe -e start ad0exe.o -L. -lad0 -L"$DEFS" -lkernel32
run ad0exe.exe; check "$RUN_RC" 52 "exe calling an andoc-compiled DLL (--export-all-symbols)"
cat > ad.c <<'EOC'
int ad_value = 77;
int *ad_ptr = &ad_value;
int ad_get(void) { return *ad_ptr; }
int ad_seven(void) { return 7; }
static int hidden_one(void) { return 1; }
int ad_hidden(void) { return hidden_one(); }
EOC
"$ANDOC" --target=x86_64-windows -O1 -c ad.c -o ad.o || { echo "FAIL andoc -c for windows"; fail=1; }
if $OBJDUMP -r ad.o 2>/dev/null | grep -q GOT || objdump -r ad.o | grep -q GOT; then
  echo "SKIP andoc-compiled DLL: andoc still emits GOT relocations for the Windows target (non-PIC codegen not landed yet)"
else
ldw -shared -o ad.dll --export-all-symbols --output-def ad.def ad.o
check "$(cat ad.def)" "LIBRARY ad.dll
EXPORTS
    ad_get
    ad_hidden
    ad_ptr DATA
    ad_seven
    ad_value DATA" "--export-all-symbols and --output-def"
cat > adexe.c <<'EOC'
#include "common.h"
extern int ad_get(void), ad_seven(void), ad_hidden(void);
extern int *__imp_ad_value HIDE;
MS void start(void) { ExitProcess(ad_get() + ad_seven() + ad_hidden() + (*__imp_ad_value == 77)); }
EOC
gcc_obj adexe.c -o adexe.o
ldw -o adexe.exe -e start adexe.o -L. -lad -L"$DEFS" -lkernel32
run adexe.exe; check "$RUN_RC" 86 "exe calling an andoc-compiled DLL (functions, data, pointer relocs)"
fi

# __declspec(dllexport) as emitted by andoc (.andoc.exports) and selectany folding
printf '__declspec(dllexport) int ex_seven(void) { return 7; }\n' > ex.c
printf '__declspec(selectany) int dup = 3;\n' > dup.c
"$ANDOC" --target=x86_64-windows -O1 -c ex.c -o ex.o && "$ANDOC" --target=x86_64-windows -O1 -c dup.c -o dup.o && cp dup.o dup2.o
ldw -shared -o ex.dll ex.o dup.o dup2.o
check "$(export_names ex.dll | tr '\n' ' ')" "ex_seven " "dllexport from andoc objects; selectany duplicates fold"

# export list from a .def on the command line, with an alias
gcc_obj "$HERE/weakdef.c" -o weakdef.o
ldw -shared -o weakdef.dll weakdef.o "$HERE/weakdef.def"
check "$(export_names weakdef.dll | tr '\n' ' ')" "data_var plain_a renamed_b " "export list from a .def (alias, DATA)"

# ---- 4. archives and -l ---------------------------------------------------
gcc_obj "$HERE/arch_a.c" -o arch_a.o; gcc_obj "$HERE/arch_b.c" -o arch_b.o; gcc_obj "$HERE/arch_main.c" -o arch_main.o
rm -f libarch.a; ar rcs libarch.a arch_a.o arch_b.o
ldw -o arch.exe -e start arch_main.o libarch.a -L"$DEFS" -lkernel32
run arch.exe; check "$RUN_OUT" 123 "only the archive member that is needed is pulled"
mkdir -p pref; cp libarch.a pref/libarch.a
ldw -o arch2.exe -e start arch_main.o -Lpref -larch -L"$DEFS" -lkernel32
run arch2.exe; check "$RUN_OUT" 123 "-lNAME finds libNAME.a"
# libfoo.a is preferred to foo.def in the same directory; foo.def is the fallback
gcc_obj "$HERE/lib_prefer.c" -o lib_prefer.o
echo 'int fromlib(void) { return 55; }' > fromlib.c; gcc_obj fromlib.c -o fromlib.o
mkdir -p both only_def; ar rcs both/libfoo.a fromlib.o
printf 'LIBRARY foo.dll\nEXPORTS\nfromlib\n' > both/foo.def; cp both/foo.def only_def/foo.def
ldw -o p1.exe -e start lib_prefer.o -Lboth -lfoo -L"$DEFS" -lkernel32; run p1.exe
check "$RUN_OUT" 55 "libfoo.a preferred over foo.def"
ldw -o p2.exe -e start lib_prefer.o -Lonly_def -lfoo -L"$DEFS" -lkernel32
H=$($OBJDUMP -x p2.exe); has "$H" "DLL Name: foo.dll" "foo.def used when there is no libfoo.a"

# ---- 5. errors --------------------------------------------------------------
gcc_obj "$HERE/bad_undef.c" -o bad_undef.o
E=$(ldw -o x.exe -e start bad_undef.o -L"$DEFS" -lkernel32 2>&1); has "$E" "undefined reference to 'nosuchfn'" "undefined reference is an error"
gcc_obj "$HERE/bad_data.c" -o bad_data.o
E=$(ldw -o x.exe -e start bad_data.o -L"$DEFS" -lucrtbase 2>&1); has "$E" "refer to it through __imp__wctype" "direct reference to imported data is an error"
gcc -c -O1 -fPIC -mcmodel=large -fno-stack-protector "$HERE/bad_got.c" -o bad_got.o
E=$(ldw -o x.exe -e start bad_got.o 2>&1); has "$E" "GOT and TLS relocations are not supported on Windows\|_GLOBAL_OFFSET_TABLE_" "GOT64 (large model PIC) is an error"
gcc -c -O1 -fPIE -fno-stack-protector "$HERE/bad_tls.c" -o bad_tls.o
E=$(ldw -o x.exe -e start bad_tls.o 2>&1); has "$E" "thread-local storage" "TLS section is an error"
gcc -c -O1 -fno-pie -fno-stack-protector "$HERE/bad_abs32.c" -o bad_abs32.o
E=$(ldw -o x.exe -e start bad_abs32.o 2>&1); has "$E" "needs a 32-bit absolute address" "R_X86_64_32 above 4 GiB is an error"
printf 'LIBRARY x.dll\nEXPORTS\n    not_there\n' > nothing.def
E=$(ldw -shared -o x.dll dll1.o nothing.def 2>&1); has "$E" "cannot export 'not_there'" "export of an undefined symbol is an error"
E=$(ldw -o x.exe dll1.o 2>&1); has "$E" "entry symbol 'mainCRTStartup' is not defined" "missing entry is an error"

# GOTPCRELX loads are relaxed to lea (what a -fPIC object needs)
gcc -c -O1 -fPIC -fno-stack-protector -ffreestanding -fno-builtin -I"$HERE" -DGOT "$HERE/got_ok.c" -o got_ok.o
ldw -o got_ok.exe -e start got_ok.o -L"$DEFS" -lkernel32
run got_ok.exe; check "$RUN_RC" 13 "GOTPCRELX relaxation (mov -> lea, call *GOT -> call)"

# ---- 5b. the cc driver ------------------------------------------------------
cat > drv.c <<'EOC'
int start(void) { return 5; }
EOC
"$ANDOC" --target=x86_64-windows -O1 -nostdlib -Wl,-e,start -o drv drv.c || { echo "FAIL driver link"; fail=1; }
[ -f drv.exe ] && echo "PASS -o drv writes drv.exe" || { echo "FAIL -o drv writes drv.exe"; fail=1; }
run drv.exe; check "$RUN_RC" 5 "andoc-compiled exe returns from its entry point: exit status"
"$ANDOC" --target=x86_64-windows -O1 -nostdlib -shared -o drvlib drv.c && [ -f drvlib.dll ] && echo "PASS -shared -o drvlib writes drvlib.dll" || { echo "FAIL -shared names the output .dll"; fail=1; }
"$ANDOC" --target=x86_64-windows -O1 -nostdlib -Wl,-e,start -o drv.bin drv.c && [ -f drv.bin ] && echo "PASS explicit extension is kept" || { echo "FAIL explicit extension"; fail=1; }
"$ANDOC" --target=x86_64-windows -O1 -nostdlib -mwindows -Wl,-e,start -o gui2 drv.c
has "$($OBJDUMP -x gui2.exe)" "Subsystem.*(Windows GUI)" "-mwindows"
"$ANDOC" --target=x86_64-windows -O1 -nostdlib -mwindows -mconsole -Wl,-e,start -o con2 drv.c
has "$($OBJDUMP -x con2.exe)" "Subsystem.*(Windows CUI)" "-mconsole after -mwindows"
"$ANDOC" --target=x86_64-windows -O1 -nostdlib -Wl,--subsystem,windows -Wl,-e,start -o gui3 drv.c
has "$($OBJDUMP -x gui3.exe)" "Subsystem.*(Windows GUI)" "-Wl,--subsystem,windows"
"$ANDOC" --target=x86_64-windows -O1 -nostdlib -static -pie -rdynamic -Wl,-e,start -o np drv.c && echo "PASS -static -pie -rdynamic are accepted" || { echo "FAIL -static/-pie"; fail=1; }
if [ -f "$ROOT/lib/x86_64-windows-posix/libandoc_posix.a" ]; then
  "$ANDOC" --target=x86_64-windows-posix -O1 -Wl,-e,start -o px drv.c -lpthread -lm -ldl -lrt -lc && echo "PASS x86_64-windows-posix links with libandoc_posix.a (-lpthread -lm ... accepted)" || { echo "FAIL posix link"; fail=1; }
else
  E=$("$ANDOC" --target=x86_64-windows-posix -O1 -Wl,-e,start -o px drv.c 2>&1); has "$E" "POSIX runtime is missing" "x86_64-windows-posix without its runtime is a clear error"
fi
"$ANDOC" --target=x86_64-windows-posix -O1 -nostdlib -Wl,-e,start -o px2 drv.c && echo "PASS x86_64-windows-posix with -nostdlib links" || { echo "FAIL posix -nostdlib"; fail=1; }
if [ -f "$ROOT/lib/x86_64-windows/kernel32.def" ]; then
  "$ANDOC" --target=x86_64-windows -O1 -nostartfiles -Wl,-e,start -o nsf drv.c && echo "PASS default libraries (-lucrtbase -lkernel32 ...) found in lib/x86_64-windows" || { echo "FAIL default libs"; fail=1; }
fi
E=$("$ANDOC" --target=x86_64-windows -v -c -o v.o drv.c 2>&1); has "$E" "include/windows" "include/windows is searched after include/"
hasnt "$E" "usr/include" "no sysroot for Windows"
printf '#include <stdint.h>\nint x;\n' > inc.c
E=$("$ANDOC" --target=x86_64-windows -E inc.c 2>&1 | grep '^# *[0-9]* "'); hasnt "$E" '"/usr/' "stdint.h does not come from the host /usr/include"

# ---- 6. mingw's DLL export table through tools/dllexports --------------------
if [ -x "$ROOT/tools/dllexports" ]; then
  cat > mg.c <<'EOC'
__declspec(dllexport) int mg_func(void) { return 1; }
__declspec(dllexport) int mg_data = 3;
__declspec(dllexport) int another(void) { return 2; }
EOC
  x86_64-w64-mingw32-gcc -shared -nostdlib -o mg.dll mg.c -Wl,--entry=0 2>/dev/null
  "$ROOT/tools/dllexports" mg.dll > mg.def
  check "$(cat mg.def)" "LIBRARY mg.dll
EXPORTS
another
mg_data DATA
mg_func" "tools/dllexports lists names, marks data"
fi

[ $fail = 0 ] && echo "link_check: OK" || { echo "link_check: FAILED"; exit 1; }
