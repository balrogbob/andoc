template <bool B, class T = void> struct ei {};
template <class T> struct ei<true, T> {
  using type = T;
};
template <bool B, class T = void> using eit = typename ei<B, T>::type;
struct tt {
  static const bool value = true;
};
template <class T, class...> using first = T;
namespace N {
template <class T, class...> using second = T;
}
template <class... B> auto af(int) -> first<tt, eit<bool(B::value)>...> { return tt(); }
template <class T> auto ag(T) -> first<tt, eit<T::value>> { return tt(); }
template <class T> auto ah(T, first<T *, typename T::type>) -> N::second<T, eit<T::value, T>> { return T(); }
struct X {
  static const bool value = true;
  using type = int;
};
int main() {
  af<tt>(1);
  ag(tt());
  ah(X(), (X *)0);
}
