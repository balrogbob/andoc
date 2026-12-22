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

# --- C23 programs of one line -----------------------------------------------

# c23_valid.txt must compile without an error, c23_invalid.txt (each line
# breaks a constraint) must be rejected with one, and c23_warn.txt must compile
# with a warning. " @@ " in a line starts a new line.
c23_lines() {
  local file=$1 want=$2 bad=0 n=0 line err status
  while IFS= read -r line; do
    n=$((n + 1))
    printf '%s\n' "${line// @@ /$'\n'}" > c23line.c
    err=$("$ANDOC" -std=c23 -O2 -c c23line.c -o c23line.o 2>&1)
    status=$?
    case $want in
    valid) [ $status -eq 0 ] ;;
    invalid) [ $status -eq 1 ] && [[ $err == *": error: "* ]] ;;
    warn) [ $status -eq 0 ] && [[ $err == *": warning: "* ]] ;;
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

# --- ar personality ---------------------------------------------------------

printf 'AAAA' > a.o
printf 'BBBBBBB' > b.o
expect "ar rcs creates an archive" bin/ar rcs libx.a a.o b.o
expect "ar t lists both members" sh -c "bin/ar t libx.a | grep -qx a.o && bin/ar t libx.a | grep -qx b.o"
mkdir extracted
expect "ar x extracts members" sh -c "cd extracted && ../bin/ar x ../libx.a"
expect "extracted members match the originals" sh -c \
  "cmp a.o extracted/a.o && cmp b.o extracted/b.o"
expect "ar d deletes a member" sh -c "bin/ar d libx.a b.o && ! bin/ar t libx.a | grep -qx b.o"
expect "ranlib indexes an archive" bin/ranlib libx.a
expect_fail "ranlib rejects a missing archive" "No such file" bin/ranlib missing.a

if [ "$fail" -eq 0 ]; then
  echo "driver tests: $pass passed"
  exit 0
fi
echo "driver tests: $pass passed, $fail failed"
exit 1
