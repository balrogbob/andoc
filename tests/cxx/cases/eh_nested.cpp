#include "exceptions.h"

struct R {
  const char *s;
  R(const char *s) : s(s) {}
  ~R() { printf("~%s %d\n", s, (int)std::uncaught_exception()); }
};
int main() {
  for (int i = 0; i < 4; i++) {
    try {
      R a("a");
      try {
        R b("b");
        if (i == 0)
          throw 1;
        if (i == 1)
          throw 'c';
        if (i == 2)
          throw 2.0;
        puts("none");
      } catch (int e) {
        R c("c");
        try {
          throw 'z';
        } catch (char ch) {
          printf("%c%d\n", ch, e);
        }
        printf("still %d\n", e);
        if (e == 1)
          continue;
      } catch (char) {
        R d("d");
        throw 77;
      }
      puts("after");
    } catch (int e) {
      printf("outer %d\n", e);
      if (i == 1)
        goto next;
    } catch (double) {
      puts("dbl");
      break;
    }
  next:;
  }
}
