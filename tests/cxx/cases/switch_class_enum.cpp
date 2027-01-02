// A switch on a class that converts to a scoped enumeration.
// flags: -std=c++20
enum class E { a, b };
template <class T> struct V {
  T x[2];
  const T &operator[](int i) const { return x[i]; }
};
struct N {
  V<E> const &v;
  int f(int j) const {
    switch (v[j]) {
    case E::a:
      return 1;
    case E::b:
      return 2;
    }
    return 0;
  }
};
struct W {
  E e;
  operator E() const { return e; }
};
int main() {
  V<E> v{};
  N n{v};
  W w{E::b};
  switch (w) {
  case E::b:
    return n.f(0) - 1;
  default:
    return 3;
  }
}
