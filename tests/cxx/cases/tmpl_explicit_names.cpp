struct type {
  static int f() { return 3; }
};
template <class type, class U = void> struct TC {
  type x;
};
template <> struct TC<void> {
  int g() { return type::f(); }
  type t;
  int h();
};
int TC<void>::h() { return type::f(); }
template <class type> int fu(type t) { return 1; }
template <> int fu(char c) { return type::f(); }
int main() {
  TC<void> t;
  return t.g() + t.h() + fu('a') - 9;
}
