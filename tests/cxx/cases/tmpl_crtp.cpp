#include <cstdio>
#include <utility>
template <class D> struct Base {
  D &self() { return static_cast<D &>(*this); }
  int run() { return self().impl() + D::k; }
  friend bool operator<(const Base &a, const Base &b) {
    return static_cast<const D &>(a).v < static_cast<const D &>(b).v;
  }
  friend D operator+(D a, const D &b) {
    a.v += b.v;
    return a;
  }
};
struct X : Base<X> {
  static const int k = 5;
  int v;
  X(int v) : v(v) {}
  int impl() { return v; }
};
int main() {
  X a(1), b(2);
  printf("%d %d %d\n", a.run(), a < b, (a + b).v);
}
