/* asm statements and register allocation: values that live across many
 * clobbers, many operands, vectors in loops, register variables, large
 * frames, results of small types, code that never runs. */
#include "test.h"

typedef long long i64;
#define NOINLINE __attribute__((noinline))
#if defined __x86_64__
#define PICK(x86, arm) x86
#else
#define PICK(x86, arm) arm
#endif

NOINLINE static i64 fixed(i64 v) {
    register i64 a asm(PICK("r11", "x16")) = v;
    register i64 b asm(PICK("r10", "x17")) = v + 1;
    asm(PICK("addq %%r10, %%r11", "add x16, x16, x17") : "+r"(a) : "r"(b));
    return a;
}

NOINLINE static i64 far_places(i64 v) {
    volatile char fill[40000];
    i64 m[3] = {v, 2, 3};
    fill[30000] = 1;
    asm(PICK("incq %0", "ldr x9, %0\n\tadd x9, x9, 1\n\tstr x9, %0") : "+m"(m[1]) : : PICK("cc", "x9"));
    register i64 a asm(PICK("r11", "x16")) = v;
    asm("" : "+r"(a) : : PICK("r10", "x17"));
    return m[1] + a + fill[30000];
}

/* Twelve values live across a statement that leaves them few registers. */
NOINLINE static i64 pressure(i64 a, i64 b, i64 c, i64 d) {
    i64 e = a * b, f = b * c, g = c * d, h = a ^ d, i = a - c, j = b + d, k = a * 3, l = b * 5;
#if defined __x86_64__
    asm volatile("xorl %%ebx, %%ebx\n\txorl %%esi, %%esi\n\txorl %%edi, %%edi\n\txorl %%r12d, %%r12d\n\t"
                 "xorl %%r13d, %%r13d\n\txorl %%r14d, %%r14d\n\txorl %%r15d, %%r15d"
                 : : : "rbx", "r12", "r13", "r14", "r15", "rsi", "rdi", "r8", "r9", "r10", "cc");
#else
    asm volatile("mov x19, 0\n\tmov x20, 0\n\tmov x21, 0\n\tmov x22, 0\n\tmov x23, 0\n\tmov x24, 0\n\tmov x25, 0"
                 : : : "x19", "x20", "x21", "x22", "x23", "x24", "x25", "x26", "x27", "x28");
#endif
    return a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g * 7 + h * 8 + i * 9 + j * 10 + k * 11 + l * 12;
}

NOINLINE static i64 many(const i64 *p) {
    i64 a = p[0], b = p[1], c = p[2], d = p[3], e = p[4], r;
    asm(PICK("movq %1, %0\n\taddq %2, %0\n\taddq %3, %0\n\taddq %4, %0\n\taddq %5, %0\n\taddq %6, %0\n\t"
             "addq %7, %0\n\taddq %8, %0",
             "add %0, %1, %2\n\tadd %0, %0, %3\n\tadd %0, %0, %4\n\tadd %0, %0, %5\n\tadd %0, %0, %6\n\t"
             "add %0, %0, %7\n\tadd %0, %0, %8")
        : "=&r"(r) : "r"(a), "r"(b), "r"(c), "r"(d), "r"(e), "r"(a + b), "r"(c * d), "r"(e + 1) : "cc");
    return r + a;
}

NOINLINE static double fp_across(const double *p, int n) {
    double s = 0, t = 1;
    for (int i = 0; i < n; i++) {
        asm(PICK("xorps %%xmm0, %%xmm0\n\txorps %%xmm1, %%xmm1", "movi v0.2d, 0\n\tmovi v8.2d, 0")
            : : : PICK("xmm0", "v0"), PICK("xmm1", "v8"));
        s += p[i] * t;
        t += 1;
    }
    return s;
}

/* 5 and 1 where v is not 0. */
NOINLINE static int small_results(int v) {
    unsigned char c;
    _Bool b;
    asm goto(PICK("movb %b2, %0\n\tmovl $1, %k1\n\ttestl %2, %2\n\tjz %l3", "mov %w0, %w2\n\tmov %w1, 1\n\tcbz %w2, %l3")
             : "=&r"(c), "=&r"(b) : "r"(v) : "cc" : zero);
    return c + b * 1000;
zero:
    return -c - b;
}

NOINLINE static int extended(int x) {
    signed char s;
    unsigned char u;
    asm(PICK("movl %1, %k0", "mov %w0, %w1") : "=r"(s) : "r"(x));
    asm(PICK("movl %1, %k0", "mov %w0, %w1") : "=r"(u) : "r"(x));
    return s * 1000 + u;
}

struct Bits { unsigned a : 3, b : 9; };

NOINLINE static int bits(struct Bits *p, int v) {
    asm("" : "=r"(p->b) : "0"(v));
    return p->a * 1000 + p->b;
}

static i64 cells[4];

NOINLINE static i64 aliased(int i) {
    cells[1] = 5;
    asm(PICK("movq $9, %0", "mov x9, 9\n\tstr x9, %0") : "=m"(cells[i]) : : PICK("cc", "x9"));
    return cells[1];
}

NOINLINE static int alternatives(int x) {
    int y;
    asm(PICK("mov{l %1, %0| %0, %1}", "mov %w0, %w1") : "=r,r"(y) : "r,r"(x));
    return y;
}

NOINLINE static i64 loop(i64 n) {
    i64 c = 0;
again:
    c++;
    asm goto(PICK("cmpq %1, %0\n\tjl %l[again]", "cmp %0, %1\n\tb.lt %l[again]") : : "r"(c), "r"(n) : "cc" : again);
    return c;
}

/* The branches never run: their statements are not assembled at any level. */
NOINLINE static int never(int x) {
    if (0)
        asm("this is not assembly %0" : : "i"(x));
    if (sizeof(x) == 4)
        x++;
    else
        asm volatile("nor is this");
    return x;
}

int main(void) {
    i64 p[5] = {1, 2, 3, 4, 5};
    double d[4] = {1, 2, 3, 4};
    struct Bits b = {5, 0};
    ASSERT(21, fixed(10));
    ASSERT(11, far_places(7));
    ASSERT(1489, pressure(3, 5, 7, 11));
    ASSERT(37, many(p));
    ASSERT(1, fp_across(d, 4) == 30);
    ASSERT(1005, small_results(5));
    ASSERT(-1, small_results(0));
    ASSERT(-1000 + 255, extended(0x1ff));
    ASSERT(5300, bits(&b, 300));
    ASSERT(9, aliased(1));
    ASSERT(5, aliased(2));
    ASSERT(6, alternatives(6));
    ASSERT(6, loop(6));
    ASSERT(4, never(3));
    printf("OK\n");
    return 0;
}
