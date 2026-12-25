#include <stdio.h>
template <class F, class... A> auto call(F &&f, A &&...a) { return f(static_cast<A &&>(a)...); }
int main() {
  int k = 5;
  const int c = 7;
  double d = 2.5;
  auto add = [](auto a, auto b) { return a + b; };
  printf("%d %g %zu\n", add(1, 2), add(1.5, 2), sizeof(add));
  auto cap = [=](auto x) { return x + k + c; };
  printf("%d %g\n", cap(1), cap(0.5));
  auto ref = [&](auto &x) {
    x += k;
    k++;
    return d;
  };
  long l = 1;
  printf("%g\n", ref(l));
  printf("%ld %d\n", l, k);
  auto pk = [](auto... xs) { return (0 + ... + xs); };
  printf("%d %d\n", pk(1, 2, 3), pk(4));
  auto ini = [n = k * 2, &r = d](auto x) mutable {
    n++;
    r = x;
    return n;
  };
  int i1 = ini(1);
  i1 = i1 * 100 + ini(2.0);
  printf("%d %g\n", i1, d);
  auto two = [&](const auto &a) { return [&, a](auto b) { return a + b + k; }; };
  printf("%d\n", two(1)(2));
  printf("%d\n", call([](auto &&a, auto b) { return sizeof(a) + b; }, 1.0, 3));
  auto rec = [](auto self, int n) -> int { return n ? n * self(self, n - 1) : 1; };
  printf("%d\n", rec(rec, 5));
  auto ptr = [](auto *p, auto(&arr)[3]) { return *p + arr[1]; };
  int arr[3] = {1, 2, 3};
  printf("%d\n", ptr(&k, arr));
}
