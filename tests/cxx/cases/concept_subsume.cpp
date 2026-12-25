// flags: -std=c++20
#include <cstdio>
#include <type_traits>
template <class T>
concept A = sizeof(T) > 1;
template <class T>
concept B = A<T> && sizeof(T) > 2;
template <class T>
concept C = A<T> || sizeof(T) == 1;
template <class T>
concept D = B<T> && C<T>;
template <A T> int f(T) { return 1; }
template <B T> int f(T) { return 2; }
template <C T> int f(T) { return 3; }
template <class T>
int g(T)
  requires C<T>
{
  return 1;
}
template <class T>
int g(T)
  requires D<T>
{
  return 2;
}
template <class T, class U>
int h(T, U)
  requires A<T>
{
  return 1;
}
template <class T, class U>
int h(T, U)
  requires A<T> && B<U>
{
  return 2;
}
template <class T>
int j(T)
  requires(A<T> && B<T>) || (sizeof(T) == 100)
{
  return 1;
}
template <class T>
int j(T)
  requires B<T>
{
  return 2;
}
int main() {
  printf("%d %d %d %d %d\n", f('a'), f((short)1), f(1), g(1), g('a'));
  printf("%d %d %d\n", h(1, 'a'), h(1, 2), j(3));
}
