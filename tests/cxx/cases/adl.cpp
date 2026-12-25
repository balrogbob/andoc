// flags: -std=c++20
#include <stdio.h>
namespace n {
struct S {
  friend int fr(S) { return 1; }
  friend int fr2(const S &, int k) { return k; }
};
enum class E { A };
int e(E) { return 2; }
void swap(S &, S &) { puts("n::swap"); }
int cb(int (*)(S)) { return 8; }
int hid(int) { return 3; }
S operator+(S, S) {
  puts("+");
  return S();
}
struct D;
int inc(D *) { return 4; }
struct D {};
} // namespace n
void swap(int &a, int &b) {
  int t = a;
  a = b;
  b = t;
}
int hid(long) { return 6; }
struct Out : n::S {};
int fp(n::S) { return 0; }
int main() {
  n::S a, b;
  printf("%d %d %d\n", fr(a), fr2(b, 7), e(n::E::A));
  swap(a, b);
  int i = 1, j = 2;
  swap(i, j);
  a + b;
  printf("%d %d %d\n", i, hid(1), inc((n::D *)0));
  printf("%d %d\n", fr(Out()), cb(fp));
}
