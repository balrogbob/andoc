// Functions declared in blocks of functions that are parsed later, and names of
// private types in the declaration of a friend.
#include <cstdio>
extern "C" {
struct Ar { int k; };
static inline int in(struct Ar *a, int size) {
  if (size > 3) {
    int slow(struct Ar * a, int size);
    return slow(a, size);
  }
  return 1;
}
}
extern "C" int slow(struct Ar *a, int size) { return a->k * size; }
class P { enum H { a, b }; friend bool operator<(H, H); friend int main(); };
bool operator<(P::H h1, P::H h2);
bool operator<(P::H h1, P::H h2) { return (int)h1 > (int)h2; }
int main() { Ar a{3}; printf("%d %d %d\n", in(&a, 5), in(&a, 1), P::a < P::b); }
extern "C" int again(struct Ar *a) { int slow(struct Ar *a, int size); return slow(a, 2) + in(a, 4); }
