/* GNU extensions: statement expressions, typeof, the omitted middle operand
 * of ?:, __attribute__ (aligned, packed, weak, constructor, destructor,
 * section, alias, visibility, used), __asm__ symbol names, zero-length arrays,
 * case ranges, __extension__, local labels and __alignof__. */
#include "test.h"

static int ctor_a;
static int ctor_b;

__attribute__((constructor)) static void set_ctor(void) { ctor_a = 1; }
__attribute__((constructor(200))) static void set_ctor2(void) { ctor_b += 10; }

static int target_fn(int x) { return x * 3; }
int alias_fn(int x) __attribute__((alias("target_fn")));

__attribute__((weak)) int weak_fn(void) { return 17; }

__attribute__((visibility("hidden"))) static int hidden_fn(int x) { return x + 2; }

int renamed_fn(int x) __asm__("andoc_renamed_symbol");
int renamed_fn(int x) { return x * 7; }

__attribute__((section(".data.andoc_test"))) int in_section = 12;
__attribute__((aligned(64))) static char big_aligned[10];
__attribute__((used)) static int used_var = 5;

struct __attribute__((packed)) PackedS { char c; int i; short s; };
struct ZArr { int n; int z[0]; };
struct FlexZ { int n; char tail[]; };
typedef struct { char c; long l; } __attribute__((aligned(32))) AlignedTd;

#define MAX_STMT(a, b) ({ __typeof__(a) _a = (a); __typeof__(b) _b = (b); _a > _b ? _a : _b; })
#define SWAP_NAME(x) __typeof__(x)

static int calls_counter;
static int next_value(void) { calls_counter++; return 0; }
static int nonzero(void) { calls_counter++; return 7; }

static void t_statement_exprs(void) {
    ASSERT(6, ({ int t = 3; t * 2; }));
    ASSERT(10, ({ int a = 4; int b = ({ int c = 6; c; }); a + b; }));
    int i = 0;
    ASSERT(9, MAX_STMT(i++ + 4, 9));
    ASSERT(1, i);
    ASSERT(5, MAX_STMT(2, 5));
    ASSERT_DBL(7, MAX_STMT(7.0, 3));
    ASSERT(3, ({ 1; 2; 3; }));
}

static void t_typeof(void) {
    int x = 5;
    __typeof__(x) y = 9;
    typeof(x * 2L) z = 1000000000L * 3;
    ASSERT(9, y);
    ASSERT(3000000000L, z);
    ASSERT(4, sizeof(typeof(x)));
    ASSERT(8, sizeof(__typeof__(&x)));
    typeof(int[3]) arr = { 1, 2, 3 };
    ASSERT(3, arr[2]);
    ASSERT(8, sizeof(typeof(arr[0] * 2.0)));
    typeof(x) *px = &x;
    ASSERT(5, *px);
    ASSERT(4, sizeof(SWAP_NAME(y)));
}

static void t_omitted_middle(void) {
    ASSERT(3, 3 ?: 9);
    ASSERT(9, 0 ?: 9);
    calls_counter = 0;
    ASSERT(7, nonzero() ?: 99);
    ASSERT(1, calls_counter);
    calls_counter = 0;
    ASSERT(9, next_value() ?: 9);
    ASSERT(1, calls_counter);
    char *p = 0;
    char buf[2] = "x";
    ASSERT(1, (p ?: buf)[0] == 'x');
}

static void t_attributes(void) {
    ASSERT(1, ctor_a == 1);
    ASSERT(10, ctor_b);
    ASSERT(3 * 5, alias_fn(5));
    ASSERT(17, weak_fn());
    ASSERT(9, hidden_fn(7));
    ASSERT(35, renamed_fn(5));
    ASSERT(12, in_section);
    ASSERT(0, (long)big_aligned % 64);
    ASSERT(5, used_var);
    ASSERT(7, sizeof(struct PackedS));
    ASSERT(0, __builtin_offsetof(AlignedTd, c));
    ASSERT(32, _Alignof(AlignedTd));
    ASSERT(0, sizeof(AlignedTd) % 32);
}

static void t_zero_length(void) {
    ASSERT(4, sizeof(struct ZArr));
    static union { struct ZArr z; int raw[4]; } u;
    u.z.n = 1;
    u.z.z[0] = 2;
    u.z.z[2] = 4;
    ASSERT(2, u.raw[1]);
    ASSERT(4, u.raw[3]);
    ASSERT(4, sizeof(struct FlexZ));
    int zarr[0];
    ASSERT(0, sizeof zarr);
}

static void t_case_ranges(void) {
    int i, hits[4] = { 0, 0, 0, 0 };
    for (i = -2; i < 25; i++) {
        switch (i) {
        case 0 ... 9: hits[0]++; break;
        case 10 ... 19: hits[1]++; break;
        case 20 ... 24: hits[2]++; break;
        default: hits[3]++;
        }
    }
    ASSERT(10, hits[0]);
    ASSERT(10, hits[1]);
    ASSERT(5, hits[2]);
    ASSERT(2, hits[3]);
}

static void t_extension_and_labels(void) {
    __extension__ typedef long long ll_t;
    __extension__ long long ext_val = 5;
    ASSERT(5, (ll_t)ext_val);
    __extension__ ({ int q = 3; ASSERT(3, q); });
    int r = 0;
    {
        __label__ out;
        int k;
        for (k = 0; k < 10; k++) {
            if (k == 4) goto out;
            r += k;
        }
    out:
        r += 100;
    }
    ASSERT(106, r);
    ASSERT(8, __alignof__(double));
    ASSERT(4, __alignof__(int));
    ASSERT(1, __alignof__(char));
    struct PackedS ps;
    ASSERT(1, __alignof__(ps) == 1);
}

int main(void) {
    t_statement_exprs();
    t_typeof();
    t_omitted_middle();
    t_attributes();
    t_zero_length();
    t_case_ranges();
    t_extension_and_labels();
    printf("OK\n");
    return 0;
}
