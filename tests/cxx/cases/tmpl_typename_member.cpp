struct A {
  static int f() { return 3; }
};
struct type : A {};
template <class T> struct TC {
  using type = T;
};
template <class T> struct TC2 : TC<T *> {};
template <> struct TC<void> {
  using type = void *;
  int g();
};
struct U : TC<void> {
  template <class T> using ct = T;
  int g();
};
namespace N {
struct type : A {};
template <class T> struct C : TC<T> {
  int g() { return type::f(); }
};
struct V : TC<void> {
  using type2 = int;
};
} // namespace N
int main() { return N::C<A>().g() - 3; }
