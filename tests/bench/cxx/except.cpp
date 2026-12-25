// Exceptions that are (nearly) never thrown, with objects to destroy.
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>
struct Lock { int &d; Lock(int &d) : d(d) { d++; } ~Lock() { d--; } };
int depth;
__attribute__((noinline)) int parse(const std::vector<int> &v, size_t i) {
  Lock l(depth);
  if (v[i] < 0) throw std::runtime_error("negative");
  return v[i] * 3 + depth;
}
__attribute__((noinline)) long run(const std::vector<int> &v) {
  long s = 0;
  for (size_t i = 0; i < v.size(); i++) {
    Lock l(depth);
    try {
      s += parse(v, i);
      if (v.at(i) == 77) s++;
    } catch (const std::exception &e) {
      s += e.what()[0];
    }
  }
  return s;
}
int main() {
  std::vector<int> v;
  for (int i = 0; i < 10000; i++) v.push_back(i == 5000 ? -1 : i % 100);
  long s = 0;
  for (int k = 0; k < 10000; k++) s += run(v);
  printf("%ld %d\n", s, depth);
}
