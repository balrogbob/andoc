template <class T> T &&dv() noexcept;
template <bool B, class T = void> struct enable_if {};
template <class T> struct enable_if<true, T> {
  using type = T;
};
struct Del {
  Del(Del &&) = delete;
};
template <class T>
typename enable_if<__is_constructible(T, T) && __is_assignable(T &, T)>::type
swap(T &, T &) noexcept(__is_nothrow_constructible(T, T));
template <class T, unsigned long N>
void swap(T (&)[N], T (&)[N]) noexcept(noexcept(swap(dv<T &>(), dv<T &>())));
template <class T, class = void> struct sw {
  static constexpr bool ok = false, nt = false;
};
template <class T> struct sw<T, decltype((void)swap(dv<T &>(), dv<T &>()))> {
  static constexpr bool ok = true, nt = noexcept(swap(dv<T &>(), dv<T &>()));
};
static_assert(sw<int[3]>::nt);
static_assert(sw<int>::nt);
static_assert(!sw<Del>::ok);
int main() {}
