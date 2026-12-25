#include <functional>
struct O {
  int k;
  int plus(int x) const { return k + x; }
  int m;
};
int main() {
  std::function<int(const O &, int)> f = &O::plus;
  std::function<int(O &)> g = &O::m;
  O o{1, 2};
  return f(o, 2) + g(o) - 5;
}
