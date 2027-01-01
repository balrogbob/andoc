// `packed` and #pragma pack with `aligned` on members and bit-fields, and with
// anonymous members. The numbers are those of GCC and, except for s11, Clang.
#include "test.h"

#define P __attribute__((packed))
#define A(n) __attribute__((aligned(n)))
#ifdef _WIN32   // bit-fields: see tests/win/bitfield_check.sh
#define G __attribute__((gcc_struct))
#else
#define G
#endif

struct P s1 { char c; int i A(8); };
struct s2 { char c; int i P A(2); char d; };
struct P s3 { char c; struct { int i; }; char d; };
struct P s4 { char c; union { int i; char b; }; };
struct G s5 { int a : 3; int i : 3 A(16); };
struct G s6 { char c; unsigned : 0 A(16); char i; };
struct P G s7 { char c; int i : 9 A(4); };
union P G s8 { char c; int i : 9 A(4); };
#pragma pack(push, 2)
struct s9 { char c; int i A(8); };
struct P G s10 { char c; int i : 9; };
struct G s11 { char c; int i : 9 A(8); };
#pragma pack(pop)

// The size, the alignment, and the first byte that a store to i changes.
#define CHECK(s, size, align, at)                 \
  do {                                            \
    s x;                                          \
    unsigned char b[sizeof x];                    \
    memset(&x, 0, sizeof x);                      \
    x.i = 1;                                      \
    memcpy(b, &x, sizeof x);                      \
    int n = 0;                                    \
    while (n < (int)sizeof x && !b[n])            \
      n++;                                        \
    ASSERT(size, sizeof(s));                      \
    ASSERT(align, _Alignof(s));                   \
    ASSERT(at, n);                                \
    ASSERT(1, x.i);                               \
  } while (0)

int main(void) {
  CHECK(struct s1, 16, 8, 8);
  CHECK(struct s2, 8, 2, 2);
  CHECK(struct s3, 6, 1, 1);
  CHECK(struct s4, 5, 1, 1);
  CHECK(struct s5, 32, 16, 16);
#ifdef __aarch64__   // an unnamed bit-field counts for the alignment
  CHECK(struct s6, 32, 16, 16);
#else
  CHECK(struct s6, 17, 1, 16);
#endif
  CHECK(struct s7, 8, 4, 4);
  CHECK(union s8, 4, 4, 0);
  CHECK(struct s9, 6, 2, 2);
  CHECK(struct s10, 4, 2, 1);
  CHECK(struct s11, 4, 2, 2);
  printf("OK\n");
  return 0;
}
