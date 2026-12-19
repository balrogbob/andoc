// rt_a.c - round-trip fixture: functions, data, bss, TLS, constructors,
// weak and hidden symbols, data relocations into another object.
// Expected output: see test_elf.c (rt_expected).
#include <stdio.h>
#include <string.h>

static int counter_static = 3;
int global_arr[4] = {1, 2, 3, 4};
const char greeting[] = "hello from rt_a";
int bss_var;
__thread int tls_var = 11;
static __thread int tls_bss;
extern int rb_common;
int rb_func(int);

int weak_hook(void) __attribute__((weak));
int weak_hook(void) { return 1; }

__attribute__((visibility("hidden"))) int hidden_fn(int x) { return x * 2; }

static int ctor_ran;
__attribute__((constructor)) static void init_ctor(void) { ctor_ran = 1; }

int (*fp)(int) = rb_func;

int main(void) {
  printf("%s\n", greeting);
  printf("%d %d %d\n", global_arr[2], counter_static, bss_var);
  tls_var += 1;
  tls_bss = 5;
  printf("%d %d\n", tls_var, tls_bss);
  printf("%d %d %d\n", hidden_fn(4), weak_hook(), rb_func(7));
  printf("%d %d\n", ctor_ran, fp(3));
  printf("%d\n", rb_common);
  return 0;
}
