/*
 * AndoC runtime: multiplication and division of complex numbers for one real
 * type (C11 Annex G.5.1). The file that includes this defines
 *   T          the real type
 *   CX_MUL, CX_DIV   the names of the functions
 *   CX_BITS    a union of T `v` and integers through which CX_EXP and CX_SIGN work
 *   CX_EXP(u)  the biased exponent field of u.v, CX_SET(u, e) a positive power
 *              of two with that field, CX_SIGN(u) nonzero for a negative u.v
 *   CX_BIAS, CX_PREC (significand bits), CX_SAFE (a power of two s such that
 *              squares and products of numbers from 1/s to s stay normal)
 *   CX_WIDE    optional: a type with twice the range and precision
 */

static int cx_finite(T x) { return x - x == 0; }
static int cx_nan(T x) { return x != x; }
static int cx_inf(T x) { return !cx_finite(x) && !cx_nan(x); }
static T cx_abs(T x) { return x < 0 ? -x : x; }
static T cx_inf_value(void) { return (T)__builtin_inff(); }

/* 1 or 0 with the sign of x. */
static T cx_box(T x, int one) {
    CX_BITS u;
    T r = one ? 1 : 0;
    u.v = x;
    return CX_SIGN(u) ? -r : r;
}

/* The exponent of a finite x that is not 0; subnormal numbers get the lowest. */
static int cx_exponent(T x) {
    CX_BITS u;
    int e;
    if (x == 0 || !cx_finite(x))
        return -100000;
    u.v = x;
    e = (int)CX_EXP(u);
    if (e == 0) {
        CX_BITS s;
        CX_SET(s, CX_BIAS + CX_PREC);
        u.v = x * s.v;
        e = (int)CX_EXP(u) - CX_PREC;
    }
    return e - CX_BIAS;
}

/* x * 2^n. The steps down stop short of the subnormal numbers, to round once. */
static T cx_scale(T x, int n) {
    CX_BITS u;
    if (x == 0 || !cx_finite(x))
        return x;
    while (n > CX_BIAS && cx_finite(x)) {
        CX_SET(u, 2 * CX_BIAS);
        x *= u.v;
        n -= CX_BIAS;
    }
    while (n < 1 - CX_BIAS && x != 0) {
        CX_SET(u, 1 + CX_PREC);
        x *= u.v;
        n += CX_BIAS - 1 - CX_PREC;
    }
    if (n > CX_BIAS || n < 1 - CX_BIAS)
        return x;   /* already infinite or zero */
    CX_SET(u, CX_BIAS + n);
    return x * u.v;
}

/* (a + bi) * (c + di) */
T _Complex CX_MUL(T a, T b, T c, T d) {
    T ac = a * c, bd = b * d, ad = a * d, bc = b * c;
    T x = ac - bd, y = ad + bc;
    if (cx_nan(x) && cx_nan(y)) {
        int ab = cx_inf(a) || cx_inf(b), cd = cx_inf(c) || cx_inf(d);
        if (ab || cd || cx_inf(ac) || cx_inf(bd) || cx_inf(ad) || cx_inf(bc)) {
            /* An infinite factor, or an overflow: the product is infinite. */
            if (ab) {
                a = cx_box(a, cx_inf(a));
                b = cx_box(b, cx_inf(b));
            }
            if (cd) {
                c = cx_box(c, cx_inf(c));
                d = cx_box(d, cx_inf(d));
            }
            if (cx_nan(a)) a = cx_box(a, 0);
            if (cx_nan(b)) b = cx_box(b, 0);
            if (cx_nan(c)) c = cx_box(c, 0);
            if (cx_nan(d)) d = cx_box(d, 0);
            x = cx_inf_value() * (a * c - b * d);
            y = cx_inf_value() * (a * d + b * c);
        }
    }
    return __builtin_complex(x, y);
}

/* (a + bi) / (c + di) */
T _Complex CX_DIV(T a, T b, T c, T d) {
#ifndef CX_WIDE
    T n = cx_abs(a) > cx_abs(b) ? cx_abs(a) : cx_abs(b);
#endif
    T m = cx_abs(c) > cx_abs(d) ? cx_abs(c) : cx_abs(d);
    T x, y;
#ifdef CX_WIDE
    /* None of the products overflows, vanishes or is rounded. */
    CX_WIDE den = (CX_WIDE)c * c + (CX_WIDE)d * d;
    x = (T)(((CX_WIDE)a * c + (CX_WIDE)b * d) / den);
    y = (T)(((CX_WIDE)b * c - (CX_WIDE)a * d) / den);
#else
    if (n <= CX_SAFE && (n >= 1 / CX_SAFE || n == 0) && m <= CX_SAFE && m >= 1 / CX_SAFE) {
        T den = c * c + d * d;
        x = (a * c + b * d) / den;
        y = (b * c - a * d) / den;
    } else {
        /* Take the exponents out of both numbers: the larger part of each is
         * then in [1, 2), so that nothing overflows, and a product that
         * underflows is next to one that does not. */
        int ea = cx_exponent(a), eb = cx_exponent(b), ec = cx_exponent(c), ed = cx_exponent(d);
        int t = ea > eb ? ea : eb, s = ec > ed ? ec : ed;
        T as = cx_scale(a, -t), bs = cx_scale(b, -t), cs = cx_scale(c, -s), ds = cx_scale(d, -s);
        T den;
        if (!cx_finite(n)) {   /* an infinity times a vanished part is no NaN */
            CX_BITS tiny;
            CX_SET(tiny, 1);
            if (cs == 0 && c != 0)
                cs = cx_box(c, 1) * tiny.v;
            if (ds == 0 && d != 0)
                ds = cx_box(d, 1) * tiny.v;
        }
        den = cs * cs + ds * ds;
        x = cx_scale((as * cs + bs * ds) / den, t - s);
        y = cx_scale((bs * cs - as * ds) / den, t - s);
    }
#endif
    if (cx_nan(x) && cx_nan(y)) {
        if (c == 0 && d == 0 && (!cx_nan(a) || !cx_nan(b))) {
            T inf = cx_box(c, 1) * cx_inf_value();
            x = inf * a;
            y = inf * b;
        } else if ((cx_inf(a) || cx_inf(b)) && cx_finite(c) && cx_finite(d)) {
            a = cx_box(a, cx_inf(a));
            b = cx_box(b, cx_inf(b));
            c = cx_scale(c, -cx_exponent(m));   /* no overflow in the sums */
            d = cx_scale(d, -cx_exponent(m));
            x = cx_inf_value() * (a * c + b * d);
            y = cx_inf_value() * (b * c - a * d);
        } else if ((cx_inf(c) || cx_inf(d)) && cx_finite(a) && cx_finite(b)) {
            c = cx_box(c, cx_inf(c));
            d = cx_box(d, cx_inf(d));
            x = 0 * (a * c + b * d);
            y = 0 * (b * c - a * d);
        }
    }
    return __builtin_complex(x, y);
}
