// push_back, indexing, iterators.
#include <cstdio>
#include <vector>
struct P { int x, y; };
__attribute__((noinline)) unsigned long push(int n) {
  std::vector<int> v;
  for (int i = 0; i < n; i++) v.push_back(i * 7);
  return v.size() + v.back();
}
__attribute__((noinline)) unsigned long index(std::vector<int> &v) {
  unsigned long s = 0;
  for (size_t i = 0; i < v.size(); i++) { v[i] ^= (int)i; s += v[i]; }
  return s;
}
__attribute__((noinline)) unsigned long iterate(const std::vector<P> &v) {
  unsigned long s = 0;
  for (const P &p : v) if (p.x & 1) s += p.y; else s ^= p.x;
  return s;
}
__attribute__((noinline)) unsigned long grid(std::vector<std::vector<int>> &g) {
  unsigned long s = 0;
  for (size_t y = 1; y + 1 < g.size(); y++)
    for (size_t x = 1; x + 1 < g[y].size(); x++)
      s += g[y][x] = (g[y - 1][x] + g[y + 1][x] + g[y][x - 1] + g[y][x + 1]) & 0xffff;
  return s;
}
int main() {
  unsigned long s = 0;
  for (int k = 0; k < 60; k++) s += push(300000);
  std::vector<int> v(100000, 3);
  for (int k = 0; k < 600; k++) s += index(v);
  std::vector<P> p;
  for (int i = 0; i < 100000; i++) p.push_back(P{i * 31 % 1000, i});
  for (int k = 0; k < 600; k++) s = s * 3 + iterate(p);
  std::vector<std::vector<int>> g(300, std::vector<int>(300, 5));
  for (int k = 0; k < 300; k++) s = s * 3 + grid(g);
  printf("%lu\n", s);
}
