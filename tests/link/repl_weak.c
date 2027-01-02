// repl_weak.c - weak definitions that repl_strong.c replaces: no function here
// may use what it knows of their bodies.
#define W __attribute__((weak))
int g;
W int val(void) { return 1; }
W int same(int x) { return x; }
W void nop(void) {}
W const int cv = 5;
#pragma weak by_pragma
int by_pragma(void) { return 1; }
W int forward(void) { return val(); }
int twice(void) { return val() * 2; }
int is_same(int x) { return same(x) == x; }
int keep(void) { g = 1; nop(); return g; }
int get_cv(void) { return cv; }
int get_pragma(void) { return by_pragma(); }
