template <unsigned long I, class T, bool B = false> struct leaf {
  T t;
};
template <unsigned long I, class T> struct leaf<I, T &, false> {
  T &t;
};
template <class S, class... T> struct impl;
template <unsigned long... I> struct seq {};
template <unsigned long... I, class... T> struct impl<seq<I...>, T...> : leaf<I, T>... {};
template <class... T> struct tup : impl<seq<0, 1>, T...> {};
template <unsigned long I, class T> constexpr leaf<I, T> &at(leaf<I, T> &l) { return l; }
template <unsigned long I, class T> constexpr const leaf<I, T> &at(const leaf<I, T> &l) { return l; }
template <unsigned long I, class... T> auto get(tup<T...> &t) { return at<I>(t).t; }
int main() {
  int a = 1, b = 2;
  tup<int &, int &> t{a, b};
  const tup<int, int> u{3, 4};
  return get<0>(t) - 1 + get<1>(t) - 2 + at<1>(u).t - 4;
}
