// The difference of pointers to a class that nothing completed before.
#include <memory>
#include <vector>
extern "C" int printf(const char *, ...);
template<class T> struct Three { T a, b, c; };
template<class T> struct Range { T *b, *e; long size() const { return e - b; } };
struct D {};
struct Owner {
  Range<Three<int>> r;
  const std::vector<std::unique_ptr<D>> v;
  long n() const { return r.size(); }
  unsigned long m() const { return v.size(); }
  Owner(void *p, int n) : r{(Three<int> *) p, nullptr}, v(n) {}
};
int main() {
  int a[12];
  Owner o(a, 3);
  o.r.e = o.r.b + 4;
  printf("%ld %lu\n", o.n(), o.m());
}
