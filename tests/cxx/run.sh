#!/usr/bin/env bash
# Tests of the C++ front end: tests/cxx/run.sh [--arch x86_64|aarch64] [name...]
#
#   cases/*.cpp     the output and exit status must be those with g++
#   interop/*.cpp   the file is compiled twice, with -DPART=1 and -DPART=2,
#                   one of them by g++ (clang++ for aarch64); the output must be
#                   that of the other compiler alone
#   mangle/*.cpp    the symbols and their visibility must be those of g++
#   errors/*.cpp    each snippet after a line "//# text" must be refused with
#                   an error that contains the text
#
# A line "// flags: ..." gives options for both compilers; @root@ in it is the
# source directory. For aarch64 there
# is no g++ to compare with: the output must be that of g++ on x86_64.
# The cases are linked with andoc's C++ library (make rt), and must behave as
# g++ does with its own.
# Environment: ANDOC, ANDOC_RESOURCE_DIR, CXX.
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
DIR=$ROOT/tests/cxx
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
CXX=${CXX:-g++}
arches="x86_64 aarch64"
if [ "${1:-}" = --arch ]; then
  arches=$2
  shift 2
fi
names=" $* "
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
pass=0
fail=0

ok() { pass=$((pass + 1)); }
bad() { fail=$((fail + 1)); echo "FAIL: $*"; }
wanted() { [ "$names" = "  " ] || [[ "$names" == *" $1 "* ]]; }
flags_of() { sed -n "s,^// flags: ,,p" "$1" | sed "s,@root@,$ROOT,g"; }
execute() { timeout 20 "$@" > "$tmp/out" 2>&1; echo "status $?" >> "$tmp/out"; }

for arch in $arches; do
  if [ "$arch" = aarch64 ]; then
    lib=$(ls /usr/aarch64-linux-gnu/lib/libstdc++.so.6 2>/dev/null)
    if ! command -v qemu-aarch64 >/dev/null || ! command -v aarch64-linux-gnu-gcc >/dev/null || [ -z "$lib" ]; then
      echo "skip: aarch64 needs qemu-aarch64, aarch64-linux-gnu-gcc and its libstdc++"
      continue
    fi
    target=--target=aarch64-linux-gnu
    link() { aarch64-linux-gnu-gcc "$@" "$lib" -lm; }
    link_own() { aarch64-linux-gnu-gcc -nodefaultlibs "$@" $own -lm -lpthread -lc; }
    run="qemu-aarch64 -L /usr/aarch64-linux-gnu"
    other=
    command -v clang++ >/dev/null && other="clang++ $target -nostdinc++"
  else
    target=
    link() { $CXX "$@"; }
    link_own() { $CXX -nodefaultlibs "$@" $own -lm -lpthread -lc; }
    run=
    other=$CXX
  fi

  own="$ANDOC_RESOURCE_DIR/lib/$arch/libandocstd_gnu.a $ANDOC_RESOURCE_DIR/lib/$arch/libandocxx.a $ANDOC_RESOURCE_DIR/lib/$arch/libandoc_rt.a"

  for f in "$DIR"/interop/*.cpp; do
    name=$(basename "$f" .cpp)
    wanted "$name" || continue
    [ -n "$other" ] || { echo "skip: interop $name ($arch) needs clang++"; continue; }
    flags=$(flags_of "$f")
    for p in 1 2; do
      $other -w $flags -O1 -DPART=$p -c "$f" -o "$tmp/g$p.o" || bad "$name: $other"
    done
    link "$tmp/g1.o" "$tmp/g2.o" -o "$tmp/ref" || continue
    execute $run "$tmp/ref"
    mv "$tmp/out" "$tmp/want"
    for o in 0 2; do
      for p in 1 2; do
        if ! "$ANDOC" $target -w $flags -O$o -DPART=$p -c "$f" -o "$tmp/a.o" 2> "$tmp/err" ||
           ! link "$tmp/a.o" "$tmp/g$((3 - p)).o" -o "$tmp/a" 2>> "$tmp/err"; then
          bad "interop $name part $p ($arch -O$o): $(head -3 "$tmp/err")"
          continue
        fi
        execute $run "$tmp/a"
        if cmp -s "$tmp/want" "$tmp/out"; then ok; else
          bad "interop $name part $p ($arch -O$o)"
          diff "$tmp/want" "$tmp/out" | head -5
        fi
      done
    done
  done

  for f in "$DIR"/cases/*.cpp; do
    name=$(basename "$f" .cpp)
    wanted "$name" || continue
    flags=$(flags_of "$f")
    if [ ! -f "$tmp/$name.want" ]; then
      $CXX -w $flags "$f" -o "$tmp/ref" || { bad "$name: g++"; continue; }
      execute "$tmp/ref"
      mv "$tmp/out" "$tmp/$name.want"
    fi
    for o in 0 2; do
      if ! "$ANDOC" $target -w $flags -O$o -c "$f" -o "$tmp/a.o" 2> "$tmp/err" || ! link_own "$tmp/a.o" -o "$tmp/a" 2>> "$tmp/err"; then
        bad "$name ($arch -O$o): $(head -3 "$tmp/err")"
        continue
      fi
      execute $run "$tmp/a"
      if cmp -s "$tmp/$name.want" "$tmp/out"; then ok; else
        bad "$name ($arch -O$o)"
        diff "$tmp/$name.want" "$tmp/out" | head -5
      fi
    done
  done
done

for f in "$DIR"/mangle/*.cpp; do
  name=$(basename "$f" .cpp)
  wanted "$name" || continue
  flags=$(flags_of "$f")
  $CXX -w $flags -c "$f" -o "$tmp/g.o" || { bad "$name: g++"; continue; }
  if ! "$ANDOC" -w $flags -c "$f" -o "$tmp/a.o" 2> "$tmp/err"; then
    bad "mangle $name: $(head -3 "$tmp/err")"
    continue
  fi
  # Versions of g++ differ in the L (internal linkage) in unnamed namespaces and
  # structured bindings.
  # Which section kinds are used may differ, and g++ emits a second name (C1,
  # D1) for weak constructors and destructors.
  nm "$tmp/a.o" | grep -q '^ *w _Z' && bad "mangle $name: a reference is weak"
  for c in g a; do
    nm "$tmp/$c.o" | sed 's/^[0-9a-f ]\{17\}//' | awk '/[CD]5E/ { next } $1 == "W" { gsub(/C1E/, "C2E"); gsub(/D1E/, "D2E") } { gsub(/_GLOBAL__N_1L/, "_GLOBAL__N_1") } $2 ~ /^_ZDC/ { gsub(/L/, "", $2) } { print ($1 == "U" ? "U" : "D"), $2 }' |
      grep ' _Z' | grep -v -e __static_initialization -e _ZSt9terminatev | sort -u > "$tmp/$c.sym"
    readelf -sW "$tmp/$c.o" | awk '/[CD]5E/ { next } { gsub(/_GLOBAL__N_1L/, "_GLOBAL__N_1") } $8 ~ /^_Z/ && $6 != "DEFAULT" && $7 != "UND" { gsub(/C1E/, "C2E"); gsub(/D1E/, "D2E"); print $6, $8 }' | sort -u >> "$tmp/$c.sym"
  done
  if cmp -s "$tmp/g.sym" "$tmp/a.sym"; then ok; else
    bad "mangle $name"
    diff "$tmp/g.sym" "$tmp/a.sym" | head -${LINES_SHOWN:-10}
  fi
done

for f in "$DIR"/errors/*.cpp; do
  name=$(basename "$f" .cpp)
  wanted "$name" || continue
  rm -rf "$tmp/errors"
  mkdir "$tmp/errors"
  awk -v d="$tmp/errors" '/^\/\/# /{ n++; print substr($0, 5) > sprintf("%s/%03d.txt", d, n); next } n { print > sprintf("%s/%03d.cpp", d, n) }' "$f"
  for s in "$tmp"/errors/*.cpp; do
    want=$(cat "${s%.cpp}.txt")
    "$ANDOC" -w $(flags_of "$f") -c "$s" -o "$tmp/a.o" 2> "$tmp/err"
    st=$?
    if [ $st = 1 ] && grep -qF -- "$want" "$tmp/err"; then ok; else
      bad "errors $name: '$want' (status $st)"
      head -3 "$tmp/err"
    fi
  done
done

echo "cxx tests: $pass passed, $fail failed"
[ $fail = 0 ]
