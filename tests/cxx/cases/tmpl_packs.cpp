#include <stdio.h>
void print() { puts("."); }
template <class T, class... R> void print(T a, R... r) {
  printf("%d ", (int)a);
  print(r...);
}
template <class... T> struct Count {
  static const int n = sizeof...(T);
};
template <class... T> int sum(T... t) { return (t + ... + 0); }
template <class... T> int all(T... t) { return (t && ...); }
template <int... I> struct Seq {};
template <int... I> void seq(Seq<I...>) {
  int a[] = {I...};
  for (int x : a)
    printf("%d ", x);
  puts("");
}
template <class... T> void sizes() {
  int a[] = {(int)sizeof(T)...};
  for (int x : a)
    printf("%d ", x);
  puts("");
}
int main() {
  print(1, 2.5, 'a');
  printf("%d %d %d %d\n", Count<>::n, Count<int, char>::n, sum(1, 2, 3), all(1, 0));
  seq(Seq<3, 1, 2>());
  sizes<char, int, double>();
}
