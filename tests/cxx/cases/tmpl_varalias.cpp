#include <stdio.h>
template <class T> constexpr T pi = T(3.14159265358979L);
template <class T> constexpr bool is_ptr = false;
template <class T> constexpr bool is_ptr<T *> = true;
template <class T> struct V {
  T a[2];
};
template <class T> using VP = V<T *>;
template <class T> using Ptr = T *;
template <class T, int N> using Arr = T[N];
template <class T> int which(Ptr<T>) { return sizeof(T); }
template <class T> T cnt = 0;
template <> int cnt<int> = 5;
int main() {
  printf("%f %d %d %d\n", pi<double>, pi<int>, is_ptr<int>, is_ptr<int *>);
  VP<int> v;
  printf("%zu %d\n", sizeof v, which((short *)0));
  Arr<int, 3> a;
  printf("%zu\n", sizeof a);
  cnt<char> ++;
  cnt<int> ++;
  printf("%d %d\n", cnt<char>, cnt<int>);
}
