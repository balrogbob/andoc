// dwarf.h - reading the encoded values of .eh_frame and .gcc_except_table.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { PE_OMIT = 0xff, PE_INDIRECT = 0x80, PE_PCREL = 0x10, PE_DATAREL = 0x30, PE_ALIGNED = 0x50 };

#define READ(name, type)                       \
  static inline type name(const uint8_t **p) { \
    type v;                                    \
    __builtin_memcpy(&v, *p, sizeof v);        \
    *p += sizeof v;                            \
    return v;                                  \
  }
READ(read_u8, uint8_t)
READ(read_s8, int8_t)
READ(read_u16, uint16_t)
READ(read_s16, int16_t)
READ(read_u32, uint32_t)
READ(read_s32, int32_t)
READ(read_u64, uint64_t)
#undef READ

static inline uint64_t read_uleb(const uint8_t **p) {
  uint64_t v = 0;
  int shift = 0;
  uint8_t b;
  do {
    b = *(*p)++;
    if (shift < 64)
      v |= (uint64_t)(b & 0x7f) << shift;
    shift += 7;
  } while (b & 0x80);
  return v;
}

static inline int64_t read_sleb(const uint8_t **p) {
  uint64_t v = 0;
  int shift = 0;
  uint8_t b;
  do {
    b = *(*p)++;
    if (shift < 64)
      v |= (uint64_t)(b & 0x7f) << shift;
    shift += 7;
  } while (b & 0x80);
  if (shift < 64 && b & 0x40)
    v |= ~(uint64_t)0 << shift;
  return (int64_t)v;
}

// A value with encoding enc (DW_EH_PE_*). data is the base of PE_DATAREL.
// Values that are 0 in the file stay 0.
static uint64_t read_encoded(const uint8_t **p, uint8_t enc, uint64_t data) {
  if (enc == PE_OMIT)
    return 0;
  if (enc == PE_ALIGNED) {
    *p = (const uint8_t *)(((uintptr_t)*p + 7) & ~(uintptr_t)7);
    return read_u64(p);
  }
  uint64_t at = (uintptr_t)*p, v;
  switch (enc & 0x0f) {
  case 0x01: v = read_uleb(p); break;
  case 0x02: v = read_u16(p); break;
  case 0x03: v = read_u32(p); break;
  case 0x09: v = (uint64_t)read_sleb(p); break;
  case 0x0a: v = (uint64_t)(int64_t)read_s16(p); break;
  case 0x0b: v = (uint64_t)(int64_t)read_s32(p); break;
  default: v = read_u64(p); break;   // absptr, udata8, sdata8
  }
  if (v == 0)
    return 0;
  if ((enc & 0x70) == PE_PCREL)
    v += at;
  else if ((enc & 0x70) == PE_DATAREL)
    v += data;
  if (enc & PE_INDIRECT)
    v = *(uint64_t *)v;
  return v;
}
