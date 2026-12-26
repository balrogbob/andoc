// vex.c - the VEX prefix of AVX instructions, for both x86_64 back ends.
#include "insn.h"

// Whether the SSE instruction pfx 0F op reads its destination, so that the VEX
// form has another operand for that. mem: the last operand is in memory.
bool vex_reads_dst(int pfx, uint8_t op, bool mem) {
  bool scalar = pfx == 0xF2 || pfx == 0xF3;
  switch (op) {
  case 0x10: case 0x11:                       // movss xmm, xmm keeps the other lanes
    return scalar && !mem;
  case 0x12: case 0x16:                       // movlps, movhps, movhlps, movlhps
    return !scalar;
  case 0x13: case 0x17: case 0x28: case 0x29: case 0x2B: case 0x2C: case 0x2D: case 0x2E: case 0x2F: case 0x50:
  case 0x5B: case 0x6E: case 0x6F: case 0x70: case 0x7E: case 0x7F: case 0xC5: case 0xD6: case 0xD7: case 0xE6:
  case 0xE7: case 0xF0:
    return false;
  case 0x51: case 0x52: case 0x53: case 0x5A:
    return scalar;
  default:                                    // 71 to 73, the shifts by a constant, too
    return true;
  }
}

// Writes the prefix of an instruction of the opcode map (1: 0F, 2: 0F 38,
// 3: 0F 3A). src: the register of the additional operand, or 0 if there is none.
void vex_prefix(ByteBuf *b, int pfx, int map, bool w, bool wide, int src, int reg, int index, int base) {
  int pp = pfx == 0x66 ? 1 : pfx == 0xF3 ? 2 : pfx == 0xF2 ? 3 : 0;
  int last = (~src & 15) << 3 | wide << 2 | pp, r = (~reg & 8) << 4;
  if (map == 1 && !w && !(index & 8) && !(base & 8)) {
    buf_u8(b, 0xC5);
    buf_u8(b, (uint8_t)(r | last));
    return;
  }
  buf_u8(b, 0xC4);
  buf_u8(b, (uint8_t)(r | (~index & 8) << 3 | (~base & 8) << 2 | map));
  buf_u8(b, (uint8_t)(w << 7 | last));
}
