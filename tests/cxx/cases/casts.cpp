// The casts.
// native: skip puts a pointer into a long
#include <stdio.h>
struct A { int a = 1; };
struct B { int b = 2; };
struct C : A, B { int c = 3; };
struct V : virtual A {};
enum E { e0, e1, e2 };
enum class S : short { s0, s1 = 5 };
struct Conv { explicit operator int() const { return 8; } explicit operator bool() const { return true; } operator double() const { return 2.5; } };
int f(int x) { return x + 1; }
int main() {
  C c;
  B *b = &c;
  C *back = static_cast<C *>(b);
  C &rback = static_cast<C &>(*b);
  printf("%d %d %d\n", back == &c, rback.c, (char *)b - (char *)&c == sizeof(A));
  B *nb = nullptr;
  C *nc = static_cast<C *>(nb);
  C *np = nullptr;
  B *upn = np;
  printf("%d %d\n", nc == nullptr, upn == nullptr);
  printf("%d %d %d\n", static_cast<int>(3.9), static_cast<int>(S::s1), static_cast<int>(static_cast<E>(2)) );
  void *v = &c;
  printf("%d\n", static_cast<C *>(v)->c);
  const int ci = 5;
  int i = 6;
  const int &cr = i;
  const_cast<int &>(cr) = 7;
  printf("%d %d\n", i, *const_cast<int *>(&ci) >= 0);
  long l = reinterpret_cast<long>(&i);
  printf("%d\n", *reinterpret_cast<int *>(l));
  float fl = 1.0f;
  printf("%x\n", reinterpret_cast<unsigned &>(fl));
  int (*pf)(int) = f;
  void (*gen)() = reinterpret_cast<void (*)()>(pf);
  printf("%d\n", reinterpret_cast<int (*)(int)>(gen)(1));
  Conv k;
  printf("%d %d %g %d\n", static_cast<int>(k), k ? 1 : 0, (double)k, (int)k);
  printf("%d %d\n", int(3.7) + int{4}, unsigned(-1) > 0u);
  typedef unsigned char uc;
  printf("%d %d\n", uc(300), (uc)-1);
  int &&r = static_cast<int &&>(i);
  r = 9;
  printf("%d\n", i);
  printf("%d %d\n", (bool)nb, (bool)b);
  char ch = static_cast<char>(65);
  printf("%c %d\n", ch, (int)sizeof('a'));
  (void)i;
  static_cast<void>(f(1));
  V vv;
  A &va = vv;
  printf("%d\n", va.a);
  const C cc;
  printf("%d %d\n", static_cast<const B &>(cc).b, ((B &)cc).b);
  unsigned long long big = static_cast<unsigned long long>(-1);
  printf("%llu\n", big);
  auto lam = !b;
  printf("%d\n", lam);
  int arr[4] = {1, 2, 3, 4};
  int (&ra)[4] = arr;
  int (*pa)[4] = &arr;
  printf("%d %d %zu\n", ra[2], (*pa)[3], sizeof(ra));
}
