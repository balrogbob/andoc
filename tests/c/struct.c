/* Structs: layout, nesting, anonymous members, copies, arrays of structs,
 * flexible array members, bit-fields of every kind, packing and alignment
 * attributes, #pragma pack. */
#include "test.h"

struct A { char c; int i; short s; };
struct B { char c; double d; char e; };
struct C { short s; char c; long l; };
struct Empty { };
struct Nested { struct A a; struct C c[2]; char tail; };
struct Outer {
    int a;
    struct { int b; int c; };
    union { long d; float e; };
};
struct Flex { int n; char data[]; };
struct PackedP { char c; int i; } __attribute__((packed));
struct Aligned16 { int x; } __attribute__((aligned(16)));
struct MemberAligned { char c; int i __attribute__((aligned(8))); };

#pragma pack(push, 1)
struct P1 { char c; short s; int i; };
#pragma pack(pop)

#pragma pack(push, 2)
struct P2 { char c; int i; };
#pragma pack(pop)

#pragma pack(1)
struct P3 { char a; long b; char c; };
#pragma pack()

struct Bits1 { unsigned a : 3; unsigned b : 5; int c : 4; };
struct Straddle8 { unsigned char a : 4; unsigned char b : 6; };
struct Straddle32 { int a : 20; int b : 20; };
struct Signed { int a : 3; int b : 5; long c : 40; };
struct ZeroWidth { unsigned a : 3; unsigned : 0; unsigned b : 4; };
struct Unnamed { unsigned a : 2; unsigned : 6; unsigned b : 8; };
struct PackedBits { unsigned char a : 3; unsigned int b : 27; unsigned char c : 2; } __attribute__((packed));
struct BoolBits { _Bool f : 1; unsigned g : 7; };
struct LongBits { unsigned long lo : 40; unsigned long hi : 24; };
struct Bits1Packed { unsigned a : 3; unsigned b : 5; int c : 4; } __attribute__((packed));

struct Pair { int x, y; };
struct Big { long v[10]; char tag; };

static struct A make_a(int v) {
    struct A r;
    r.c = (char)v;
    r.i = v * 100;
    r.s = (short)(v + 1);
    return r;
}

static struct Pair swap_pair(struct Pair p) {
    struct Pair r;
    r.x = p.y;
    r.y = p.x;
    return r;
}

static struct Big make_big(long base) {
    struct Big b;
    int i;
    for (i = 0; i < 10; i++) b.v[i] = base + i;
    b.tag = 'T';
    return b;
}

static unsigned long raw_bits(const void *p, int n) {
    unsigned long v = 0;
    memcpy(&v, p, (unsigned long)n);
    return v;
}

static void t_layout(void) {
    ASSERT(12, sizeof(struct A));
    ASSERT(4, __builtin_offsetof(struct A, i));
    ASSERT(8, __builtin_offsetof(struct A, s));
    ASSERT(24, sizeof(struct B));
    ASSERT(8, __builtin_offsetof(struct B, d));
    ASSERT(16, __builtin_offsetof(struct B, e));
    ASSERT(16, sizeof(struct C));
    ASSERT(2, __builtin_offsetof(struct C, c));
    ASSERT(8, __builtin_offsetof(struct C, l));
    ASSERT(0, sizeof(struct Empty));
    ASSERT(8, _Alignof(struct B));
    ASSERT(4, _Alignof(struct A));
    ASSERT(56, sizeof(struct Nested));
    ASSERT(16, __builtin_offsetof(struct Nested, c));
    ASSERT(48, __builtin_offsetof(struct Nested, tail));
    ASSERT(24, sizeof(struct Outer));
    ASSERT(4, __builtin_offsetof(struct Outer, b));
    ASSERT(8, __builtin_offsetof(struct Outer, c));
    ASSERT(16, __builtin_offsetof(struct Outer, d));
    ASSERT(4, sizeof(struct Flex));
    ASSERT(4, __builtin_offsetof(struct Flex, data));
    ASSERT(5, sizeof(struct PackedP));
    ASSERT(1, __builtin_offsetof(struct PackedP, i));
    ASSERT(16, sizeof(struct Aligned16));
    ASSERT(16, _Alignof(struct Aligned16));
    ASSERT(16, sizeof(struct MemberAligned));
    ASSERT(8, __builtin_offsetof(struct MemberAligned, i));
}

static void t_pragma_pack(void) {
    ASSERT(7, sizeof(struct P1));
    ASSERT(1, __builtin_offsetof(struct P1, s));
    ASSERT(3, __builtin_offsetof(struct P1, i));
    ASSERT(6, sizeof(struct P2));
    ASSERT(2, __builtin_offsetof(struct P2, i));
    ASSERT(10, sizeof(struct P3));
    ASSERT(1, __builtin_offsetof(struct P3, b));
    ASSERT(9, __builtin_offsetof(struct P3, c));
    ASSERT(24, sizeof(struct B));
    ASSERT(8, _Alignof(struct B));
}

static void t_bitfield_layout(void) {
    ASSERT(4, sizeof(struct Bits1));
    ASSERT(2, sizeof(struct Straddle8));
    ASSERT(8, sizeof(struct Straddle32));
    ASSERT(8, sizeof(struct Signed));
    ASSERT(8, sizeof(struct ZeroWidth));
    ASSERT(4, sizeof(struct Unnamed));
    ASSERT(4, sizeof(struct PackedBits));
    ASSERT(4, sizeof(struct BoolBits));
    ASSERT(8, sizeof(struct LongBits));
    ASSERT(2, sizeof(struct Bits1Packed));
}

static void t_bitfield_values(void) {
    struct Bits1 b;
    memset(&b, 0, sizeof b);
    b.a = 5;
    b.b = 17;
    b.c = -3;
    ASSERT(5, b.a);
    ASSERT(17, b.b);
    ASSERT(-3, b.c);
    ASSERT(3469, raw_bits(&b, 4));
    b.a = 0;
    ASSERT(3464, raw_bits(&b, 4));
    b.a = 8;
    ASSERT(0, b.a);
    ASSERT(3464, raw_bits(&b, 4));
}

static void t_bitfield_straddle(void) {
    struct Straddle8 s;
    memset(&s, 0, sizeof s);
    s.a = 15;
    s.b = 63;
    ASSERT(15, s.a);
    ASSERT(63, s.b);
    ASSERT(0x0F, raw_bits(&s, 1));
    ASSERT(0x3F, raw_bits((char *)&s + 1, 1));
    struct Straddle32 w;
    memset(&w, 0, sizeof w);
    w.a = -1;
    w.b = 0x7FFFF;
    ASSERT(-1, w.a);
    ASSERT(0x7FFFF, w.b);
    ASSERT(0xFFFFF, raw_bits(&w, 4));
    ASSERT(0x7FFFF, raw_bits((char *)&w + 4, 4));
}

static void t_signed_bitfields(void) {
    struct Signed s;
    s.a = -4;
    s.b = -1;
    s.c = -5;
    ASSERT(-4, s.a);
    ASSERT(-1, s.b);
    ASSERT(-5, s.c);
    s.a = 3;
    s.b = -16;
    s.c = 1099511627775L;
    ASSERT(3, s.a);
    ASSERT(-16, s.b);
    ASSERT(-1, s.c);
    s.c = 549755813888L;
    ASSERT(-549755813888L, s.c);
}

static void t_unsigned_bitfields(void) {
    struct Bits1 b;
    memset(&b, 0, sizeof b);
    b.a = 7;
    b.b = 31;
    b.c = 7;
    ASSERT(7, b.a);
    ASSERT(31, b.b);
    ASSERT(7, b.c);
    b.a = 8;
    ASSERT(0, b.a);
    struct LongBits lb;
    memset(&lb, 0, sizeof lb);
    lb.lo = 0xFFFFFFFFFFul;
    lb.hi = 0x123456;
    ASSERT_U(0xFFFFFFFFFFul, lb.lo);
    ASSERT_U(0x123456, lb.hi);
    ASSERT_U(0x123456FFFFFFFFFFul, raw_bits(&lb, 8));
    struct BoolBits bb;
    bb.f = 1;
    bb.g = 127;
    ASSERT(1, bb.f);
    ASSERT(127, bb.g);
    bb.f = 0;
    ASSERT(0, bb.f);
    ASSERT(127, bb.g);
}

static void t_bitfield_packed_values(void) {
    struct PackedBits p;
    memset(&p, 0, sizeof p);
    p.a = 6;
    p.b = 0x5555555;
    p.c = 2;
    ASSERT(6, p.a);
    ASSERT(0x5555555, p.b);
    ASSERT(2, p.c);
    ASSERT(6 | (0x5555555UL << 3) | (2UL << 30), raw_bits(&p, 4));
    struct Bits1Packed q;
    q.a = 1;
    q.b = 2;
    q.c = -1;
    ASSERT(1, q.a);
    ASSERT(2, q.b);
    ASSERT(-1, q.c);
}

static void t_bitfield_zero_and_unnamed(void) {
    struct ZeroWidth z;
    memset(&z, 0, sizeof z);
    z.a = 5;
    z.b = 9;
    ASSERT(5, z.a);
    ASSERT(9, z.b);
    ASSERT(9, raw_bits((char *)&z + 4, 4));
    struct Unnamed u;
    memset(&u, 0, sizeof u);
    u.a = 3;
    u.b = 200;
    ASSERT(3, u.a);
    ASSERT(200, u.b);
    ASSERT(0x3 | (200UL << 8), raw_bits(&u, 4));
}

static void t_bitfield_arith(void) {
    struct Bits1 b;
    b.a = 2;
    b.b = 3;
    b.c = 1;
    ASSERT(5, b.a + b.b);
    b.b += 9;
    ASSERT(12, b.b);
    b.b++;
    ASSERT(13, b.b);
    ASSERT(14, ++b.b);
    b.c = 7;
    ASSERT(7, b.c);
    ASSERT(1, b.c > 0);
}

static void t_copy_and_assign(void) {
    struct A x = make_a(3);
    struct A y;
    ASSERT(3, x.c);
    ASSERT(300, x.i);
    ASSERT(4, x.s);
    y = x;
    ASSERT(300, y.i);
    y.i = 1;
    ASSERT(300, x.i);
    ASSERT(0, memcmp(&x, &x, sizeof x));
    struct Pair p = { 1, 2 };
    struct Pair q = swap_pair(p);
    ASSERT(2, q.x);
    ASSERT(1, q.y);
    ASSERT(1, p.x);
    struct Big big = make_big(1000);
    struct Big copy = big;
    ASSERT(1009, copy.v[9]);
    ASSERT('T', copy.tag);
    ASSERT(0, memcmp(&big, &copy, sizeof big));
    copy.v[0] = -1;
    ASSERT(1000, big.v[0]);
    ASSERT(1, make_big(5).v[2] == 7);
    ASSERT(5, make_big(5).v[0]);
}

static void t_arrays_of_structs(void) {
    struct Pair arr[3] = { { 1, 2 }, { 3, 4 }, { 5, 6 } };
    int i, sum = 0;
    for (i = 0; i < 3; i++) sum += arr[i].x * arr[i].y;
    ASSERT(2 + 12 + 30, sum);
    struct Pair *pp = arr + 1;
    ASSERT(3, pp->x);
    ASSERT(6, (pp + 1)->y);
    ASSERT(4, (*pp).y);
    ASSERT(2, (int)((char *)&arr[2] - (char *)&arr[1]) / 4);
    struct Pair local[2];
    local[1] = arr[2];
    ASSERT(6, local[1].y);
    struct Nested n;
    memset(&n, 0, sizeof n);
    n.c[1].s = 77;
    n.tail = 'z';
    ASSERT(77, n.c[1].s);
    ASSERT(0, n.c[0].s);
    ASSERT('z', n.tail);
    n.a = make_a(9);
    ASSERT(9, n.a.c);
    ASSERT(902, n.a.i + 2);
}

static void t_flexible(void) {
    static long store[8];
    struct Flex *f = (struct Flex *)store;
    f->n = 3;
    f->data[0] = 'a';
    f->data[1] = 'b';
    f->data[2] = 0;
    ASSERT(3, f->n);
    ASSERT(0, strcmp(f->data, "ab"));
    ASSERT(4, __builtin_offsetof(struct Flex, data));
    ASSERT(1, (char *)f->data == (char *)f + 4);
}

static void t_anonymous_members(void) {
    struct Outer o;
    o.a = 1;
    o.b = 2;
    o.c = 3;
    o.d = 40;
    ASSERT(1, o.a);
    ASSERT(2, o.b);
    ASSERT(3, o.c);
    ASSERT(40, o.d);
    o.e = 1.5f;
    ASSERT(1, o.e == 1.5f);
    ASSERT(3, o.c);
}

static void t_alignment_attrs(void) {
    struct Aligned16 al;
    struct MemberAligned ma;
    ASSERT(0, (long)&al % 16);
    ASSERT(0, (long)&ma.i % 8);
    struct PackedP pk;
    pk.c = 'p';
    pk.i = 0x01020304;
    ASSERT(0x04, ((unsigned char *)&pk)[1]);
    ASSERT(0x01, ((unsigned char *)&pk)[4]);
}

static void t_struct_pointers(void) {
    struct Pair arr[2] = { { 7, 8 }, { 9, 10 } };
    struct Pair *p = &arr[0];
    p->x += 1;
    ASSERT(8, arr[0].x);
    ASSERT(10, (&arr[1])->y);
    struct Nested n;
    struct Nested *np = &n;
    np->a.s = -9;
    ASSERT(-9, n.a.s);
    ASSERT(1, sizeof(*np) == sizeof(struct Nested));
}

int main(void) {
    t_layout();
    t_pragma_pack();
    t_bitfield_layout();
    t_bitfield_values();
    t_bitfield_straddle();
    t_signed_bitfields();
    t_unsigned_bitfields();
    t_bitfield_packed_values();
    t_bitfield_zero_and_unnamed();
    t_bitfield_arith();
    t_copy_and_assign();
    t_arrays_of_structs();
    t_flexible();
    t_anonymous_members();
    t_alignment_attrs();
    t_struct_pointers();
    printf("OK\n");
    return 0;
}
