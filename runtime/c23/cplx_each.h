/* cplx_each.h - includes CPLX_FILE for double and long double, with
 *   T, F(name)   the type and the name of its function
 *   K, E_K, E_MK an integer below log(largest value), exp(K), exp(-K)
 *   PI_HI + PI_LO, LN2_HI + LN2_LO
 *   EPS          distance from 1 to the next value
 *   MAX, MIN     largest and smallest normal value
 *   SQRT_MAX, SQRT_MIN  powers of two near their square roots
 *   TANH_ONE     tanh(x) rounds to 1 from here on
 * and the helpers of cplx_t.h. */
#define T double
#define F(n) n
#define K 708.0
#define E_K 0x1.586f6bf260cf1p+1021
#define E_MK 0x1.7c8ab2288c9abp-1022
#define PI_HI 0x1.921fb54442d18p+1
#define PI_LO 0x1.1a62633145c07p-53
#define LN2_HI 0x1.62e42fefa39efp-1
#define LN2_LO 0x1.abc9e3b39803fp-56
#define EPS 0x1p-52
#define MAX __DBL_MAX__
#define MIN __DBL_MIN__
#define SQRT_MAX 0x1p511
#define SQRT_MIN 0x1p-511
#define TANH_ONE 22
#define T_(n) n##_d
#include "cplx_t.h"
#include CPLX_FILE
#undef T
#undef F
#undef K
#undef E_K
#undef E_MK
#undef PI_HI
#undef PI_LO
#undef LN2_HI
#undef LN2_LO
#undef EPS
#undef MAX
#undef MIN
#undef SQRT_MAX
#undef SQRT_MIN
#undef TANH_ONE
#undef T_

#if __LDBL_MANT_DIG__ != 53
#define T long double
#define F(n) n##l
#define K 11355.0L
#if __LDBL_MANT_DIG__ == 113
#define E_K 0x1.be6616da801429b1f558961dbd27p+16381L
#define E_MK 0x1.259ef1570032b38931df9c2dc574p-16382L
#define PI_HI 0x1.921fb54442d18469898cc51701b8p+1L
#define PI_LO 0x1.cd129024e088a67cc74020bbea64p-114L
#define LN2_HI 0x1.62e42fefa39ef35793c7673007e6p-1L
#define LN2_LO (-0x1.2a17e1979b31ace93a4ebe5d148fp-117L)
#define EPS 0x1p-112L
#define TANH_ONE 41
#else
#define E_K 0x1.be6616da801429b2p+16381L
#define E_MK 0x1.259ef1570032b38ap-16382L
#define PI_HI 0x1.921fb54442d1846ap+1L
#define PI_LO (-0x1.d9cceba3f91f1976p-65L)
#define LN2_HI 0x1.62e42fefa39ef358p-1L
#define LN2_LO (-0x1.b0e2633fe0684a86p-67L)
#define EPS 0x1p-63L
#define TANH_ONE 24
#endif
#define MAX __LDBL_MAX__
#define MIN __LDBL_MIN__
#define SQRT_MAX 0x1p8191L
#define SQRT_MIN 0x1p-8191L
#define T_(n) n##_l
#include "cplx_t.h"
#include CPLX_FILE
#undef T
#endif
