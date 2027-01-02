// Template arguments with brackets in a member initializer.
// flags: -std=c++20
struct O {};
template <class I, class F> struct M {
  M(I, F) {}
};
struct S : M<int, O *(*)(O &)> {
  static O *u(O &o) { return &o; }
  S(int i) : M<int, O *(*)(O &)>(i, &u) {}
};
int main() { S s(1); }
