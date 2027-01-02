#!/bin/sh
# Builds each test of this directory against our library and against the
# system's, and compares the output. Usage: run.sh [test.cpp...]
# CXXS="$PWD/andoc" tests andoc++ itself, linked by g++; the output may
# then be g++'s or clang++'s, which evaluates arguments in another order.
# CXXS, OPTS and SAN=0 narrow the configurations. RT=0 takes the runtime that
# is there: `make rt` disturbs other tests that run at the same time.
cd "$(dirname "$0")/../../.." || exit 1
dir=tests/cxx/lib
out=${OUT:-tests/out/cxxlib}
CXXS=${CXXS:-"clang++ g++"}
OPTS=${OPTS:-"-O0 -O2"}
if [ $# -eq 0 ]; then set -- "$dir"/*.cpp; fi
mkdir -p "$out"
rt=lib/x86_64
[ "${RT:-1}" = 0 ] || make -j2 rt >"$out/rt.log" 2>&1 || { echo "make rt failed: see $out/rt.log"; exit 1; }
failed=0
passed=0

# clang picks the newest gcc installation, which may lack libstdc++.
toolchain() {
  case $1 in
  *clang*)
    if ! echo '#include <cstring>' | "$1" -x c++ -fsyntax-only - 2>/dev/null; then
      for d in $(ls -d /usr/lib/gcc/*/* | sort -V -r); do
        if echo '#include <cstring>' | "$1" --gcc-install-dir="$d" -x c++ -fsyntax-only - 2>/dev/null
        then
          echo "--gcc-install-dir=$d"
          return
        fi
      done
    fi
    ;;
  esac
}

is_andoc() { case $(basename "$1") in andoc*) return 0 ;; esac; return 1; }

# like_clang <standard> <flags>: whether the output is that of clang++ with the
# system's library.
like_clang() {
  [ -n "$(command -v clang++)" ] &&
    clang++ $(toolchain clang++) -w -std=$1 $2 -pthread -I$dir/support "$t" -o "$exe.clang" -lstdc++fs &&
    "$exe.clang" </dev/null 2>&1 | cmp -s - "$exe.out"
}

# config <compiler> <name> <flags...>
config() {
  cxx=$1
  name=$(basename "$2")
  shift 2
  ref=$cxx
  ld=$cxx
  concepts=1
  if is_andoc "$cxx"; then
    export ANDOC_RESOURCE_DIR="${ANDOC_RESOURCE_DIR:-$PWD}"
    ld=g++
    ref=g++
    echo 'template<class T> concept C = true; static_assert(C<int>);' | "$cxx" -std=c++20 -fsyntax-only -x c++ - 2>/dev/null || concepts=0
  fi
  opt_flags=$*
  set -- "$@" $(toolchain "$cxx")
  obj=$out/$name
  mkdir -p "$obj"
  rm -f "$obj"/*.o "$obj"/lib.a
  for f in runtime/cxx/*.cpp; do
    "$cxx" -std=c++17 -nostdinc++ -isystem include/c++ -Wall -Wextra "$@" -c "$f" \
      -o "$obj/$(basename "$f" .cpp).o" || exit 1
  done
  ar rcs "$obj/lib.a" "$obj"/*.o
  # Our ABI runtime, and nothing else but the C library. The sanitizers'
  # runtimes need more: see the end of this file.
  link=-nodefaultlibs
  abi="$rt/libandocxx.a $rt/libandoc_rt.a -lm -lc"
  case $name in
  *-san) link=-nostdlib++ ;;
  esac
  for t in $tests; do
    base=$(basename "$t" .cpp)
    std=$(sed -n 's|^// std: ||p' "$t")
    std=${std:-c++17}
    exe=$obj/$base
    if [ $concepts = 0 ] && grep -q '^// needs: concepts' "$t"; then
      echo "skip $name $base: no concepts"
      continue
    fi
    if ! is_andoc "$cxx" && grep -q '^// needs: andoc++' "$t"; then
      continue
    fi
    if ! $ref -std=$std "$@" -pthread -I$dir/support "$t" -o "$exe.ref" -lstdc++fs ||
       ! "$exe.ref" >"$exe.ref.out" 2>&1 </dev/null; then
      echo "FAIL $name $base (with the system's library)"
      failed=$((failed + 1))
      continue
    fi
    if "$cxx" -std=$std -nostdinc++ -isystem include/c++ -Wall -Wextra -Wno-unused-parameter -Wno-unused-local-typedefs \
         "$@" -pthread -I$dir/support -c "$t" -o "$exe.o" &&
       $ld "$@" -pthread $link "$exe.o" "$obj/lib.a" $abi -o "$exe" &&
       "$exe" >"$exe.out" 2>&1 </dev/null &&
       { cmp -s "$exe.out" "$exe.ref.out" || { is_andoc "$cxx" && like_clang "$std" "$opt_flags"; }; }; then
      passed=$((passed + 1))
    else
      echo "FAIL $name $base"
      diff "$exe.ref.out" "$exe.out" 2>/dev/null | head -10
      failed=$((failed + 1))
    fi
  done
}

# Every header must compile on its own.
for cxx in $CXXS; do
  flags=$(toolchain "$cxx")
  for std in c++17 c++20; do
    for h in include/c++/*; do
      [ -f "$h" ] || continue
      if ! echo "#include <$(basename "$h")>" |
           "$cxx" -std=$std -nostdinc++ -isystem include/c++ $flags -fsyntax-only -x c++ -; then
        echo "FAIL $cxx <$(basename "$h")> alone as $std"
        failed=$((failed + 1))
      fi
    done
  done
done

# Also where <stdlib.h> and <math.h> of the C library bring in a header that
# includes them again, as in some versions of the Android NDK.
mkdir -p "$out/cycle"
for h in stdlib math; do
  printf '#ifndef CYCLE_%s\n#define CYCLE_%s\n#include <%s.h>\n#include_next <%s.h>\n#endif\n' $h $h $h $h \
    > "$out/cycle/$h.h"
done
for cxx in $CXXS; do
  for h in cstdlib stdlib.h cmath math.h; do
    if printf '#include <%s>\n#include <stdlib.h>\n#include <math.h>\nstatic_assert(sizeof(abs(1L)) == 8 && sizeof(sqrt(1.f)) == 4);\n' $h |
       "$cxx" -std=c++17 -nostdinc++ -isystem include/c++ -isystem "$out/cycle" $(toolchain "$cxx") -fsyntax-only -x c++ -; then
      passed=$((passed + 1))
    else
      echo "FAIL $cxx <$h> with a C library that includes it again"
      failed=$((failed + 1))
    fi
  done
done

tests=$*
for cxx in $CXXS; do
  for opt in $OPTS; do
    config "$cxx" "$cxx$opt" "$opt"
  done
done
if [ "${SAN:-1}" = 1 ]; then
  for cxx in $CXXS; do
    is_andoc "$cxx" && continue
    # Not every installation has the sanitizers' runtime.
    if echo 'int main() {}' | "$cxx" $(toolchain "$cxx") -fsanitize=address,undefined -x c++ - \
         -o "$out/probe" 2>/dev/null; then
      # The check of dynamic types (vptr) is made with the system's own
      # __dynamic_cast, which cannot read the type_info of our runtime.
      config "$cxx" "$cxx-san" -O1 -g -fsanitize=address,undefined -fno-sanitize=vptr -fno-sanitize-recover=undefined
    else
      echo "skip $cxx-san: no sanitizer runtime"
    fi
  done
fi
echo "cxx library: $passed passed, $failed failed"
[ $failed -eq 0 ]
