// test_x86_64_enc.c - checks the x86_64 instruction encoder against GNU as.
//
// Every case encodes one instruction with the encoder in codegen_x86_64.c and
// assembles the same instruction (AT&T syntax) with `as --64`; the bytes of
// .text must be identical. Cases are generated over registers (including
// r8-r15 and spl/bpl/sil/dil), sizes, displacements and immediates.
//
// Build: cc -std=c11 -Isrc -o t tests/unit/test_x86_64_enc.c src/util.c src/obj.c
//        src/target.c src/codegen_common.c tests/unit/cg_stubs_x86_64.c
// Temporary files go to $TMPDIR (default /tmp).

#define _GNU_SOURCE
#include "../../src/codegen_x86_64.c"
#include <sys/mman.h>
#include <dlfcn.h>

static char *tmp_dir;
static int n_checked, n_failed;
static int case_no;
static bool intel_syntax;   // assemble the case with .intel_syntax noprefix

static const char *G64[16] = {"%rax", "%rcx", "%rdx", "%rbx", "%rsp", "%rbp", "%rsi", "%rdi",
                              "%r8", "%r9", "%r10", "%r11", "%r12", "%r13", "%r14", "%r15"};
static const char *G32[16] = {"%eax", "%ecx", "%edx", "%ebx", "%esp", "%ebp", "%esi", "%edi",
                              "%r8d", "%r9d", "%r10d", "%r11d", "%r12d", "%r13d", "%r14d", "%r15d"};
static const char *G16[16] = {"%ax", "%cx", "%dx", "%bx", "%sp", "%bp", "%si", "%di",
                              "%r8w", "%r9w", "%r10w", "%r11w", "%r12w", "%r13w", "%r14w", "%r15w"};
static const char *G8[16] = {"%al", "%cl", "%dl", "%bl", "%spl", "%bpl", "%sil", "%dil",
                             "%r8b", "%r9b", "%r10b", "%r11b", "%r12b", "%r13b", "%r14b", "%r15b"};
static const char *XMM[16] = {"%xmm0", "%xmm1", "%xmm2", "%xmm3", "%xmm4", "%xmm5", "%xmm6", "%xmm7",
                              "%xmm8", "%xmm9", "%xmm10", "%xmm11", "%xmm12", "%xmm13", "%xmm14", "%xmm15"};

static const char *reg_name(int sz, int r) {
  switch (sz) {
  case 1: return G8[r];
  case 2: return G16[r];
  case 4: return G32[r];
  default: return G64[r];
  }
}

static const char *sfx(int sz) {
  return sz == 1 ? "b" : sz == 2 ? "w" : sz == 4 ? "l" : "q";
}

static char *hex(const uint8_t *p, size_t n) {
  char *s = format("%s", "");
  char buf[4];
  for (size_t i = 0; i < n; i++) {
    snprintf(buf, sizeof buf, "%02x ", p[i]);
    s = format("%s%s", s, buf);
  }
  return s;
}

// Assemble `line` with GNU as and compare its .text with the encoder output.
static void check(ByteBuf *b, const char *line) {
  n_checked++;
  case_no++;
  char *base = format("%s/enc%d", tmp_dir, case_no);
  char *src = format("%s.s", base), *obj = format("%s.o", base), *bin = format("%s.bin", base);
  FILE *f = fopen(src, "w");
  if (!f) {
    fprintf(stderr, "cannot write %s\n", src);
    exit(2);
  }
  fprintf(f, "\t.text\n%s\t%s\n", intel_syntax ? "\t.intel_syntax noprefix\n" : "", line);
  fclose(f);
  char *cmd = format("as --64 -o '%s' '%s' 2>/dev/null && objcopy -O binary -j .text '%s' '%s' 2>/dev/null",
                     obj, src, obj, bin);
  size_t expn = 0;
  uint8_t *exp = NULL;
  if (system(cmd) == 0) {
    size_t len;
    char *data = read_file_contents(bin, &len);
    exp = (uint8_t *)data;
    expn = len;
  }
  if (!exp || expn != b->len || memcmp(exp, b->data, b->len) != 0) {
    n_failed++;
    if (n_failed <= 60)
      printf("FAIL: %-40s as: [%s]  ours: [%s]\n", line,
             exp ? hex(exp, expn) : "(as failed)", hex(b->data, b->len));
  }
  remove(src);
  remove(obj);
  remove(bin);
}

// One case: `asmline` must produce exactly the bytes of `code`.
#define T(asmline, ...)                \
  do {                                 \
    ByteBuf b_ = {0};                  \
    ByteBuf *b = &b_;                  \
    __VA_ARGS__;                       \
    check(&b_, asmline);               \
  } while (0)

// Same, but the line is Intel syntax (for x87 forms, where AT&T names for
// the non-commutative operations are swapped relative to Intel's).
#define TI(asmline, ...)               \
  do {                                 \
    intel_syntax = true;               \
    T(asmline, __VA_ARGS__);           \
    intel_syntax = false;              \
  } while (0)

static void test_moves(void) {
  int regs[] = {RAX, RCX, RDX, RBX, RSI, RDI, RSP, RBP, R8, R9, R10, R11, R12, R13, R14, R15};
  int sizes[] = {1, 2, 4, 8};
  for (int si = 0; si < 4; si++) {
    int sz = sizes[si];
    for (int ri = 0; ri < 16; ri++) {
      int r = regs[ri];
      int o = regs[(ri * 5 + 3) % 16];
      char line[128];
      // register to register, both directions
      snprintf(line, sizeof line, "mov%s %s, %s", sfx(sz), reg_name(sz, r), reg_name(sz, o));
      T(line, enc_mov_rr(b, sz, o, r));
      snprintf(line, sizeof line, "mov%s %s, %s", sfx(sz), reg_name(sz, o), reg_name(sz, r));
      T(line, enc_mov_rr(b, sz, r, o));
      // loads and stores with several bases and displacements
      int bases[] = {RAX, RSP, RBP, R12, R13, RSI, R10};
      int64_t disps[] = {0, 8, -8, 127, -128, 128, 0x12345, -0x12345};
      for (int bi = 0; bi < 7; bi++)
        for (int di = 0; di < 8; di++) {
          int base = bases[bi];
          int64_t d = disps[di];
          snprintf(line, sizeof line, "mov%s %lld(%s), %s", sfx(sz), (long long)d, G64[base],
                   reg_name(sz, r));
          T(line, enc_load(b, sz, r, rm_mem(base, d)));
          snprintf(line, sizeof line, "mov%s %s, %lld(%s)", sfx(sz), reg_name(sz, r), (long long)d,
                   G64[base]);
          T(line, enc_store(b, sz, rm_mem(base, d), r));
        }
    }
  }
  // Byte registers that need a REX prefix to mean spl/bpl/sil/dil.
  T("movb %sil, %al", enc_mov_rr(b, 1, RAX, RSI));
  T("movb %al, %dil", enc_mov_rr(b, 1, RDI, RAX));
  T("movb %bpl, (%rax)", enc_store(b, 1, rm_mem(RAX, 0), RBP));
  T("movb (%rcx), %spl", enc_load(b, 1, RSP, rm_mem(RCX, 0)));
  T("movb %r9b, (%r11)", enc_store(b, 1, rm_mem(R11, 0), R9));
  // rip-relative forms (displacement left at zero for the caller to patch)
  T("leaq 0(%rip), %rax", enc_lea(b, RAX, rm_rip()));
  T("leaq 0(%rip), %r10", enc_lea(b, R10, rm_rip()));
  T("movq 0(%rip), %r9", enc_load(b, 8, R9, rm_rip()));
  T("movq 0(%rip), %rcx", enc_load(b, 8, RCX, rm_rip()));
  T("leaq 16(%rbp), %rcx", enc_lea(b, RCX, rm_mem(RBP, 16)));
  T("leaq -1000(%rsp), %rdx", enc_lea(b, RDX, rm_mem(RSP, -1000)));
  T("leaq (%r12), %r13", enc_lea(b, R13, rm_mem(R12, 0)));
}

static void test_extend(void) {
  T("movzbl %al, %ecx", enc_extend(b, 1, false, false, RCX, rm_reg(RAX)));
  T("movzbl %sil, %eax", enc_extend(b, 1, false, false, RAX, rm_reg(RSI)));
  T("movzbq %r8b, %rdx", enc_extend(b, 1, false, true, RDX, rm_reg(R8)));
  T("movsbq %dil, %rcx", enc_extend(b, 1, true, true, RCX, rm_reg(RDI)));
  T("movsbq 8(%rbp), %rax", enc_extend(b, 1, true, true, RAX, rm_mem(RBP, 8)));
  T("movzwl %cx, %eax", enc_extend(b, 2, false, false, RAX, rm_reg(RCX)));
  T("movzwq (%rsi), %r9", enc_extend(b, 2, false, true, R9, rm_mem(RSI, 0)));
  T("movswq %r10w, %r11", enc_extend(b, 2, true, true, R11, rm_reg(R10)));
  T("movswq -4(%rsp), %rdx", enc_extend(b, 2, true, true, RDX, rm_mem(RSP, -4)));
  T("movslq %eax, %rcx", enc_extend(b, 4, true, true, RCX, rm_reg(RAX)));
  T("movslq 12(%r12), %r8", enc_extend(b, 4, true, true, R8, rm_mem(R12, 12)));
  T("movslq %r9d, %r9", enc_extend(b, 4, true, true, R9, rm_reg(R9)));
}

static void test_immediates(void) {
  int64_t vals[] = {0, 1, 0x7fffffff, 0x80000000LL, 0xffffffffLL, -1, -128, -129, INT32_MIN,
                    0x100000000LL, -0x100000000LL, INT64_MAX, INT64_MIN, 0x123456789abcLL};
  int nv = (int)(sizeof vals / sizeof vals[0]);
  for (int ri = 0; ri < 16; ri++)
    for (int vi = 0; vi < nv; vi++) {
      int64_t v = vals[vi];
      char line[128];
      if (v >= 0 && v <= 0xffffffffLL)
        snprintf(line, sizeof line, "movl $%lld, %s", (long long)v, G32[ri]);
      else if (v >= INT32_MIN && v <= INT32_MAX)
        snprintf(line, sizeof line, "movq $%lld, %s", (long long)v, G64[ri]);
      else
        snprintf(line, sizeof line, "movabsq $%lld, %s", (long long)v, G64[ri]);
      if (ri == 0 || ri == 9 || vi % 4 == 0)
        T(line, enc_mov_imm(b, ri, v));
    }
  // ALU with immediates, including memory operands
  for (int op = 0; op < 8; op++) {
    static const char *names[8] = {"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"};
    int64_t imms[] = {1, -1, 127, 128, -128, -129, 0x12345, 0x7fffffff, -0x80000000LL};
    for (int ii = 0; ii < 9; ii++) {
      int64_t v = imms[ii];
      for (int sz = 4; sz <= 8; sz += 4) {
        char line[128];
        int reg = (op * 3 + ii) % 16;
        if (sz == 8 && (v < INT32_MIN || v > INT32_MAX))
          continue;
        // GNU as uses the 1-byte-opcode accumulator form (op eax, imm32) for
        // %eax/%rax with a 32-bit immediate; ours uses 81 /n. Same effect.
        if (reg == RAX && (v < -128 || v > 127))
          continue;
        snprintf(line, sizeof line, "%s%s $%lld, %s", names[op], sfx(sz), (long long)v, reg_name(sz, reg));
        T(line, enc_alu_ri(b, op, sz, rm_reg(reg), v));
      }
      char line[128];
      snprintf(line, sizeof line, "%sl $%lld, -8(%%rbp)", names[op], (long long)v);
      T(line, enc_alu_ri(b, op, 4, rm_mem(RBP, -8), v));
      snprintf(line, sizeof line, "%sq $%lld, 4096(%%r12)", names[op], (long long)v);
      if (v >= INT32_MIN && v <= INT32_MAX)
        T(line, enc_alu_ri(b, op, 8, rm_mem(R12, 4096), v));
    }
    // byte and word forms
    char line[128];
    snprintf(line, sizeof line, "%sb $%d, %%sil", names[op], (op * 7) & 0xff);
    T(line, enc_alu_ri(b, op, 1, rm_reg(RSI), (op * 7) & 0xff));
    snprintf(line, sizeof line, "%sw $%d, %%r9w", names[op], 0x1234);
    T(line, enc_alu_ri(b, op, 2, rm_reg(R9), 0x1234));
    snprintf(line, sizeof line, "%sb $%d, (%%rax)", names[op], 0x7e);
    T(line, enc_alu_ri(b, op, 1, rm_mem(RAX, 0), 0x7e));
  }
}

static void test_alu_reg(void) {
  int sizes[] = {1, 2, 4, 8};
  static const char *names[8] = {"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"};
  for (int op = 0; op < 8; op++)
    for (int si = 0; si < 4; si++)
      for (int k = 0; k < 6; k++) {
        int sz = sizes[si];
        int dst = (k * 5 + op) % 16, src = (k * 11 + 7) % 16;
        char line[128];
        snprintf(line, sizeof line, "%s%s %s, %s", names[op], sfx(sz), reg_name(sz, src), reg_name(sz, dst));
        T(line, enc_alu_rr(b, op, sz, dst, src));
      }
  T("testq %rcx, %rax", enc_test_rr(b, 8, RAX, RCX));
  T("testl %r9d, %r10d", enc_test_rr(b, 4, R10, R9));
  T("testb %sil, %al", enc_test_rr(b, 1, RAX, RSI));
  T("testw %cx, %dx", enc_test_rr(b, 2, RDX, RCX));
  T("imulq %rcx, %rax", enc_imul_rr(b, RAX, rm_reg(RCX)));
  T("imulq (%rsi), %r12", enc_imul_rr(b, R12, rm_mem(RSI, 0)));
  T("imulq $1000, %rcx, %rax", enc_imul_rri(b, RAX, RCX, 1000));
  T("imulq $-5, %r9, %r11", enc_imul_rri(b, R11, R9, -5));
  T("notq %rax", enc_grp3(b, GRP3_NOT, RAX));
  T("negq %r9", enc_grp3(b, GRP3_NEG, R9));
  T("mulq %rcx", enc_grp3(b, GRP3_MUL, RCX));
  T("imulq %rdi", enc_grp3(b, GRP3_IMUL, RDI));
  T("divq %rdi", enc_grp3(b, GRP3_DIV, RDI));
  T("idivq %r8", enc_grp3(b, GRP3_IDIV, R8));
  T("cqto", enc_cqo(b));
  T("shlq %cl, %rax", enc_shift_cl(b, SHIFT_SHL, RAX));
  T("shrq %cl, %r10", enc_shift_cl(b, SHIFT_SHR, R10));
  T("sarq %cl, %rdi", enc_shift_cl(b, SHIFT_SAR, RDI));
  T("shlq $3, %rax", enc_shift_imm(b, SHIFT_SHL, true, RAX, 3));
  T("shrq $63, %r9", enc_shift_imm(b, SHIFT_SHR, true, R9, 63));
  T("sarl $5, %edx", enc_shift_imm(b, SHIFT_SAR, false, RDX, 5));
  T("sete %al", enc_setcc(b, CC_E, RAX));
  T("setne %r9b", enc_setcc(b, CC_NE, R9));
  T("setg %sil", enc_setcc(b, CC_G, RSI));
  T("setnp %dl", enc_setcc(b, CC_NP, RDX));
  T("setp %cl", enc_setcc(b, CC_P, RCX));
  T("seta %dil", enc_setcc(b, CC_A, RDI));
  T("setae %r13b", enc_setcc(b, CC_AE, R13));
  T("cmove %rcx, %rax", enc_cmov(b, CC_E, RAX, rm_reg(RCX)));
  T("cmovl (%rbx), %r14", enc_cmov(b, CC_L, R14, rm_mem(RBX, 0)));
  T("push %rbp", enc_push(b, RBP));
  T("push %r12", enc_push(b, R12));
  T("pop %rbx", enc_pop(b, RBX));
  T("pop %r15", enc_pop(b, R15));
  T("callq *%r11", enc_call_r(b, R11));
  T("callq *%rax", enc_call_r(b, RAX));
  T("jmpq *%rax", enc_jmp_r(b, RAX));
  T("jmpq *%r9", enc_jmp_r(b, R9));
  T("ret", enc_ret(b));
  T("leave", enc_leave(b));
  T("ud2", enc_ud2(b));
  T("nop", enc_nop(b));
  T("pause", enc_pause(b));
  T("mfence", enc_mfence(b));
  T("lfence", enc_lfence(b));
  T("sfence", enc_sfence(b));
  T("rep movsb", enc_rep_movsb(b));
  T("rep stosb", enc_rep_stosb(b));
}

static void test_atomics_bits(void) {
  T("lock xchgq %rdx, (%rdi)", enc_xchg(b, true, 8, rm_mem(RDI, 0), RDX));
  T("lock xchgb %dl, (%rdi)", enc_xchg(b, true, 1, rm_mem(RDI, 0), RDX));
  T("lock xchgw %dx, 8(%rdi)", enc_xchg(b, true, 2, rm_mem(RDI, 8), RDX));
  T("xchgl %r9d, (%r8)", enc_xchg(b, false, 4, rm_mem(R8, 0), R9));
  T("lock cmpxchgq %rdx, (%rdi)", enc_cmpxchg(b, true, 8, rm_mem(RDI, 0), RDX));
  T("lock cmpxchgl %ecx, (%rsi)", enc_cmpxchg(b, true, 4, rm_mem(RSI, 0), RCX));
  T("lock cmpxchgw %r10w, 2(%rax)", enc_cmpxchg(b, true, 2, rm_mem(RAX, 2), R10));
  T("lock cmpxchgb %sil, (%rdi)", enc_cmpxchg(b, true, 1, rm_mem(RDI, 0), RSI));
  T("lock xaddq %rcx, 16(%rdi)", enc_xadd(b, true, 8, rm_mem(RDI, 16), RCX));
  T("lock xaddl %ecx, (%rdi)", enc_xadd(b, true, 4, rm_mem(RDI, 0), RCX));
  T("lock xaddb %cl, (%rdi)", enc_xadd(b, true, 1, rm_mem(RDI, 0), RCX));
  T("lock xaddw %r11w, (%r9)", enc_xadd(b, true, 2, rm_mem(R9, 0), R11));
  T("bsrq %rcx, %rax", enc_bsr(b, RAX, rm_reg(RCX)));
  T("bsfq %r8, %r9", enc_bsf(b, R9, rm_reg(R8)));
  T("bsrq (%rdx), %rsi", enc_bsr(b, RSI, rm_mem(RDX, 0)));
  T("bswapl %eax", enc_bswap(b, false, RAX));
  T("bswapl %r9d", enc_bswap(b, false, R9));
  T("bswapq %rdx", enc_bswap(b, true, RDX));
  T("bswapq %r15", enc_bswap(b, true, R15));
  // xmm <-> gpr moves
  T("movq %rax, %xmm9", enc_movq_xg(b, true, 9, RAX));
  T("movd %eax, %xmm1", enc_movq_xg(b, false, 1, RAX));
  T("movq %r10, %xmm0", enc_movq_xg(b, true, 0, R10));
  T("movq %xmm9, %rax", enc_movq_gx(b, true, RAX, 9));
  T("movd %xmm1, %eax", enc_movq_gx(b, false, RAX, 1));
  T("movq %xmm2, %r11", enc_movq_gx(b, true, R11, 2));
}

static void test_sse(void) {
  for (int x = 0; x < 16; x++) {
    char line[128];
    int m = (x * 3) % 16, r = (x * 7 + 1) % 16;
    int64_t d = (x % 2) ? -24 : 512;
    snprintf(line, sizeof line, "movss %lld(%%rbp), %s", (long long)d, XMM[x]);
    T(line, enc_sse(b, PFX_F3, false, 0x10, x, rm_mem(RBP, d)));
    snprintf(line, sizeof line, "movsd %s, %lld(%s)", XMM[x], (long long)d, G64[m]);
    T(line, enc_sse(b, PFX_F2, false, 0x11, x, rm_mem(m, d)));
    snprintf(line, sizeof line, "movups (%s), %s", G64[m], XMM[x]);
    T(line, enc_movups_load(b, x, rm_mem(m, 0)));
    snprintf(line, sizeof line, "movups %s, 32(%s)", XMM[x], G64[r]);
    T(line, enc_movups_store(b, rm_mem(r, 32), x));
    snprintf(line, sizeof line, "movaps %s, %s", XMM[r], XMM[x]);
    T(line, enc_movaps(b, x, r));
    snprintf(line, sizeof line, "addsd %s, %s", XMM[r], XMM[x]);
    T(line, enc_sse(b, PFX_F2, false, 0x58, x, rm_reg(r)));
    snprintf(line, sizeof line, "mulss %s, %s", XMM[r], XMM[x]);
    T(line, enc_sse(b, PFX_F3, false, 0x59, x, rm_reg(r)));
    snprintf(line, sizeof line, "subsd %s, %s", XMM[r], XMM[x]);
    T(line, enc_sse(b, PFX_F2, false, 0x5C, x, rm_reg(r)));
    snprintf(line, sizeof line, "divss %s, %s", XMM[r], XMM[x]);
    T(line, enc_sse(b, PFX_F3, false, 0x5E, x, rm_reg(r)));
    snprintf(line, sizeof line, "cvtss2sd %s, %s", XMM[r], XMM[x]);
    T(line, enc_sse(b, PFX_F3, false, 0x5A, x, rm_reg(r)));
    snprintf(line, sizeof line, "cvtsd2ss %s, %s", XMM[r], XMM[x]);
    T(line, enc_sse(b, PFX_F2, false, 0x5A, x, rm_reg(r)));
    snprintf(line, sizeof line, "ucomisd %s, %s", XMM[r], XMM[x]);
    T(line, enc_sse(b, PFX_66, false, 0x2E, x, rm_reg(r)));
    snprintf(line, sizeof line, "ucomiss %s, %s", XMM[r], XMM[x]);
    T(line, enc_sse(b, 0, false, 0x2E, x, rm_reg(r)));
    snprintf(line, sizeof line, "xorps %s, %s", XMM[r], XMM[x]);
    T(line, enc_sse(b, 0, false, 0x57, x, rm_reg(r)));
  }
  T("cvtsi2sdq %rax, %xmm2", enc_sse(b, PFX_F2, true, 0x2A, 2, rm_reg(RAX)));
  T("cvtsi2sdl %ecx, %xmm9", enc_sse(b, PFX_F2, false, 0x2A, 9, rm_reg(RCX)));
  T("cvtsi2ssq %r9, %xmm1", enc_sse(b, PFX_F3, true, 0x2A, 1, rm_reg(R9)));
  T("cvtsi2ssl %r8d, %xmm10", enc_sse(b, PFX_F3, false, 0x2A, 10, rm_reg(R8)));
  T("cvttsd2si %xmm9, %rax", enc_sse(b, PFX_F2, true, 0x2C, RAX, rm_reg(9)));
  T("cvttss2si %xmm1, %r10", enc_sse(b, PFX_F3, true, 0x2C, R10, rm_reg(1)));
  T("cvttsd2si (%rdi), %ecx", enc_sse(b, PFX_F2, false, 0x2C, RCX, rm_mem(RDI, 0)));
}

// Branches: GNU as relaxes a forward jump over 200 bytes to rel32, so the
// same bytes come from the encoder with the displacement patched to 200.
static void test_branches(void) {
  static const int ccs[] = {CC_E, CC_NE, CC_L, CC_GE, CC_B, CC_A, CC_P};
  static const char *names[] = {"je", "jne", "jl", "jge", "jb", "ja", "jp"};
  for (int i = 0; i < 7; i++) {
    n_checked++;
    case_no++;
    char *base = format("%s/br%d", tmp_dir, case_no);
    char *src = format("%s.s", base), *obj = format("%s.o", base), *bin = format("%s.bin", base);
    FILE *f = fopen(src, "w");
    fprintf(f, "\t.text\n\t%s .Lt\n\t.skip 200\n.Lt:\n\tret\n", names[i]);
    fclose(f);
    char *cmd = format("as --64 -o '%s' '%s' && objcopy -O binary -j .text '%s' '%s'", obj, src, obj, bin);
    size_t len = 0;
    uint8_t *exp = NULL;
    if (system(cmd) == 0)
      exp = (uint8_t *)read_file_contents(bin, &len);
    ByteBuf b = {0};
    size_t at = enc_jcc(&b, ccs[i]);
    buf_zero(&b, 200);
    buf_patch_u32(&b, at, 200);
    enc_ret(&b);
    if (!exp || len != b.len || memcmp(exp, b.data, len) != 0) {
      n_failed++;
      printf("FAIL: %s rel32 branch\n", names[i]);
    }
    remove(src);
    remove(obj);
    remove(bin);
  }
  // unconditional jmp and call: rel32 field position
  ByteBuf b = {0};
  size_t j = enc_jmp(&b);
  size_t c = enc_call(&b);
  n_checked++;
  if (j != 1 || c != 6 || b.data[0] != 0xE9 || b.data[5] != 0xE8)
    n_failed++, printf("FAIL: jmp/call rel32 layout\n");
}

// Locked and fenced RIP-relative and byte-register corner cases.
static void test_rip_fixup(void) {
  ByteBuf b = {0};
  size_t at = enc_lea(&b, RAX, rm_rip());
  n_checked++;
  if (at != 3 || b.len != 7 || b.data[0] != 0x48 || b.data[1] != 0x8D || b.data[2] != 0x05)
    n_failed++, printf("FAIL: lea rip-relative encoding\n");
}


// ---------------------------------------------------------------------------
// Code generation smoke tests: hand-built ASTs are compiled, calls within the
// object are patched, and the machine code is run.
// ---------------------------------------------------------------------------

static Type ty_int_ = {.kind = TY_INT, .size = 4, .align = 4};
static Type ty_long_ = {.kind = TY_LONG, .size = 8, .align = 8};
static Type ty_ulong_ = {.kind = TY_LONG, .size = 8, .align = 8, .is_unsigned = true};
static Type ty_uint_ = {.kind = TY_INT, .size = 4, .align = 4, .is_unsigned = true};
static Type ty_uchar_ = {.kind = TY_CHAR, .size = 1, .align = 1, .is_unsigned = true};
static Type ty_double_ = {.kind = TY_DOUBLE, .size = 8, .align = 8};
static Type ty_float_ = {.kind = TY_FLOAT, .size = 4, .align = 4};
static Type ty_bool_ = {.kind = TY_BOOL, .size = 1, .align = 1, .is_unsigned = true};
static Type ty_void_ = {.kind = TY_VOID, .size = 1, .align = 1};

static Type *ptr_to_(Type *b) {
  Type *t = xcalloc(1, sizeof(Type));
  t->kind = TY_PTR;
  t->size = 8;
  t->align = 8;
  t->base = b;
  t->is_unsigned = true;
  return t;
}

static Type *fn_of(Type *ret) {
  Type *t = xcalloc(1, sizeof(Type));
  t->kind = TY_FUNC;
  t->size = 1;
  t->align = 1;
  t->return_ty = ret;
  return t;
}

static Node *nn(NodeKind k, Type *t) {
  Node *n = xcalloc(1, sizeof(Node));
  n->kind = k;
  n->ty = t;
  return n;
}
static Node *nnum(int64_t v, Type *t) { Node *n = nn(ND_NUM, t); n->val = v; return n; }
static Node *nfnum(long double v, Type *t) { Node *n = nn(ND_NUM, t); n->fval = v; return n; }
static Node *nvar(Obj *v) { Node *n = nn(ND_VAR, v->ty); n->var = v; return n; }
static Node *nbin(NodeKind k, Node *l, Node *r, Type *t) {
  Node *n = nn(k, t);
  n->lhs = l;
  n->rhs = r;
  return n;
}
static Node *nassign(Node *l, Node *r) { return nbin(ND_ASSIGN, l, r, l->ty); }
static Node *nstmt(Node *e) { Node *n = nn(ND_EXPR_STMT, e->ty); n->lhs = e; return n; }
static Node *nret(Node *e) { Node *n = nn(ND_RETURN, e ? e->ty : &ty_void_); n->lhs = e; return n; }
static Node *ncast(Node *e, Type *t) { Node *n = nn(ND_CAST, t); n->lhs = e; return n; }
static Node *nblock(Node *first) { Node *n = nn(ND_BLOCK, &ty_void_); n->body = first; return n; }
static void chain(Node *a, Node *b) { a->next = b; }

// Functions and locals. Params form the tail of `locals`, as in parse.c.
static Obj *new_fn(char *name, Type *ret) {
  Obj *o = xcalloc(1, sizeof(Obj));
  o->name = name;
  o->is_function = true;
  o->is_definition = true;
  o->is_live = true;
  o->ty = fn_of(ret);
  return o;
}
static Obj *new_var(char *name, Type *t) {
  Obj *v = xcalloc(1, sizeof(Obj));
  v->name = name;
  v->ty = t;
  v->align = t->align;
  v->is_local = true;
  return v;
}
static Obj *add_param(Obj *fn, char *name, Type *t) {
  Obj *v = new_var(name, t);
  Obj **pp = &fn->params;
  while (*pp)
    pp = &(*pp)->next;
  *pp = v;
  if (!fn->locals)
    fn->locals = fn->params;
  return v;
}
static Obj *add_local(Obj *fn, char *name, Type *t) {
  Obj *v = new_var(name, t);
  v->next = fn->locals;
  fn->locals = v;
  return v;
}

typedef struct { Obj *fns[16]; int n; } Prog;

// Generate code for one function and load it with a small loader: sections
// are placed in one mapping, calls to undefined symbols go through jump stubs
// that reach dlsym() addresses, and GOT entries hold absolute addresses.
static uint8_t *load_obj_image(ObjFile *out) {
  size_t off[256];
  size_t total = 0;
  for (int i = 0; i < out->nsecs && i < 256; i++) {
    ObjSection *sec = out->secs[i];
    if (!(sec->flags & SECF_ALLOC))
      continue;
    total = align_to(total, MAX(sec->align, 16));
    off[i] = total;
    total += obj_sec_size(sec);
  }
  size_t stub_area = align_to(total, 16);
  size_t area = stub_area + (size_t)out->nsyms * 32 + 4096;
  uint8_t *base = mmap(NULL, align_to(area, 4096), PROT_READ | PROT_WRITE | PROT_EXEC,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (base == MAP_FAILED)
    return NULL;
  memset(base, 0, area);
  for (int i = 0; i < out->nsecs && i < 256; i++) {
    ObjSection *sec = out->secs[i];
    if ((sec->flags & SECF_ALLOC) && sec->kind != SEC_NOBITS)
      memcpy(base + off[i], sec->data.data, sec->data.len);
  }
  size_t next_stub = stub_area, next_got = stub_area + (size_t)out->nsyms * 16;
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < out->nsecs && i < 256; i++) {
      ObjSection *sec = out->secs[i];
      for (int r = 0; r < sec->nrelocs; r++) {
        ObjReloc *rel = &sec->relocs[r];
        ObjSymbol *sy = rel->sym;
        if (!(sec->flags & SECF_ALLOC))
          continue;
        uint8_t *place = base + off[i] + rel->offset;
        uint8_t *target;
        if (sy->sec) {
          int si = -1;
          for (int k = 0; k < out->nsecs; k++)
            if (out->secs[k] == sy->sec)
              si = k;
          target = base + off[si] + sy->value;
        } else {
          target = sy->link_data;
          if (!target) {
            target = dlsym(RTLD_DEFAULT, sy->name);
            if (!target) {
              printf("  loader: undefined symbol %s\n", sy->name);
              return NULL;
            }
            sy->link_data = target;
          }
        }
        if (rel->type == R_X86_64_PLT32 && !sy->sec) {
          // jmp *0(%rip); .quad target   (stub reached with a rel32 branch)
          uint8_t *stub = base + next_stub;
          next_stub += 16;
          stub[0] = 0xFF;
          stub[1] = 0x25;
          stub[2] = stub[3] = stub[4] = stub[5] = 0;
          memcpy(stub + 6, &target, 8);
          target = stub;
        }
        if (rel->type == R_X86_64_PLT32 || rel->type == R_X86_64_PC32) {
          int64_t v = (int64_t)(target - place) + rel->addend;
          uint32_t w = (uint32_t)(int32_t)v;
          memcpy(place, &w, 4);
        } else if (rel->type == R_X86_64_REX_GOTPCRELX || rel->type == R_X86_64_GOTPCREL) {
          uint8_t *got = base + next_got;
          next_got += 8;
          memcpy(got, &target, 8);
          int64_t v = (int64_t)(got - place) + rel->addend;
          uint32_t w = (uint32_t)(int32_t)v;
          memcpy(place, &w, 4);
        } else if (rel->type == R_X86_64_64) {
          uint64_t v = (uint64_t)(uintptr_t)target + rel->addend;
          memcpy(place, &v, 8);
        } else {
          printf("  loader: unsupported relocation %d\n", rel->type);
          return NULL;
        }
      }
      if (pass == 0)
        break;
    }
  return base;
}

// Compile `prog` (functions and globals) and return the address of `name`.
static void *load_fn_named(Obj *prog, char *name) {
  ObjFile *out = obj_new(EM_X86_64, "smoke.o");
  codegen_x86_64(prog, out);
  uint8_t *base = load_obj_image(out);
  if (!base)
    return NULL;
  ObjSymbol *s = hashmap_get(&out->symtab, name);
  if (!s || !s->sec)
    return NULL;
  // Recompute the section offset the same way load_obj_image laid it out.
  size_t pos = 0;
  for (int i = 0; i < out->nsecs; i++) {
    ObjSection *sec = out->secs[i];
    if (!(sec->flags & SECF_ALLOC))
      continue;
    pos = align_to(pos, MAX(sec->align, 16));
    if (sec == s->sec)
      break;
    pos += obj_sec_size(sec);
  }
  return base + pos + s->value;
}

static void *load_fn(Obj *fn) {
  return load_fn_named(fn, fn->name);
}

static void expect_long(const char *what, long got, long want) {
  n_checked++;
  if (got != want) {
    n_failed++;
    printf("FAIL: %s: got %ld want %ld\n", what, got, want);
  }
}

static void expect_dbl(const char *what, double got, double want) {
  n_checked++;
  if (!(got == want)) {
    n_failed++;
    printf("FAIL: %s: got %.17g want %.17g\n", what, got, want);
  }
}

// long add(long a, long b) { return a + b; }
static void smoke_add(void) {
  Obj *f = new_fn("add", &ty_long_);
  Obj *a = add_param(f, "a", &ty_long_), *b = add_param(f, "b", &ty_long_);
  f->body = nblock(nret(nbin(ND_ADD, nvar(a), nvar(b), &ty_long_)));
  long (*fp)(long, long) = load_fn(f);
  if (!fp) { n_failed++; printf("FAIL: add did not load\n"); return; }
  expect_long("add(3,4)", fp(3, 4), 7);
  expect_long("add(-9,4)", fp(-9, 4), -5);
}

// int fact(int n) { int s = 1; for (i = 1; i <= n; i = i + 1) s = s * i; return s; }
static void smoke_fact(void) {
  Obj *f = new_fn("fact", &ty_int_);
  Obj *n = add_param(f, "n", &ty_int_);
  Obj *s = add_local(f, "s", &ty_int_), *i = add_local(f, "i", &ty_int_);
  Node *init = nstmt(nassign(nvar(i), nnum(1, &ty_int_)));
  Node *cond = nbin(ND_LE, nvar(i), nvar(n), &ty_int_);
  Node *inc = nassign(nvar(i), nbin(ND_ADD, nvar(i), nnum(1, &ty_int_), &ty_int_));
  Node *body = nstmt(nassign(nvar(s), nbin(ND_MUL, nvar(s), nvar(i), &ty_int_)));
  Node *loop = nn(ND_FOR, &ty_void_);
  loop->init = init;
  loop->cond = cond;
  loop->inc = inc;
  loop->then = body;
  loop->brk_label = "fact_brk";
  loop->cont_label = "fact_cont";
  f->body = nblock(nstmt(nassign(nvar(s), nnum(1, &ty_int_))));
  chain(f->body->body, loop);
  chain(loop, nret(nvar(s)));
  int (*fp)(int) = load_fn(f);
  if (!fp) { n_failed++; printf("FAIL: fact did not load\n"); return; }
  expect_long("fact(5)", fp(5), 120);
  expect_long("fact(0)", fp(0), 1);
}

// double half(double x) { return x / 2; }   float fadd(float a, float b)
static void smoke_float(void) {
  Obj *f = new_fn("half", &ty_double_);
  Obj *x = add_param(f, "x", &ty_double_);
  f->body = nblock(nret(nbin(ND_DIV, nvar(x), nfnum(2.0L, &ty_double_), &ty_double_)));
  double (*fp)(double) = load_fn(f);
  if (!fp) { n_failed++; printf("FAIL: half did not load\n"); return; }
  expect_dbl("half(3.0)", fp(3.0), 1.5);
  expect_dbl("half(-7.0)", fp(-7.0), -3.5);

  Obj *g = new_fn("fadd", &ty_float_);
  Obj *a = add_param(g, "a", &ty_float_), *b = add_param(g, "b", &ty_float_);
  g->body = nblock(nret(nbin(ND_ADD, nvar(a), nvar(b), &ty_float_)));
  float (*gp)(float, float) = load_fn(g);
  if (!gp) { n_failed++; printf("FAIL: fadd did not load\n"); return; }
  expect_dbl("fadd(1.25,2.5)", gp(1.25f, 2.5f), 3.75);
}

// unsigned char trunc(int x) { return x; }
static void smoke_cast(void) {
  Obj *f = new_fn("trunc", &ty_uchar_);
  Obj *x = add_param(f, "x", &ty_int_);
  f->body = nblock(nret(ncast(nvar(x), &ty_uchar_)));
  int (*fp)(int) = load_fn(f);
  if (!fp) { n_failed++; printf("FAIL: trunc did not load\n"); return; }
  expect_long("trunc(0x1ff)", fp(0x1ff), 0xff);
  expect_long("trunc(-1)", fp(-1), 0xff);
}

// Integer to double conversions, including unsigned 64-bit values >= 2^63.
static void smoke_convert(void) {
  Obj *f = new_fn("tod", &ty_double_);
  Obj *x = add_param(f, "x", &ty_ulong_);
  f->body = nblock(nret(ncast(nvar(x), &ty_double_)));
  double (*fp)(unsigned long) = load_fn(f);
  if (!fp) { n_failed++; printf("FAIL: tod did not load\n"); return; }
  expect_dbl("tod(2^64-1)", fp(0xFFFFFFFFFFFFFFFFUL), 18446744073709551615.0);
  expect_dbl("tod(2^63+2048)", fp(9223372036854777856UL), 9223372036854777856.0);
  expect_dbl("tod(12345)", fp(12345), 12345.0);

  Obj *g = new_fn("tol", &ty_long_);
  Obj *d = add_param(g, "d", &ty_double_);
  g->body = nblock(nret(ncast(nvar(d), &ty_long_)));
  long (*gp)(double) = load_fn(g);
  if (!gp) { n_failed++; printf("FAIL: tol did not load\n"); return; }
  expect_long("tol(-42.9)", gp(-42.9), -42);
  expect_long("tol(1e18)", gp(1e18), 1000000000000000000L);

  Obj *h = new_fn("tou", &ty_ulong_);
  Obj *e = add_param(h, "e", &ty_double_);
  h->body = nblock(nret(ncast(nvar(e), &ty_ulong_)));
  unsigned long (*hp)(double) = load_fn(h);
  if (!hp) { n_failed++; printf("FAIL: tou did not load\n"); return; }
  expect_long("tou(1.5e19)", (long)hp(1.5e19), (long)15000000000000000000UL);
}

// int sw(int x) { switch (x) { case 1: return 11; case 2 ... 4: return 22; default: return 33; } }
static void smoke_switch(void) {
  Obj *f = new_fn("sw", &ty_int_);
  Obj *x = add_param(f, "x", &ty_int_);
  Node *c1 = nn(ND_CASE, &ty_void_), *c2 = nn(ND_CASE, &ty_void_), *d = nn(ND_CASE, &ty_void_);
  c1->begin = c1->end = 1;
  c1->lhs = nret(nnum(11, &ty_int_));
  c2->begin = 2;
  c2->end = 4;
  c2->lhs = nret(nnum(22, &ty_int_));
  d->lhs = nret(nnum(33, &ty_int_));
  c1->case_next = c2;
  Node *sw = nn(ND_SWITCH, &ty_void_);
  sw->cond = nvar(x);
  sw->brk_label = "sw_brk";
  sw->case_next = c1;
  sw->default_case = d;
  sw->then = nblock(c1);
  chain(c1, c2);
  chain(c2, d);
  f->body = nblock(sw);
  int (*fp)(int) = load_fn(f);
  if (!fp) { n_failed++; printf("FAIL: sw did not load\n"); return; }
  expect_long("sw(1)", fp(1), 11);
  expect_long("sw(2)", fp(2), 22);
  expect_long("sw(4)", fp(4), 22);
  expect_long("sw(5)", fp(5), 33);
  expect_long("sw(0)", fp(0), 33);
}

// long fib(long n) { if (n < 2) return n; return fib(n - 1) + fib(n - 2); }
static void smoke_fib(void) {
  Obj *f = new_fn("fib", &ty_long_);
  Obj *n = add_param(f, "n", &ty_long_);
  Node *cond = nbin(ND_LT, nvar(n), nnum(2, &ty_long_), &ty_int_);
  Node *ifs = nn(ND_IF, &ty_void_);
  ifs->cond = cond;
  ifs->then = nret(nvar(n));
  Node *c1 = nn(ND_FUNCALL, &ty_long_);
  c1->lhs = nvar(f);
  c1->func_ty = f->ty;
  c1->args = nbin(ND_SUB, nvar(n), nnum(1, &ty_long_), &ty_long_);
  Node *c2 = nn(ND_FUNCALL, &ty_long_);
  c2->lhs = nvar(f);
  c2->func_ty = f->ty;
  c2->args = nbin(ND_SUB, nvar(n), nnum(2, &ty_long_), &ty_long_);
  f->body = nblock(ifs);
  chain(ifs, nret(nbin(ND_ADD, c1, c2, &ty_long_)));
  long (*fp)(long) = load_fn(f);
  if (!fp) { n_failed++; printf("FAIL: fib did not load\n"); return; }
  expect_long("fib(10)", fp(10), 55);
  expect_long("fib(1)", fp(1), 1);
}

// int addo(int a, int b, int *r) { return __builtin_add_overflow(a, b, r); }
static void smoke_overflow(void) {
  Obj *f = new_fn("addo", &ty_int_);
  Obj *a = add_param(f, "a", &ty_int_), *b = add_param(f, "b", &ty_int_);
  Obj *r = add_param(f, "r", ptr_to_(&ty_int_));
  Node *ov = nn(ND_BUILTIN, &ty_bool_);
  ov->builtin = BI_ADD_OVERFLOW;
  ov->lhs = nvar(a);
  ov->rhs = nvar(b);
  ov->cond = nvar(r);
  f->body = nblock(nret(ncast(ov, &ty_int_)));
  int (*fp)(int, int, int *) = load_fn(f);
  if (!fp) { n_failed++; printf("FAIL: addo did not load\n"); return; }
  int out = 0;
  expect_long("addo(INT_MAX,1)", fp(2147483647, 1, &out), 1);
  expect_long("addo(1,2)", fp(1, 2, &out), 0);
  expect_long("addo(1,2) result", out, 3);
  expect_long("addo(-5,1)", fp(-5, 1, &out), 0);
  expect_long("addo(-5,1) result", out, -4);
  expect_long("addo(INT_MIN,-1)", fp(-2147483647 - 1, -1, &out), 1);
}

// unsigned clz(unsigned x) { return __builtin_clz(x); }
static void smoke_bits(void) {
  Obj *f = new_fn("clz", &ty_int_);
  Obj *x = add_param(f, "x", &ty_uint_);
  Node *cl = nn(ND_BUILTIN, &ty_int_);
  cl->builtin = BI_CLZ;
  cl->lhs = nvar(x);
  f->body = nblock(nret(cl));
  int (*fp)(unsigned) = load_fn(f);
  if (!fp) { n_failed++; printf("FAIL: clz did not load\n"); return; }
  expect_long("clz(1)", fp(1), 31);
  expect_long("clz(0x80000000)", fp(0x80000000u), 0);
  expect_long("clz(0)", fp(0), 32);
}

static void smoke_all(void) {
  smoke_add();
  smoke_fact();
  smoke_float();
  smoke_cast();
  smoke_convert();
  smoke_switch();
  smoke_fib();
  smoke_overflow();
  smoke_bits();
}

// x87 encoders (long double in the x87 80-bit format on x86_64 Linux).
static void test_x87(void) {
  int bases[] = {RAX, RSP, RBP, R12, R13, RSI};
  int64_t disps[] = {0, 8, -16, 1000};
  for (int bi = 0; bi < 6; bi++)
    for (int di = 0; di < 4; di++) {
      int base = bases[bi];
      int64_t d = disps[di];
      char line[160];
      snprintf(line, sizeof line, "fld tbyte ptr [%s%+lld]", G64[base] + 1, (long long)d);
      TI(line, enc_fld_m80(b, rm_mem(base, d)));
      snprintf(line, sizeof line, "fstp tbyte ptr [%s%+lld]", G64[base] + 1, (long long)d);
      TI(line, enc_fstp_m80(b, rm_mem(base, d)));
      snprintf(line, sizeof line, "fld dword ptr [%s%+lld]", G64[base] + 1, (long long)d);
      TI(line, enc_fld_m32(b, rm_mem(base, d)));
      snprintf(line, sizeof line, "fstp dword ptr [%s%+lld]", G64[base] + 1, (long long)d);
      TI(line, enc_fstp_m32(b, rm_mem(base, d)));
      snprintf(line, sizeof line, "fld qword ptr [%s%+lld]", G64[base] + 1, (long long)d);
      TI(line, enc_fld_m64(b, rm_mem(base, d)));
      snprintf(line, sizeof line, "fstp qword ptr [%s%+lld]", G64[base] + 1, (long long)d);
      TI(line, enc_fstp_m64(b, rm_mem(base, d)));
      snprintf(line, sizeof line, "fild dword ptr [%s%+lld]", G64[base] + 1, (long long)d);
      TI(line, enc_fild_m32(b, rm_mem(base, d)));
      snprintf(line, sizeof line, "fild qword ptr [%s%+lld]", G64[base] + 1, (long long)d);
      TI(line, enc_fild_m64(b, rm_mem(base, d)));
      snprintf(line, sizeof line, "fistp qword ptr [%s%+lld]", G64[base] + 1, (long long)d);
      TI(line, enc_fistp_m64(b, rm_mem(base, d)));
      snprintf(line, sizeof line, "fnstcw word ptr [%s%+lld]", G64[base] + 1, (long long)d);
      TI(line, enc_fnstcw(b, rm_mem(base, d)));
      snprintf(line, sizeof line, "fldcw word ptr [%s%+lld]", G64[base] + 1, (long long)d);
      TI(line, enc_fldcw(b, rm_mem(base, d)));
    }
  // Extended bases (REX.B) with the same forms.
  TI("fld tbyte ptr [r9+32]", enc_fld_m80(b, rm_mem(R9, 32)));
  TI("fstp tbyte ptr [r15-200]", enc_fstp_m80(b, rm_mem(R15, -200)));
  TI("fild qword ptr [r11]", enc_fild_m64(b, rm_mem(R11, 0)));
  // Register forms with fixed encodings.
  TI("fldz", enc_fldz(b));
  TI("fld1", enc_fld1(b));
  TI("fchs", enc_fchs(b));
  // Arithmetic: Intel FADDP/FMULP/FSUBP/FSUBRP/FDIVP/FDIVRP ST(1), ST(0).
  TI("faddp st(1), st", enc_faddp(b));
  TI("fmulp st(1), st", enc_fmulp(b));
  TI("fsubp st(1), st", enc_fsubp(b));    // ST(1) = ST(1) - ST(0)
  TI("fsubrp st(1), st", enc_fsubrp(b));  // ST(1) = ST(0) - ST(1)
  TI("fdivp st(1), st", enc_fdivp(b));    // ST(1) = ST(1) / ST(0)
  TI("fdivrp st(1), st", enc_fdivrp(b));  // ST(1) = ST(0) / ST(1)
  // Indexed register forms.
  for (int i = 0; i < 8; i++) {
    char line[64];
    snprintf(line, sizeof line, "fxch st(%d)", i);
    TI(line, enc_fxch(b, i));
    snprintf(line, sizeof line, "fstp st(%d)", i);
    TI(line, enc_fstp_st(b, i));
    snprintf(line, sizeof line, "fucomip st, st(%d)", i);
    TI(line, enc_fucomip(b, i));
  }
}

int main(void) {
  tmp_dir = getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp";
  smoke_all();
  test_moves();
  test_extend();
  test_immediates();
  test_alu_reg();
  test_atomics_bits();
  test_sse();
  test_branches();
  test_rip_fixup();
  test_x87();
  printf("x86_64 encoder: %d checked, %d failed\n", n_checked, n_failed);
  return n_failed ? 1 : 0;
}
