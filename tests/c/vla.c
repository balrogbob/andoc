/* Variable-length arrays: sizes computed at run time, sizeof of VLAs,
 * VLAs in loops (the stack must not grow per iteration), VLA parameters
 * (int n, int a[n]) and a[*] prototypes, multi-dimensional and pointer-to-VLA
 * types, typedefs of VLAs, and alloca. */
#include "test.h"

static int sum_vla(int n, int a[n]) {
    int i, s = 0;
    for (i = 0; i < n; i++) s += a[i];
    return s;
}

static int sum_star(int n, int a[*]);
static int sum_star(int n, int a[n]) {
    int i, s = 0;
    for (i = 0; i < n; i++) s += a[i];
    return s;
}

static int dims(int r, int c, int m[r][c]) {
    return m[r - 1][c - 1] * 100 + (int)(sizeof(int[r][c]) / sizeof(int));
}

static void fill_rows(int rows, int cols, int m[rows][cols]) {
    int r, c;
    for (r = 0; r < rows; r++)
        for (c = 0; c < cols; c++)
            m[r][c] = r * 10 + c;
}

static long sizeof_vla(int n) {
    int v[n];
    return (long)sizeof v;
}

static long sizeof_2d(int r, int c) {
    char g[r][c];
    return (long)sizeof g;
}

static int square_sum(int n) {
    int sq[n];
    int i, s = 0;
    for (i = 0; i < n; i++) sq[i] = i * i;
    for (i = 0; i < n; i++) s += sq[i];
    return s;
}

static int loop_stack_check(void) {
    /* 200000 iterations of a 64-byte VLA: the stack would reach 12.8 MB if
     * the storage were not released at the end of each iteration */
    long i;
    int total = 0;
    for (i = 0; i < 200000; i++) {
        int n = 16;
        int buf[n];
        buf[0] = (int)i;
        buf[15] = 1;
        total += buf[15];
    }
    return total;
}

static int nested_scopes(int n) {
    int outer[n];
    int i;
    for (i = 0; i < n; i++) outer[i] = i + 1;
    {
        int inner[n * 2];
        for (i = 0; i < n * 2; i++) inner[i] = i;
        return outer[n - 1] * 100 + inner[n * 2 - 1];
    }
}

static int goto_vla(int k) {
    int i = 0, s = 0;
again:
    {
        int tmp[k + 1];
        tmp[k] = i;
        s += tmp[k];
        i++;
        if (i <= k) goto again;
    }
    return s;
}

static int vla_typedef(int n) {
    typedef int row_t[n];
    row_t r;
    int i, s = 0;
    for (i = 0; i < n; i++) r[i] = i * 2;
    for (i = 0; i < n; i++) s += r[i];
    return s + (int)sizeof(row_t);
}

static int pointer_to_vla(int r, int c) {
    int m[r][c];
    int (*p)[c] = m;
    int i, j, s = 0;
    for (i = 0; i < r; i++)
        for (j = 0; j < c; j++)
            p[i][j] = i + j;
    for (i = 0; i < r; i++) s += p[i][c - 1];
    return s;
}

static int alloca_sum(int n) {
    int *p = __builtin_alloca(n * sizeof(int));
    int i, s = 0;
    for (i = 0; i < n; i++) p[i] = i * 3;
    for (i = 0; i < n; i++) s += p[i];
    return s;
}

static int vla_of_struct(int n) {
    struct P { int a; char b; } arr[n];
    int i, s = 0;
    for (i = 0; i < n; i++) {
        arr[i].a = i;
        arr[i].b = (char)(i + 1);
    }
    for (i = 0; i < n; i++) s += arr[i].a * 10 + arr[i].b;
    return s;
}

static int vla_fresh_each_iteration(int n) {
    int i, j, cnt = 0;
    for (i = 0; i < 3; i++) {
        int v[n];
        for (j = 0; j < n; j++) v[j] = i;
        cnt += v[n - 1];
    }
    return cnt;
}

static void t_sizes(void) {
    int n = 5;
    int vla[n];
    int i;
    for (i = 0; i < n; i++) vla[i] = i * 2;
    ASSERT(8, vla[n - 1]);
    ASSERT(40, sizeof vla * 2);
    ASSERT(20, sizeof(int[n]));
    ASSERT(5, sizeof vla / sizeof vla[0]);
    ASSERT(20, sizeof_vla(5));
    ASSERT(12, sizeof_2d(3, 4));
    ASSERT(1, sizeof_2d(1, 1) == 1);
    ASSERT(4, sizeof_vla(1));
}

static void t_parameters(void) {
    int arr[5] = { 1, 2, 3, 4, 5 };
    ASSERT(15, sum_vla(5, arr));
    ASSERT(9, sum_star(3, arr + 1));
    ASSERT(0, sum_star(0, arr));
    ASSERT(0, square_sum(1));
    ASSERT(30, square_sum(5));
}

static void t_multidim(void) {
    int m[2][3];
    int m2[3][4];
    fill_rows(2, 3, m);
    ASSERT(12, m[1][2]);
    ASSERT(10, m[1][0]);
    fill_rows(3, 4, m2);
    ASSERT(23, m2[2][3]);
    ASSERT(3, sizeof m2 / sizeof m2[0]);
    ASSERT(1206, dims(2, 3, m));
}

static void t_loops_and_scopes(void) {
    ASSERT(200000, loop_stack_check());
    ASSERT(509, nested_scopes(5));
    ASSERT(10, goto_vla(4));
    ASSERT(3, vla_fresh_each_iteration(2));
    ASSERT(13, vla_of_struct(2));
}

static void t_pointers_and_typedefs(void) {
    ASSERT(28, vla_typedef(4));
    ASSERT(9, pointer_to_vla(3, 3));
    ASSERT(18, alloca_sum(4));
}

/* What alloca returns lasts until the function returns, whatever block, loop,
 * switch or goto it was called in. */
static int clobber(int n) {   /* overwrites the stack below the caller */
    volatile char junk[2000];
    for (int i = 0; i < 2000; i++) junk[i] = (char)n;
    return junk[n];
}

static int alloca_in_block(int n) {
    int *p = 0;
    if (n > 0) {
        p = __builtin_alloca(n * sizeof(int));
        for (int i = 0; i < n; i++) p[i] = i;
    }
    clobber(99);
    int s = 0;
    for (int i = 0; i < n; i++) s += p[i];
    return s;
}

static int alloca_list(int n) {
    struct cell { struct cell *next; int v; } *head = 0;
    for (int i = 0; i < n; i++) {
        struct cell *c = __builtin_alloca(sizeof *c);
        c->next = head;
        c->v = i;
        head = c;
        if (i & 1) continue;
        clobber(i);
    }
    int k = 0;
again:
    switch (k) {
    case 0: case 1: {
        struct cell *c = __builtin_alloca(sizeof *c);
        c->next = head;
        c->v = 1000;
        head = c;
        break;
    }
    }
    clobber(77);
    if (++k < 2) goto again;
    int s = 0;
    for (struct cell *c = head; c; c = c->next) s += c->v;
    return s;
}

static int alloca_and_vla(int n) {
    int *keep = 0, s = 0;
    for (int i = 0; i < n; i++) {
        if (!keep) {
            keep = __builtin_alloca(sizeof(int) * 4);
            keep[0] = 5;
            keep[3] = 7;
        }
        int v[n + i];
        for (int k = 0; k < n + i; k++) v[k] = k;
        s += v[n + i - 1];
        if (i == 1) continue;
        clobber(33);
    }
    return s;
}

static void t_alloca_lifetime(void) {
    ASSERT(45, alloca_in_block(10));
    ASSERT(2045, alloca_list(10));
    ASSERT(18, alloca_and_vla(4));
}

int main(void) {
    t_sizes();
    t_parameters();
    t_multidim();
    t_loops_and_scopes();
    t_pointers_and_typedefs();
    t_alloca_lifetime();
    printf("OK\n");
    return 0;
}
