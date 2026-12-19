/* Unions: size and alignment, shared storage, type punning, unions of
 * structs and arrays, nested unions, unions as function arguments/results,
 * unions with bit-fields and anonymous members. */
#include "test.h"

union U1 { int i; char c[4]; short s[2]; };
union U2 { double d; long l; char b[8]; };
union U3 { char c; struct { short lo; short hi; } parts; int whole; };
union UFloat { float f; unsigned int bits; };
union UDbl { double d; unsigned long long bits; };
union UNest { union U1 inner; long pad[2]; };
union UArr { int a[3]; struct { char x; long y; } s; };
union UBits { unsigned int raw; struct { unsigned int lo : 16; unsigned int hi : 16; } f; };
union UBig { char c[24]; int i; };
union UAnon { struct { int p; int q; }; long both; };

struct Holder { int tag; union U3 u; };

static union U1 make_u1(int v) {
    union U1 r;
    r.i = v;
    return r;
}

static int get_i(union U1 u) { return u.i + u.c[0]; }

static union UFloat float_union(float f) {
    union UFloat u;
    u.f = f;
    return u;
}

static void t_size(void) {
    ASSERT(4, sizeof(union U1));
    ASSERT(8, sizeof(union U2));
    ASSERT(4, sizeof(union U3));
    ASSERT(4, _Alignof(union U1));
    ASSERT(8, _Alignof(union U2));
    ASSERT(16, sizeof(union UNest));
    ASSERT(32, sizeof(union UNest) * 2);
    ASSERT(24, sizeof(union UBig));
    ASSERT(8, sizeof(union UAnon));
    ASSERT(16, sizeof(union UArr));
    ASSERT(4, sizeof(union UBits));
}

static void t_shared_storage(void) {
    union U1 u;
    u.i = 0x04030201;
    ASSERT(1, u.c[0]);
    ASSERT(2, u.c[1]);
    ASSERT(4, u.c[3]);
    ASSERT(0x0201, u.s[0]);
    ASSERT(0x0403, u.s[1]);
    u.c[0] = 0x7F;
    ASSERT(0x7F, u.i & 0xFF);
    u.s[1] = -1;
    ASSERT(-1, u.s[1]);
    ASSERT(0xFFFF, (unsigned short)u.s[1]);
}

static void t_punning(void) {
    union UFloat f;
    f.f = 1.0f;
    ASSERT(0x3F800000u, f.bits);
    f.bits = 0x40490FDBu;
    ASSERT(1, f.f > 3.14f);
    union UDbl d;
    d.d = 2.0;
    ASSERT_U(0x4000000000000000ull, d.bits);
    d.bits = 0xBFF0000000000000ull;
    ASSERT_DBL(-1.0, d.d);
    union U2 u2;
    u2.l = -2L;
    ASSERT(-2, u2.l);
    ASSERT(0xFE, (unsigned char)u2.b[0]);
    ASSERT(0xFF, (unsigned char)u2.b[7]);
}

static void t_initializers(void) {
    union U1 a = { 42 };
    union U1 b = { .c = { 1, 2 } };
    union U2 c = { .l = 5 };
    union U3 d = { .whole = 0x00020001 };
    ASSERT(42, a.i);
    ASSERT(0x0201, b.s[0]);
    ASSERT(5, c.l);
    ASSERT(1, d.parts.lo);
    ASSERT(2, d.parts.hi);
    ASSERT(1, d.c);
}

static void t_functions(void) {
    union U1 v = make_u1(0x101);
    ASSERT(0x101, v.i);
    ASSERT(0x101 + 1, get_i(v));
    union UFloat fu = float_union(2.5f);
    ASSERT(0x40200000u, fu.bits);
}

static void t_nested(void) {
    union UNest n;
    n.pad[0] = 0;
    n.pad[1] = 0;
    n.inner.i = 77;
    ASSERT(77, n.inner.i);
    ASSERT(77, n.pad[0]);
    ASSERT(0, n.pad[1]);
    n.inner.s[1] = 1;
    ASSERT(65613, n.inner.i);
}

static void t_arrays_and_structs(void) {
    union UArr u;
    u.a[0] = 1;
    u.a[1] = 2;
    u.a[2] = 3;
    ASSERT(1, u.a[0]);
    ASSERT(3, u.a[2]);
    u.s.x = 'q';
    u.s.y = 123456;
    ASSERT('q', u.s.x);
    ASSERT(123456, u.s.y);
    struct Holder h;
    h.tag = 9;
    h.u.whole = 65536 * 7 + 1;
    ASSERT(9, h.tag);
    ASSERT(1, h.u.c);
    ASSERT(7, h.u.parts.hi);
    ASSERT(1, h.u.parts.lo);
}

static void t_bitfields_in_union(void) {
    union UBits b;
    b.raw = 0x00050003u;
    ASSERT(3, b.f.lo);
    ASSERT(5, b.f.hi);
    b.f.lo = 0xABCD;
    ASSERT(0xABCD, b.raw & 0xFFFF);
    ASSERT(0x0005ABCDu, b.raw);
}

static void t_anonymous(void) {
    union UAnon u;
    u.both = 0;
    u.p = 4;
    u.q = 5;
    ASSERT(4, u.p);
    ASSERT(5, u.q);
    ASSERT(0x0000000500000004L, u.both);
}

static void t_big_union(void) {
    union UBig b;
    memset(&b, 0, sizeof b);
    b.c[23] = 'X';
    ASSERT('X', b.c[23]);
    b.i = 0x11223344;
    ASSERT(0x44, b.c[0]);
    ASSERT('X', b.c[23]);
    ASSERT(0x11, b.c[3]);
}

static void t_union_copy(void) {
    union U1 x;
    union U1 y;
    x.i = 1234;
    y = x;
    ASSERT(1234, y.i);
    y.c[0] = 0;
    ASSERT(1234, x.i);
    ASSERT(1024, y.i);
}

int main(void) {
    t_size();
    t_shared_storage();
    t_punning();
    t_initializers();
    t_functions();
    t_nested();
    t_arrays_and_structs();
    t_bitfields_in_union();
    t_anonymous();
    t_big_union();
    t_union_copy();
    printf("OK\n");
    return 0;
}
