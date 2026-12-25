#include <cstdio>
#include <map>
#include <string>
#include <unordered_map>
int main() {
  unsigned long s = 0;
  for (int k = 0; k < 4; k++) {
    std::map<int, int> m;
    std::unordered_map<unsigned, int> u;
    unsigned r = k;
    for (int i = 0; i < 100000; i++) {
      r = r * 1664525 + 1013904223;
      m[r >> 14] += i;
      u[r >> 12] += i;
    }
    for (int i = 0; i < 100000; i++) {
      auto a = m.find(i); if (a != m.end()) s += a->second;
      auto b = u.find(i); if (b != u.end()) s += b->second;
    }
    for (auto &p : m) s = s * 3 + p.first;
    for (int i = 0; i < 50000; i += 2) m.erase(i);
    s += m.size() + u.size();
  }
  std::unordered_map<std::string, int> c;
  for (int i = 0; i < 200000; i++) c["k" + std::to_string(i % 5000)]++;
  for (int i = 0; i < 5000; i++) s += c["k" + std::to_string(i)] * i;
  printf("%lu\n", s);
}
