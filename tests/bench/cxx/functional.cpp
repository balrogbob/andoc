// Lambdas through algorithms, std::function.
#include <algorithm>
#include <cstdio>
#include <functional>
#include <numeric>
#include <vector>
template<class F> __attribute__((noinline)) long each(const std::vector<int> &v, F f) {
  long s = 0;
  for (int x : v) s += f(x);
  return s;
}
__attribute__((noinline)) long call(const std::vector<int> &v, const std::function<int(int)> &f) {
  long s = 0;
  for (int x : v) s += f(x);
  return s;
}
int main() {
  std::vector<int> v(50000), w(50000);
  std::iota(v.begin(), v.end(), 1);
  long s = 0;
  int k = 3;
  std::function<int(int)> f = [&k](int x) { return x * k + 1; };
  for (int i = 0; i < 1000; i++) {
    k = i & 7;
    s += each(v, [&](int x) { return x ^ k; });
    s += std::accumulate(v.begin(), v.end(), 0L, [k](long a, int x) { return a + x * k; });
    std::transform(v.begin(), v.end(), w.begin(), [k](int x) { return x - k; });
    s += std::count_if(w.begin(), w.end(), [k](int x) { return x % 8 == k; });
    s += *std::max_element(w.begin(), w.end());
    auto it = std::find_if(w.begin(), w.end(), [](int x) { return x > 40000; });
    s += it - w.begin();
    std::for_each(w.begin(), w.end(), [&s](int &x) { s += x; });
    if (i % 2) s += call(v, f);
  }
  printf("%ld\n", s);
}
