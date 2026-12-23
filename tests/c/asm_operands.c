/* asm statements: operands in registers, memory, as constants and conditions,
 * clobbers, asm goto, register variables. x86_64 and aarch64. */
#include "test.h"

#if defined __x86_64__
#define X86 1
#define CC_X9 "cc"
#define PICK(x86, arm) x86
#else
#define X86 0
#define CC_X9 "cc", "x9"
#define PICK(x86, arm) arm
#endif
#define NOINLINE __attribute__((noinline))

typedef long long i64;
typedef unsigned long long u64;
typedef struct { int a, b; } Pair;
typedef struct { i64 v[4]; } Big;
typedef struct { unsigned lo : 5, mid : 7, hi : 20; } Bits;

static int counter;
static int *next_place(int *p) { counter++; return p; }

NOINLINE static i64 add(i64 a, i64 b) {
    i64 r;
    __asm__(PICK("leaq (%1,%2), %0", "add %0, %1, %2") : "=r"(r) : "r"(a), "r"(b));
    return r;
}

NOINLINE static int add_tied(int a, int b) {
    asm(PICK("addl %2, %0", "add %w0, %w0, %w2") : "=r"(a) : "0"(a), "r"(b) : "cc");
    return a;
}

NOINLINE static int add_plus(int a, int b) {
    asm(PICK("addl %[b], %[a]", "add %w[a], %w[a], %w[b]") : [a] "+r"(a) : [b] "r"(b) : "cc");
    return a;
}

NOINLINE static void t_registers(void) {
    ASSERT(42, add(40, 2));
    ASSERT(-38, add(-40, 2));
    ASSERT(11, add_tied(5, 6));
    ASSERT(1, add_plus(-5, 6));
    int same = 21, r;
    asm(PICK("leal (%1,%2), %0", "add %w0, %w1, %w2") : "=r"(r) : "r"(same), "r"(same));
    ASSERT(42, r);
    /* an early clobber must not share a register with an input */
    i64 a = 7, b = 9, t;
    asm(PICK("movq $1, %0\n\taddq %1, %0\n\taddq %2, %0", "mov %0, 1\n\tadd %0, %0, %1\n\tadd %0, %0, %2")
        : "=&r"(t) : "r"(a), "r"(b) : "cc");
    ASSERT(17, t);
    ASSERT(16, a + b);
    /* swapped values */
    i64 x = 1, y = 2;
    asm("" : "=r"(x), "=r"(y) : "0"(y), "1"(x));
    ASSERT(2, x);
    ASSERT(1, y);
}

NOINLINE static void t_sizes(signed char c, short s, _Bool f, unsigned char u) {
    signed char c2 = c;
    short s2 = s;
    unsigned char u2 = u;
    asm(PICK("addb $1, %b0", "add %w0, %w0, 1") : "+r"(c2) : : "cc");
    asm(PICK("addw $1, %w0", "add %w0, %w0, 1") : "+r"(s2) : : "cc");
    asm(PICK("addb $1, %0", "add %w0, %w0, 1") : "+r"(u2) : : "cc");
    ASSERT((signed char)(c + 1), c2);
    ASSERT((short)(s + 1), s2);
    ASSERT((unsigned char)(u + 1), u2);
    int i;
    asm(PICK("movzbl %b1, %0", "and %w0, %w1, 255") : "=r"(i) : "r"(f));
    ASSERT(f, i);
    _Bool g;
    asm(PICK("movb $1, %0", "mov %w0, 1") : "=r"(g));
    ASSERT(1, g);
    int *p = &i, *q;
    asm(PICK("movq %1, %0", "mov %0, %1") : "=r"(q) : "r"(p));
    ASSERT(1, q == p);
}

NOINLINE static void t_float(double d, float f) {
    double r;
    float g;
    asm(PICK("movapd %1, %0\n\taddsd %1, %0", "fadd %d0, %d1, %d1") : PICK("=&x", "=&w")(r) : PICK("x", "w")(d));
    ASSERT(1, r == 2 * d);
    asm(PICK("mulss %1, %0", "fmul %s0, %s0, %s1") : PICK("+x", "+w")(f) : PICK("x", "w")(f));
    asm("" : "=m"(g) : "m"(g));
    ASSERT(1, f == 6.25f);
    /* a double in an integer register and back */
    double back;
    i64 bits;
    asm(PICK("movq %1, %0", "mov %0, %1") : "=r"(bits) : "r"(d));
    asm(PICK("movq %1, %0", "mov %0, %1") : "=r"(back) : "r"(bits));
    ASSERT(1, back == d);
}

NOINLINE static void t_memory(int n) {
    int v = n, arr[4] = {1, 2, 3, 4};
    asm(PICK("addl $5, %0", "ldr w9, %0\n\tadd w9, w9, 5\n\tstr w9, %0") : "+m"(v) : : CC_X9);
    ASSERT(n + 5, v);
    asm(PICK("movl $9, %0", "mov w9, 9\n\tstr w9, %0") : "=m"(arr[n]) : : CC_X9, "memory");
    ASSERT(9, arr[n]);
    int *p = arr;
    asm(PICK("movl $77, (%0)", "mov w9, 77\n\tstr w9, [%0]") : : "r"(p + 1) : CC_X9, "memory");
    ASSERT(77, arr[1]);
    Big big = {{1, 2, 3, 4}};
    i64 sum;
    asm(PICK("movq %1, %0\n\taddq 24%1, %0", "ldr %0, %1") : "=&r"(sum) : "m"(big) : "cc");
#if X86
    (void)sum;
#else
    ASSERT(1, sum);
#endif
    ASSERT(4, big.v[3]);
    static int st = 3;
    int got;
    asm(PICK("movl %1, %0", "ldr %w0, %1") : "=r"(got) : "m"(st));
    ASSERT(3, got);
#if X86
    asm("incl %0" : "=m"(st) : "0"(st) : "cc");
    ASSERT(4, st);
#endif
}

NOINLINE static void t_lvalues(void) {
    int a[3] = {10, 20, 30};
    counter = 0;
    asm(PICK("addl $1, %0", "add %w0, %w0, 1") : "+r"(*next_place(&a[1])) : : "cc");
    ASSERT(21, a[1]);
    ASSERT(1, counter);
    asm(PICK("movl $4, %0", "mov %w0, 4") : "=r"(*next_place(&a[2])));
    ASSERT(4, a[2]);
    ASSERT(2, counter);
    Bits b = {1, 2, 3};
    asm(PICK("movl $100, %k0", "mov %w0, 100") : "=r"(b.mid));
    ASSERT(1, b.lo);
    ASSERT(100, b.mid);
    ASSERT(3, b.hi);
    volatile int vol = 5;
    asm(PICK("addl %0, %0", "add %w0, %w0, %w0") : "+r"(vol) : : "cc");
    ASSERT(10, vol);
    Pair p = {3, 4}, q;
    i64 bits;
    asm(PICK("movq %1, %0", "mov %0, %1") : "=r"(bits) : "r"(p));
    ASSERT(3 | (i64)4 << 32, bits);
    asm(PICK("movq %1, %0", "mov %0, %1") : "=r"(q) : "r"(bits));
    ASSERT(4, q.b);
    ASSERT(3, q.a);
}

enum { FIVE = 5 };
NOINLINE static void t_constants(void) {
    int r;
    asm(PICK("movl %1, %0", "mov %w0, %1") : "=r"(r) : "i"(FIVE * 2));
    ASSERT(10, r);
    asm(PICK("movl $%c1, %0", "mov %w0, %1") : "=r"(r) : "n"(sizeof(int)));
    ASSERT(4, r);
    asm(PICK("addl %2, %0", "add %w0, %w0, %w2") : "=r"(r) : "0"(1), PICK("ri", "r")(41) : "cc");
    ASSERT(42, r);
#if X86
    asm("shll %b1, %0" : "+r"(r) : "cI"(1) : "cc");
    ASSERT(84, r);
    int n = 2;
    asm("shll %b1, %0" : "+r"(r) : "cI"(n) : "cc");
    ASSERT(336, r);
    asm("subl $%n1, %0" : "+r"(r) : "i"(4) : "cc");
    ASSERT(340, r);
    unsigned char *p;
    asm("leaq %a1, %0" : "=r"(p) : "i"(&counter));
    ASSERT(1, p == (unsigned char *)&counter);
#else
    i64 l = 5;
    asm("add %0, %0, %1" : "+r"(l) : "I"(4095));
    ASSERT(4100, l);
    asm("and %0, %0, %1" : "+r"(l) : "L"((i64)0xFF00));
    ASSERT(0x1000, l);
    asm("str %w1, %0" : "=m"(r) : "rZ"(0));
    ASSERT(0, r);
#endif
}

NOINLINE static int is_less(i64 a, i64 b) {
    int lt, eq;
    asm(PICK("cmpq %3, %2", "cmp %2, %3") : PICK("=@ccl", "=@cclt")(lt), PICK("=@cce", "=@cceq")(eq) : "r"(a), "r"(b));
    return lt * 10 + eq;
}

NOINLINE static void t_flags(void) {
    ASSERT(10, is_less(1, 2));
    ASSERT(1, is_less(2, 2));
    ASSERT(0, is_less(3, 2));
    int hits = 0;
    for (int i = 0; i < 10; i++) {
        _Bool odd;
        asm(PICK("testb $1, %b1", "tst %w1, 1") : PICK("=@ccnz", "=@ccne")(odd) : "r"(i));
        if (odd)
            hits += i;
    }
    ASSERT(25, hits);
}

/* Everything that survives a statement is outside what it destroys. */
NOINLINE static i64 t_clobbers(i64 a, i64 b, i64 c, i64 d, i64 e, i64 f) {
    i64 g = a + b, h = c * d, i = e - f, j = a ^ c, k = b | d, l = e & f;
    double x = (double)a, y = (double)b;
    i64 before = a + b * 3 + c * 5 + d * 7 + e * 11 + f * 13 + g * 17 + h * 19 + i * 23 + j * 29 + k * 31 + l * 37;
#if X86
    asm volatile("xorl %%eax, %%eax\n\txorl %%ebx, %%ebx\n\txorl %%ecx, %%ecx\n\txorl %%edx, %%edx\n\t"
                 "xorl %%esi, %%esi\n\txorl %%edi, %%edi\n\txorl %%r8d, %%r8d\n\txorl %%r9d, %%r9d\n\t"
                 "xorl %%r10d, %%r10d\n\txorl %%r11d, %%r11d\n\txorl %%r12d, %%r12d\n\txorl %%r13d, %%r13d\n\t"
                 "xorl %%r14d, %%r14d\n\txorl %%r15d, %%r15d\n\txorps %%xmm0, %%xmm0\n\txorps %%xmm1, %%xmm1\n\t"
                 "xorps %%xmm2, %%xmm2\n\txorps %%xmm7, %%xmm7\n\txorps %%xmm8, %%xmm8"
                 : : : "rax", "rbx", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15",
                 "xmm0", "xmm1", "xmm2", "xmm7", "xmm8", "cc");
#else
    asm volatile("mov x0, 0\n\tmov x1, 0\n\tmov x2, 0\n\tmov x3, 0\n\tmov x4, 0\n\tmov x5, 0\n\tmov x8, 0\n\t"
                 "mov x16, 0\n\tmov x17, 0\n\tmov x19, 0\n\tmov x20, 0\n\tmov x21, 0\n\tmov x22, 0\n\tmov x28, 0\n\t"
                 "movi v0.2d, 0\n\tmovi v8.2d, 0\n\tmovi v9.2d, 0\n\tmovi v31.2d, 0"
                 : : : "x0", "x1", "x2", "x3", "x4", "x5", "x8", "x16", "x17", "x19", "x20", "x21", "x22", "x28",
                 "v0", "v8", "v9", "v31", "cc");
#endif
    i64 after = a + b * 3 + c * 5 + d * 7 + e * 11 + f * 13 + g * 17 + h * 19 + i * 23 + j * 29 + k * 31 + l * 37;
    ASSERT(1, x == (double)a && y == (double)b);
    return before - after;
}

NOINLINE static int find(int v, int limit) {
    asm goto(PICK("cmpl %1, %0\n\tjl %l[small]\n\tje %l3", "cmp %w0, %w1\n\tb.lt %l[small]\n\tb.eq %l3")
             : : "r"(v), "r"(limit) : "cc" : small, same);
    return 3;
small:
    return 1;
same:
    return 2;
}

NOINLINE static int goto_output(int v, int *place) {
    int r;
    asm goto(PICK("leal 1(%2), %0\n\tmovl %0, %1\n\ttestl %2, %2\n\tjs %l[neg]",
                  "add %w0, %w2, 1\n\tmov %w1, %w0\n\ttbnz %w2, 31, %l[neg]")
             : "=&r"(r), "=&r"(*place) : "r"(v) : "cc" : neg);
    return r;
neg:
    return -r;
}

NOINLINE static int goto_loop(int n) {
    int sum = 0;
again:
again2:
    sum += n;
    asm goto(PICK("subl $1, %0\n\tjnz %l2", "subs %w0, %w0, 1\n\tb.ne %l[again2]") : "+r"(n) : : "cc" : PICK(again, again2));
    return sum;
}

NOINLINE static void t_goto(void) {
    int p = 0;
    ASSERT(1, find(1, 2));
    ASSERT(2, find(2, 2));
    ASSERT(3, find(3, 2));
    ASSERT(6, goto_output(5, &p));
    ASSERT(6, p);
    ASSERT(4, goto_output(-5, &p));
    ASSERT(-4, p);
}

NOINLINE static i64 with_register_variable(i64 v) {
#if X86
    register i64 in asm("r10") = v;
    register i64 out asm("rax");
    asm("leaq 1(%%r10), %%rax" : "=r"(out) : "r"(in));
#else
    register i64 in asm("x8") = v;
    register i64 out asm("x0");
    asm("add x0, x8, 1" : "=r"(out) : "r"(in));
#endif
    return out;
}

/* The same statement several times in one function: its labels are its own. */
static inline __attribute__((always_inline)) int count_down(int n) {
    int steps = 0;
    asm(PICK("1:\taddl $1, %0\n\tsubl $1, %1\n\tjnz 1b\n.Lend%=:", "1:\tadd %w0, %w0, 1\n\tsubs %w1, %w1, 1\n\tb.ne 1b\n.Lend%=:")
        : "+r"(steps), "+r"(n) : : "cc");
    return steps;
}

static inline u64 rotate(u64 v, const int by) {
    asm(PICK("rolq %1, %0", "ror %0, %0, %1") : "+r"(v) : PICK("cJ", "r")((char)by) : "cc");
    return v;
}

NOINLINE static void t_inline(void) {
    int a = count_down(3), b = count_down(4), c = count_down(a + b);
    ASSERT(347, a * 100 + b * 10 + c);
#if X86
    ASSERT(16, rotate(1, 4));
#else
    ASSERT(1, rotate(16, 4));
#endif
}

/* A barrier: the store before it and the load after it both happen. */
static int shared;
NOINLINE static int t_barrier(int *p) {
    shared = 1;
    asm volatile("" : : : "memory");
    *p = 2;
    asm volatile("" : : : "memory");
    int v = shared;
    int hidden = 6;
    asm("" : "+r"(hidden));
    return v * 10 + hidden;
}

NOINLINE static __int128 wide(__int128 v) {
#if X86
    u64 lo = (u64)v, hi = (u64)(v >> 64);
    asm("addq $1, %0\n\tadcq $0, %1" : "+r"(lo), "+r"(hi) : : "cc");
    return (__int128)((unsigned __int128)hi << 64 | lo);
#else
    __int128 r;
    asm("adds %0, %1, 1\n\tadc %H0, %H1, xzr" : "=&r"(r) : "r"(v) : "cc");
    return r;
#endif
}

#if X86
NOINLINE static void t_x86(void) {
    unsigned a, b, c, d;
    asm volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "0"(0), "2"(0));
    ASSERT(1, a >= 1);
    asm volatile("xchgq %%rbx, %q1\n\tcpuid\n\txchgq %%rbx, %q1" : "=a"(a), "=&r"(b), "=c"(c), "=d"(d) : "0"(0), "2"(0));
    u64 q, r;
    asm("divq %4" : "=a"(q), "=d"(r) : "0"(1000ULL), "1"(0ULL), "rm"(7ULL) : "cc");
    ASSERT(142, q);
    ASSERT(6, r);
    u64 lo, hi;
    asm("mulq %3" : "=a"(lo), "=d"(hi) : "a"(1ULL << 63), "rm"(6ULL) : "cc");
    ASSERT(0, lo);
    ASSERT(3, hi);
    unsigned __int128 w;
    asm("mulq %2" : "=A"(w) : "a"(1ULL << 63), "r"(6ULL) : "cc");
    ASSERT(3, (i64)(w >> 64));
    unsigned v = 0x1234;
    asm("xchgb %b0, %h0" : "+Q"(v));
    ASSERT(0x3412, v);
    asm("bswap %k0" : "+r"(v));
    ASSERT(0x12340000, v);
    char src[] = "hello", dst[8] = {0};
    void *s = src, *e = dst;
    u64 n = 6;
    asm volatile("rep movsb" : "+S"(s), "+D"(e), "+c"(n) : : "memory");
    ASSERT('o', dst[4]);
    ASSERT(0, n);
    asm("{movl $1, %0|mov %0, 1}" : "=r"(a));
    ASSERT(1, a);
    i64 x = 3;
    asm("add%z0 $1, %0" : "+rm"(x) : : "cc");
    ASSERT(4, x);
#if defined __andoc__ || defined __OPTIMIZE__
    /* the frame pointer is destroyed */
    asm volatile("xorl %%ebp, %%ebp" : : : "rbp", "cc");
    ASSERT(4, x);
#endif
#ifndef _WIN32
    /* the type of the x87 registers; long double is another one on Android */
#if __LDBL_MANT_DIG__ == 64
    typedef long double x87;
#else
    typedef double x87;
#endif
    x87 ld = 2.0L, lr, two = 3.0L;
    asm("fsqrt" : "=t"(lr) : "0"(ld * 8));
    ASSERT(1, lr == 4.0L);
    asm("fmulp" : "=t"(lr) : "0"(ld), "u"(two) : "st(1)");
    ASSERT(1, lr == 6.0L);
    double sine = 0.0, cosine;
    asm("fsincos" : "=t"(cosine), "=u"(sine) : "0"(sine));
    ASSERT(1, cosine == 1.0);
    ASSERT(1, sine == 0.0);
    unsigned short cw;
    asm("fnstcw %0" : "=m"(cw));
    ASSERT(1, (cw & 0x3F) == 0x3F);
#endif
}
#endif

/* More values than registers. */
NOINLINE static i64 t_pressure(i64 a, i64 b) {
    i64 v0 = a, v1 = b, v2 = a + b, v3 = a - b, v4 = a * b, v5 = a ^ b, v6 = a | b, v7 = a & b, v8 = a + 1, v9 = b + 1;
    asm("" : "+r"(v0), "+r"(v1), "+r"(v2), "+r"(v3), "+r"(v4), "+r"(v5), "+r"(v6), "+r"(v7), "+r"(v8), "+r"(v9));
    i64 s = v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9;
    asm(PICK("addq %1, %0\n\taddq %2, %0\n\taddq %3, %0", "add %0, %0, %1\n\tadd %0, %0, %2\n\tadd %0, %0, %3")
        : "+&r"(s) : "r"(v2), "r"(v3), "r"(v4) : "cc");
    return s + v0 + v1 + v5 + v6 + v7 + v8 + v9;
}

int main(void) {
    t_registers();
    t_sizes(127, -7, 1, 255);
    t_float(1.5, 2.5f);
    t_memory(2);
    t_lvalues();
    t_constants();
    t_flags();
    ASSERT(0, t_clobbers(1, 2, 3, 4, 5, 6));
    t_goto();
    ASSERT(10, goto_loop(4));
    ASSERT(42, with_register_variable(41));
    t_inline();
    int z = 0;
    ASSERT(16, t_barrier(&z));
    ASSERT(26, t_barrier(&shared));
    __int128 w = wide(((__int128)5 << 64) | 0xFFFFFFFFFFFFFFFFULL);
    ASSERT(6, (i64)(w >> 64));
    ASSERT(0, (i64)w);
#if X86
    t_x86();
#endif
    ASSERT(2 * (12 + 5 + 9 + 13 + 4 + 13 + 6) + 2 * (17 + 7 + 60), t_pressure(12, 5));
    printf("OK\n");
    return 0;
}
