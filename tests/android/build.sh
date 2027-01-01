#!/usr/bin/env bash
# Cross-build the C test suite for Android with andoc.
#
#   tests/android/build.sh ARCH NDK OUT [CHAQUOPY_TARGET_DIR]
#
# Builds an Android resource directory (tools/android-resources.sh) in
# OUT/res, then compiles every tests/c/*.c test with
# andoc --target=ARCH-linux-android24 and links it with andoc against the
# NDK's Bionic stubs. The helper objects (common.c, abi_helper.c) are built by
# the NDK's clang so the ABI is checked against a reference compiler. Each
# executable is checked with readelf: PIE, /system/bin/linker64, no TEXTREL,
# DT_HASH and DT_GNU_HASH present.
#
# The system headers are compiled one by one as well.
#
# With CHAQUOPY_TARGET_DIR (an unpacked com.chaquo.python:target zip for the
# same ABI) it also builds a CPython extension against libpython3.13.so.
#
# OUT/bin holds the executables for tests/android/run-adb.sh.
set -u
ARCH=$1 NDK=$2 OUT=$3 CHAQ=${4:-}
API=24
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
TC=$NDK/toolchains/llvm/prebuilt/linux-x86_64
CLANG="$TC/bin/clang --target=$ARCH-linux-android$API"
READELF=$TC/bin/llvm-readelf

"$ROOT/tools/android-resources.sh" "$NDK" "$ARCH" "$API" "$OUT/res"
res=$?
export ANDOC_RESOURCE_DIR=$OUT/res
TGT=--target=$ARCH-linux-android$API
mkdir -p "$OUT/bin" "$OUT/log"

pass=0 fail=0 failed=()
[ $res = 0 ] || { fail=1; failed+=("the C++ library"); }
note() { echo "$1"; [ "${1%% *}" = PASS ] && pass=$((pass+1)) || { fail=$((fail+1)); failed+=("${1#* }"); }; }

# readelf checks shared by executables and shared objects.
check_elf() {  # FILE KIND(exe|so) -> prints problems
  local f=$1 kind=$2 h d
  h=$("$READELF" -h "$f" 2>&1); d=$("$READELF" -d "$f" 2>&1)
  if [ "$kind" = exe ]; then
    echo "$h" | grep -q "DYN (Shared object file)" || echo "not PIE"
    "$READELF" -l "$f" | grep -q "/system/bin/linker64" || echo "interpreter is not /system/bin/linker64"
  fi
  echo "$d" | grep -q TEXTREL && echo "has TEXTREL"
  echo "$d" | grep -q "(HASH)" || echo "no DT_HASH"
  echo "$d" | grep -q "(GNU_HASH)" || echo "no DT_GNU_HASH"
  "$READELF" -l "$f" | awk '/LOAD/ {print $NF}' | grep -qv "0x10000" && echo "a PT_LOAD is not 64 KiB aligned"
  return 0
}

# Every header of the C library and the platform that the NDK's clang accepts on
# its own must be accepted by andoc, before C23, in it, and as C++.
check_headers() {  # STD -> prints the rejected headers with the first error
  export CLANG ANDOC TGT OUT INC=$OUT/res/sysroot/$ARCH-linux-android/usr/include
  (cd "$INC" && find . -name '*.h' ! -path './c++/*' ! -path './asm*' |
      sed 's|^\./||' | sort) |
    xargs -P 4 -I{} bash -c '
      f=$OUT/log/hdr.$$; echo "#include <$1>" > $f.c
      x="-x c"; case $2 in *++*) x="-x c++"; [ "$1" != bits/stdatomic.h ] || exit 0 ;; esac   # _Atomic is C
      if ! $ANDOC $TGT -std=$2 -w -fsyntax-only $x $f.c > $f.log 2>&1 &&
           $CLANG -std=$2 -w -fsyntax-only $x $f.c 2> /dev/null; then
        echo "$1: $(grep -m1 error: $f.log | sed "s|$INC/||")"
      fi
      rm -f "$f.c" "$f.log"' _ {} "$1"
}
for std in gnu11 gnu23 gnu++17; do
  bad=$(check_headers $std)
  if [ -n "$bad" ]; then
    note "FAIL $ARCH/headers-$std ($(echo "$bad" | wc -l) rejected)"; echo "$bad" | sed 's/^/    /' | head -60
    echo "    The lines:"
    echo "$bad" | sed -n 's/^[^:]*: \([^:]*\):\([0-9]*\):.*/\1 \2/p' | sort -u | head -20 | while read -r f n; do
      echo "    -- $f:$n"; sed -n "$((n > 5 ? n - 5 : 1)),$((n + 3))p" "$OUT/res/sysroot/$ARCH-linux-android/usr/include/$f" | sed 's/^/    /'
    done
  else
    note "PASS $ARCH/headers-$std"
  fi
done

CF="-std=gnu11 ${ANDOC_TEST_OPT:--O0} -w"   # ANDOC_TEST_OPT=-O2 tests the optimizing backend
$CLANG $CF -fPIC -c -o "$OUT/common.o" "$ROOT/tests/c/common.c" || exit 1
$CLANG $CF -fPIC -c -o "$OUT/abi_helper.o" "$ROOT/tests/c/abi_helper.c" || exit 1

for src in "$ROOT"/tests/c/*.c; do
  t=$(basename "$src" .c)
  case $t in common|abi_helper) continue;; esac
  log=$OUT/log/$t.log
  case $t in c23_*) std=-std=gnu23;; *) std=;; esac
  if ! "$ANDOC" $TGT $CF $std -c -o "$OUT/$t.o" "$src" > "$log" 2>&1; then
    note "FAIL $ARCH/$t (compile)"; sed 's/^/    /' "$log" | head -15; continue
  fi
  if ! "$ANDOC" $TGT -o "$OUT/bin/$t" "$OUT/$t.o" "$OUT/common.o" "$OUT/abi_helper.o" -lm >> "$log" 2>&1; then
    note "FAIL $ARCH/$t (link)"; sed 's/^/    /' "$log" | head -15; continue
  fi
  probs=$(check_elf "$OUT/bin/$t" exe)
  if [ -n "$probs" ]; then note "FAIL $ARCH/$t ($probs)"; else note "PASS $ARCH/$t"; fi
done

# Exceptions (tests/cxx/eh): programs with libandocxx.a, and what they print.
# abi.cpp and mix.cpp are compiled by the NDK's clang++.
mkdir -p "$OUT/eh"
EH=$ROOT/tests/cxx/eh
eh() {  # NAME ANDOC-ARGS...: links OUT/eh/NAME
  local t=$1; shift
  if "$ANDOC" $TGT $CF -fandoc-eh "$@" -o "$OUT/eh/$t" > "$OUT/log/eh-$t.log" 2>&1; then
    cp "$EH/expected/$t.txt" "$OUT/eh/$t.txt"; note "PASS $ARCH/eh-$t"
  else
    note "FAIL $ARCH/eh-$t"; sed 's/^/    /' "$OUT/log/eh-$t.log" | head -15
  fi
}
for t in basic regs ptr; do eh $t "$EH/$t.c"; done
eh system -fnon-call-exceptions "$EH/system.c"   # it throws from a signal handler
for t in abi mix; do
  $TC/bin/clang++ --target=$ARCH-linux-android$API -std=c++17 -w -O2 -fPIC -c -o "$OUT/eh-$t.o" "$EH/$t.cpp" || exit 1
done
eh abi "$OUT/eh-abi.o"
eh mix "$EH/mix.c" "$OUT/eh-mix.o"

# The C++ library's tests (tests/cxx/lib) with andoc++ and our library. What
# they print is g++'s or, as arguments may be evaluated in either order,
# clang++'s output on this machine. OUT/cxx holds the programs.
mkdir -p "$OUT/cxx"
LT=$ROOT/tests/cxx/lib
if [ "$(uname -m)" = "$ARCH" ]; then
  for src in "$LT"/*.cpp; do
    t=$(basename "$src" .cpp)
    std=$(sed -n 's|^// std: ||p' "$src")
    std=${std:-c++17}
    if ! "$ANDOC" $TGT -std=$std ${ANDOC_TEST_OPT:--O0} -w -I"$LT/support" "$src" -o "$OUT/cxx/$t" > "$OUT/log/cxx-$t.log" 2>&1; then
      note "FAIL $ARCH/cxx-$t"; grep -m8 -i "error\|undefined" "$OUT/log/cxx-$t.log" | sed 's/^/    /'
      rm -f "$OUT/cxx/$t"
      continue
    fi
    note "PASS $ARCH/cxx-$t"
    for c in g++ clang++; do
      "$c" -std=$std -w -pthread -I"$LT/support" "$src" -o "$OUT/ref" -lstdc++fs 2> /dev/null &&
        (cd "$OUT/log" && "$OUT/ref") > "$OUT/cxx/$t.$c.txt" 2>&1 < /dev/null || rm -f "$OUT/cxx/$t.$c.txt"
    done
  done
fi

if [ -n "$CHAQ" ]; then
  case $ARCH in aarch64) ABI=arm64-v8a;; x86_64) ABI=x86_64;; esac
  PYINC=$CHAQ/include/python3.13 PYLIB=$CHAQ/jniLibs/$ABI
  so=$OUT/spam.cpython-313-$ARCH-linux-android.so
  # The flags setuptools passes on Chaquopy's Python (its sysconfig CFLAGS).
  PYCF="-fno-strict-overflow -Wsign-compare -Wunreachable-code -DNDEBUG -g -O3 -Wall -D__BIONIC_NO_PAGE_SIZE_MACRO -fPIC"
  if "$ANDOC" $TGT $PYCF -I"$PYINC" -c -o "$OUT/spam.o" "$ROOT/tests/link/spam.c" > "$OUT/log/spam.log" 2>&1 &&
     "$ANDOC" $TGT -shared -o "$so" "$OUT/spam.o" -L"$PYLIB" -lpython3.13 >> "$OUT/log/spam.log" 2>&1; then
    probs=$(check_elf "$so" so)
    "$READELF" -d "$so" | grep -q "libpython3.13.so" || probs="$probs no DT_NEEDED libpython3.13.so"
    "$READELF" --dyn-syms "$so" | grep -q " PyInit_spam" || probs="$probs PyInit_spam not exported"
    [ -n "$probs" ] && note "FAIL $ARCH/python-extension ($probs)" || note "PASS $ARCH/python-extension"
  else
    note "FAIL $ARCH/python-extension"; sed 's/^/    /' "$OUT/log/spam.log" | head -20
  fi
fi

echo
echo "summary ($ARCH): $pass passed, $fail failed"
[ $fail = 0 ] || { printf '  failed: %s\n' "${failed[@]}"; exit 1; }
