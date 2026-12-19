// rt_b.c - second round-trip translation unit. Compiled with -fcommon so
// that rb_common is a COMMON symbol.
int rb_common;
static int counter_b;
int rb_func(int x) { return x * 10 + rb_common; }
int rb_counter(void) { return ++counter_b; }
