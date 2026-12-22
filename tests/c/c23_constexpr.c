/* C23 constexpr objects (6.7.1, 6.7.2): file and block scope, combined with
 * static and auto; values usable as integer constant expressions (array sizes,
 * case labels, bit-field widths, _Static_assert, enumerators, other constexpr
 * initializers); scalar floating, pointer (null) and struct/array members. */
#include "test.h"

/* File scope: internal linkage, usable in constant expressions. */
constexpr int G = 7;
constexpr unsigned char UC = 200;
constexpr signed char SC = -100;
constexpr unsigned long long ULL = 0xFFFFFFFFFFFFFFFFull;
constexpr long long LL_MIN = -9223372036854775807LL - 1;
constexpr _Bool FLAG = 1;
constexpr double DD = 2.5;
constexpr float FF = 0.5f;
constexpr double DD_FROM_F = 0.25f; /* exact widening */
constexpr double INF = 1.0 / 0.0;
constexpr int *NUL = 0;
constexpr const char *NAME = 0;   /* null pointer to const char */
constexpr int DERIVED = G * 3 + UC;   /* from other constexpr objects */
constexpr int MAXSIZE = 4;

enum { E_G = G, E_DOUBLE = G * 2, E_UC = UC };
enum color { RED = 1, GREEN = RED + 1, BLUE = (int)(G - 2) };

static int table_by_g[G];
static char text[MAXSIZE + 1];

struct point { int x; int y; };
constexpr struct point ORIGIN = {3, -4};
constexpr int ARR_CONST[3] = {1, 2, 3};
constexpr char WORD[] = "ok";

/* Bit-field width taken from a constexpr object. */
struct flags { unsigned a : G; unsigned b : 1; };

_Static_assert(G == 7, "G");
_Static_assert(UC == 200, "UC");
_Static_assert(DERIVED == 221, "DERIVED");
_Static_assert(E_DOUBLE == 14, "enum from constexpr");
_Static_assert(sizeof(struct flags) == sizeof(unsigned), "bit-field width");

static int classify(int v) {
    switch (v) {
    case G: return 1;
    case G + 1: return 2;
    case E_DOUBLE: return 3;
    case UC - 1: return 4;
    case MAXSIZE: return 5;
    default: return 0;
    }
}

static void t_file_scope(void) {
    ASSERT(7, G);
    ASSERT(200, UC);
    ASSERT(-100, SC);
    ASSERT_U(0xFFFFFFFFFFFFFFFFull, ULL);
    ASSERT_U(0x8000000000000000ull, (unsigned long long)LL_MIN);
    ASSERT(1, FLAG);
    ASSERT(221, DERIVED);
    ASSERT(7, E_G);
    ASSERT(14, E_DOUBLE);
    ASSERT(200, E_UC);
    ASSERT(1, RED);
    ASSERT(2, GREEN);
    ASSERT(5, BLUE);
    ASSERT(sizeof(table_by_g) / sizeof(int), G);
    ASSERT(sizeof(text), MAXSIZE + 1);
    ASSERT(sizeof(struct flags), sizeof(unsigned));
}

static void t_scalars_runtime(void) {
    /* Floating constexpr objects read like any other value. */
    ASSERT_DBL(2.5, DD);
    ASSERT_DBL(0.5, FF);
    ASSERT_DBL(0.25, DD_FROM_F);
    ASSERT_TRUE(INF > 1e300);
    ASSERT_TRUE(NUL == 0);
    ASSERT_TRUE(NAME == 0);
    ASSERT(2, (int)DD);
    ASSERT(1, (int)(FF * 2));
    /* Integer values are constants: usable in floating arithmetic too. */
    ASSERT_DBL(9.5, DD + 7);
}

static void t_struct_and_array(void) {
    ASSERT(3, ORIGIN.x);
    ASSERT(-4, ORIGIN.y);
    ASSERT(2, ARR_CONST[1]);
    ASSERT(3, sizeof(ARR_CONST) / sizeof(ARR_CONST[0]));
    ASSERT('o', WORD[0]);
    ASSERT('k', WORD[1]);
    ASSERT(0, WORD[2]);
    /* Taking the address of constexpr objects still works. */
    const struct point *p = &ORIGIN;
    ASSERT(-4, p->y);
    const int *q = ARR_CONST;
    ASSERT(3, q[2]);
}

static void t_block_scope(void) {
    constexpr int L = 3;
    constexpr auto A = 11;
    static constexpr long S = -4;
    constexpr unsigned U = 0xFFFFFFFFu;
    constexpr double BD = 1.25;
    constexpr int DEP = L * 2 + G;     /* block constexpr from file constexpr */
    int tab[L];
    ASSERT(3, sizeof(tab) / sizeof(int));
    ASSERT(3, L);
    ASSERT(11, A);
    ASSERT(-4, S);
    ASSERT_U(0xFFFFFFFFu, U);
    ASSERT_DBL(1.25, BD);
    ASSERT(13, DEP);
    /* Block constexpr usable as a case label and as an array size. */
    ASSERT(5, classify(MAXSIZE));
    char buf[A - 6];
    ASSERT(5, sizeof(buf));
    ASSERT(2, classify(G + 1));
    ASSERT(4, classify(UC - 1));
    ASSERT(0, classify(0));
    /* A constexpr initializer that is itself a constant of an inner block. */
    {
        constexpr int INNER = L + 1;
        ASSERT(4, INNER);
        int arr2[INNER];
        ASSERT(4, sizeof(arr2) / sizeof(int));
    }
    /* Static constexpr keeps its value across calls. */
    ASSERT(-4, S);
}

static int counter_from_constexpr(void) {
    static constexpr int BASE = 40;
    static int calls;
    calls++;
    return BASE + calls;
}

static void t_static_and_repeat(void) {
    ASSERT(41, counter_from_constexpr());
    ASSERT(42, counter_from_constexpr());
    ASSERT(6, sizeof(char[G * 2 - 8]));
}

static void t_bitfield_width(void) {
    struct flags f;
    f.a = 127;
    f.b = 1;
    ASSERT(127, f.a);
    ASSERT(1, f.b);
    ASSERT(sizeof(f), sizeof(unsigned));
}

int main(void) {
    t_file_scope();
    t_scalars_runtime();
    t_struct_and_array();
    t_block_scope();
    t_static_and_repeat();
    t_bitfield_width();
    printf("OK\n");
    return 0;
}
