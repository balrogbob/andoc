template <bool B, class T = void> struct ei {};
template <class T> struct ei<true, T> {
  using type = T;
};
template <bool B, class T = void> using eit = typename ei<B, T>::type;
template <class... B> struct an {
  static const bool value = (B::value && ...);
};
template <class... C> using req = eit<an<C...>::value>;
template <class T> struct mv {
  static const bool value = true;
};
template <class T> struct as {
  static const bool value = sizeof(T) > 1;
};
template <class T> req<mv<T>, as<T>> sw(T &, T &);
template <class T> typename ei<an<mv<T>, as<T>>::value>::type sw(T &a, T &b) {
  T t = a;
  a = b;
  b = t;
}
template <class T> eit<!as<T>::value> sw(T &, T &) {}
int main() {
  int a = 1, b = 2;
  sw(a, b);
  char c = 0, d = 1;
  sw(c, d);
  return a * 10 + b + c - 21;
}
