struct C {
  float a, b;
  C(float a = 0, float b = 0) : a(a), b(b) {}
};
template <class T> struct add {
  T x;
  explicit add(T x) : x(x) {}
  T operator()(T y) const { return y; }
};
int main() {
  add<C> a({0, -0.125f});
  auto b = add<C>({0, -0.125f});
  return a.x.b != b.x.b;
}
