#!/usr/bin/env bash
# Run Android test builds on a device or emulator over adb.
#
#   tests/android/run-adb.sh BUILD_OUT [ANDOC_FOR_ANDROID]
#
# BUILD_OUT is the OUT directory of tests/android/build.sh for the device's
# ABI. Every executable in BUILD_OUT/bin is pushed and run; it passes when it
# exits 0 and its last output line is "OK".
#
# With ANDOC_FOR_ANDROID (andoc itself built for the device's ABI, e.g. by the
# NDK's clang) it also self-hosts: pushes andoc, the resource directory and
# tests/c, then compiles, links and runs every test ON the device, helpers
# included, with no other compiler involved.
set -u
OUT=$1 ANDOC_DEV=${2:-}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
D=/data/local/tmp/andoc-test
pass=0 fail=0 failed=()

adb shell "rm -rf $D && mkdir -p $D/bin" >/dev/null
adb push "$OUT/bin/." "$D/bin/" >/dev/null || exit 1
adb shell "chmod 755 $D/bin/*"

run_dev() {  # LABEL EXE
  local res last st
  res=$(adb shell "cd $D && timeout 30 $2; echo \"__STATUS=\$?\"" 2>&1 | tr -d '\r')
  st=$(echo "$res" | sed -n 's/^__STATUS=//p')
  last=$(echo "$res" | grep -v '^__STATUS=' | tail -n 1)
  if [ "$st" = 0 ] && [ "$last" = OK ]; then
    echo "PASS $1"; pass=$((pass+1))
  else
    echo "FAIL $1 (status $st)"; echo "$res" | tail -n 15 | sed 's/^/    /'
    fail=$((fail+1)); failed+=("$1")
  fi
}

for exe in "$OUT"/bin/*; do
  t=$(basename "$exe")
  run_dev "device/$t" "./bin/$t"
done

# Exceptions: the output is compared with OUT/eh/NAME.txt.
if [ -d "$OUT/eh" ]; then
  adb push "$OUT/eh" "$D/" >/dev/null && adb shell "chmod 755 $D/eh/*"
  for exp in "$OUT"/eh/*.txt; do
    t=$(basename "$exp" .txt)
    adb shell "cd $D/eh && timeout 60 ./$t 2>err; echo __STATUS=\$?" 2>&1 | tr -d '\r' > "$OUT/eh-$t.out"
    if (cat "$exp"; echo __STATUS=0) | cmp -s - "$OUT/eh-$t.out"; then
      echo "PASS device/eh-$t"; pass=$((pass+1))
    else
      echo "FAIL device/eh-$t"; diff "$exp" "$OUT/eh-$t.out" | head -20 | sed 's/^/    /'
      adb shell "tail -n 5 $D/eh/err" | sed 's/^/    /'
      fail=$((fail+1)); failed+=("eh-$t")
    fi
  done
fi

# The C++ library's tests: the output is one of OUT/cxx/NAME.*.txt.
if [ -d "$OUT/cxx" ]; then
  adb push "$OUT/cxx" "$D/" >/dev/null && adb shell "chmod 755 $D/cxx/*"
  for exe in "$OUT"/cxx/*; do
    case $exe in *.txt) continue ;; esac
    t=$(basename "$exe")
    adb shell "cd $D/cxx && TMPDIR=$D/cxx timeout 60 ./$t 2>&1 </dev/null; echo __STATUS=\$?" | tr -d '\r' > "$OUT/cxx-$t.out"
    ok=0
    for exp in "$exe".*.txt; do
      [ -f "$exp" ] && (cat "$exp"; echo __STATUS=0) | cmp -s - "$OUT/cxx-$t.out" && ok=1
    done
    if [ $ok = 1 ]; then
      echo "PASS device/cxx-$t"; pass=$((pass+1))
    else
      echo "FAIL device/cxx-$t"; diff "$exe.g++.txt" "$OUT/cxx-$t.out" | (head -12; echo ...; tail -8) | sed 's/^/    /'
      fail=$((fail+1)); failed+=("cxx-$t")
    fi
  done
fi

if [ -n "$ANDOC_DEV" ]; then
  adb push "$ANDOC_DEV" "$D/andoc" >/dev/null && adb shell "chmod 755 $D/andoc"
  adb push "$OUT/res" "$D/" >/dev/null
  adb shell "mkdir -p $D/src $D/self"
  adb push "$ROOT/tests/c/." "$D/src/" >/dev/null
  E="ANDOC_RESOURCE_DIR=$D/res"
  if adb shell "cd $D && $E ./andoc -w -c -o self/common.o src/common.c && $E ./andoc -w -c -o self/abi_helper.o src/abi_helper.c" ; then
    # Each test is compiled on the device twice: by the direct backend (-O0)
    # and by the optimizing backend (-O2).
    for opt in -O0 -O2; do
    for src in "$ROOT"/tests/c/*.c; do
      t=$(basename "$src" .c)
      case $t in common|abi_helper) continue;; esac
      case $t in c23_*) std=gnu23;; *) std=gnu11;; esac
      log=$(adb shell "cd $D && $E ./andoc -std=$std $opt -w -o self/$t src/$t.c self/common.o self/abi_helper.o -lm 2>&1; echo __STATUS=\$?" | tr -d '\r')
      if ! echo "$log" | grep -q '^__STATUS=0$'; then
        echo "FAIL self-hosted$opt/$t (compile on device)"; echo "$log" | tail -n 15 | sed 's/^/    /'
        fail=$((fail+1)); failed+=("self-hosted$opt/$t"); continue
      fi
      run_dev "self-hosted$opt/$t" "./self/$t"
    done
    done
  else
    echo "FAIL self-hosted helpers (andoc on device cannot compile common.c)"
    fail=$((fail+1)); failed+=("self-hosted/helpers")
  fi
fi

echo
echo "summary (device): $pass passed, $fail failed"
[ $fail = 0 ] || { printf '  failed: %s\n' "${failed[@]}"; exit 1; }
