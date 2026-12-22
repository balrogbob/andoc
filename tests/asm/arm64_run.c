#include <stdio.h>

long sum_words(int *p, long n);
unsigned long literals(void);
long call_back(long x);
long tail(long x);
int get_data(void);
int bump(void);
int peek(void);
long *zeros(void);
int dispatch(unsigned i);
void vadd(float *a, float *b);

int c_data = 7;
long c_function(long x) { return x * 3 + 5; }

int main(void) {
  int w[5] = {1, -2, 3, -4, 100}, bad = 0;
  float a[4] = {1, 2, 3, 4}, b[4] = {1, 2, 3, 4};
#define CHECK(e) if (!(e)) { printf("wrong: %s\n", #e); bad++; }
  CHECK(sum_words(w, 5) == 98);
  CHECK(sum_words(w, 0) == 0);
  CHECK(literals() == 0x1122334455667788ul + 0x9abcdef0ul + 5);
  CHECK(call_back(9) == 35);
  CHECK(tail(0) == 5);
  CHECK(tail(1) == -1);
  CHECK(get_data() == 11007);
  CHECK(peek() == 41);
  CHECK(bump() == 42);
  CHECK(bump() == 43);
  CHECK(peek() == 43);
  CHECK((long)zeros() % 64 == 0 && *zeros() == 0);
  CHECK(dispatch(0) == 10 && dispatch(1) == 20 && dispatch(2) == 30);
  vadd(a, b);
  CHECK(a[0] == 3 && a[1] == 6 && a[2] == 9 && a[3] == 12);
  if (!bad)
    puts("OK");
  return bad;
}
