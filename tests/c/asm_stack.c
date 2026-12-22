/* Coroutines that share one stack: a switch copies the part of the stack that
 * the other one needs to the heap and moves the stack pointer with asm
 * statements. What that expects of a compiler: "m" operands are found from the
 * registers that the statements move, and the registers in a clobber list are
 * in the frame from the start of the function to its end, also those of an
 * empty statement. */
#include "test.h"

void *malloc(__SIZE_TYPE__);
void free(void *);
void abort(void);

typedef long long i64;
#define NOINLINE __attribute__((noinline))

typedef struct {
    char *low, *high;   /* its part of the stack, while it does not run */
    char *copy;         /* what others may overwrite of it */
    i64 copied;
    int started, done;
} Routine;

static Routine first, second, *current, *next;
static int value;

/* Keeps the part of current that next uses as well; 1 if next is new. */
static int leave(char *sp) {
    char *high = current->high < next->high ? current->high : next->high;
    i64 n = high > sp ? high - sp : 0;
    current->low = sp;
    free(current->copy);
    current->copy = malloc(n + 1);
    memcpy(current->copy, sp, n);
    current->copied = n;
    return !next->started;
}

static void enter(void) {
    memcpy(next->low, next->copy, next->copied);
    next->copied = 0;
    current = next;
}

/* Continues next where it called this function; that call returns 0. If next
 * is new, returns 1 at once. */
#if defined __x86_64__
#if defined _WIN32 || defined __ANDOC_WINDOWS__
#define KEEP "r12", "r13", "r14", "r15", "rsi", "rdi", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", \
             "xmm11", "xmm12", "xmm13", "xmm14", "xmm15"
#else
#define KEEP "r12", "r13", "r14", "r15"
#endif
NOINLINE static int swap(void) {
    void *frame, *bx;
    char *sp;
    i64 distance;
    int zero;
    asm volatile("" : : : KEEP);
    asm volatile("movq %%rbp, %0" : "=m"(frame));
    asm volatile("movq %%rbx, %0" : "=m"(bx));
    asm("movq %%rsp, %0" : "=g"(sp));
    if (leave(sp))
        return 1;
    distance = next->low - sp;
    asm volatile("addq %0, %%rsp\n\taddq %0, %%rbp" : : "r"(distance));
    enter();
    asm volatile("xorl %0, %0" : "=r"(zero) : : "cc");
    asm volatile("movq %0, %%rbx" : : "m"(bx));
    asm volatile("movq %0, %%rbp" : : "m"(frame));
    asm volatile("" : : : KEEP);
    return zero;
}
#else
#define KEEP "x19", "x20", "x21", "x22", "x23", "x24", "x25", "x26", "x27", "x28", \
             "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15"
NOINLINE static int swap(void) {
    void *frame;
    char *sp;
    i64 distance;
    int zero;
    asm volatile("" : : : KEEP);
    asm volatile("str x29, %0" : "=m"(frame));
    asm("mov %0, sp" : "=r"(sp));
    if (leave(sp))
        return 1;
    distance = next->low - sp;
    asm volatile("add sp, sp, %0\n\tadd x29, x29, %0" : : "r"(distance));
    enter();
    asm volatile("mov %w0, wzr" : "=r"(zero));
    asm volatile("ldr x29, %0" : : "m"(frame));
    asm volatile("" : : : KEEP);
    return zero;
}
#endif

NOINLINE static void switch_to(Routine *r);

/* A switch from deep inside of calls. */
NOINLINE static int deep(int n) {
    volatile int pad[50];
    pad[n] = n;
    if (n == 0) {
        value++;
        switch_to(&first);
        return value;
    }
    return deep(n - 1) + pad[n];
}

NOINLINE static void run_second(void) {
    double k = 1.5;
    int a = 3, b = 5, s = 0;
    for (int i = 0; i < 5; i++) {
        s += deep(i * 3) + a * b;
        k *= 2;
        value = s + (int)k;
        switch_to(&first);
    }
    second.done = 1;
    switch_to(&first);
    abort();
}

NOINLINE static void hop(void) {
    if (swap()) {
        next->started = 1;
        current = next;
        run_second();
    }
}

/* The new routine's part of the stack is all below mark. */
NOINLINE static void start(Routine *r) {
    char mark[64];
    r->high = mark;
    asm volatile("" : : "r"(mark) : "memory");
    hop();
    asm volatile("" : : "r"(mark) : "memory");
}

NOINLINE static void switch_to(Routine *r) {
    next = r;
    if (r->started)
        hop();
    else
        start(r);
}

NOINLINE static int run_first(void) {
    i64 a = 11, b = 22, c = 33, d = 44, e = 55, f = 66, g = 77;
    double x = 0.5, y = 0.25, z = 8;
    int turns = 0, hash = 0;
    for (;;) {
        a += b, b ^= c, c += d, d += turns, e -= f, f += g, g ^= 1;
        x += y, y *= 1.5, z -= 0.125;
        switch_to(&second);
        if (second.done)
            break;
        turns++;
        hash = (hash * 31 + value) & 0xffffff;
        value = turns * 7;
    }
    ASSERT(10, turns);
    ASSERT(2034, a);
    ASSERT(219, b);
    ASSERT(682, c);
    ASSERT(99, d);
    ASSERT(-4881, e);
    ASSERT(908, f);
    ASSERT(76, g);
    ASSERT(1, x > 43.248 && x < 43.249 && y > 21.624 && y < 21.625 && z == 6.625);
    return hash;
}

int main(void) {
    first.started = 1;
    first.high = (char *)-1;
    current = &first;
    int hash = run_first();
    ASSERT(902408397 & 0xffffff, hash);
    printf("OK\n");
    return 0;
}
