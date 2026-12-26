/* What the <arm_neon.h> and <arm_acle.h> of gcc 13 to 15 lack, for the expected results of tests/simd/arm64.py. */
#ifndef __A64
#define CVT(r)                                                                               \
  static inline int64_t vcvt##r##s_s64_f32(float32_t a) { return vcvt##r##d_s64_f64(a); }     \
  static inline uint64_t vcvt##r##s_u64_f32(float32_t a) { return vcvt##r##d_u64_f64(a); }    \
  static inline int32_t vcvt##r##d_s32_f64(float64_t a) { return vqmovnd_s64(vcvt##r##d_s64_f64(a)); } \
  static inline uint32_t vcvt##r##d_u32_f64(float64_t a) { return vqmovnd_u64(vcvt##r##d_u64_f64(a)); }
CVT()
CVT(n)
CVT(m)
CVT(p)
CVT(a)
/* gcc 13 makes fmaxnm and fminnm of these two, which treat a NaN in another way. */
#define vmaxh_f16(a, b) vget_lane_f16(vmax_f16(vdup_n_f16(a), vdup_n_f16(b)), 0)
#define vminh_f16(a, b) vget_lane_f16(vmin_f16(vdup_n_f16(a), vdup_n_f16(b)), 0)
/* These two are fused, but in gcc's header only as long as -ffp-contract allows it. */
#define vfma_n_f64(a, b, c) vfma_f64(a, b, vdup_n_f64(c))
#define vfms_n_f64(a, b, c) vfms_f64(a, b, vdup_n_f64(c))
#define vldap1_lane_u64 vld1_lane_u64
#define vldap1_lane_s64 vld1_lane_s64
#define vldap1_lane_f64 vld1_lane_f64
#define vldap1_lane_p64 vld1_lane_p64
#define vldap1q_lane_u64 vld1q_lane_u64
#define vldap1q_lane_s64 vld1q_lane_s64
#define vldap1q_lane_f64 vld1q_lane_f64
#define vldap1q_lane_p64 vld1q_lane_p64
#define vstl1_lane_u64 vst1_lane_u64
#define vstl1_lane_s64 vst1_lane_s64
#define vstl1_lane_f64 vst1_lane_f64
#define vstl1_lane_p64 vst1_lane_p64
#define vstl1q_lane_u64 vst1q_lane_u64
#define vstl1q_lane_s64 vst1q_lane_s64
#define vstl1q_lane_f64 vst1q_lane_f64
#define vstl1q_lane_p64 vst1q_lane_p64
#endif

#if !defined(__ARM_ACLE_FN)
static inline unsigned __clz(uint32_t x) { return x ? __builtin_clz(x) : 32; }
static inline unsigned __clzl(unsigned long x) { return x ? __builtin_clzl(x) : 64; }
static inline unsigned __clzll(uint64_t x) { return x ? __builtin_clzl(x) : 64; }
static inline unsigned __cls(uint32_t x) { return __builtin_clrsb(x); }
static inline unsigned __clsl(unsigned long x) { return __builtin_clrsbl(x); }
static inline unsigned __clsll(uint64_t x) { return __builtin_clrsbl(x); }
static inline uint64_t __rbitll(uint64_t x) {
  uint64_t r = 0;
  for (int i = 0; i < 64; i++)
    r |= (x >> i & 1) << (63 - i);
  return r;
}
static inline unsigned long __rbitl(unsigned long x) { return __rbitll(x); }
static inline uint32_t __rbit(uint32_t x) { return __rbitll(x) >> 32; }
static inline uint64_t __rev16ll(uint64_t x) { return (x & 0xff00ff00ff00ff) << 8 | (x >> 8 & 0xff00ff00ff00ff); }
static inline unsigned long __rev16l(unsigned long x) { return __rev16ll(x); }
static inline uint32_t __rev16(uint32_t x) { return __rev16ll(x); }
static inline int16_t __revsh(int16_t x) { return __builtin_bswap16(x); }
static inline uint32_t __ror(uint32_t x, uint32_t n) { return n %= 32, n ? x >> n | x << (32 - n) : x; }
static inline uint64_t __rorll(uint64_t x, uint32_t n) { return n %= 64, n ? x >> n | x << (64 - n) : x; }
static inline unsigned long __rorl(unsigned long x, uint32_t n) { return __rorll(x, n); }
static inline double __rintn(double x) { return __builtin_roundeven(x); }
static inline float __rintnf(float x) { return __builtin_roundevenf(x); }
#if __GNUC__ < 14
static inline double __fma(double x, double y, double z) { return __builtin_fma(x, y, z); }
static inline float __fmaf(float x, float y, float z) { return __builtin_fmaf(x, y, z); }
#endif
#endif
