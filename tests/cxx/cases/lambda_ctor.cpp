// Closures in constructors that are parsed for whole objects and for bases.
struct V { V(int); int v; };
struct M : virtual V { int a, b; int arr[2];
  M(int k) : b([k] { static int s1; return k + ++s1; }()), a([] { static int s2; return ++s2; }()), V([&](int q) { return k * q; }(2) + [] { return 5; }()), arr{[](int) { return 1; }(1), [this] { return a; }()} { auto l = [this] { return a + b; }; arr[0] = l(); }
  ~M();
};
V::V(int x) : v(x) {}
M::~M() { auto l = [this] { a = b; }; l(); }
struct N : M { N() : V([] { return 1; }()), M([] { return 2; }()) {} };
int main() { M m(3); N n; return m.v + m.a + m.b + m.arr[0] + m.arr[1] + n.a + n.b; }
