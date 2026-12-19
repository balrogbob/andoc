/* Pointers: arithmetic and scaling, differences, arrays of pointers,
 * pointers to arrays, multi-dimensional arrays, void pointers, casts. */
#include "test.h"

struct pt { int x; short y; char z; long w; };

static int sum_arr(int *a, int n) {
    int s = 0;
    while (n-- > 0) s += *a++;
    return s;
}

static void fill(int (*m)[4], int rows) {
    int r, c;
    for (r = 0; r < rows; r++)
        for (c = 0; c < 4; c++)
            m[r][c] = r * 10 + c;
}

static int *pick(int *a, int i) { return &a[i]; }

static void swap_ptr(int **a, int **b) {
    int *t = *a;
    *a = *b;
    *b = t;
}

static void set_through(void *v, int size, int val) {
    if (size == 1) *(unsigned char *)v = (unsigned char)val;
    else if (size == 2) *(unsigned short *)v = (unsigned short)val;
    else if (size == 4) *(unsigned int *)v = (unsigned int)val;
    else *(unsigned long *)v = (unsigned long)val;
}

static void t_scaling(void) {
    int a[6] = {10, 20, 30, 40, 50, 60};
    short sa[5] = {1, 2, 3, 4, 5};
    long la[3] = {100, 200, 300};
    char ca[4] = {'w', 'x', 'y', 'z'};
    double da[3] = {0.5, 1.5, 2.5};
    ASSERT(20, *(a + 1));
    ASSERT(60, *(a + 5));
    ASSERT(40, *(a + 3));
    ASSERT(30, *(2 + a));
    ASSERT(20, 1[a]);
    ASSERT(3, *(sa + 2));
    ASSERT(4, *(sa + 3));
    ASSERT(300, *(la + 2));
    ASSERT('y', *(ca + 2));
    ASSERT(1, *(da + 1) == 1.5);
    ASSERT(4, (a + 4) - a);
    ASSERT(-4, a - (a + 4));
    ASSERT(3, (sa + 4) - (sa + 1));
    ASSERT(2, &la[2] - &la[0]);
    ASSERT(3, (char *)(ca + 3) - (char *)ca);
    ASSERT(2, &da[2] - da);
    ASSERT(4, (char *)(sa + 2) - (char *)sa);
    ASSERT(1, (char *)(la + 1) - (char *)la == 8);
}

static void t_inc_dec(void) {
    int a[6] = {10, 20, 30, 40, 50, 60};
    int *p = a;
    p++;
    ASSERT(20, *p);
    ++p;
    ASSERT(30, *p);
    p--;
    ASSERT(20, *p);
    ASSERT(20, *p--);
    ASSERT(10, *p);
    p += 2;
    ASSERT(30, *p);
    p -= 1;
    ASSERT(20, *p);
    ASSERT(40, *(p += 2));
    ASSERT(3, p - a);
    ASSERT(50, a[4]);
    ASSERT(30, p[-1]);
    ASSERT(60, p[2]);
    p = p - 3;
    ASSERT(10, *p);
    ASSERT(60, *(a + 5));
}

static void t_subscripts_and_decay(void) {
    int a[6] = {10, 20, 30, 40, 50, 60};
    short sa[5] = {1, 2, 3, 4, 5};
    ASSERT(2, sa[1]);
    ASSERT(5, sa[4]);
    ASSERT(210, sum_arr(a, 6));
    ASSERT(60, sum_arr(a, 3));
    ASSERT(90, sum_arr(a + 3, 2));
    ASSERT(0, sum_arr(a, 0));
    ASSERT(20, sum_arr(a + 1, 1));
}

static void t_pointer_to_pointer(void) {
    int a[6] = {10, 20, 30, 40, 50, 60};
    int *q1 = &a[1], *q2 = &a[4];
    int **pp = &q1;
    ASSERT(20, **pp);
    *pp = q2;
    ASSERT(50, *q1);
    q1 = &a[1];
    swap_ptr(&q1, &q2);
    ASSERT(20, *q2);
    ASSERT(50, *q1);
    ASSERT(1, pp == &q1);
    ASSERT(60, *(*pp + 1));
}

static void t_arrays_of_pointers(void) {
    int a[6] = {10, 20, 30, 40, 50, 60};
    int *ptrs[3];
    ptrs[0] = &a[0];
    ptrs[1] = &a[2];
    ptrs[2] = pick(a, 5);
    ASSERT(10, *ptrs[0]);
    ASSERT(30, *ptrs[1]);
    ASSERT(60, *ptrs[2]);
    ASSERT(2, ptrs[2] - ptrs[1] - 1);
    ASSERT(3, sizeof(ptrs) / sizeof(ptrs[0]));
    const char *names[] = { "zero", "one", "three" };
    ASSERT_STR("zero", names[0]);
    ASSERT_STR("three", names[2]);
    ASSERT(3, strlen(names[1]));
    ASSERT(3, sizeof(names) / sizeof(names[0]));
}

static void t_pointer_to_array(void) {
    int a[6] = {10, 20, 30, 40, 50, 60};
    int (*pa)[6] = &a;
    ASSERT(60, (*pa)[5]);
    ASSERT(20, (*pa)[1]);
    ASSERT(6, sizeof(*pa) / sizeof(int));
    int (*row)[3];
    int m[2][3] = {{1, 2, 3}, {4, 5, 6}};
    row = m;
    ASSERT(6, row[1][2]);
    ASSERT(4, (*(row + 1))[0]);
    ASSERT(24, sizeof(m));
    ASSERT(48, sizeof(m) * 2);
}

static void t_multidim(void) {
    int m[3][4];
    int r, c, total = 0;
    fill(m, 3);
    for (r = 0; r < 3; r++)
        for (c = 0; c < 4; c++)
            total += m[r][c];
    ASSERT(138, total);
    ASSERT(12, m[2][0] - 8);
    ASSERT(23, m[2][3]);
    ASSERT(4, sizeof(m[0]) / sizeof(m[0][0]));
    ASSERT(3, sizeof(m) / sizeof(m[0]));
    int *flat = &m[0][0];
    ASSERT(11, flat[5]);
    ASSERT(20, flat[8]);
    int cube[2][2][2] = {{{1, 2}, {3, 4}}, {{5, 6}, {7, 8}}};
    ASSERT(7, cube[1][1][0]);
    ASSERT(4, cube[0][1][1]);
    ASSERT(6, cube[1][0][1]);
    ASSERT(8, sizeof(cube) / sizeof(int));
}

static void t_void_and_casts(void) {
    int a[6] = {10, 20, 30, 40, 50, 60};
    void *vp = a;
    ASSERT(30, *(int *)((char *)vp + 8));
    ASSERT(4, (long)&a[1] - (long)&a[0]);
    unsigned char bytes[8] = {0};
    set_through(&bytes[0], 1, 0xAB);
    ASSERT(0xAB, bytes[0]);
    set_through(&bytes[2], 2, 0x1234);
    ASSERT(0x34, bytes[2]);
    ASSERT(0x12, bytes[3]);
    set_through(&bytes[4], 4, 0x0A0B0C0D);
    ASSERT(0x0D, bytes[4]);
    ASSERT(0x0C, bytes[5]);
    ASSERT(0x0A, bytes[7]);
    const char *s = "hello";
    ASSERT('l', s[2]);
    ASSERT(5, strlen(s));
    ASSERT(0, *(s + 5));
    int *ip = a + 2;
    char *cp = (char *)ip;
    ASSERT(30, *(int *)cp);
    ASSERT(0, (void *)0 != 0);
    ASSERT(1, (void *)a == (void *)&a[0]);
}

static void t_structs_via_pointers(void) {
    struct pt pts[3];
    struct pt *sp = &pts[1];
    struct pt *end = pts + 3;
    ASSERT(16, sizeof(struct pt));
    sp->x = 5;
    (*sp).y = 6;
    sp->z = 7;
    sp->w = 8;
    ASSERT(5, pts[1].x);
    ASSERT(6, pts[1].y);
    ASSERT(7, pts[1].z);
    ASSERT(8, pts[1].w);
    ASSERT(2, end - pts - 1);
    ASSERT(16, (char *)&pts[1] - (char *)&pts[0]);
    ASSERT(8, (char *)&pts[0].w - (char *)&pts[0]);
}

static void t_misc_pointers(void) {
    int x = 3;
    int *px = &x;
    int **ppx = &px;
    ASSERT(3, **ppx);
    **ppx = 9;
    ASSERT(9, x);
    int *null = 0;
    ASSERT(1, null == 0);
    ASSERT(0, null);
    ASSERT(8, sizeof(px));
    ASSERT(8, sizeof(null));
    ASSERT(1, sizeof(*px) == sizeof(int));
    const int ci = 4;
    const int *pci = &ci;
    ASSERT(4, *pci);
    int *const cpi = &x;
    *cpi = 11;
    ASSERT(11, x);
    ASSERT(1, pick(&x, 0) == &x);
}

int main(void) {
    t_scaling();
    t_inc_dec();
    t_subscripts_and_decay();
    t_pointer_to_pointer();
    t_arrays_of_pointers();
    t_pointer_to_array();
    t_multidim();
    t_void_and_casts();
    t_structs_via_pointers();
    t_misc_pointers();
    printf("OK\n");
    return 0;
}
