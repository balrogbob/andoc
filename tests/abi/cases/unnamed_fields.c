// Alignment that unnamed bit-fields give a structure: none in the x86-64 psABI,
// that of their type under AAPCS64 10.1.8.2 (a zero-width one even if packed).
#include "../common.h"
struct a { char x; int : 0; char y; };
struct b { char x; int : 5; char y; };
struct c { char x; long : 0; };
union d { char x; int : 0; };
union e { char x; int : 3; };
struct __attribute__((packed)) f { char x; int : 0; char y; };
struct __attribute__((packed)) g { char x; int : 5; char y; };
#pragma pack(2)
struct h { char x; int : 0; char y; };
struct i { char x; int : 5; char y; };
#pragma pack()
struct k { char x; int : 0 __attribute__((aligned(16))); char y; };
#ifndef ABI_CALLEE
int half(void);
int main(void) { return half(); }
#define half other
#endif
#define P(t) printf(#t " %d %d\n", (int)sizeof(t), (int)_Alignof(t));
int half(void) {
  P(struct a) P(struct b) P(struct c) P(union d) P(union e) P(struct f)
  P(struct g) P(struct h) P(struct i) P(struct k)
  return 0;
}
