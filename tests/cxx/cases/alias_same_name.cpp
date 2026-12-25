// A member alias template with the name of the template that it stands for.
template<class V, class... T> struct Dec { static const int v = sizeof...(T); };
template<class H> struct M {
  template<class... T> using Dec = Dec<void, H, T...>;
  template<class T> using Two = Dec<T, T>;
  static const int n = Two<int>::v;
};
static_assert(M<int>::Dec<int>::v == 2 );
static_assert(M<int>::n == 3);
int main() { return 0; }
