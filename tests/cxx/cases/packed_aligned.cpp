// packed, #pragma pack and aligned: members, bit-fields, vptrs and bases.
#include <cstdio>
#include <cstring>
#define P __attribute__((packed))
#define A(n) __attribute__((aligned(n)))
struct P s1 { char c; int i A(8); };
struct s2 { char c; int i P A(2); char d; };
struct P s3 { char c; struct { int i; }; char d; };
struct P s4 { char c; union { int i; char b; }; };
struct s5 { int a : 3; int i : 3 A(16); };
struct A(16) s6 { char c; unsigned : 0 A(16); char i; };   // (the alignment: on aarch64 the field gives it)
struct P s7 { char c; int i : 9 A(4); };
union P s8 { char c; int i : 9 A(4); };
#pragma pack(push, 2)
struct s9 { char c; int i A(8); };
struct P s10 { char c; int i : 9; };
struct s11 { char c; int i : 9 A(8); };
#pragma pack(pop)
struct P v1 { virtual int f() { return i; } char c; int i : 9; };
struct B { virtual int f() { return 1; } char c; };
struct P v2 : B { char d; int i; int f() { return i; } };
struct P v3 : virtual v1 { char d; int i; int f() { return i; } };
#pragma pack(push, 2)
struct v4 { virtual int f() { return i; } char c; int i; };
struct v5 : B { char d; int i; int f() { return i; } };
struct v6 : virtual B { char d; int i; int f() { return i; } };
#pragma pack(pop)
struct w { int a : 3 P, i : 5 A(8); };   // attributes after the width
struct A(8) e1 {};
union A(4) e2 {};
struct e3 : e1 {};
template <class T> struct P t { char c; T i A(4); virtual ~t() {} };
template <class T> void show(const char *name) {
  alignas(16) unsigned char a[sizeof(T)] = {};   // zeros, no object: no padding of unknown value
  T &x = *(T *)a;
  x.i = 1;
  unsigned char b[sizeof(T)];
  memcpy(b, a, sizeof b);
  int n = 0;
  while (n < (int)sizeof b && !b[n])
    n++;
  printf("%s: %d %d %d %d\n", name, (int)sizeof(T), (int)alignof(T), n, (int)x.i);
}
template <class T> void call(T *p) {
  p[1].i = 7;
  printf("%d\n", p[1].f());
}
#define S(x) show<x>(#x)
int main() {
  S(s1); S(s2); S(s3); S(s4); S(s5); S(s6); S(s7); S(s8); S(s9); S(s10); S(s11);
  S(v1); S(v2); S(v3); S(v4); S(v5); S(v6); S(w); S(t<int>); S(t<double>);
  call(new v1[2]); call(new v2[2]); call(new v3[2]); call(new v4[2]); call(new v5[2]); call(new v6[2]);
  printf("%d %d %d\n", (int)sizeof(e1), (int)sizeof(e2), (int)sizeof(e3));
}
