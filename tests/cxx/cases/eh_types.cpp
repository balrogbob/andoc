#include "exceptions.h"

struct E {
  int v;
};
struct D : E {
  D() { v = 7; }
};
int f(int x) {
  if (x == 1)
    throw 5;
  if (x == 2)
    throw "str";
  if (x == 3)
    throw E{3};
  if (x == 4)
    throw D();
  if (x == 5)
    throw 2.5;
  if (x == 6)
    throw nullptr;
  if (x == 7)
    throw 5u;
  return x;
}
int main() {
  for (int i = 0; i < 9; i++) {
    try {
      printf("%d\n", f(i));
    } catch (int e) {
      printf("int %d\n", e);
    } catch (const char *s) {
      printf("s %s\n", s);
    } catch (D &d) {
      printf("D %d\n", d.v);
    } catch (E e) {
      printf("E %d\n", e.v);
    } catch (double d) {
      printf("d %g\n", d);
    } catch (...) {
      puts("...");
    }
  }
}
