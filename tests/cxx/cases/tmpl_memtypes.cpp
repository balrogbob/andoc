template <class T> struct L {
  using size_type = int;
  using value_type = T;
};
template <class T> struct al {
  using value_type = T;
};
template <class K, class A = al<K>> struct um {
  using key = K;
  using size_type = unsigned;
  using value_type = L<K>;
  explicit um(size_type n, const A &a = A()) {}
  um(value_type l, int) {}
  template <class I> um(I a, I b, size_type n = 0) {}
  um(const key *k) {}
};
template <class K, class A> struct um2 {
  typedef um<K, A> base;
  typedef typename base::size_type size_type;
  um2(size_type, A, K) {}
};
int main() {
  um<int> a(3);
  um b(L<char>(), 1);
  int k;
  um c(&k);
  static_assert(__is_same(decltype(b), um<char>) && __is_same(decltype(c), um<int>));
  um2 d(1, al<int>(), 2);
}
