template <class T> struct S {
  static constexpr T sq(T x) { return x * x; }
  constexpr S(T v) : v(v) {}
  T v;
  constexpr T get() const { return v + helper(); }
  constexpr T helper() const { return 1; }
};
template <class T> constexpr T later(T);
template <class T> constexpr T user(T t) { return later(t); }
template <class T> constexpr T later(T t) { return t + 1; }
int a[S<int>::sq(3)];
static_assert(sizeof a == 36);
static_assert(S<long>(4).get() == 5);
static_assert(user(3) == 4);
constexpr S<char> c('a');
int main() { return c.get() == 'b' ? 0 : 1; }
