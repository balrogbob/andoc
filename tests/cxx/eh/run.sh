#!/usr/bin/env bash
# run.sh - tests of exceptions: the tables of both back ends, the linker's
# .eh_frame and .eh_frame_hdr, and runtime/cxx (libandocxx.a, from `make rt`).
#
#   tests/cxx/eh/run.sh [--seeds N]
#
# arm64 programs run under qemu-aarch64. The C++ sides are built by g++ and
# clang++, whichever exist; for arm64 only clang++ is used. N random programs
# (default 20) are compared with g++'s; see stress.py. So are N C++ programs
# with lambdas; see lambdas.py.
set -u

ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
SRC=$ROOT/tests/cxx/eh
DIR=$ROOT/tests/out/cxx-eh
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
seeds=20
[ "${1:-}" = --seeds ] && seeds=$2

A64=/usr/aarch64-linux-gnu
arm="--target=aarch64-linux --sysroot=$A64 -isystem $A64/include"
fail=0
pass() { echo "PASS $1"; }
bad() { echo "FAIL $1"; fail=1; }
have() { command -v "$1" >/dev/null 2>&1; }

archs=x86_64
have qemu-aarch64 && [ -d $A64/include ] && archs="x86_64 aarch64"
flags() { [ "$1" = aarch64 ] && echo "$arm"; }
run() {   # run ARCH PROGRAM
  if [ "$1" = aarch64 ]; then timeout 120 qemu-aarch64 -L $A64 -E LD_LIBRARY_PATH="$DIR/$1" "$2"
  else LD_LIBRARY_PATH="$DIR/$1" timeout 60 "$2"; fi
}
# expect NAME ARCH PROGRAM EXPECTED: runs the program and compares its output
expect() {
  if run "$2" "$3" > "$3.out" 2> "$3.err" && cmp -s "$3.out" "$4"; then pass "$1"; else bad "$1"; fi
}

for a in $archs; do
  d=$DIR/$a
  mkdir -p "$d"
  f=$(flags $a)
  for o in 0 1 2 3; do
    for t in basic regs system ptr; do
      nc=; [ $t = system ] && nc=-fnon-call-exceptions   # it throws from a signal handler
      if $ANDOC $f -O$o -fandoc-eh $nc "$SRC/$t.c" -o "$d/$t$o" -lpthread; then
        expect "$t $a -O$o" $a "$d/$t$o" "$SRC/expected/$t.txt"
      else bad "$t $a -O$o (compile)"; fi
    done
    if $ANDOC $f -O$o -shared -fPIC -fandoc-eh "$SRC/so_lib.c" -o "$d/libeh$o.so" &&
       $ANDOC $f -O$o -fandoc-eh "$SRC/so_main.c" -L"$d" -leh$o -o "$d/so$o"; then
      expect "shared library $a -O$o" $a "$d/so$o" "$SRC/expected/so.txt"
    else bad "shared library $a -O$o (link)"; fi
  done

  for o in 0 1 2 3; do
    n="prologue after branches $a -O$o"
    if $ANDOC $f --driver-mode=g++ -std=c++17 -O$o "$SRC/lateframe.cpp" -o "$d/lateframe$o"; then
      expect "$n" $a "$d/lateframe$o" "$SRC/expected/lateframe.txt"
    else bad "$n (compile)"; fi
  done

  # Equal functions: with folding the program is smaller and does the same.
  for o in 0 2; do
    n="equal functions $a -O$o"
    if $ANDOC $f --driver-mode=g++ -std=c++17 -O$o "$SRC/fold.cpp" -o "$d/fold$o" &&
       $ANDOC $f --driver-mode=g++ -std=c++17 -O$o -Wl,--icf=none "$SRC/fold.cpp" -o "$d/nofold$o"; then
      expect "$n" $a "$d/fold$o" "$SRC/expected/fold.txt"
      expect "$n, --icf=none" $a "$d/nofold$o" "$SRC/expected/fold.txt"
      text() { readelf -SW "$1" | awk '$2 == ".text" || $3 == ".text" { sub(/.*\.text/, ""); print $4 }'; }
      [ $((0x$(text "$d/fold$o"))) -lt $((0x$(text "$d/nofold$o"))) ] && pass "$n: smaller" || bad "$n: not smaller"
      python3 "$SRC/check_hdr.py" "$d/fold$o" && pass "$n: .eh_frame_hdr" || bad "$n: .eh_frame_hdr"
    else bad "$n (compile)"; fi
  done

  # C++ code of other compilers, with andoc's linker and runtime.
  cxxs="g++ clang++"
  [ $a = aarch64 ] && cxxs="clang++"
  for cxx in $cxxs; do
    have $cxx || continue
    c="$cxx -std=c++17 -w -fPIC"
    [ $a = aarch64 ] && c="$c --target=aarch64-linux-gnu -mbranch-protection=standard"
    for o in 0 2; do
      n="$cxx $a -O$o"
      $c -O$o -c "$SRC/abi.cpp" -o "$d/abi.o" && $ANDOC $f "$d/abi.o" -o "$d/abi" &&
        expect "ABI library, $n" $a "$d/abi" "$SRC/expected/abi.txt" || bad "ABI library, $n (build)"
      $c -O$o -c "$SRC/mix.cpp" -o "$d/mixp.o" &&
        $ANDOC $f -O$o -fPIC -fandoc-eh -c "$SRC/mix.c" -o "$d/mixc.o" &&
        $ANDOC $f "$d/mixc.o" "$d/mixp.o" -o "$d/mix" &&
        expect "mixed frames, $n" $a "$d/mix" "$SRC/expected/mix.txt" || bad "mixed frames, $n (build)"
      # The same objects with the compiler's own runtime and GNU ld.
      if [ $a = x86_64 ]; then
        g++ "$d/abi.o" -o "$d/abi_ref" && expect "ABI library with libstdc++, $n" $a "$d/abi_ref" "$SRC/expected/abi.txt"
        g++ "$d/mixc.o" "$d/mixp.o" -o "$d/mix_ref" &&
          expect "mixed frames with libstdc++, $n" $a "$d/mix_ref" "$SRC/expected/mix.txt" ||
          bad "mixed frames with libstdc++, $n (build)"
      fi
    done
  done

  # Plain C has no tables; -funwind-tables gives backtrace() what it needs.
  $ANDOC $f -O2 "$SRC/backtrace.c" -o "$d/bt0"
  if readelf -lSW "$d/bt0" | grep -q "eh_frame\|EH_FRAME"; then bad "plain C $a: tables"; else pass "plain C $a: no tables"; fi
  for o in 0 2; do
    $ANDOC $f -O$o -funwind-tables "$SRC/backtrace.c" -o "$d/bt$o" &&
      if run $a "$d/bt$o" > "$d/bt.out"; then pass "backtrace() $a -O$o"; else bad "backtrace() $a -O$o"; fi
  done
  python3 "$SRC/check_hdr.py" "$d/abi" "$d/basic2" "$d/libeh2.so" "$d/mix" &&
    pass ".eh_frame_hdr $a" || bad ".eh_frame_hdr $a"
done

# .cfi_* directives: the tables must say what gas makes of them.
d=$DIR/cfi
mkdir -p "$d"
cfi() {   # cfi NAME GAS ANDOC-FLAGS: of $d/t.s
  if $ANDOC $3 -c "$d/t.s" -o "$d/a.o" && $2 -c "$d/t.s" -o "$d/b.o" &&
     python3 "$SRC/cfi_check.py" "$d/a.o" "$d/b.o" > "$d/log"; then pass ".cfi_*: $1"
  else bad ".cfi_*: $1"; fi
}
cp "$SRC/cfi.s" "$d/t.s" && cfi "all directives" cc ""
for cxx in g++ "clang++ -fno-addrsig"; do
  have ${cxx%% *} || continue
  for o in "-O0" "-O2" "-Os -fno-pic -fomit-frame-pointer"; do
    $cxx -std=c++17 -w $o -S "$SRC/abi.cpp" -o "$d/t.s" && cfi "${cxx%% *} $o" cc ""
  done
done
if have clang++ && have aarch64-linux-gnu-gcc; then
  clang++ --target=aarch64-linux-gnu -fno-addrsig -mbranch-protection=standard -std=c++17 -w -O2 \
    -S "$SRC/abi.cpp" -o "$d/t.s" && cfi "clang++ arm64" aarch64-linux-gnu-gcc --target=aarch64-linux
fi

if have g++; then
  d=$DIR/stress
  mkdir -p "$d"
  for ((i = 1; i <= seeds; i++)); do
    python3 "$SRC/stress.py" $i "$d" && g++ -w -O1 "$d/s.cpp" -o "$d/ref" &&
      "$d/ref" > "$d/ref.txt" || { bad "stress $i (reference)"; continue; }
    ok=1
    for a in $archs; do
      for o in 0 1 2 3; do
        $ANDOC $(flags $a) -w -O$o -fandoc-eh "$d/s.c" -o "$d/s" && run $a "$d/s" > "$d/s.txt" &&
          cmp -s "$d/ref.txt" "$d/s.txt" || { bad "stress $i $a -O$o"; ok=0; }
      done
    done
    [ $ok = 1 ] && pass "stress $i"
  done
  if python3 "$SRC/lambdas.py" --count $seeds; then pass "lambdas"; else bad "lambdas"; fi
  if python3 "$SRC/throwing.py" --count $seeds; then pass "throwing destructors"; else bad "throwing destructors"; fi
fi

[ $fail = 0 ] && echo "all exception tests passed"
exit $fail
