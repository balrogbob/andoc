/* asm statements next to other parts of the language: names of variables in
 * assembly, the stack pointer, asm goto in inlined functions and loops,
 * structures, statement expressions, switch. x86_64 and aarch64. */
#include "test.h"

typedef long long i64;
typedef unsigned long long u64;
#define NOINLINE __attribute__((noinline))

#if defined __x86_64__
#define PICK(x86, arm) x86
register u64 stack_pointer asm("rsp");
#else
#define PICK(x86, arm) arm
register u64 stack_pointer asm("sp");
#endif

int real_name asm("odd_name") = 5;

NOINLINE static int by_name(void) {
    extern int other asm("odd_name");
    static int st asm("asm_misc_static") = 3;
    st++;
    return other * 10 + st;
}

NOINLINE static int near_stack(void) {
    int x;
    u64 s = stack_pointer, t;
    asm("" : "=m"(x));
    asm(PICK("movq %1, %0", "mov %0, %1") : "=r"(t), "+r"(stack_pointer));
    return s - (u64)&x + 65536 < 131072 && s == t;
}

static inline int above(i64 v, i64 limit) {
    asm goto(PICK("cmpq %1, %0\n\tjg %l2", "cmp %0, %1\n\tb.gt %l2") : : "r"(v), "r"(limit) : "cc" : yes);
    return 0;
yes:
    return 1;
}

NOINLINE static int count_above(const i64 *v, int n) {
    int c = 0;
    for (int i = 0; i < n; i++)
        if (above(v[i], 10) && !above(v[i], 100))
            c++;
    return c;
}

NOINLINE static i64 sum(const int *p, i64 n) {
    i64 s = 0;
    do {
        int t;
        asm(PICK("movl (%1), %0\n\taddq $4, %1\n\tdecq %2", "ldr %w0, [%1], 4\n\tsub %2, %2, 1")
            : "=&r"(t), "+r"(p), "+r"(n) : : "cc", "memory");
        s += t;
    } while (n);
    return s;
}

struct Text { char c[24]; };
union Both { i64 i; double d; };
static struct Text text;

NOINLINE static int member(struct Text *s, int i) {
    asm(PICK("movb $7, %0", "mov w9, 7\n\tstrb w9, %0") : "=m"(s->c[i]) : : PICK("cc", "x9"));
    return s->c[i];
}

NOINLINE static double through_union(double d) {
    union Both u, v;
    u.d = d;
    asm("" : "=r"(v) : "0"(u));
    return v.d;
}

/* a pointer as a large object, to say how much memory is read */
#define AS_ARRAY(p) (*(const volatile struct { i64 a[4]; } *)(p))
static i64 numbers[4] = {1, 2, 3, 4};

NOINLINE static i64 whole_array(void) {
    i64 r;
    asm(PICK("movq %1, %0", "ldr %0, %1") : "=r"(r) : "m"(AS_ARRAY(numbers)));
    return r;
}

NOINLINE static int nested(int x) {
    return ({ int y; asm("" : "=r"(y) : "0"(x)); y * 2; }) + ({ int y; asm("" : "=r"(y) : "0"(x + 1)); y; });
}

NOINLINE static int in_switch(int x) {
    int r = 0;
    switch (x) {
    case 1:
        asm("" : "+m"(r));
    case 2: {
        int k = 5;
        asm("" : "+r"(k));
        r = k;
        break;
    }
    default:
        asm goto("" : : : : out);
    }
    return r + 1;
out:
    return -1;
}

static int callee(int x) { return x + 1; }

NOINLINE static int hidden_pointer(void) {
    int (*f)(int);
    asm("" : "=r"(f) : "0"(callee));
    return f(3);
}

int main(void) {
    i64 v[5] = {5, 15, 10, 11, 1000};
    int a[4] = {1, 2, 3, 4};
    ASSERT(54, by_name());
    ASSERT(1, near_stack());
    ASSERT(2, count_above(v, 5));
    ASSERT(10, sum(a, 4));
    ASSERT(7, member(&text, 11));
    ASSERT(1, through_union(2.5) == 2.5);
    ASSERT(1, whole_array());
    ASSERT(16, nested(5));
    ASSERT(6, in_switch(1));
    ASSERT(6, in_switch(2));
    ASSERT(1, in_switch(3));
    ASSERT(4, hidden_pointer());
    printf("OK\n");
    return 0;
}
