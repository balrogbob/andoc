/* Initializers: local and global, designated, nested with brace elision,
 * GNU ranges and old-style designators, strings, compound literals, global
 * pointers into globals, arrays, strings and functions, const tables. */
#include "test.h"

struct Point { int x, y; };
struct Rect { struct Point min, max; };
struct Mixed { char c; short s; long l; const char *name; };
struct Bits { unsigned a : 3; unsigned b : 5; int c : 8; };
union Un { int i; char c; };

static int gint = 10;
static int garr[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
static int gsparse[10] = { [2] = 5, [7] = 9, 1 };
static int granges[12] = { [1 ... 5] = 3, [6 ... 8] = 4, 99 };
static struct Point gpt = { .y = 7, .x = 6 };
static struct Rect grect = { { 1, 2 }, { .x = 3 } };
static struct Mixed gmix = { 'm', -2, 123456789L, "mixed" };
static struct Bits gbits = { 5, 17, -100 };
static union Un gun = { 65 };
static int gbrace[2][3] = { 1, 2, 3, 4 };
static char gstr[] = "hello";
static char gstr_exact[3] = "abc";
static const char *gptrs[] = { "one", "two", "three" };
static int *gp = &garr[3];
static int *gp_end = garr + 8;
static char *gcp = gstr + 1;
static const char *gsp = "pointer";
static int (*gfn)(int) = 0;
static int inc_it(int x) { return x + 1; }
static int (*gfn2)(int) = inc_it;
static struct Point *gpp = &gpt;
static struct Point *gpts = &grect.max;
static void *gvoid = (char *)&gint + 0;
static long gaddr = (long)&garr[1];
static int *gtable[] = { &gint, &garr[7], 0, garr };
static int gstatic_cl_x = 3;
static int *gcl = (int[]){ 5, 6, 7 };
static struct Point *gcl_pt = &(struct Point){ 8, 9 };
static const int ctable[5] = { 10, 20, 30, 40, 50 };
static const struct Point ctpts[] = { { 1, 2 }, { 3, 4 }, [3] = { 7, 8 } };
static double gdbl[] = { 1.5, -0.25, 2 };
static float gflt = 0.5f;
static long gconst_expr = (3 + 4) * 2 - 1;
static char gch = 'A' + 2;
static unsigned char guc[4] = { 255, 0x80, 'z' };
static int gsizes[] = { sizeof(struct Mixed), sizeof garr / sizeof garr[0] };
static int gbig_index[] = { [4] = 1 };

static int local_array_init(void) {
    int a[5] = { 1, 2 };
    int b[3] = { 0 };
    int c[] = { 4, 5, 6, 7 };
    return a[0] + a[1] + a[4] + b[2] + c[3] + sizeof(c) / sizeof(c[0]) * 100;
}

static void t_global_scalars(void) {
    ASSERT(10, gint);
    ASSERT(5, garr[4]);
    ASSERT(8, garr[7]);
    ASSERT(5, gsparse[2]);
    ASSERT(0, gsparse[3]);
    ASSERT(9, gsparse[7]);
    ASSERT(1, gsparse[8]);
    ASSERT(3, granges[1]);
    ASSERT(3, granges[5]);
    ASSERT(4, granges[6]);
    ASSERT(4, granges[8]);
    ASSERT(99, granges[9]);
    ASSERT(0, granges[10]);
    ASSERT(1, gbig_index[4]);
    ASSERT(0, gbig_index[3]);
    ASSERT(5, sizeof(gbig_index) / sizeof(int));
    ASSERT(0, gbig_index[0]);
}

static void t_global_aggregates(void) {
    ASSERT(6, gpt.x);
    ASSERT(7, gpt.y);
    ASSERT(1, grect.min.x);
    ASSERT(2, grect.min.y);
    ASSERT(3, grect.max.x);
    ASSERT(0, grect.max.y);
    ASSERT('m', gmix.c);
    ASSERT(-2, gmix.s);
    ASSERT(123456789L, gmix.l);
    ASSERT(0, strcmp(gmix.name, "mixed"));
    ASSERT(5, gbits.a);
    ASSERT(17, gbits.b);
    ASSERT(-100, gbits.c);
    ASSERT(65, gun.i);
    ASSERT(1, gbrace[0][0]);
    ASSERT(3, gbrace[0][2]);
    ASSERT(4, gbrace[1][0]);
    ASSERT(0, gbrace[1][2]);
}

static void t_global_strings(void) {
    ASSERT(6, sizeof gstr);
    ASSERT('e', gstr[1]);
    ASSERT(0, gstr[5]);
    ASSERT(3, sizeof gstr_exact);
    ASSERT('c', gstr_exact[2]);
    ASSERT(0, strcmp(gptrs[1], "two"));
    ASSERT(5, strlen(gptrs[2]));
    ASSERT(3, sizeof gptrs / sizeof gptrs[0]);
    ASSERT(3, sizeof(gdbl) / sizeof(gdbl[0]));
}

static void t_global_pointers(void) {
    ASSERT(4, *gp);
    ASSERT(1, gp_end - gp == 5);
    ASSERT('e', *gcp);
    ASSERT('p', gsp[0]);
    ASSERT(0, gfn);
    ASSERT(8, gfn2(7));
    ASSERT(6, gpp->x);
    ASSERT(3, gpts->x);
    ASSERT(10, *(int *)gvoid);
    ASSERT(garr[1], *(int *)gaddr);
    ASSERT(1, gtable[0] == &gint);
    ASSERT(8, *gtable[1]);
    ASSERT(0, gtable[2]);
    ASSERT(2, gtable[3][1]);
    ASSERT(5, gcl[0]);
    ASSERT(7, gcl[2]);
    ASSERT(9, gcl_pt->y);
    ASSERT(-1, gcl_pt->x - 9);
}

static void t_const_tables(void) {
    ASSERT(30, ctable[2]);
    ASSERT(50, ctable[sizeof ctable / sizeof ctable[0] - 1]);
    ASSERT(3, ctpts[1].x);
    ASSERT(7, ctpts[3].x);
    ASSERT(8, ctpts[3].y);
    ASSERT(4, sizeof ctpts / sizeof ctpts[0]);
    ASSERT_DBL(-0.25, gdbl[1]);
    ASSERT_DBL(2, gdbl[2]);
    ASSERT_DBL(0.5, gflt);
    ASSERT(13, gconst_expr);
    ASSERT('C', gch);
    ASSERT(255, guc[0]);
    ASSERT(0x80, guc[1]);
    ASSERT('z', guc[2]);
    ASSERT(0, guc[3]);
    ASSERT(24, gsizes[0]);
    ASSERT(8, gsizes[1]);
}

static void t_local_initializers(void) {
    ASSERT(410, local_array_init());
    struct Point p = { 4 };
    ASSERT(4, p.x);
    ASSERT(0, p.y);
    struct Point q = { .y = 2 };
    ASSERT(0, q.x);
    ASSERT(2, q.y);
    struct Rect r = { { 1, 2 }, { 3, 4 } };
    ASSERT(4, r.max.y);
    struct Rect r2 = { 1, 2, 3, 4 };
    ASSERT(3, r2.max.x);
    struct Point pts[3] = { [1] = { 5, 6 }, 7 };
    ASSERT(7, pts[2].x);
    ASSERT(0, pts[0].x);
    ASSERT(6, pts[1].y);
    int arr[6] = { [0 ... 2] = 1, [3 ... 5] = 2 };
    ASSERT(1, arr[2]);
    ASSERT(2, arr[3]);
    struct Point oldpt = { x: 8, y: 9 };
    ASSERT(9, oldpt.y);
    int nested[2][2][2] = { { { 1 } }, { { 2, 3 } } };
    ASSERT(1, nested[0][0][0]);
    ASSERT(0, nested[0][1][0]);
    ASSERT(3, nested[1][0][1]);
    ASSERT(0, nested[1][1][1]);
}

static void t_brace_elision(void) {
    struct Rect r[2] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    ASSERT(3, r[0].max.x);
    ASSERT(8, r[1].max.y);
    int m[2][2] = { 9, 8, 7, 6 };
    ASSERT(7, m[1][0]);
    char cs[2][4] = { "ab", "cde" };
    ASSERT('b', cs[0][1]);
    ASSERT(0, cs[0][2]);
    ASSERT('e', cs[1][2]);
    struct Mixed mx = { 'z' };
    ASSERT(0, mx.s);
    ASSERT(1, mx.name == 0);
}

static void t_strings_local(void) {
    char s1[] = "abc";
    char s2[5] = "xy";
    char s3[3] = "pqr";
    ASSERT(4, sizeof s1);
    ASSERT(0, s1[3]);
    ASSERT(0, s2[2]);
    ASSERT(0, s2[4]);
    ASSERT('r', s3[2]);
    ASSERT(0, strcmp(s1, "abc"));
    s1[0] = 'A';
    ASSERT('A', s1[0]);
    ASSERT(0, strcmp(s1, "Abc"));
    const char *p = "literal";
    ASSERT('t', p[2]);
    char bytes[] = { 'h', 'i', 0 };
    ASSERT(0, strcmp(bytes, "hi"));
}

static void t_compound_literals(void) {
    struct Point *p = &(struct Point){ 3, 4 };
    ASSERT(3, p->x);
    ASSERT(4, p->y);
    p->x = 30;
    ASSERT(30, p->x);
    int *arr = (int[]){ 10, 20, 30 };
    ASSERT(30, arr[2]);
    ASSERT(3, sizeof((int[]){ 1, 2, 3 }) / sizeof(int));
    ASSERT(6, ((struct Point){ 1, 2 }).x * ((struct Point){ 1, 2 }).y * 2 + 2);
    struct Rect rc = (struct Rect){ { 1, 1 }, { 2, 2 } };
    ASSERT(2, rc.max.x);
    int i = 0;
    int *q = (int[]){ i, i + 1, i + 2 };
    ASSERT(2, q[2]);
    ASSERT(5, ((int[2]){ 5, 6 })[0]);
}

static void t_string_arrays(void) {
    static const char *words[] = { "alpha", "beta", "gamma", 0 };
    int count = 0;
    while (words[count]) count++;
    ASSERT(3, count);
    ASSERT('g', words[2][0]);
}

/* designators that name members of anonymous structs and unions, and the
 * items after a designator, which go on behind the subobject it named */
struct Anon {
    int a;
    union {
        struct { unsigned pad : 31; unsigned leaf : 1; };
        struct { unsigned pad2 : 31; unsigned leaf2 : 1; int eq; } inner;
    };
    struct { int b, c; struct { int d, e; }; };
    int f;
};
struct Path { struct Point p[3]; int q[4]; int r; };
static struct Anon ganon = { 1, .leaf = 1, .c = 3, 4, 5, 6 };
static struct Anon ganon2 = { .inner = { .eq = 9 }, .d = 7, 8 };
static struct Path gpath = { .p[1].x = 1, 2, 3, 4, 5, .q[2] = 6, 7, 8 };
static struct Path gpath2 = { .q[0 ... 1] = 5, 6, 7, 8 };
static int gm[3][3] = { [1][1] = 1, 2, 3, [0][2] = 4 };

static void t_nested_designators(void) {
    int five = 5;
    ASSERT(1, ganon.a);
    ASSERT(1, ganon.leaf);
    ASSERT(0, ganon.b);
    ASSERT(3456, ganon.c * 1000 + ganon.d * 100 + ganon.e * 10 + ganon.f);
    ASSERT(9, ganon2.inner.eq);
    ASSERT(780, ganon2.d * 100 + ganon2.e * 10 + ganon2.f);
    ASSERT(12345, gpath.p[1].x * 10000 + gpath.p[1].y * 1000 + gpath.p[2].x * 100 + gpath.p[2].y * 10 + gpath.q[0]);
    ASSERT(678, gpath.q[2] * 100 + gpath.q[3] * 10 + gpath.r);
    ASSERT(55678, gpath2.q[0] * 10000 + gpath2.q[1] * 1000 + gpath2.q[2] * 100 + gpath2.q[3] * 10 + gpath2.r);
    ASSERT(4123, gm[0][2] * 1000 + gm[1][1] * 100 + gm[1][2] * 10 + gm[2][0]);
    struct Anon l = { .e = five, 6, .inner.eq = five };
    ASSERT(56, l.e * 10 + l.f);
    ASSERT(5, l.inner.eq);
    union Un u = { .c = 3, .i = 0x1234 };   /* the last one counts */
    ASSERT(0x1234, u.i);
}

int main(void) {
    t_global_scalars();
    t_global_aggregates();
    t_global_strings();
    t_global_pointers();
    t_const_tables();
    t_local_initializers();
    t_brace_elision();
    t_strings_local();
    t_compound_literals();
    t_string_arrays();
    t_nested_designators();
    printf("OK\n");
    return 0;
}
