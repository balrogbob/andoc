// flags: -std=c++20
#include <stdio.h>
enum E { A, B = 5, C };
enum class F : unsigned char { P = 200, Q };
enum struct G { X = -1 };
enum H : long long { big = 1LL << 40 };
enum class Fwd : short;
Fwd fw(int);
enum class Fwd : short { a = 3 };
E operator|(E a, E b) { return E(int(a) | int(b)); }
F &operator++(F &f) { return f = static_cast<F>(static_cast<int>(f) + 1); }
int over(int) { return 1; }
int over(E) { return 2; }
int over(F) { return 3; }
int main() {
  E e = A | B;
  F f = F::P;
  ++f;
  printf("%d %d %zu %zu %lld %d\n", e, f == F::Q, sizeof(F), sizeof(H), (long long)big, over(E::C));
  printf("%d%d%d\n", over(A + 1), over(f), over(B));
  switch (f) {
  case F::P:
    puts("P");
    break;
  case F::Q:
    puts("Q");
  }
  F z{7};
  printf("%d %d\n", (int)z, F::P < F::Q);
  printf("%d\n", (int)Fwd::a);
}
