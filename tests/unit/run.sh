#!/bin/sh
# Build and run every unit test. Usage: tests/unit/run.sh (from anywhere).
# Binaries go to $OUT (default tests/out/unit). Exit status 0 = all pass.
set -e
cd "$(dirname "$0")/../.."
OUT=${OUT:-tests/out/unit}
mkdir -p "$OUT"
CC=${CC:-cc}
CF="-std=c11 -g -Wall -Wno-switch -Isrc"
ASM="src/asm_stmt.c src/eh_frame.c tests/unit/asm_stubs.c"
CXX=$(echo src/cxx_*.c)
fail=0
build() { name=$1; shift; $CC $CF -o "$OUT/$name" "$@"; }
run() { echo "== $*"; "$@" || fail=1; }

build test_pp tests/unit/test_pp.c tests/unit/pp_stubs.c src/isa.c \
  src/tokenize.c src/unicode_id.c src/preprocess.c src/util.c src/target.c
build test_parse tests/unit/test_parse.c src/type.c src/check.c src/bitint.c src/complex.c src/vector.c src/cpu_builtin.c src/half.c src/insn.c src/vex.c src/isa.c src/parse.c $CXX \
  src/tokenize.c src/unicode_id.c src/preprocess.c src/util.c src/target.c src/obj.c $ASM
build test_elf tests/unit/test_elf.c src/elf_write.c src/elf_read.c \
  src/util.c src/obj.c src/target.c tests/unit/elf_stubs.c
build test_x86_64_enc tests/unit/test_x86_64_enc.c src/util.c src/obj.c \
  src/target.c src/codegen_common.c src/isa.c src/vex.c $ASM tests/unit/cg_stubs_x86_64.c
build test_arm64_enc tests/unit/test_arm64_enc.c tests/unit/cg_stubs_arm64.c \
  src/util.c src/obj.c src/target.c src/codegen_common.c src/isa.c $ASM
build test_ir_emit_arm64 tests/unit/test_ir_emit_arm64.c tests/unit/ir_arm64_stubs.c \
  src/ir.c src/ir_insn.c src/ir_regalloc.c src/ir_layout.c src/ir_shrink.c src/ir_complex.c src/ir_emit_arm64.c src/ir_asm.c $ASM src/type.c src/check.c src/bitint.c src/complex.c src/vector.c src/cpu_builtin.c src/half.c src/insn.c src/vex.c src/isa.c src/parse.c $CXX src/tokenize.c src/unicode_id.c \
  src/preprocess.c src/util.c src/target.c src/obj.c src/elf_write.c src/codegen_common.c -lm
build test_ir_emit_x86_64 tests/unit/test_ir_emit_x86_64.c src/ir.c src/ir_emit_x86_64.c src/ir_asm.c $ASM \
  src/ir_insn.c src/ir_regalloc.c src/ir_layout.c src/ir_shrink.c src/ir_complex.c src/obj.c src/util.c src/target.c src/elf_write.c src/codegen_common.c src/isa.c src/vex.c \
  tests/unit/ir_stubs_x86_64.c tests/unit/vec_stubs.c
build test_ir_regalloc tests/unit/test_ir_regalloc.c src/util.c src/ir.c src/ir_insn.c src/ir_regalloc.c src/ir_layout.c src/ir_shrink.c src/ir_complex.c src/ir_asm.c \
  $ASM src/obj.c src/isa.c tests/unit/vec_stubs.c

run "$OUT/test_pp"
run "$OUT/test_parse"
run "$OUT/test_elf" x86_64
if command -v qemu-aarch64 >/dev/null && command -v aarch64-linux-gnu-gcc >/dev/null; then
  run "$OUT/test_elf" aarch64
  run "$OUT/test_arm64_enc"
  run "$OUT/test_ir_emit_arm64" "$OUT"
else
  echo "skip: aarch64 checks need qemu-aarch64 and aarch64-linux-gnu-gcc"
fi
run "$OUT/test_x86_64_enc"
run "$OUT/test_ir_regalloc"
run "$OUT/test_ir_emit_x86_64"
[ $fail = 0 ] && echo "unit tests: all passed" || { echo "unit tests: FAILED"; exit 1; }
