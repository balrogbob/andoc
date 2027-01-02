// What a generic lambda captures.
// flags: -std=c++20
#include <cstdio>
#include <memory>
int main() {
  auto p = std::make_unique<int>(1);
  int x = 5;
  auto f = [=](auto p, int y) { return x + p + y; };
  printf("%zu %d\n", sizeof f, f(1, 2));
  auto fact = [](auto &&fact, int n) -> long { return n < 2 ? 1 : n * fact(fact, n - 1); };
  printf("%ld\n", fact(fact, 10));
  return *p - 1;
}
