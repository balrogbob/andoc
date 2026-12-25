/* What gcc 13's <arm_neon.h> lacks, for the expected results of tests/simd/arm64.py. */
#if !defined(__A64) && __GNUC__ < 15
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
