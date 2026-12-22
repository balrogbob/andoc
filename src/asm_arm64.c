// asm_arm64.c - aarch64 instructions for the built-in assembler (asm.h).
#include "asm.h"

static void insn(Asm *as, char *name, char *p) {
  (void)p;
  asm_error(as, "unknown instruction '%s'", name);
}

static bool directive(Asm *as, char *name, char *p) {
  (void)as, (void)name, (void)p;
  return false;
}

static bool patch(uint8_t *p, int reloc, uint64_t value, uint64_t pc) {
  int size = 0;
  switch (reloc) {
  case R_AARCH64_ABS64: size = 8; break;
  case R_AARCH64_ABS32: size = 4; break;
  case R_AARCH64_ABS16: size = 2; break;
  case R_AARCH64_PREL64: size = 8, value -= pc; break;
  case R_AARCH64_PREL32: size = 4, value -= pc; break;
  case R_AARCH64_PREL16: size = 2, value -= pc; break;
  }
  for (int i = 0; i < size; i++)
    p[i] = (uint8_t)(value >> (8 * i));
  return size > 0;
}

static int pcrel(int reloc) {
  if (reloc >= R_AARCH64_ABS64 && reloc <= R_AARCH64_ABS16)
    return reloc - R_AARCH64_ABS64 + R_AARCH64_PREL64;
  return reloc >= R_AARCH64_PREL64 && reloc <= R_AARCH64_PREL16 ? reloc : -1;
}

static int data_reloc(int size, bool rel, char *modifier) {
  int r = size == 8 ? R_AARCH64_ABS64 : size == 4 ? R_AARCH64_ABS32 : size == 2 ? R_AARCH64_ABS16 : -1;
  return modifier || r < 0 ? -1 : rel ? pcrel(r) : r;
}

static void fill_nops(uint8_t *p, size_t n) {
  for (; n % 4; n--)
    *p++ = 0;
  for (; n; n -= 4, p += 4)
    memcpy(p, "\x1f\x20\x03\xd5", 4);
}

const AsmTarget asm_arm64 = {
  .insn = insn,
  .directive = directive,
  .patch = patch,
  .pcrel = pcrel,
  .data_reloc = data_reloc,
  .fill_nops = fill_nops,
  .comment = "//",
};
