// vector moves and copies elements as such also when a constructor takes anything.
#include <cstdio>
#include <type_traits>
#include <vector>

struct Arg {
  int v = 0;
  Arg() {}
  Arg(int* p, int n) : v(p ? 1 : n) {}
  template<class T> Arg(T&& x) : v(static_cast<int>(sizeof x)) {
    static_assert(!std::is_same<std::decay_t<T>, Arg>::value, "a copy is no conversion");
  }
};

int main() {
  std::vector<Arg> v;
  v.emplace_back(3);
  v.insert(v.begin(), Arg(nullptr, 7));
  v.reserve(64);
  v[0] = {nullptr, 9};
  std::printf("%zu %d %d\n", v.size(), v[0].v, v[1].v);
}
