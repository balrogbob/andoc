#include <cstdio>
#include <initializer_list>
int main() {
  auto x = {1, 2, 3};
  for (int i : x)
    printf("%d", i);
  for (auto d : {1.5, 2.5})
    printf(" %g", d);
  auto l = [y = {4, 5}] {
    int s = 0;
    for (int i : y)
      s += i;
    return s;
  };
  printf(" %d\n", l());
}
