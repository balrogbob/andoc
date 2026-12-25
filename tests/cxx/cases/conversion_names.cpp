#include <cstdio>
#include <utility>
#include <type_traits>
template <class T> struct TC {
  T v;
  operator T *() { return &v; }
  operator T &() { return v; }
  operator T &&() && { return std::move(v); }
  template <class U>
  using ct = std::conditional_t<std::is_pointer<std::remove_reference_t<U>>::value, T *,
                                std::conditional_t<std::is_lvalue_reference<U>::value, T &, T &&>>;
};
template <class T> typename TC<int>::template ct<T> co(TC<int> &&c) {
  using r = typename TC<int>::template ct<T>;
  return std::move(c).operator r();
}
struct D : TC<char> {
  template <class U, class = std::enable_if_t<!std::is_pointer<U>::value>> operator U() const { return U(9); }
};
int main() {
  TC<int> t{4};
  printf("%d %d %d\n", co<int &>(std::move(t)), *co<int *>(std::move(t)), co<int &&>(std::move(t)));
  int &a = t.operator int &();
  int *p = t.operator int *();
  printf("%d\n", &a == p);
  D d;
  d.v = 'x';
  printf("%c %g %c\n", char(d.operator char()), d.operator double(), d.TC<char>::operator char &());
}
