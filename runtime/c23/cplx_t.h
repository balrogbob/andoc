/* cplx_t.h - helpers for one type, included by cplx_each.h. */
typedef T _Complex T_(cplx);

#define CT T_(cplx)
#define cx T_(cx)
#define parts T_(parts)
#define mag T_(mag)
#define is_inf T_(is_inf)
#define two_sum T_(two_sum)
#define unit_distance T_(unit_distance)

static inline CT cx(T re, T im) { return __builtin_complex(re, im); }
static inline void parts(CT z, T *re, T *im) {
  *re = __real__ z;
  *im = __imag__ z;
}
static inline T mag(T x) { return F(copysign)(x, 1); }
static inline int is_inf(T x) { return mag(x) == (T)__builtin_huge_vall(); }

/* a + b exactly, as the rounded sum and what it lacks */
static inline T two_sum(T a, T b, T *err) {
  T s = a + b;
  T t = s - a;
  *err = (a - (s - t)) + (b - t);
  return s;
}

/* x*x + y*y - 1 without loss from cancellation; x and y so that the squares do
 * not overflow. */
static inline T unit_distance(T x, T y) {
  T v[5];
  v[0] = x * x;
  v[1] = y * y;
  v[2] = F(fma)(x, x, -v[0]);
  v[3] = F(fma)(y, y, -v[1]);
  v[4] = -1;
  /* Each pass moves the sum up into v[4] and leaves the rounding errors. */
  for (int pass = 0; pass < 3; pass++)
    for (int i = 0; i < 4; i++)
      v[i + 1] = two_sum(v[i + 1], v[i], &v[i]);
  return v[4] + (v[3] + (v[2] + (v[1] + v[0])));
}
