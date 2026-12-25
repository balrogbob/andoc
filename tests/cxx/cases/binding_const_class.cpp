// The parts of const objects of classes, where <tuple> has a tuple_size of them.
#include <cstdio>
#include <tuple>
struct S { int a; char b; };
S make() { return {3, 'x'}; }
int main() {
  const auto [a, b] = make();
  const auto &[c, d] = make();
  const auto [e, f] = std::make_tuple(1, 2);
  printf("%d %c %d %c %d %d\n", a, b, c, d, e, f);
}
