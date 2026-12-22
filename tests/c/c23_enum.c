/* Enumerations with a fixed underlying type, wide enumerations, repeated
 * declarations of tags, and types with the same tag in other scopes. */
#include "test.h"

enum small : unsigned char { SA, SB = 255 };
enum neg : signed char { NA = -128, NB };
enum wide : unsigned long long { WA = 1ull << 63, WB };
enum flag : bool { OFF, ON };
enum fwd : short;
struct holder { enum fwd f; enum small s; };
enum fwd : short { FA = -5, FB = FA + 2 };
enum big { BIG = 1ll << 40, LOW = 1 };
enum plain { PA, PB = 3 };
enum plain { PB = 3, PA = 0 };

static_assert(sizeof(enum small) == 1 && sizeof(enum wide) == 8 && sizeof(enum flag) == sizeof(bool));
static_assert(sizeof(struct holder) == 4 && sizeof(enum big) == 8);
static_assert(_Generic(SB, enum small: 1) && _Generic(SB + 0, int: 1) && _Generic(WA + 0, unsigned long long: 1));
static_assert(_Generic(PA, int: 1) && WB > WA && (enum small)256 == 0 && (enum flag)2 == ON);
static_assert(BIG > 0x7fffffff && LOW == 1);

struct bits { enum plain p : 2; enum neg n : 3; enum flag f : 1; };

struct tag { int a; struct { short b; }; struct tag *next; };
struct tag { int a; struct { short b; }; struct tag *next; };
union un { int i; float f; };
typedef struct tag tag_t;
typedef struct tag { int a; struct { short b; }; struct tag *next; } tag_t;

#define PAIR(T) struct pair_##T { T a, b; }
static PAIR(int) make(int a, int b) { return (PAIR(int)){a, b}; }

static int through(struct tag *t) {
  struct tag { int a; struct { short b; }; struct tag *next; } copy;   /* compatible */
  copy = *t;
  return copy.a + copy.b;
}

static enum small wrap(enum small s) { return s + 1; }

int main(void) {
  struct holder h = {FB, SB};
  ASSERT_TRUE(h.f == -3 && h.s == 255);
  h.s++;
  ASSERT_TRUE(h.s == 0 && wrap(SB) == SA);
  enum neg n = NA;
  n--;
  ASSERT_TRUE(n == 127);
  enum wide w = WB;
  ASSERT_TRUE(w - 1 == WA && w > 5);
  enum big b = BIG;
  ASSERT_TRUE(b / 2 == 1ll << 39);
  enum flag f = 7;
  ASSERT_TRUE(f == ON);
  struct bits z = {PB, -4, ON};
  ASSERT_TRUE(z.p == PB && z.n == -4 && z.f == ON);
  PAIR(int) p = make(3, 4);
  ASSERT_TRUE(p.a * p.b == 12);
  struct tag t = {.a = 5, .b = 6};
  ASSERT_TRUE(through(&t) == 11);
  static_assert(_Generic((struct tag *)0, struct tag { int a; struct { short b; }; struct tag *next; } *: 1));
  { static_assert(_Generic(&p, struct pair_int { long a, b; } *: 0, default: 1)); }
  printf("OK\n");
  return 0;
}
