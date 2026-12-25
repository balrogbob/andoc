// std::sort with and without a comparison object, lower_bound, reverse.
#include <algorithm>
#include <cstdio>
#include <vector>
struct Rec { unsigned key; int id; double w; };
int main() {
  unsigned long s = 0;
  unsigned r = 1;
  for (int k = 0; k < 6; k++) {
    std::vector<unsigned> v;
    std::vector<Rec> q;
    for (int i = 0; i < 200000; i++) {
      r = r * 1664525 + 1013904223;
      v.push_back(r >> 4);
      if (i % 2) q.push_back(Rec{r >> 9, i, i * 0.5});
    }
    std::sort(v.begin(), v.end());
    std::sort(q.begin(), q.end(), [](const Rec &a, const Rec &b) { return a.key != b.key ? a.key < b.key : a.id < b.id; });
    for (int i = 0; i < 200000; i++) s = s * 7 + (std::lower_bound(v.begin(), v.end(), (unsigned)i * 1000) - v.begin());
    std::reverse(v.begin(), v.end());
    s = s * 31 + v[17] + q[1000].id;
  }
  printf("%lu\n", s);
}
