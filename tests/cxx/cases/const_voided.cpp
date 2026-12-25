// A constant whose value is not used, or is cast, stays defined where its
// address is taken.
#include <cstdio>
constexpr unsigned long K = 1;
constexpr int V = 3, U = 4;
unsigned long n;
void f() { while (false && ((void)(n), (void)(K), 0)) ; }
int get(const int *p) { return *p; }
long g() { long r = get(&V); return r * (long)V; }
long h() { const int &c = U; return (long)U + (char)U + (float)U + c; }
int main() {
  f();
  printf("%ld %ld\n", g(), h());
}
