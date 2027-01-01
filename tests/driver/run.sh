#!/bin/sh
# tests/driver/run.sh - checks for the gcc-compatible driver (cc, ar, ranlib).
#
# Usage: tests/driver/run.sh [path/to/andoc]
#
# Covers flag parsing (-dumpmachine, -dumpversion, -E -D, -MD -MF), the ar
# personality (create, list, extract, compare), include-path selection (-v)
# and the error paths the driver spec requires. Needs the whole compiler
# linked; the cc-level checks fail until the other modules are finished.
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${1:-$ROOT/andoc}
ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
export ANDOC_RESOURCE_DIR

case $ANDOC in
/*) ;;
*) ANDOC=$(pwd)/$ANDOC ;;
esac

WORK=$(mktemp -d "${TMPDIR:-/tmp}/andoc-driver-test-XXXXXX") || exit 1
trap 'rm -rf "$WORK"' EXIT
cd "$WORK" || exit 1

# Personalities are chosen from argv[0], so the ar/ranlib checks use symlinks.
mkdir bin
ln -s "$ANDOC" bin/ar
ln -s "$ANDOC" bin/ranlib
ln -s "$ANDOC" bin/cc

pass=0
fail=0

ok() {
  pass=$((pass + 1))
}

bad() {
  fail=$((fail + 1))
  echo "FAIL: $1"
  [ -f log ] && sed 's/^/    /' log
}

# expect DESC COMMAND...: the command must succeed
expect() {
  desc=$1
  shift
  if "$@" >log 2>&1; then ok; else bad "$desc"; fi
}

# expect_fail DESC WANT_SUBSTRING COMMAND...: must fail with the text in stderr
expect_fail() {
  desc=$1
  want=$2
  shift 2
  if "$@" >log 2>&1; then
    bad "$desc (succeeded, expected failure)"
  elif grep -q -- "$want" log; then
    ok
  else
    bad "$desc (missing '$want')"
  fi
}

# --- Flag parsing -----------------------------------------------------------

expect "-dumpmachine names a linux triple" sh -c \
  "'$ANDOC' -dumpmachine | grep -Eq '^(aarch64|x86_64)-linux-(gnu|android)\$'"

expect "-dumpversion prints 12.0.0" sh -c \
  "[ \"\$('$ANDOC' -dumpversion)\" = 12.0.0 ]"

printf 'int foo = FOO;\n' > macro.c
expect "-E applies -D" sh -c \
  "'$ANDOC' -E -DFOO=1 macro.c | grep -q 'int foo = 1;'"

printf '#include "dep.h"\nint main(void) { return 0; }\n' > dep.c
printf 'int dep_value;\n' > dep.h
expect "-MD -MF writes a dependency file" sh -c \
  "'$ANDOC' -c dep.c -MD -MF dep.d -o dep.o && grep -q 'dep.o:' dep.d && grep -q 'dep.h' dep.d"

expect "-M prints a rule on stdout" sh -c \
  "'$ANDOC' -M dep.c | grep -q 'dep.c'"

# --- Include-path selection -------------------------------------------------

expect "-v lists the search directories" sh -c \
  "'$ANDOC' -v -fsyntax-only -I$WORK dep.c 2>&1 | grep -q '#include <...> search starts here:'"

expect "-v lists -I directories before the system ones" sh -c \
  "'$ANDOC' -v -fsyntax-only -I$WORK dep.c 2>&1 | sed -n '/<...> search/,/End of search/p' | sed -n '2p' | grep -q '$WORK'"

# --- Error paths ------------------------------------------------------------

# --- What meson looks at to recognize a compiler -----------------------------

expect "--version names Clang and its version first" sh -c \
  "'$ANDOC' --version | head -1 | grep -Eq '^[^0-9]*clang version 12\.0\.0 '"
expect "the linker says that it is like GNU's" sh -c "'$ANDOC' -Wl,--version | grep -q GNU"
probe="-Werror=unknown-warning-option -Werror=unused-command-line-argument"
for o in -fno-strict-aliasing -fwrapv -fvisibility=hidden -Wall -Werror=int-conversion -msse2 -std=c17 -fexceptions \
         -funwind-tables -fasynchronous-unwind-tables; do
  expect "$o exists" "$ANDOC" $probe $o -c dep.c -o probe.o
done
for o in -fnonsense -Wnonsense -mavx512f -mgfni -fopenmp; do
  expect_fail "$o does not" "unknown option '$o'" "$ANDOC" $probe $o -c dep.c -o probe.o
  expect "$o is ignored in a build" "$ANDOC" $o -c dep.c -o probe.o
done

# What a build system compiles to find out about the processor's features.
X86="$ANDOC --target=x86_64-linux-gnu"
for o in -mavx -mavx2 -mfma -mf16c -mbmi2 -march=haswell -march=x86-64-v3; do
  expect "$o exists" $X86 $probe $o -c dep.c -o probe.o
done
echo '#include <immintrin.h>
__m256i f(__m256i a) { return _mm256_add_epi32(a, a); }' > avx2.c
expect "an AVX2 function with -mavx2" $X86 -mavx2 -c avx2.c -o probe.o
expect_fail "but not with -mavx" "target specific option mismatch" $X86 -mavx -c avx2.c -o probe.o
expect_fail "nor without an option" "need the target option -mavx" $X86 -c avx2.c -o probe.o
echo 'typedef int V __attribute__((vector_size(32)));
V f(V *a, V *b) { return *a + *b; }' > v32.c
expect "vectors of 32 bytes with -mavx" $X86 -mavx -c v32.c -o probe.o
expect_fail "and without" "need the target option -mavx" $X86 -c v32.c -o probe.o
echo '#include <immintrin.h>
int f(void) { return _mm512_reduce_add_epi32(_mm512_set1_epi32(1)); }' > avx512.c
# -ffp-contract: fused multiply-add in the GNU modes, not in ISO C.
echo 'double fused(double a, double b, double c) { return a * b + c; }' > fma.c
fused() {   # DESCRIPTION yes|no COMPILER...: whether the code differs from that without
  local what=$1 want=$2 got=yes; shift 2
  "$@" -c fma.c -o fma.o && "$@" -ffp-contract=off -c fma.c -o fma0.o || got=error
  cmp -s fma.o fma0.o && got=no
  if [ $want = $got ]; then ok "$what"; else bad "$what"; fi
}
fused "a * b + c is fused with -mfma" yes $X86 -mfma -O2
fused "... and on arm64" yes "$ANDOC" --target=aarch64-linux-gnu -O2
fused "not with -mavx alone" no $X86 -mavx -O2
fused "not at -O1" no $X86 -mfma -O1
fused "not with -std=c11" no $X86 -mfma -O2 -std=c11
fused "but with -std=c11 -ffp-contract=fast" yes $X86 -mfma -O2 -ffp-contract=fast -std=c11
fused "with -std=c++17" yes $X86 -mfma -O2 -std=c++17 -xc++
fused "not with -ffp-contract=off" no $X86 -mfma -O2 -ffp-contract=off
expect_fail "no AVX-512" "_mm512_set1_epi32" $X86 -mavx512f -c avx512.c -o probe.o
echo '__attribute__((target("avx512f"))) int f(void) { return 1; }' > avx512.c
expect_fail "nor by the attribute" "processor feature that is not supported" $X86 -c avx512.c -o probe.o

echo 'int main(void) { return 0; }' > probe.c
expect_fail "an unknown linker option, asked for" "unrecognized linker option" \
  "$ANDOC" -Wl,--fatal-warnings -Wl,--nonsense probe.c -o probe

expect_fail "-S is refused" "-S is not supported" "$ANDOC" -S dep.c
expect_fail "-m32 is refused" "-m32 is not supported" "$ANDOC" -m32 -c dep.c
expect_fail "no input files" "no input files" "$ANDOC"
expect_fail "missing source" "No such file or directory" "$ANDOC" -c nothere.c
expect_fail "-o with several -c sources" "cannot specify -o" \
  "$ANDOC" -c dep.c dep.c -o both.o

# --- Commands (-###) --------------------------------------------------------

expect "-### prints the compile step without running it" sh -c \
  "'$ANDOC' -### -c dep.c -o x.o 2>&1 | grep -q -- '-c dep.c -o x.o'"

# --- Review regressions: linker options, -Wp, -M -o, -dM, -P, -I slashes -----

printf 'int lib_fn(void) { return 1; }\n' > lib.c
printf 'int wp = WPMACRO;\n' > wp.c

# Linker options from Python's sysconfig LDSHARED and common GNU ld usage.
expect "-Wl,--exclude-libs,ALL (value consumed) links a shared object" sh -c \
  "'$ANDOC' -shared -fPIC -Wl,--exclude-libs,ALL lib.c -o lib_ex.so"

for opt in -Wl,-Bsymbolic-functions -Wl,--enable-new-dtags -Wl,--no-undefined-version \
  -Wl,-Map=lib.map -Wl,-Map,lib.map -Wl,-rpath-link,. -Wl,-export-dynamic-symbol=lib_fn \
  -Wl,--export-dynamic-symbol,lib_fn -Wl,-z,relro -Wl,--hash-style=gnu -Wl,--build-id
do
  expect "$opt is accepted" sh -c "'$ANDOC' -shared -fPIC $opt lib.c -o lib_opt.so"
done

expect "-Wl,-soname=X sets the SONAME" sh -c \
  "'$ANDOC' -shared -fPIC -Wl,-soname=libx.so.1 lib.c -o lib_sn.so && readelf -d lib_sn.so | grep -q 'Library soname: \[libx.so.1\]'"

expect "an unknown -Wl option is warned about and ignored" sh -c \
  "'$ANDOC' -shared -fPIC -Wl,--frobnicate lib.c -o lib_unk.so 2>log_unk && grep -q 'ignoring unsupported linker option' log_unk"

expect_fail "the ld personality still rejects unknown options" "unrecognized linker option" \
  "$ANDOC" ld --frobnicate

expect "-static with -shared is accepted" sh -c \
  "'$ANDOC' -shared -static lib.c -o lib_st.so"
expect_fail "-static for an executable is refused" "static linking is not supported" \
  "$ANDOC" -static lib.c -o lib_static_exe

# -M / -MM with -o write the rule to FILE (gcc behaviour).
expect "-M -o FILE writes the rule to FILE" sh -c \
  "'$ANDOC' -M dep.c -o dep_m.d && grep -q '^dep.o: dep.c' dep_m.d"

# -Wp,... passes preprocessor options through.
expect "-Wp,-MD,FILE writes the dependency file" sh -c \
  "'$ANDOC' -c dep.c -Wp,-MD,dep_wp.d -o dep_wp.o && grep -q 'dep.h' dep_wp.d"
expect "-Wp,-D applies the macro" sh -c \
  "'$ANDOC' -E -Wp,-DWPMACRO=5 wp.c | grep -q 'int wp = 5;'"
expect "-Wp,-D,NAME,VAL (separate item) applies the macro" sh -c \
  "'$ANDOC' -E -Wp,-D,WPMACRO=6 wp.c | grep -q 'int wp = 6;'"

# -dM prints the macros in effect; -E -P drops the line markers.
expect "-dM lists a -D macro" sh -c \
  "'$ANDOC' -dM -E -DFOO=1 macro.c | grep -qx '#define FOO 1'"
expect "-dM lists a function-like macro" sh -c \
  "'$ANDOC' -dM -E '-DG(x)=x+1' macro.c | grep -qx '#define G(x) x+1'"
expect "-dM does not list __FILE__" sh -c \
  "! '$ANDOC' -dM -E macro.c | grep -q '__FILE__'"
expect "-E -P prints no line markers" sh -c \
  "'$ANDOC' -E -P -DFOO=1 macro.c | grep -qx 'int foo = 1;' && ! '$ANDOC' -E -P -DFOO=1 macro.c | grep -q '^# '"
expect "-E without -P keeps line markers" sh -c \
  "'$ANDOC' -E -DFOO=1 macro.c | grep -q '^# 1 '"

# Trailing slashes on include directories are dropped.
expect "-I DIR/ is listed without its trailing slash" sh -c \
  "'$ANDOC' -v -fsyntax-only -I$WORK/ dep.c 2>&1 | grep -qx ' $WORK'"

# --- _BitInt constraints ----------------------------------------------------

# rejects DESC WANT CODE: compiling CODE must fail with WANT in the message
rejects() {
  printf '%s\n' "$3" > reject.c
  expect_fail "$1" "$2" "$ANDOC" -std=c23 -fsyntax-only reject.c
}
rejects "_BitInt(0)" "must be positive" '_BitInt(0) x;'
rejects "unsigned _BitInt(-1)" "must be positive" 'unsigned _BitInt(-1) x;'
rejects "signed _BitInt(1)" "at least 2 bits" '_BitInt(1) x;'
rejects "_BitInt(65536)" "at most 65535" '_BitInt(65536) x;'
rejects "_BitInt with a variable width" "constant" 'int n; _BitInt(n) x;'
rejects "_BitInt without a width" "expected" '_BitInt x;'
rejects "long _BitInt" "invalid type" 'long _BitInt(9) x;'
rejects "_BitInt int" "invalid type" '_BitInt(9) int x;'
rejects "signed unsigned _BitInt" "invalid type" 'signed _BitInt(9) unsigned x;'
rejects "_Complex _BitInt" "_Complex cannot be applied" '_Complex _BitInt(9) x;'
rejects "a bit-field wider than its _BitInt" "width" 'struct s { _BitInt(9) f : 10; };'
rejects "an enumeration over _BitInt" "underlying type" 'enum e : _BitInt(9) { A };'
rejects "conflicting _BitInt widths" "conflicting\|different" 'extern _BitInt(9) x; extern _BitInt(10) x;'
rejects "a pointer to another width" "incompatible" '_BitInt(9) *p; _BitInt(10) *q; void f(void) { p = q; }'
rejects "a pointer to the standard type of the width" "incompatible" '_BitInt(32) *p; int *q; void f(void) { p = q; }'
rejects "a wide _BitInt for a pointer" "int-conversion" 'int *p; void f(_BitInt(99) x) { p = x; }'
rejects "_BitInt subscript of an integer" "" 'int f(_BitInt(99) x) { return x[x]; }'
rejects "duplicate wide case" "duplicate case" \
  'int f(_BitInt(99) x) { switch (x) { case 1wb: case 0 ... 3: return 1; } return 0; }'
rejects "wide case range the wrong way round" "empty range" \
  'int f(_BitInt(99) x) { switch (x) { case 3 ... 1: return 1; } return 0; }'
rejects "% on a floating operand" "invalid operands" 'double f(_BitInt(99) x) { return x % 2.0; }'
rejects "constexpr value out of range" "representable" 'constexpr _BitInt(99) x = 1ull << 63, y = (_BitInt(200))1 << 98;'
rejects "small constexpr value out of range" "representable" 'constexpr _BitInt(5) x = 16;'
rejects "a constant divided by zero" "zero" 'static _BitInt(99) x = 1wb / 0;'
rejects "wbl suffix" "suffix\|constant" 'int x = 1wbl;'
rejects "wB suffix" "suffix\|constant" 'int x = 1wB;'
rejects "1.0wb" "suffix\|constant" 'int x = 1.0wb;'
rejects "an atomic wide _BitInt" "not supported" '_Atomic _BitInt(65) x;'
rejects "an atomic wide _BitInt, specifier form" "not supported" '_Atomic(_BitInt(65)) x;'
expect "wb constants in #if" sh -c \
  "printf '#if 5wb != 5 || -1wb >= 0 || 18446744073709551615uwb != ~0ull\n#error no\n#endif\n' > pp.c && '$ANDOC' -std=c23 -fsyntax-only pp.c"
echo 'int f(a, b) _BitInt(7) a; _BitInt(99) b; { return a + b; }' > bkr.c
expect "K&R parameters of _BitInt type" "$ANDOC" -std=gnu11 -c bkr.c -o bkr.o
expect "_BitInt in every language mode" sh -c \
  "echo 'unsigned _BitInt(77) x = 3uwb;' > modes.c && for s in c99 gnu11 c17 gnu23; do '$ANDOC' -std=\$s -fsyntax-only modes.c || exit 1; done"

# --- Complex numbers ---------------------------------------------------------

complex_rejects() {
  rejects "complex: $1" "$2" "double _Complex z, w; int *p; int n; struct s { int a; } s; void f(void) { $1; }"
}
complex_rejects 'z < w' "invalid operands to a comparison"
complex_rejects 'n >= z' "invalid operands to a comparison"
complex_rejects 'z % 2' "complex operand"
complex_rejects 'n &= z' "complex operand"
complex_rejects 'z << 1' "invalid operands to shift"
complex_rejects 'switch (z) {}' "not an integer"
complex_rejects 'p + z' "invalid operands"
complex_rejects 'p[z]' "invalid operands"
complex_rejects 'p = z' "incompatible types"
complex_rejects '(int *)z' "invalid cast"
complex_rejects 'z = s' "incompatible types"
complex_rejects '_Complex struct s c' "_Complex cannot be applied"
complex_rejects '_Complex _Bool c' "_Complex cannot be applied"
complex_rejects '_Complex _Complex double c' "duplicate"
complex_rejects '_Complex unsigned double c' "invalid type"
complex_rejects '_Atomic double _Complex c' "not supported"
complex_rejects '__real__ s' "operand of __real__"
complex_rejects '__real__ (z + 1) = 1' "not an lvalue"
complex_rejects '__imag__ n = 1' "not an lvalue"
complex_rejects '1.0ii' "suffix"
complex_rejects '1i / 2i' "division of complex integers"
complex_rejects '__builtin_isnan(z)' "real argument"
complex_rejects 'enum { E = 1.0i }' "integer constant"
complex_rejects 'constexpr double _Complex c = 0.1L' "representable"

expect "__STDC_NO_COMPLEX__ is not defined" sh -c \
  "! '$ANDOC' -dM -E macro.c | grep -q '__STDC_NO_COMPLEX__\|__STDC_IEC_559_COMPLEX__\|__STDC_IEC_60559_COMPLEX__'"
expect "_Complex in every language mode" sh -c \
  "echo 'double _Complex f(double _Complex x) { return x * 2.0i; }' > modes.c && for s in c99 gnu11 c17 gnu23; do '$ANDOC' -std=\$s -fsyntax-only modes.c || exit 1; done"
echo 'double _Complex f(double _Complex a, double _Complex b) { return a OP b; }' > cx.c
# cx_calls OP OPTIONS NAME...: exactly these runtime functions are called
cx_calls() {
  op=$1 opts=$2; shift 2
  expect "a $op b with '$opts' calls: $*" sh -c \
    "'$ANDOC' '-DOP=$op' $opts -c cx.c -o cx.o && test \"\$(nm -u cx.o | sed 's/.* //' | tr '\n' ' ')\" = '${*:+$* }'"
}
for o in -O0 -O2; do
  cx_calls '*' "$o" __muldc3
  cx_calls '/' "$o" __divdc3
  for l in -ffast-math -Ofast -fcx-limited-range; do
    cx_calls '*' "$o $l"
    cx_calls '/' "$o $l"
  done
  cx_calls '*' "$o -fcx-fortran-rules"
  cx_calls '/' "$o -fcx-fortran-rules" __divdc3
  cx_calls '*' "$o -ffast-math -fno-fast-math" __muldc3
  cx_calls '*' "$o -fcx-limited-range -fno-cx-limited-range" __muldc3
done

# --- C23 programs of one line -----------------------------------------------

# c23_valid.txt must compile without an error, c23_invalid.txt (each line
# breaks a constraint) must be rejected with one, and c23_warn.txt must compile
# with a warning. " @@ " in a line starts a new line.
c23_lines() {
  local file=$1 want=$2 bad=0 n=0 line status
  while IFS= read -r line; do
    n=$((n + 1))
    printf '%s\n' "$line" | awk '{ gsub(/ @@ /, "\n"); print }' > c23line.c
    "$ANDOC" -std=c23 -O2 -c c23line.c -o c23line.o > c23line.err 2>&1
    status=$?
    case $want in
    valid) [ $status -eq 0 ] ;;
    invalid) [ $status -eq 1 ] && grep -q ": error: " c23line.err ;;
    warn) [ $status -eq 0 ] && grep -q ": warning: " c23line.err ;;
    esac || { echo "  $(basename "$file"):$n: $line"; bad=1; }
  done < "$file"
  return $bad
}
expect "valid C23 lines compile" c23_lines "$ROOT/tests/driver/c23_valid.txt" valid
expect "invalid C23 lines are rejected" c23_lines "$ROOT/tests/driver/c23_invalid.txt" invalid
expect "valid C23 tokens and directives compile" c23_lines "$ROOT/tests/driver/c23_lex_valid.txt" valid
expect "invalid C23 tokens and directives are rejected" c23_lines "$ROOT/tests/driver/c23_lex_invalid.txt" invalid
expect "questionable C23 lines are warned about" c23_lines "$ROOT/tests/driver/c23_warn.txt" warn

# How severe a diagnostic is depends on the language version and the options.
echo 'const int *p; int *q; void f(void) { q = p; }' > sev.c
expect "a dropped qualifier is a warning before C23" "$ANDOC" -c sev.c -o sev.o
expect_fail "a dropped qualifier is an error in C23" "-Wdiscarded-qualifiers" "$ANDOC" -std=c23 -c sev.c -o sev.o
expect "-Wno-error=NAME makes it a warning" "$ANDOC" -std=c23 -Wno-error=discarded-qualifiers -c sev.c -o sev.o
expect_fail "-Werror=NAME makes it an error" "-Wdiscarded-qualifiers" \
  "$ANDOC" -Werror=discarded-qualifiers -c sev.c -o sev.o
expect "-Wno-NAME silences it" sh -c "test -z \"\$('$ANDOC' -std=c23 -Wno-discarded-qualifiers -c sev.c -o sev.o 2>&1)\""
echo 'int *p; void f(int x) { p = x; }' > sev2.c
expect_fail "an integer for a pointer is an error" "-Wint-conversion" "$ANDOC" -c sev2.c -o sev.o
expect "-fpermissive accepts an integer for a pointer" "$ANDOC" -fpermissive -c sev2.c -o sev.o
echo 'int size(void) { return sizeof(void); }' > sev3.c
"$ANDOC" -pedantic -c sev3.c -o sev.o 2> sev3.err
expect "-pedantic warns about an extension" grep -q "Wpedantic" sev3.err
expect "it is quiet by default" "$ANDOC" -Werror -c sev3.c -o sev.o
printf '#pragma GCC diagnostic ignored "-Wint-conversion"\n' | cat - sev2.c > sev3.c
expect "#pragma GCC diagnostic ignored" "$ANDOC" -c sev3.c -o sev.o

# The C23 keywords are names before C23, and K&R definitions still work.
cat > old.c <<'EOF'
int bool, true, false, nullptr, constexpr, static_assert, thread_local, alignas, alignof, typeof_unqual;
int noreturn, unsequenced;
int f(a, b) int a; char *b; { return a + bool + true; }
int g(); int h(void) { return g(1, 2) + f(1, "x"); }
void k(int x) { auto int y = x; switch (y) { case 1: bool = 2; } }
EOF
expect "C23 keywords are ordinary names in gnu11" "$ANDOC" -std=gnu11 -c old.c -o old.o
expect_fail "and keywords in C23" "error" "$ANDOC" -std=c23 -c old.c -o old.o

# --- output that is not a regular file --------------------------------------

# A pipe stands for /dev/null here: it must be written to, not replaced.
echo 'int main(void) { return 0; }' > dev.c
mkfifo dev.pipe
mkdir want   # the same name: a linked file holds its own
for how in "-c dev.c" "dev.c" "-shared -fPIC dev.c" "--target=x86_64-windows -nostdlib -Wl,-e,main dev.c"; do
  # shellcheck disable=SC2086
  "$ANDOC" $how -o want/dev.pipe > dev.log 2>&1
  timeout 20 cat dev.pipe > dev.got &
  # shellcheck disable=SC2086
  expect "-o PIPE writes to it ($how)" timeout 20 "$ANDOC" $how -o dev.pipe
  wait $!
  expect "and leaves it in place" sh -c "[ -p dev.pipe ] && cmp want/dev.pipe dev.got"
done

# --- <complex.h> and <tgmath.h> ----------------------------------------------

for f in 'cbrt(z)' 'floor(z)' 'atan2(1, z)' 'fma(1, z, 2)' 'ldexp(z, 1)'; do
  printf '%s\n' '#include <tgmath.h>' "double complex z; void f(void) { $f; }" > tg.c
  expect_fail "<tgmath.h> has no complex $f" "" "$ANDOC" -fsyntax-only tg.c
done
printf '%s\n' '#include <complex.h>' \
  '_Static_assert(__STDC_VERSION_COMPLEX_H__ >= 202311L, "");' \
  'constexpr double complex z = CMPLX(1, -0.0);' > cx.c
for t in x86_64-windows x86_64-windows-posix; do
  expect "<complex.h> in C23 for $t" "$ANDOC" --target=$t -std=c23 -fsyntax-only cx.c
done
# What Bionic has only from API level 26 is in the archive for it.
printf '%s\n' 'double _Complex clog(double _Complex);' \
  'long double _Complex cexpl(long double _Complex);' \
  'double _Complex f(double _Complex z) { return clog(z) + cexpl(z); }' > cl.c
for a in aarch64 x86_64; do
  [ -f "$ROOT/lib/$a/libandoc_c23.a" ] || continue
  expect "clog and cexpl for Android on $a" "$ANDOC" --target=$a-linux-android24 -fPIC -shared \
    -s -nostdlib cl.c "$ROOT/lib/$a/libandoc_c23.a" "$ROOT/lib/$a/libandoc_rt.a" -o cl.so
  expect "they are not exported from the shared object" sh -c \
    "! grep -q 'clog\|cexpl' cl.so"
done

# --- Assembly files ---------------------------------------------------------

mkdir asmdir
printf '.set value, 41\n' > asmdir/value.inc
printf '#define NAME answer\n' > asmdir/name.h
printf '.include "value.inc"\n.data\n.globl answer\nanswer: .long value + 1\n' > plain.s
printf '#include "name.h"\n#ifndef __ASSEMBLER__\n#error no\n#endif\n# not a directive: don'"'"'t\n.data\n.globl NAME\nNAME: .long EXTRA + 1 // 42\n' > pp.S
printf 'extern int answer; int main(void) { return answer != 42; }\n' > useasm.c
printf 'int f(void);\n__asm__(".data\\n" ".globl answer\\nanswer: .long 42\\n");\nint main(void) { extern int answer; return answer != 42; }\n' > topasm.c
run() { [ "$(uname -s)" = Linux ] || return 0; "$@"; }
expect ".s is assembled and linked, -Wa,-I" "$ANDOC" -Wa,-I,asmdir,--noexecstack useasm.c plain.s -o t1
expect "that program works" run ./t1
expect ".S is preprocessed" "$ANDOC" -Iasmdir -DEXTRA=41 -c pp.S -MD
expect "-MD of a .S file" grep -q 'asmdir/name.h' pp.d
expect ".S object links" "$ANDOC" useasm.c pp.o -o t2
expect "that program works too" run ./t2
expect "-E of a .S file" sh -c "'$ANDOC' -Iasmdir -DEXTRA=41 -E pp.S | grep -qx 'answer: .long 41 + 1'"
expect "-x assembler from stdin" sh -c "'$ANDOC' -Iasmdir -x assembler -c - -o in.o < plain.s"
expect "-x assembler-with-cpp" "$ANDOC" -x assembler-with-cpp -Iasmdir -DEXTRA=1 -c pp.S -o x.o
expect "-Wa,--defsym" sh -c "printf '.long outer\n.ifndef outer\n.error \"no\"\n.endif\n' > d.s && '$ANDOC' -Wa,--defsym,outer=5 -c d.s"
expect "-Xassembler" "$ANDOC" -Xassembler -Iasmdir -c plain.s
expect "top-level asm" "$ANDOC" topasm.c -o t3
expect "that program works as well" run ./t3
printf 'nop\nfrobnicate\n' > bad.s
expect_fail "an error names file and line" "bad.s:2: error: unknown instruction 'frobnicate'" "$ANDOC" -c bad.s
printf '\n#include "bad.inc"\n' > bad2.S
printf 'nop\n\nfrobnicate\n' > bad.inc
expect_fail "also in included files" "bad.inc:3: error" "$ANDOC" -c bad2.S
printf 'int x;\nasm("nop\\n"\n    "frobnicate");\n' > bad3.c
expect_fail "and in top-level asm" "bad3.c:2:5: error: unknown instruction 'frobnicate'" "$ANDOC" -c bad3.c
expect_fail "top-level asm has no operands" "cannot have operands" sh -c "echo 'asm(\"nop\" : : );' | '$ANDOC' -x c -c - -o y.o"

# --- C++ --------------------------------------------------------------------

cat > prog.cc <<'EOF'
extern "C" int puts(const char *);
struct S { S() { puts("made"); } ~S() { puts("gone"); } } s;
#if __cplusplus < STD
#error too old
#endif
int main() {
  static_assert(sizeof 'a' == 1, "C++");
#ifdef __EXCEPTIONS
  try { throw 1; } catch (int) { puts("caught"); }
#endif
}
EOF
printf 'made\ncaught\ngone\n' > want.txt
printf 'made\ngone\n' > want-no-eh.txt
for ext in cpp cxx C c++ ii; do
  sed 's/STD/201703L/' prog.cc > "p.$ext"
  expect ".$ext is C++" sh -c "'$ANDOC' p.$ext -o cxx1 && ./cxx1 | cmp - want.txt"
done
expect "-x c++" sh -c "'$ANDOC' -std=gnu++11 -DSTD=201103L -x c++ - -o cxx1 < prog.cc && ./cxx1 | cmp - want.txt"
expect "-std=c++20" sh -c "'$ANDOC' -std=c++20 -DSTD=202002L prog.cc -o cxx1 && ./cxx1 | cmp - want.txt"
expect "-fno-exceptions" sh -c "'$ANDOC' -fno-exceptions -DSTD=1 prog.cc -o cxx1 && ./cxx1 | cmp - want-no-eh.txt"
ln -sf "$ANDOC" bin/andoc++
cp prog.cc prog-as.c
expect "andoc++ takes .c as C++" sh -c "bin/andoc++ -DSTD=1 prog-as.c -o cxx1 && ./cxx1 | cmp - want.txt"
expect "--driver-mode=g++ is andoc++" sh -c "'$ANDOC' --driver-mode=g++ -DSTD=1 prog-as.c -o cxx1m && ./cxx1m | cmp - want.txt"
expect "--driver-mode=gcc is andoc" sh -c "echo 'int class = 0;' > cmode.c && bin/andoc++ --driver-mode=gcc -c cmode.c"
echo 'int f(int class) { return class; }' > inc.c
expect "C and C++ in one command" sh -c "'$ANDOC' -DSTD=1 prog.cc inc.c -o cxx1 && ./cxx1 | cmp - want.txt"

# What build tools of packages say to g++.
expect "-std=c++11 and c++23" sh -c "'$ANDOC' -std=c++11 -DSTD=201103L prog.cc -o cxx1 && '$ANDOC' -std=c++23 -DSTD=202002L prog.cc -o cxx1"
expect "-lstdc++ names our own library" sh -c \
  "'$ANDOC' -DSTD=1 -stdlib=libstdc++ -static-libstdc++ -static-libgcc prog.cc -lstdc++ -lgcc_s -lm -o cxx1 && ./cxx1 | cmp - want.txt"
cat > pylib.cc <<'EOF'
#include <map>
#include <string>
#include <stdexcept>
static std::map<std::string, int> names;
inline int shared(int x) { static int n; return n += x; }
int hidden_by_flag() { return shared(1); }
thread_local std::string tls;
extern "C" __attribute__((visibility("default"))) int entry(int k) {
  try {
    tls += "x";
    names["a"] += k;
    if (k > 1) throw std::runtime_error("k");
  } catch (std::exception &e) { return -shared(1); }
  return names["a"] + hidden_by_flag();
}
EOF
echo 'int entry(int); int main(void) { return entry(1) == 2 && entry(2) == -2 ? 0 : 1; }' > pymain.c
# What every C++ file defines that uses it is in the program once.
cat > once.h <<'EOF'
#include <cstdio>
#include <stdexcept>
template <class T> struct Big { static int made; T a[600]; virtual ~Big() { made--; } virtual int sum(int x);
  Big() : a() { made++; } };
template <class T> int Big<T>::made = 100;
template <class T> __attribute__((noinline)) int Big<T>::sum(int x) {
  static int calls = 0;
  static const Big *first = this;
  if (x < 0) throw std::out_of_range("sum");
  for (T &e : a) x += e;
  return x + ++calls + (first == nullptr);
}
inline int table[3000] = {1, 2, 3};
inline thread_local int per_thread = 5;
inline __attribute__((noinline)) int caught(Big<int> *b) { try { return b->sum(-1); } catch (std::exception &) { return ++per_thread; } }
int other(int);
typedef int fn(Big<int> *);
fn *address();
EOF
echo '#include "once.h"
int other(int x) { Big<int> b; table[1]++; return b.sum(x) + caught(&b) * 100; }
fn *address() { return caught; }' > once1.cc
cat > once2.cc <<'EOF'
#include "once.h"
int main() { Big<int> b; int x = other(1); x += b.sum(0) * 1000 + caught(&b) * 100000;
  printf("%d %d %d %d %d\n", x, table[1], per_thread, Big<int>::made, address() == caught); }
EOF
echo '702602 3 7 101 1' > once.txt
for O in 0 2; do
  "$ANDOC" -O$O -fPIC -c once1.cc -o once1.o && "$ANDOC" -O$O -fPIC -c once2.cc -o once2.o
  g++ -std=c++17 -nostdinc++ -isystem "$ROOT/include/c++" -w -O$O -fPIC -c once2.cc -o once2g.o
  expect "inline functions are in the program once, -O$O" sh -c "'$ANDOC' once1.o once2.o -o once && ./once | cmp - once.txt"
  expect "... and take their space once, -O$O" sh -c "
    size -A once | awk '\$1 == \".data\" { a = \$2 } END { exit !(a > 12000 && a < 24000) }'"
  expect "... with g++'s and GNU ld, -O$O" sh -c "'$ANDOC' once1.o once2g.o -o once && ./once | cmp - once.txt &&
    '$ANDOC' once2g.o once1.o -o once && ./once | cmp - once.txt && ld -r once1.o once2.o -o once3.o && '$ANDOC' once3.o -o once && ./once | cmp - once.txt"
  expect "... in a shared library, -O$O" sh -c "'$ANDOC' -shared once1.o -o libonce.so && '$ANDOC' once2.o -L. -lonce -Wl,-rpath,. -o once && ./once | cmp - once.txt"
done
# Equal strings are kept once, whichever compiler made them.
cat > str1.c <<'EOF'
const char *s1(void) { return "a string that two files have"; } const char *n1(void) { return "b\0b"; }
const char *t1(void) { return "only here" + 5; } const char *f1(void) { return __func__; } const char *e1(void) { return ""; }
EOF
cat > str2.c <<'EOF'
#include <stdio.h>
#include <string.h>
const char *s1(void), *n1(void), *t1(void), *f1(void), *e1(void);
extern __typeof__(L' ') w[];
__typeof__(L' ') w[] = L"wide";
int main(void) {
  const char *p = "a string that two files have";
  return !(p == s1() && !memcmp(n1(), "b\0b", 4) && !strcmp(t1(), "here") && !strcmp(f1(), "f1") && !*e1() && w[3] == 'e');
}
EOF
for O in 0 2; do
  expect "equal strings of two files, -O$O" sh -c "'$ANDOC' -O$O str1.c str2.c -o str && ./str && test \$(strings str | grep -c 'two files') = 1"
done
gcc -O2 -c str1.c -o str1g.o      # at -O0 it does not let a linker merge them
expect "... one of them gcc's" sh -c "'$ANDOC' -O2 str1g.o str2.c -o str && ./str"
cat > ti.cc <<'EOF'
#include <typeinfo>
template <class T> const char *f(T) { constexpr bool b = sizeof(T) == 1; return b ? typeid(T *).name() : ""; }
int main() { return *f(1); }
EOF
expect "a type_info that nothing needs" sh -c "'$ANDOC' -O2 ti.cc -c -o ti.o && ! nm ti.o | grep _ZTI"

printf '__attribute__((weak)) int w() { return 1; }\nint main() { return w(); }\n' > once3.cc
expect "a weak function is not in a group" sh -c "'$ANDOC' -c once3.cc -o once3.o && ! readelf -SW once3.o | grep -q GROUP"

if command -v readelf >/dev/null; then
  # defined FILE: its defined dynamic symbols; needed FILE: its DT_NEEDED
  defined() { readelf -W --dyn-syms "$1" | awk '$7 != "UND" && $7 != "Ndx" && NF >= 8 { print $8 }' | sort | tr '\n' ' '; }
  needed() { readelf -d "$1" | sed -n 's/.*NEEDED.*\[\(.*\)\]/\1/p' | sort | tr '\n' ' '; }
  expect "a shared object of C++ files" sh -c \
    "'$ANDOC' -fPIC -fvisibility=hidden -c pylib.cc && bin/andoc++ -shared pylib.o -lstdc++ -lc -lc -o libpylib.so && '$ANDOC' pymain.c -L. -lpylib -Wl,-rpath,. -o pymain && ./pymain"
  expect "exports what it says ($(defined libpylib.so))" [ "$(defined libpylib.so)" = "entry " ]
  expect "and needs no C++ library ($(needed libpylib.so))" sh -c "! echo '$(needed libpylib.so)' | grep -q 'stdc\|gcc\|libc\..*libc\.'"
  "$ANDOC" -fPIC -fvisibility-inlines-hidden -shared pylib.cc -o libpylib.so
  expect "-fvisibility-inlines-hidden" [ "$(defined libpylib.so)" = "_Z14hidden_by_flagv _ZTH3tls entry tls " ]
  echo 'int a(void) { return 1; } __attribute__((visibility("default"))) int b(void) { return a(); }' > vis.c
  "$ANDOC" -fPIC -fvisibility=hidden -shared vis.c -o libvis.so
  expect "-fvisibility=hidden in C" [ "$(defined libvis.so)" = "b " ]
  echo '__attribute__((weak)) int a(void) { return 1; } int c(void) { return a(); }' > vis1.c
  echo '__attribute__((weak, visibility("hidden"))) int a(void) { return 1; } int d(void) { return a(); }' > vis2.c
  for order in "vis1.c vis2.c" "vis2.c vis1.c"; do
    "$ANDOC" -fPIC -shared $order -o libvis.so
    expect "the strictest visibility of $order" [ "$(defined libvis.so)" = "c d " ]
  done
  echo 'int c(void) { return 1; }' > excl.c
  echo 'int c(void); int b(void) { return c(); }' > vis.c
  "$ANDOC" -fPIC -c excl.c && bin/ar rcs libexcl.a excl.o
  "$ANDOC" -fPIC -shared vis.c libexcl.a -o libvis.so
  expect "a member of an archive is exported" [ "$(defined libvis.so)" = "b c " ]
  "$ANDOC" -fPIC -shared vis.c libexcl.a -Wl,--exclude-libs,ALL -o libvis.so
  expect "but not with --exclude-libs" [ "$(defined libvis.so)" = "b " ]
fi

# --- ar personality ---------------------------------------------------------

printf 'AAAA' > a.o
printf 'BBBBBBB' > b.o
expect "ar rcs creates an archive" bin/ar rcs libx.a a.o b.o
expect "ar t lists both members" sh -c "bin/ar t libx.a | grep -qx a.o && bin/ar t libx.a | grep -qx b.o"
expect "ar has a version" sh -c "bin/ar --version | grep -q AndoC"
expect "ar takes T" bin/ar csrDT liby.a a.o b.o
expect "and writes the same archive" cmp libx.a liby.a
mkdir extracted
expect "ar x extracts members" sh -c "cd extracted && ../bin/ar x ../libx.a"
expect "extracted members match the originals" sh -c \
  "cmp a.o extracted/a.o && cmp b.o extracted/b.o"
expect "ar d deletes a member" sh -c "bin/ar d libx.a b.o && ! bin/ar t libx.a | grep -qx b.o"
expect "ranlib indexes an archive" bin/ranlib libx.a
# A thin archive (ar rcsT), written here by hand: two members, no data.
mkdir -p thin/sub
echo 'int one(void) { return 1; }' > thin/one.c
echo 'int two(void) { return 2; }' > thin/two.c
"$ANDOC" -c thin/one.c -o thin/one.o && "$ANDOC" -c thin/two.c -o thin/sub/a_long_member_name.o
{
  printf '!<thin>\n'
  printf '%-16s%-12s%-6s%-6s%-8s%-10s`\n' // '' '' '' '' 33
  printf 'one.o/\nsub/a_long_member_name.o/\n\n'
  printf '%-16s%-12s%-6s%-6s%-8s%-10s`\n' /0 0 0 0 644 $(wc -c < thin/one.o)
  printf '%-16s%-12s%-6s%-6s%-8s%-10s`\n' /7 0 0 0 644 $(wc -c < thin/sub/a_long_member_name.o)
} > thin/lib.a
echo 'int one(void), two(void); int main(void) { return one() + two() - 3; }' > thinmain.c
expect "a thin archive links" sh -c "'$ANDOC' thinmain.c thin/lib.a -o thinmain"
expect "that program works" run ./thinmain
rm thin/sub/a_long_member_name.o
expect_fail "a missing member of it is named" "a_long_member_name.o" "$ANDOC" thinmain.c thin/lib.a -o thinmain

# Type-based aliasing is on, and off for a file that asks for that.
cat > alias.c <<'EOF'
int printf(const char *, ...);
#ifdef MAY
typedef int __attribute__((may_alias)) I;
#else
typedef int I;
#endif
__attribute__((noinline)) int f(I *i, float *x) { int a = *i; *x = 1; return *i - a; }
int main(void) { int i = 0; return f((I *)&i, (float *)&i) != 0x3f800000; }
EOF
expect "-fno-strict-aliasing" sh -c "'$ANDOC' -O2 -fno-strict-aliasing alias.c -o alias && ./alias"
expect "__attribute__((may_alias))" sh -c "'$ANDOC' -O2 -DMAY alias.c -o alias && ./alias"

# A variable of the program is addressed directly, one of a shared library
# through its GOT, where the program's variable of the same name takes over.
echo 'int shared_v = 1; int get_v(void) { return shared_v; } int *addr_v(void) { return &shared_v; }' > piclib.c
echo 'int shared_v = 2; int get_v(void); int *addr_v(void); int main(void) { return !(get_v() == 2 && addr_v() == &shared_v); }' > picmain.c
for o in -O0 -O2; do
  expect "a shared library uses the program's variable $o" sh -c \
    "'$ANDOC' $o -fPIC -c piclib.c -o piclib.o && '$ANDOC' -shared piclib.o -o libpiclib.so && '$ANDOC' $o -c picmain.c && '$ANDOC' picmain.o -L. -lpiclib -o picmain && LD_LIBRARY_PATH=. ./picmain"
  expect "-shared alone is enough $o" sh -c "'$ANDOC' $o -shared piclib.c -o libpiclib.so && LD_LIBRARY_PATH=. ./picmain"
done

# What only gcc's own directory has is found there; long linker options may
# have one dash.
if [ "$(uname -s)" = Linux ] && [ -e "$(gcc -print-file-name=libgomp.so 2>/dev/null)" ]; then
  expect "-lgomp" sh -c "echo 'int omp_get_max_threads(void); int main(void) { return omp_get_max_threads() < 1; }' > gomp.c && '$ANDOC' gomp.c -lgomp -o gomp && ./gomp"
fi
expect "-Wl,-strip-all" sh -c "echo 'int main(void) { return 0; }' > strip.c && '$ANDOC' strip.c -Wl,-strip-all,-gc-sections -o strip 2> strip.err && ./strip && ! grep . strip.err"

# Tables of definitions (#pragma andoc table), which <arm_neon.h> uses. The
# header and its table are in a resource directory made for the test.
mkdir -p res/include sub
ln -s "$ROOT/lib" res/lib
ln -s "$ROOT"/include/* res/include/
cat > res/include/tab.h <<'EOF'
#ifndef TAB_H
#define TAB_H
typedef int tab_t;
#pragma andoc table "tab.tab"
#endif
EOF
cat > res/include/tab.tab <<'EOF'
t_inc static inline tab_t t_inc(tab_t a) { return a + 1; }
t_inc2 static inline tab_t t_inc2(tab_t a) { return t_inc(t_inc(a)); }
#t_twice(a) ((a) * 2)
#t_twice_inc(a) t_twice(t_inc(a))
t_line static inline tab_t t_line(void) { return t_twice_inc(3); }
t_bad static inline tab_t t_bad(void) { return no_such_name; }
EOF
RES=$PWD/res
tab() { ANDOC_RESOURCE_DIR=$RES "$ANDOC" "$@"; }
tabrun() { tab "$@" -o tabprog && ./tabprog; }
cat > tab1.c <<'EOF'
#ifdef __cplusplus
extern "C"
#endif
int g(void);
#ifdef t_twice
#error "defined before the header"
#endif
#include <tab.h>
#include <tab.h>
#ifndef t_twice
#error "no t_twice"
#endif
#if !defined(t_twice_inc) || defined(t_inc) || defined(t_nothing)
#error "defined()"
#endif
#define CAT(a, b) a##b
#define UNUSED t_bad()
#undef t_twice_inc
#define t_twice_inc(a) ((a) + 100)
#define tab_t no_such_type
#define static
struct S { int t_inc; };
int main(void) {
  struct S s = {5};
  int t_inc2 = CAT(t_, inc)(s.t_inc);
  if (t_inc2 != 6 || t_twice(4) != 8 || CAT(t_tw, ice)(4) != 8 || t_twice_inc(1) != 101)
    return 1;
  if (__LINE__ != 28)
    return 2;
  goto t_line;
t_line:
  return g() != 5;
}
EOF
cat > tab2.c <<'EOF'
#ifdef __cplusplus
extern "C" {
#endif
#include <tab.h>
int g(void);
#ifdef __cplusplus
}
#endif
#undef t_twice
#define t_twice(a) t_inc2(a)
int g(void) { return t_twice(3); }
EOF
for x in c c++; do
  expect "a table of definitions, $x" tabrun -x $x tab1.c tab2.c
  expect "a table: -E compiles again, $x" sh -c "ANDOC_RESOURCE_DIR='$RES' '$ANDOC' -x $x -E tab2.c -o sub/tab2.c &&
    ANDOC_RESOURCE_DIR='$RES' '$ANDOC' -x $x -c tab2.c -o tab2a.o && cd sub && '$ANDOC' -x $x -c tab2.c -o tab2b.o && cmp ../tab2a.o tab2b.o"
  mv sub/tab2.c tab2.$x.i
done
expect "a table: -E output is for gcc too" gcc -Werror -x c -c tab2.c.i -o tab2c.o
expect "a table: several files with -c" tab -c tab1.c tab2.c
expect "a table is a dependency" sh -c "ANDOC_RESOURCE_DIR='$RES' '$ANDOC' -M tab2.c | grep -q '/res/include/tab\.tab'"
expect "a table: only what is used" sh -c "! grep -q 't_bad\|t_line' tab2.c.i"
printf '#include <tab.h>\nint f(void) { return t_bad(); }\n' > tab3.c
expect_fail "an error in a table names its line" "/tab.tab:6:" tab -c tab3.c
printf '#include <tab.h>\nint f(void) {\n return zzz; }\n' > tab3.c
expect_fail "an error after a table names its line" "^tab3.c:3:" tab -c tab3.c
printf 'int f(void) { return t_inc(1); }\n#include <tab.h>\n' > tab3.c
expect "a name before the header is not from the table" sh -c "ANDOC_RESOURCE_DIR='$RES' '$ANDOC' -E tab3.c -o tab3.i && ! grep -q inline tab3.i"
printf 'int x;\n#pragma andoc table "none.tab"\n' > tab3.c
expect "the pragma means nothing in a program" tab -c tab3.c
sed 's/tab\.tab/none.tab/' res/include/tab.h > res/include/none.h
echo '#include <none.h>' > tab3.c
expect_fail "a missing table" "none.tab: cannot open file" tab -c tab3.c
printf 't_inc static inline int t_inc(int a) { ret' > res/include/none.tab
expect_fail "a cut table" "none.tab: the table is damaged" tab -c tab3.c
printf 't_inc int t_inc(int);\nt_dec\n' > res/include/none.tab
expect_fail "a damaged line of a table" "none.tab:2: the table is damaged" tab -c tab3.c
RES=res/
expect "a relative resource directory" tab -c tab2.c

expect_fail "ranlib rejects a missing archive" "No such file" bin/ranlib missing.a

if [ "$fail" -eq 0 ]; then
  echo "driver tests: $pass passed"
  exit 0
fi
echo "driver tests: $pass passed, $fail failed"
exit 1
