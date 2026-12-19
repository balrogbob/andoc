/* Calling convention: aggregates by value (small, HFA, mixed-class and
 * memory-class shapes) as arguments (alone, after many register arguments so
 * they spill), as return values, in callbacks the host helper calls, and in
 * variadic calls. The helper (abi_helper.c) is built by the host compiler, so
 * every disagreement with the host ABI shows up here. */
#include "test.h"
#include "abi_helper.h"

/* andoc-side implementations used as callbacks by the helper */
static long cb_ints_ll(long a, long b, long c, long d, long e, long f, S_ll s, long g) {
    return a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + s.a * 7 + s.b * 8 + g * 9;
}
static long cb_ints_lll(long a, long b, long c, long d, long e, long f, long g, long h,
                        S_lll s, long k) {
    return a + b + c + d + e + f + g * 2 + h * 3 + s.a * 4 + s.b * 5 + s.c * 6 + k * 7;
}
static double cb_dbl_fff(double a, double b, double c, double d, double e, double f,
                         double g, double h, S_fff s) {
    return a + b + c + d + e + f + g * 2 + h * 3 + s.a * 4 + s.b * 5 + s.c * 6;
}
static double cb_spill_d3(long a, long b, long c, long d, long e, long f, long g, long h,
                          S_d3 s, double x) {
    return a + b + c + d + e + f + g + h + s.a[0] + s.a[1] * 10 + s.a[2] * 100 + x * 1000;
}
static double cb_spill_f4(long a, long b, long c, long d, long e, long f, long g, long h,
                          long i, S_f4 s) {
    return a + b + c + d + e + f + g + h + i * 2 + s.a[0] + s.a[3] * 1000;
}
static double cb_mixed(int a, double b, S_dd s, char c, double d) {
    return a + b * 2 + s.a * 3 + s.b * 4 + c * 5 + d * 6;
}
static S_ll cb_ret_ll_impl(long x) { S_ll r = { x, x + 1 }; return r; }
static S_dd cb_ret_dd_impl(double x) { S_dd r = { x, x * 2 }; return r; }
static S_fff cb_ret_fff_impl(float x) { S_fff r = { x, x + 1, x + 2 }; return r; }
static S_lll cb_ret_lll_impl(long x) { S_lll r = { x, x + 1, x + 2 }; return r; }
static S_c3 cb_ret_c3_impl(int x) { S_c3 r = { { (char)x, (char)(x + 1), (char)(x + 2) } }; return r; }
static S_d3 cb_ret_d3_impl(double x) { S_d3 r = { { x, x * 2, x * 3 } }; return r; }
static S_f4 cb_ret_f4_impl(float x) { S_f4 r = { { x, x + 1, x + 2, x + 3 } }; return r; }
static S_ld cb_ret_ld_impl(double x) { S_ld r = { (long)x, x * 3 }; return r; }
static S_dl cb_ret_dl_impl(double x) { S_dl r = { x, 5 }; return r; }
static S_mixarr cb_ret_mixarr_impl(int x) {
    S_mixarr r = { x, { 'v', 'w', 'x', 'y', 'z' }, (short)x };
    return r;
}
static U_if cb_ret_union_impl(int x) { U_if u; u.i = x * 2; return u; }
static S_cd cb_ret_cd_impl(double x) { S_cd r = { 'k', x }; return r; }
static S_ifd cb_ret_ifd_impl(int x) { S_ifd r = { x, 2.0f, 0.5 }; return r; }
static int cb_c_impl(S_c s) { return s.c + 1; }

/* andoc-defined functions with the same shapes, called from andoc */
static S_ll a_ll(S_ll v) { v.a += 1; v.b += 1; return v; }
static S_lll a_lll(S_lll v) { v.c = v.a + v.b; return v; }
static S_fff a_fff(S_fff v) { v.b = v.a * 2; return v; }
static S_d3 a_d3(S_d3 v) { v.a[2] = v.a[0] + v.a[1]; return v; }
static S_c3 a_c3(S_c3 v) { v.a[0] = v.a[2]; return v; }
static S_ld a_ld(S_ld v) { v.d = (double)v.l; return v; }
static double a_mix_many(int a, int b, int c, int d, int e, int f, int g, int h, S_dd s,
                         S_fff t, S_ll u) {
    return a + b + c + d + e + f + g + h + s.a + s.b + t.a + t.b + t.c + u.a + u.b;
}

static void t_arg_small(void) {
    ASSERT(7, h_c((S_c){ 7 }));
    ASSERT(34, h_sc((S_sc){ 3, 4 }));
    ASSERT(506, h_ii((S_ii){ 5, 6 }));
    ASSERT(5006, h_ll((S_ll){ 5, 6 }));
    ASSERT(10203, h_lll((S_lll){ 1, 2, 3 }));
    ASSERT_DBL(2.5, h_d((S_d){ 1.25 }));
    ASSERT_DBL(12, h_ff((S_ff){ 1.0f, 2.0f }));
    ASSERT_DBL(123, h_fff((S_fff){ 1, 2, 3 }));
    ASSERT_DBL(17.5, h_dd((S_dd){ 1.5, 2.5 }));
    ASSERT_DBL(31.5, h_dl((S_dl){ 1.5, 3 }));
    ASSERT_DBL(29, h_ld((S_ld){ 4, 2.5 }));
    ASSERT_DBL(200.5, h_fi((S_fi){ 0.5f, 2 }));
}

static void t_arg_aggregates(void) {
    ASSERT(123, h_c3((S_c3){ { 1, 2, 3 } }));
    ASSERT_DBL(4321, h_f4((S_f4){ { 1, 2, 3, 4 } }));
    ASSERT_DBL(321, h_d3((S_d3){ { 1, 2, 3 } }));
    ASSERT_DBL(4321, h_d4((S_d4){ { 1, 2, 3, 4 } }));
    ASSERT(303071, h_mixarr((S_mixarr){ 2, { 'a', 'b', 'c', 'd', 'e' }, 3 }));
    ASSERT(77, h_union_if((U_if){ .i = 77 }));
    ASSERT_DBL(2.5, h_union_dlc((U_dlc){ .d = 2.5 }));
    ASSERT(30, h_cd((S_cd){ 10, 2.5 }));
    ASSERT_DBL(21.5, h_fd((S_fd){ 1.5f, 2.0 }));
    ASSERT_DBL(31, h_ifd((S_ifd){ 1, 0.5f, 0.25 }));
    ASSERT(901, h_c9((S_c9){ { 1, 2, 3, 4, 5, 6, 7, 8, 9 } }));
}

static void t_arg_after_registers(void) {
    ASSERT(285, h_ints_then_ll(1, 2, 3, 4, 5, 6, (S_ll){ 7, 8 }, 9));
    ASSERT(295, h_ints_then_lll(1, 2, 3, 4, 5, 6, 7, 8, (S_lll){ 9, 10, 11 }, 12));
    ASSERT_DBL(91, h_dbl_then_fff(1, 2, 3, 4, 5, 6, 7, 8, (S_fff){ 1, 2, 3 }));
    ASSERT_DBL(58.5, h_mixed_dd(1, 2.0, (S_dd){ 1.5, 2.5 }, 3, 4.0));
    ASSERT_DBL(857, h_spill_d3(1, 2, 3, 4, 5, 6, 7, 8, (S_d3){ { 1, 2, 3 } }, 0.5));
    ASSERT_DBL(4055, h_spill_f4(1, 2, 3, 4, 5, 6, 7, 8, 9, (S_f4){ { 1, 2, 3, 4 } }));
    ASSERT(1059, h_spill_c3(1, 2, 3, 4, 5, 6, 7, 8, (S_c3){ { 1, 2, 3 } }, 4));
}

static void t_return_small(void) {
    ASSERT(5, r_c(5).c);
    ASSERT(12, r_sc(4).s);
    ASSERT(5, r_sc(4).c);
    ASSERT(6, r_ii(3).b);
    ASSERT(3, r_ii(3).a);
    ASSERT(-10, r_ll(10).b);
    ASSERT(10, r_ll(10).a);
    ASSERT(7, r_lll(5).c);
    ASSERT_DBL(1.5, r_d(3.0).d);
    ASSERT_DBL(4, r_ff(2.0f).b);
    ASSERT_DBL(3, r_fff(1.0f).c);
    ASSERT_DBL(8, r_dd(2.0).b);
    ASSERT_DBL(77, r_dl(4.0).l);
    ASSERT_DBL(3, r_ld(3.0).d);
    ASSERT_DBL(9, r_fi(1.5f).i);
}

static void t_return_aggregates(void) {
    S_c3 c3 = r_c3(10);
    ASSERT(12, c3.a[2]);
    ASSERT_DBL(4, r_f4(1.0f).a[3]);
    ASSERT_DBL(6, r_d3(2.0).a[2]);
    ASSERT_DBL(4, r_d4(1.0).a[3]);
    S_mixarr m = r_mixarr(7);
    ASSERT(7, m.n);
    ASSERT('l', m.tag[4]);
    ASSERT(7, m.x);
    ASSERT(99, r_union_if(99).i);
    ASSERT_DBL(0.75, r_union_dlc(0.75).d);
    ASSERT('q', r_cd(3.0).c);
    ASSERT_DBL(3, r_cd(3.0).d);
    ASSERT_DBL(1, r_fd(0.5f).d);
    ASSERT_DBL(1.5, r_ifd(2).b);
    ASSERT_DBL(0.5, r_ifd(2).c);
    ASSERT(12, r_c9(10).c[2]);
    ASSERT(18, r_c9(10).c[8]);
}

static void t_callbacks(void) {
    ASSERT(321, cb_call_ints_ll(cb_ints_ll, 10));
    ASSERT(186, cb_call_ints_lll(cb_ints_lll, 2));
    ASSERT_DBL(80.5, cb_call_dbl_fff(cb_dbl_fff, 0.5));
    ASSERT_DBL(857, cb_call_spill_d3(cb_spill_d3));
    ASSERT_DBL(4055, cb_call_spill_f4(cb_spill_f4));
    ASSERT_DBL(58.5, cb_call_mixed(cb_mixed));
    ASSERT(34, cb_ret_ll(cb_ret_ll_impl, 3));
    ASSERT_DBL(301.5, cb_ret_dd(cb_ret_dd_impl, 1.5));
    ASSERT_DBL(432, cb_ret_fff(cb_ret_fff_impl, 2.0f));
    ASSERT(654, cb_ret_lll(cb_ret_lll_impl, 4));
    ASSERT(321, cb_ret_c3(cb_ret_c3_impl, 1));
    ASSERT_DBL(160.5, cb_ret_d3(cb_ret_d3_impl, 0.5));
    ASSERT_DBL(4321, cb_ret_f4(cb_ret_f4_impl, 1.0f));
    ASSERT_DBL(62, cb_ret_ld(cb_ret_ld_impl, 2.0));
    ASSERT_DBL(51, cb_ret_dl(cb_ret_dl_impl, 1.0));
    ASSERT(401306, cb_ret_mixarr(cb_ret_mixarr_impl, 4));
    ASSERT(66, cb_ret_union(cb_ret_union_impl, 33));
    ASSERT(147, cb_ret_cd(cb_ret_cd_impl, 4.5));
    ASSERT_DBL(73, cb_ret_ifd(cb_ret_ifd_impl, 3));
    ASSERT(43, cb_c(cb_c_impl));
}

static void t_andoc_to_andoc(void) {
    S_ll ll = a_ll((S_ll){ 1, 2 });
    ASSERT(2, ll.a);
    ASSERT(3, ll.b);
    S_lll lll = a_lll((S_lll){ 1, 2, 0 });
    ASSERT(3, lll.c);
    S_fff fff = a_fff((S_fff){ 1.5f, 0, 9 });
    ASSERT_DBL(3, fff.b);
    ASSERT_DBL(9, fff.c);
    S_d3 d3 = a_d3((S_d3){ { 1, 2, 0 } });
    ASSERT_DBL(3, d3.a[2]);
    S_c3 c3 = a_c3((S_c3){ { 1, 2, 9 } });
    ASSERT(9, c3.a[0]);
    S_ld ld = a_ld((S_ld){ 6, 0 });
    ASSERT_DBL(6, ld.d);
    ASSERT_DBL(3 + 4 + 5 + 6 + 7 + 8 + 9 + 10 + 0.5 + 0.25 + 1 + 2 + 3 + 4 + 5,
               a_mix_many(3, 4, 5, 6, 7, 8, 9, 10, (S_dd){ 0.5, 0.25 }, (S_fff){ 1, 2, 3 },
                          (S_ll){ 4, 5 }));
}

static void t_variadic_host(void) {
    ASSERT(18, v_ints(3, 1L, 2L, 3L));
    ASSERT_DBL(43, v_mixed(2, 1, 1.5, 2, 2.5));
    ASSERT(14, v_struct(2, (S_ll){ 1, 2 }, (S_ll){ 3, 4 }));
    ASSERT_DBL(64, v_dbl_struct(2, (S_dd){ 1, 2 }, (S_dd){ 3, 4 }));
}

int main(void) {
    t_arg_small();
    t_arg_aggregates();
    t_arg_after_registers();
    t_return_small();
    t_return_aggregates();
    t_callbacks();
    t_andoc_to_andoc();
    t_variadic_host();
    printf("OK\n");
    return 0;
}
