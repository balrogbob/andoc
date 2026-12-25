/* gnu.c - GNU's vectors without intrinsics: fades one image into another and
   counts bright points. The same source for all machines. */
#include "bench.h"

#define N 8192
const char name[] = "gnu";
const size_t work = N;
typedef uint8_t u8x16 __attribute__((vector_size(16)));
typedef uint16_t u16x8 __attribute__((vector_size(16)));
typedef uint32_t u32x4 __attribute__((vector_size(16)));
static u8x16 a[N / 16], b[N / 16], d[N / 16];

void setup(void) {
  fill(a, sizeof a);
  fill((char *)b + 7, sizeof b - 7);
}

uint64_t run(void) {
  u32x4 count = {0};
  for (size_t i = 0; i < N / 16; i++) {
    u16x8 x = (u16x8)a[i], y = (u16x8)b[i];
    u16x8 even = ((x & 255) * 90 + (y & 255) * 166) >> 8;
    u16x8 odd = (x >> 8) * 90 + (y >> 8) * 166;
    d[i] = (u8x16)(even | (odd & 0xff00));
    u16x8 bright = (u16x8)(d[i] > 200) & 0x0101;
    count += (u32x4)((bright + (bright >> 8)) & 255);
  }
  count = (count & 0xffff) + (count >> 16);
  return count[0] + count[1] + count[2] + count[3] + ((uint64_t)((u32x4)d[77])[2] << 32);
}
