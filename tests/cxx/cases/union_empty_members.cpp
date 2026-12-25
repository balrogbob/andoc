// Members of a union are all at offset 0, also with subobjects of one empty
// class. The union itself keeps such a class away from others.
#include <cstddef>
#include <cstdio>
struct E {};
struct A : E { long x; };
struct B : E { E e; int y; };
template<class T> union U { ~U(); T t; A a; B b; E e; [[no_unique_address]] E f; };
struct W : E { union { A a; B b; E e; } u; int z; };
struct X { E e; U<int> u; E g; };
int main() {
  using V = U<A>;
  printf("%d %d %d %d %d\n", (int)offsetof(V, t), (int)offsetof(V, a), (int)offsetof(V, b), (int)offsetof(V, e), (int)offsetof(V, f));
  printf("%d %d %d %d\n", (int)sizeof(V), (int)alignof(V), (int)sizeof(W), (int)sizeof(X));
  printf("%d %d %d\n", (int)offsetof(W, u), (int)offsetof(W, z), (int)offsetof(X, g));
}
