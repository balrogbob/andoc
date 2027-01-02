// repl_strong.c - replaces the weak definitions of repl_weak.c.
extern int g;
const int cv = 50;
int val(void) { return 21; }
int same(int x) { return x + 1; }
void nop(void) { g = 7; }
int by_pragma(void) { return 9; }
int forward(void), twice(void), is_same(int), keep(void), get_cv(void), get_pragma(void);
int main(void) {
  return forward() != 21 ? 1 : twice() != 42 ? 2 : is_same(3) ? 3 : keep() != 7 ? 4 : get_cv() != 50 ? 5 : get_pragma() != 9 ? 6 : 0;
}
