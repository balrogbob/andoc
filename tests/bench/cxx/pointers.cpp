// unique_ptr and shared_ptr.
#include <cstdio>
#include <memory>
#include <vector>
struct Node { int v; std::unique_ptr<Node> l, r; Node(int v) : v(v) {} };
void insert(std::unique_ptr<Node> &t, int v) {
  if (!t) t = std::make_unique<Node>(v);
  else insert(v < t->v ? t->l : t->r, v);
}
long sum(const std::unique_ptr<Node> &t) { return t ? t->v + sum(t->l) + 2 * sum(t->r) : 0; }
struct Buf { int n; explicit Buf(int n) : n(n) {} };
__attribute__((noinline)) int use(std::shared_ptr<Buf> p) { return p->n; }
int main() {
  long s = 0;
  unsigned r = 1;
  for (int k = 0; k < 40; k++) {
    std::unique_ptr<Node> t;
    for (int i = 0; i < 10000; i++) { r = r * 1664525 + 1013904223; insert(t, r >> 10); }
    s += sum(t);
  }
  std::vector<std::shared_ptr<Buf>> v;
  for (int i = 0; i < 1000; i++) v.push_back(std::make_shared<Buf>(i));
  for (int k = 0; k < 5000; k++) for (auto &p : v) s += use(p);
  std::vector<std::unique_ptr<int>> u;
  for (int i = 0; i < 2000000; i++) u.push_back(std::unique_ptr<int>(new int(i)));
  for (size_t i = 1; i < u.size(); i++) std::swap(u[i], u[i * 7 % i]);
  for (auto &p : u) s = s * 3 + *p;
  printf("%ld\n", s);
}
