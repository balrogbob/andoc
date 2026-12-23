// Top-level asm: data, symbols that C uses and symbols of C that asm uses.
#include "test.h"

asm(".data\n"
    ".balign 4\n"
    ".globl asm_numbers\n"
    "asm_numbers: .long 1, 2, 3\n"
    "asm_end:\n"
    ".set asm_size, asm_end - asm_numbers\n"
    ".balign 8\n"
    "asm_sum: .quad asm_size + 30\n"
    ".globl asm_sum\n"
    ".text\n");

extern int asm_numbers[3];
extern long long asm_sum;

int from_c = 77;

// from_c is defined in C, and the table uses it.
__asm__(".data\n"
        ".balign 8\n"
        ".globl asm_table\n"
        "asm_table: .quad from_c, asm_numbers + 4, twice\n"
        ".text\n");
extern int *asm_table[3];

int twice(int x) { return 2 * x; }

// Macros and repeats, and adjacent strings.
asm(".macro ENTRY n\n .byte \\n, \\n * 2\n.endm\n"
    ".section .rodata\n"
    ".globl asm_bytes_\n"
    "asm_bytes_:\n"
    ".irp x, 1, 2, 3\n" " ENTRY \\x\n" ".endr\n"
    ".text");
extern const unsigned char asm_bytes_[6];

asm("");

int main(void) {
  ASSERT(1, asm_numbers[0]);
  ASSERT(3, asm_numbers[2]);
  ASSERT(42, asm_sum);
  ASSERT(77, *asm_table[0]);
  ASSERT(2, *asm_table[1]);
  ASSERT(10, ((int (*)(int))(void *)asm_table[2])(5));
  ASSERT(1, asm_bytes_[0]);
  ASSERT(6, asm_bytes_[5]);
  printf("OK\n");
  return 0;
}
