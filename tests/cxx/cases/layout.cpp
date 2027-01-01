// windows: skip long double is a double
// Sizes and offsets of classes.
#include <stdio.h>
#include <stddef.h>
struct E {}; struct E2 {}; struct E3 : E {};
struct A { int a; char b; };
struct NP { NP() {} int a; char b; };
struct D1 : A { char c; };
struct D2 : NP { char c; };
struct D3 : D2 { char d; short s; };
struct EE : E { int i; };
struct EF : E { E e; int i; };
struct EG : E, E2 { char c; };
struct EH : E, E3 { char c; };
struct EM { E e; E2 f; char c; };
struct NU { [[no_unique_address]] E e; int i; };
struct NU2 { [[no_unique_address]] E a; [[no_unique_address]] E b; char c; };
struct NU3 { [[no_unique_address]] NP p; char q; };
struct Vp { virtual void f() {} };
struct Vp1 : Vp { char c; };
struct Vp2 : Vp1 { char d; virtual void g() {} };
struct Late : A { virtual void f() {} long l; };
struct Two : Vp1, Late { char z; };
struct VB : virtual A { int v; };
struct VB2 : virtual A { char w; };
struct Dia : VB, VB2 { char x; };
struct VE : virtual E { int i; };
struct VVp : virtual Vp { char y; };
struct VVp2 : virtual Vp { char y2; };
struct DV : VVp, VVp2 { char z; };
struct DV2 : VVp2, virtual VVp { long z; };
struct NEV : virtual Vp {};
struct Deep : DV, NEV { short s; };
struct alignas(32) Al { char c; };
struct Al2 { char c; alignas(16) int i; char d; };
struct AlB : Al { char e; };
struct Bf { int a : 3; int b : 30; char c; int d : 4; long long e : 40; };
struct Bf2 : Bf { char f; };
struct Bf3 { bool a : 1; unsigned char b : 7; short c : 9; char d; };
struct __attribute__((packed)) Pk { char c; int i; double d; };
#pragma pack(push, 2)
struct Pk2 { char c; int i; double d; };
#pragma pack(pop)
union Un { char c[5]; int i; E e; };
struct AnU { char c; union { int i; double d; }; char e; };
struct Emp : E { }; struct Emp2 : Emp, E2 { E x; };
struct Ld { char c; long double l; };
struct Ref { int &r; char c; };
struct Mp { int A::*p; void (A::*f)(); char c; };
enum class S : char { a }; struct En { S s; S t; short q; };
struct ArrT { NP n[2]; char c; }; struct ArrD : ArrT { char d; };
#define SZ(T) printf(#T " %zu %zu\n", sizeof(T), alignof(T))
struct Acc : D2 { private: int p; public: int q; protected: char r; public: static size_t o() { return offsetof(Acc, r); } };
int main() {
  SZ(E); SZ(E3); SZ(A); SZ(NP); SZ(D1); SZ(D2); SZ(D3); SZ(EE); SZ(EF); SZ(EG); SZ(EH); SZ(EM); SZ(NU); SZ(NU2); SZ(NU3);
  SZ(Vp); SZ(Vp1); SZ(Vp2); SZ(Late); SZ(Two); SZ(VB); SZ(VB2); SZ(Dia); SZ(VE); SZ(VVp); SZ(DV); SZ(DV2); SZ(NEV); SZ(Deep);
  SZ(Al); SZ(Al2); SZ(AlB); SZ(Bf); SZ(Bf2); SZ(Bf3); SZ(Pk); SZ(Pk2); SZ(Un); SZ(AnU); SZ(Emp); SZ(Emp2); SZ(Ld); SZ(Ref); SZ(Mp); SZ(En); SZ(ArrT); SZ(ArrD); SZ(Acc);
  printf("%zu %zu %zu %zu\n", offsetof(D1, c), offsetof(D2, c), offsetof(D3, d), offsetof(D3, s));
  printf("%zu %zu %zu %zu\n", offsetof(EF, e), offsetof(EF, i), offsetof(EH, c), offsetof(NU, i));
  printf("%zu %zu %zu\n", offsetof(Pk, d), offsetof(Pk2, d), offsetof(AnU, d));
  printf("%zu %zu %zu\n", offsetof(Bf, c), offsetof(Bf3, d), Acc::o());
  Dia d; DV v; DV2 w; Deep p; Two t; EH h;
#define OFF(o, B) printf(#o " " #B " %d\n", (int)((char *)static_cast<B *>(&o) - (char *)&o))
  OFF(d, A); OFF(d, VB2); OFF(v, Vp); OFF(v, VVp2); OFF(w, VVp); OFF(w, Vp); OFF(p, Vp); OFF(p, NEV); OFF(t, Late); OFF(t, A); OFF(h, E3);
  printf("%d %d\n", (int)((char *)&d.x - (char *)&d), (int)((char *)&p.s - (char *)&p));
}
