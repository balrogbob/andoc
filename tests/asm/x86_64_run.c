#include <stdio.h>
#include <string.h>
#include "x86_64_run.h"

int counter = 41;
_Thread_local int thread_value = 77;
static int twice(int x) { return 2 * x; }

// Top-level asm: before, between and after what it names.
__asm__(".globl from_top\n"
        "from_top: movl top_data(%rip), %eax\n"
        "  addl c_value(%rip), %eax\n"
        "  jmp done\n"
        ".pushsection .data\n"
        "top_data: .long 30\n"
        ".popsection\n");
int c_value = 12;
int from_top(void);
asm("done: ret");
extern int renamed(int) __asm__("twice_in_asm");
asm(".type twice_in_asm, @function\ntwice_in_asm: leal (%rdi,%rdi), %eax; ret");

#define CHECK(x) \
  if (!(x)) return printf("line %d: %s\n", __LINE__, #x), 1

int main(void) {
  int v[] = {1, 2, 3, 4, 5};
  CHECK(sum(v, 5) == 15);
  CHECK(sum(v, 0) == 0);
  CHECK(scale(1.5) == 4.5);
  CHECK(call_back(twice, 10) == 22);
  CHECK(table_jump(0) == 100 && table_jump(1) == 101 && table_jump(2) == 102);
  CHECK(get_tls() == 77);
  CHECK(count() == 42 && counter == 42);
  CHECK(!strcmp(message, "from assembly"));
  CHECK(from_top() == 42);
  CHECK(renamed(21) == 42);
  return 0;
}
