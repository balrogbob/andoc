// Members with trailing requires-clauses that are defined outside.
// flags: -std=c++20
template <int N> struct S {
  int v = N;
  int g(int)
    requires(N == 2);
  int g(int)
    requires(N == 4);
  void h(int)
    requires(N > 2);
};
template <int N>
int S<N>::g(int a)
  requires(N == 2)
{
  return a + 2;
}
template <int N>
int S<N>::g(int a)
  requires(N == 4)
{
  return a + 4;
}
template <int N>
void S<N>::h(int a)
  requires(N > 2)
{
  v = a;
}
int main() {
  S<2> a;
  S<4> b;
  b.h(9);
  return a.g(1) + b.g(1) + b.v - 17;
}
