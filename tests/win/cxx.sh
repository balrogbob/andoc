#!/usr/bin/env bash
# C++ for the Windows targets, run under Wine.
#
#   tests/win/cxx.sh [--target native|posix] [-O LEVELS] [NAME...]
#
# The programs of tests/cxx/cases, tests/cxx/lib, tests/cxx/eh and tests/win/cxx
# are built for both targets at -O0 and -O2; the output and the exit status must
# be those of g++ on this machine, or for the native target of MinGW's g++ if it
# is installed or those in tests/win/cxx/expected/native (for tests/cxx/eh and tests/win/cxx those in the
# directory expected). A line "// windows: skip REASON" in a program
# leaves it out, and "// native: " or "// posix: " only for that target. Needs `make rt`. JOBS: how many at once.
# RUN: what runs the programs, Wine by default; empty on Windows.
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
RUN=${RUN-$ROOT/tests/win/wine.sh}
export LC_ALL=C.UTF-8      # or Wine has no file names but those in ASCII

# same FILE OUTPUT: whatever the ends of the lines in FILE (git on Windows).
same() { [ -f "$1" ] && diff -q --strip-trailing-cr "$1" "$2" > /dev/null; }

# one TARGET LEVEL FILE: prints a line of the result.
one() {
  t=$1 o=$2 f=$3
  base=$(basename "$f")
  name=${base%.*}
  kind=$(basename "$(dirname "$f")")
  d=$OUT/$t/O$o/$kind
  exe=$d/$name.exe
  triple=x86_64-windows; [ "$t" = posix ] && triple=x86_64-windows-posix
  skip=$(sed -n 's,^// windows: skip ,,p' "$f")
  skip=$skip$(sed -n "s,^// $t: skip ,,p" "$f")
  [ -n "$skip" ] && { echo "skip $t $kind/$name: $skip"; return; }
  flags=$(sed -n 's,^// flags: ,,p' "$f" | sed "s,@root@,$ROOT,g")
  case $kind in
  eh) case $base in *.c) flags=-fandoc-eh ;; esac
      want=$ROOT/tests/cxx/eh/expected/$name.txt ;;
  cxx) want=$ROOT/tests/win/cxx/expected/$name.txt ;;
  *) want=$OUT/want/$kind/$name ;;
  esac
  if [ $kind = lib ]; then
    std=$(sed -n 's|^// std: ||p' "$f")
    flags="$flags -std=${std:-c++17} -I$ROOT/tests/cxx/lib/support"
  fi
  driver=--driver-mode=g++; case $base in *.c) driver= ;; esac
  # "// dll: FILE": made into a DLL that the program uses.
  dll=$(sed -n 's,^// dll: ,,p' "$f")
  if [ -n "$dll" ]; then
    mkdir -p "$d/$name.dir"
    "$ANDOC" $driver --target=$triple -w $flags -O$o -shared "$(dirname "$f")/$dll" \
        -Wl,--out-implib,"$d/$name.dir/$name-part.def" -o "$d/$name.dir/$name-part.dll" ||
      { echo "FAIL $t -O$o $kind/$name (DLL)"; return; }
    flags="$flags $d/$name.dir/$name-part.def"
  fi
  if ! "$ANDOC" $driver --target=$triple -w -O$o "$f" $flags -o "$exe" > "$d/$name.log" 2>&1; then
    echo "FAIL $t -O$o $kind/$name (build): $(grep -m1 -E 'error|undefined' "$d/$name.log" | cut -c1-160)"
    return
  fi
  for try in 1 2 3; do
    (cd "$d" && mkdir -p "$name.dir" && cd "$name.dir" && timeout 60 $RUN "$exe" < /dev/null) 2>&1 | tr -d '\r' |
      sed '/^wine: Read access denied for device/d' > "$d/$name.out"
    st=${PIPESTATUS[0]}
    # a dying wineserver can lose a run
    [ -s "$d/$name.out" ] && ! grep -q '^wine client error' "$d/$name.out" && break
  done
  case $kind in cases|lib) echo "status $st" >> "$d/$name.out" ;; esac
  if same "$want" "$d/$name.out" || same "$want.clang" "$d/$name.out" ||
    { [ "$t" = native ] && { same "$want.mingw" "$d/$name.out" ||
      same "$ROOT/tests/win/cxx/expected/native/$name.txt" "$d/$name.out"; }; }; then echo "pass"; rm -f "$exe"; else
    echo "FAIL $t -O$o $kind/$name"
    ref=$want; [ "$t" = native ] && [ -f "$want.mingw" ] && ref=$want.mingw
    diff --strip-trailing-cr "$ref" "$d/$name.out" | head -12 | cut -c1-160
  fi
}

# want FILE: the output with g++.
want() {
  f=$1 name=$(basename "$1" .cpp) kind=$(basename "$(dirname "$1")")
  w=$OUT/want/$kind/$name
  [ "$w" -nt "$f" ] && return
  flags=$(sed -n 's,^// flags: ,,p' "$f" | sed "s,@root@,$ROOT,g")
  if [ $kind = lib ]; then
    std=$(sed -n 's|^// std: ||p' "$f")
    flags="$flags -std=${std:-c++17} -I$ROOT/tests/cxx/lib/support"
  fi
  g++ -w $flags "$f" -pthread -o "$w.ref" -lstdc++fs || return
  mkdir -p "$w.dir"
  (cd "$w.dir" && timeout 60 "$w.ref" < /dev/null) > "$w.tmp" 2>&1
  echo "status $?" >> "$w.tmp"
  rm -f "$w.ref"
  # Arguments are evaluated in the other order by clang++ and by andoc.
  if [ $kind = lib ] && command -v clang++ > /dev/null; then
    for dir in "" $(ls -d /usr/lib/gcc/*/* | sort -V -r | sed 's/^/--gcc-install-dir=/'); do
      clang++ $dir -w $flags "$f" -pthread -o "$w.ref" -lstdc++fs 2> /dev/null || continue
      (cd "$w.dir" && timeout 60 "$w.ref" < /dev/null) > "$w.clang" 2>&1
      echo "status $?" >> "$w.clang"
      break
    done
    rm -f "$w.ref"
  fi
  # Where long has 32 bits and wchar_t 16.
  if command -v x86_64-w64-mingw32-g++ > /dev/null &&
     x86_64-w64-mingw32-g++ -w -static $flags "$f" -o "$w.exe" 2> /dev/null; then
    (cd "$w.dir" && timeout 60 $RUN "$w.exe" < /dev/null) 2>&1 | tr -d '\r' > "$w.mingw"
    echo "status ${PIPESTATUS[0]}" >> "$w.mingw"
  fi
  rm -f "$w.exe"
  mv "$w.tmp" "$w"
}

if [ "${1:-}" = --one ]; then shift; one "$@"; exit; fi
if [ "${1:-}" = --want ]; then want "$2"; exit; fi

export OUT=$ROOT/tests/out/win-cxx
targets="native posix" levels="0 2"
while :; do
  case ${1:-} in
  --target) targets=$2; shift 2 ;;
  -O) levels=$2; shift 2 ;;
  *) break ;;
  esac
done
names=" $* "
files=
for f in "$ROOT"/tests/win/cxx/*.cpp "$ROOT"/tests/cxx/eh/{basic,regs,ptr}.c "$ROOT"/tests/cxx/eh/{lateframe,fold}.cpp \
         "$ROOT"/tests/cxx/lib/*.cpp "$ROOT"/tests/cxx/cases/*.cpp; do
  [ -f "$f" ] || continue
  n=$(basename "$f"); n=${n%.*}
  if [ "$names" = "  " ] || [[ "$names" == *" $n "* ]]; then files="$files $f"; fi
done
mkdir -p "$OUT"/want/{cases,lib} "$OUT"/{native,posix}/O{0,1,2,3}/{cases,lib,eh,cxx}
JOBS=${JOBS:-$(nproc)}
echo 'int main(void) { return 0; }' > "$OUT/first.c"   # starts the wineserver
"$ANDOC" --target=x86_64-windows "$OUT/first.c" -o "$OUT/first.exe" && $RUN "$OUT/first.exe"
for f in $files; do case $f in */cases/*|*/cxx/lib/*) echo "$f" ;; esac; done | xargs -r -P "$JOBS" -n 1 "$0" --want
for t in $targets; do for o in $levels; do for f in $files; do echo "$t $o $f"; done; done; done |
  xargs -r -P "$JOBS" -n 3 "$0" --one > "$OUT/log"
grep -v '^pass$' "$OUT/log"
p=$(grep -c '^pass$' "$OUT/log") n=$(grep -c '^FAIL' "$OUT/log")
echo "C++ for Windows: $p passed, $n failed"
[ "$n" = 0 ]
