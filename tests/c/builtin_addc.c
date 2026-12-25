/* __builtin_addc and __builtin_subc with their suffixes. */
#include "test.h"

#define TRY(TY, S) \
  do { \
    TY v[] = {0, 1, (TY)-1, (TY)-2, (TY)((TY)1 << (sizeof(TY) * 8 - 1))}; \
    for (int i = 0; i < 5; i++) \
      for (int j = 0; j < 5; j++) \
        for (int c = 0; c < 2; c++) { \
          TY o, o2; \
          TY r = __builtin_addc##S(v[i], v[j], c, &o), r2 = __builtin_subc##S(v[i], v[j], c, &o2); \
          TY s = v[i] + v[j], s2 = v[i] - v[j]; \
          int q = s < v[i] || (TY)(s + c) < s, q2 = v[i] < v[j] || s2 < (TY)c; \
          ASSERT(1, r == (TY)(s + c) && o == q && r2 == (TY)(s2 - c) && o2 == q2); \
        } \
  } while (0)

int main(void) {
  TRY(unsigned char, b);
  TRY(unsigned short, s);
  TRY(unsigned, );
  TRY(unsigned long, l);
  TRY(unsigned long long, ll);
  int n = 0;
  unsigned long k = 7;
  ASSERT(6, (int)__builtin_addcl(n += 3, 2, 1, &k));
  ASSERT(3, n);
  ASSERT(0, (int)k);
#if !__has_builtin(__builtin_addcll) || !__has_builtin(__builtin_subc)
  ASSERT(1, 0);
#endif
  printf("OK\n");
  return 0;
}
