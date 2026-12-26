// insn.c - instructions as expressions (insn.h): their texts are assembled once
// for each choice of registers.
#include "insn.h"

typedef struct InsnCode InsnCode;
struct InsnCode {
  InsnCode *next;
  int reg[INSN_MAXOPS];
  int len;
  uint8_t bytes[];
};

int insn_mem_op(Insn *in) { return in->kind == INSN_LOAD ? 1 : in->kind == INSN_STORE ? 0 : -1; }

// Whether the text names operand n.
static bool names_operand(char *text, int n) {
  for (char *p = strchr(text, '%'); p; p = strchr(p, '%')) {
    p++;
    if (*p == '%') {
      p++;
      continue;
    }
    if (isalpha((unsigned char)*p))
      p++;
    if (isdigit((unsigned char)*p) && strtol(p, NULL, 10) == n)
      return true;
  }
  return false;
}

// The operands whose lanes of 16 bits the text names: such an instruction has
// only four bits for the register.
static uint32_t by_half(char *text) {
  uint32_t low = 0;
  for (char *p = strchr(text, '%'); p; p = strchr(p + 1, '%'))
    if (isdigit((unsigned char)p[1]) && !strncmp(p + 2, ".h[", 3))
      low |= 1u << (p[1] - '0');
  return low;
}

// Fills in what kind of register an operand of type ty has.
static void set_operand(Insn *in, int n, Type *ty, Token *tok) {
  AsmOperand *op = &in->s.ops[n];
  op->tok = tok;
  op->ty = ty;
  op->match = op->input = -1;
  op->kind = AO_REG;
  op->size = ty->size;
  in->nregs[n] = 1;
  int size = 0, k = vector_regs(ty, &size);
  if (k && (size == 8 || size == 16 || (size == 32 && target.arch == ARCH_X86_64)) && (k == 1 || target.arch == ARCH_ARM64)) {
    op->cls = AC_FP;
    op->size = size;
    in->nregs[n] = k;
  } else if (ty->kind == TY_FLOAT || ty->kind == TY_DOUBLE || ty->kind == TY_HALF) {
    op->cls = AC_FP;
    if (ty->kind == TY_HALF) {      // half.c makes a float of it
      op->ty = ty_float;
      op->size = 4;
    }
  } else if ((is_integer(ty) || ty->kind == TY_PTR) && ty->size <= 8) {
    op->cls = AC_INT;
  } else {
    error_tok(tok, "an operand of type '%s' does not fit a register of an instruction", type_str(ty));
  }
}

static void add_key(ByteBuf *b, int64_t v) { buf_write(b, &v, 8); }

static void set_ties(Insn *in) {
  char *text = in->s.text;
  int first = in->s.nout + (in->kind != INSN_PURE);
  in->tied = in->s.nout && first < in->s.nops && in->s.ops[first].kind == AO_REG && !names_operand(text, first);
  in->early = in->tied || strchr(text, ';') || strchr(text, '\n');
}

// The one object for instructions that are equal to in.
static Insn *shared(Insn *in) {
  static HashMap seen;
  AsmOperand *ops = in->s.ops;
  int n = in->s.nops;
  ByteBuf key = {0};
  add_key(&key, in->kind | in->mem_size << 8 | in->mem_aligned << 16);
  for (int i = 0; i < n; i++) {
    add_key(&key, ops[i].kind | ops[i].cls << 4 | in->nregs[i] << 8 | (int64_t)ops[i].size << 16);
    add_key(&key, ops[i].kind == AO_IMM ? ops[i].imm_val : 0);
  }
  buf_write(&key, in->s.text, strlen(in->s.text));
  Insn *old = hashmap_get2(&seen, (char *)key.data, (int)key.len);
  if (old) {
    free(key.data);
    return old;
  }
  Insn *res = xcalloc(1, sizeof(Insn));
  *res = *in;
  res->s.ops = xcalloc(n + 1, sizeof(AsmOperand));
  memcpy(res->s.ops, ops, n * sizeof(AsmOperand));
  hashmap_put2(&seen, (char *)key.data, (int)key.len, res);
  return res;
}

//
// VEX: the encoding of AVX. The texts are written for SSE, where the result is
// also the first source. With AVX it is an operand of its own.
//

static bool in_words(char *s, int len, char *list) {
  for (char *p = list; *p; p += strspn(p, " ")) {
    int n = strcspn(p, " ");
    if (n == len && !memcmp(p, s, n))
      return true;
    p += n;
  }
  return false;
}

// The number of the operand that p, a text up to a comma, names; -1: none.
static int operand_of(char *p) {
  p += strspn(p, " ");
  if (*p != '%' || p[1] == '%')
    return -1;
  p += 1 + (isalpha((unsigned char)p[1]) != 0);
  return isdigit((unsigned char)*p) ? (int)strtol(p, NULL, 10) : -1;
}

// Appends the statement s to b. Returns whether it has a VEX form.
static bool vex_statement(Insn *in, char *s, ByteBuf *b) {
  static char *no_vex = "sha1rnds4 sha1nexte sha1msg1 sha1msg2 sha256rnds2 sha256msg1 sha256msg2 extrq insertq movdq2q movq2dq "
                        "gf2p8mulb gf2p8affineqb gf2p8affineinvqb";
  // The result is not a source of these.
  static char *unary = "movd movq movaps movups movapd movupd movdqa movdqu lddqu movntdqa movntps movntpd movntdq movmskps "
                       "movmskpd pmovmskb pshufd pshuflw pshufhw cvtdq2ps cvtps2dq cvttps2dq cvtdq2pd cvtps2pd cvtpd2ps "
                       "cvtpd2dq cvttpd2dq cvtss2si cvttss2si cvtsd2si cvttsd2si pabsb pabsw pabsd sqrtps sqrtpd rcpps "
                       "rsqrtps roundps roundpd movddup movshdup movsldup ptest comiss comisd ucomiss ucomisd pextrb pextrw "
                       "pextrd pextrq extractps phminposuw pcmpestri pcmpestrm pcmpistri pcmpistrm aesimc aeskeygenassist "
                       "maskmovdqu cvtss2sil cvtss2siq cvttss2sil cvttss2siq cvtsd2sil cvtsd2siq cvttsd2sil cvttsd2siq";
  s += strspn(s, " ");
  int n = strcspn(s, " "), nops = 0;
  char *op[8];
  int num[8];
  for (char *p = s + n; *p && nops < 8;) {
    p += strspn(p, " ,");
    int len = strcspn(p, ",");
    op[nops] = xstrndup(p, len);
    num[nops] = operand_of(op[nops]);
    nops++;
    p += len;
  }
  bool vector = false;
  for (int i = 0; i < nops; i++)
    vector |= num[i] >= 0 && in->s.ops[num[i]].kind == AO_REG && in->s.ops[num[i]].cls == AC_FP;
  if (!vector || *s == 'v') {
    buf_write(b, s, strlen(s));
    return true;
  }
  if (in_words(s, n, no_vex))
    return false;
  bool single = nops < 2 || in_words(s, n, unary) || !strncmp(s, "pmovsx", 6) || !strncmp(s, "pmovzx", 6);
  if (in_words(s, n, "movss movsd"))
    single = in->s.ops[num[0]].kind == AO_MEM || in->s.ops[num[1]].kind == AO_MEM;
  if (in_words(s, n, "movlps movhps movlpd movhpd"))
    single = in->s.ops[num[nops - 1]].kind == AO_MEM;
  asm_outf(b, "v%.*s", n, s);
  // cvtpd2ps and its like need the size of a source that may be in memory.
  bool narrowing = in_words(s, n, "cvtpd2ps cvtpd2dq cvttpd2dq");
  if (narrowing)
    asm_outf(b, "%s", in->s.ops[num[0]].size == 32 ? "y" : "x");
  int first = in->s.nout + (in->kind != INSN_PURE);
  bool several = strchr(in->s.text, ';') || strchr(in->s.text, '\n');
  char *source = op[nops - 1];
  if (in->tied && !several)
    source = format("%%%d", first);
  else if (!in->tied && first < in->s.nops && num[0] == first && in->s.ops[first].kind == AO_REG &&
           in->s.ops[first].cls == AC_FP)
    source = op[0];           // the lanes that stay as they are may be any
  for (int i = 0; i < nops; i++) {
    if (i == nops - 1 && !single)
      asm_outf(b, ", %s", source);
    asm_outf(b, "%s%s", i ? ", " : " ", i < nops - 1 && num[i] == 0 && in->s.nout && !several ? source : op[i]);
  }
  return true;
}

// Rewrites the text of in; returns false if there is no VEX form.
static bool write_vex(Insn *in) {
  if (in->is_move)
    return true;
  ByteBuf b = {0};
  char *text = in->s.text;
  for (char *p = text; *p;) {
    int n = strcspn(p, ";\n");
    if (p != text)
      asm_outf(&b, "; ");
    if (!vex_statement(in, xstrndup(p, n), &b))
      return false;
    p += n;
    p += strspn(p, ";\n ");
  }
  buf_u8(&b, 0);
  in->s.text = (char *)b.data;
  in->mem_aligned = false;
  set_ties(in);
  return true;
}

Insn *insn_vex(Insn *in) {
  if (!in->vex) {
    Insn v = *in;
    v.code = NULL;
    v.mem_modrm = -1;
    if (in->is_move || !write_vex(&v) || !strcmp(v.s.text, in->s.text)) {
      in->vex = in;
    } else {
      in->vex = shared(&v);
      in->vex->vex = in->vex;
    }
  }
  return in->vex;
}

Insn *insn_sse(Insn *in) {
  char *t = in->s.text;
  if (in->wide || strncmp(t, "vcmp", 4) || !in_words(t + 1, 5, "cmpps cmppd cmpss cmpsd") ||
      strcmp(t + 6, " %3, %2, %1, %0") || (uint64_t)in->s.ops[3].imm_val > 7)
    return NULL;
  Insn v = *in;
  v.code = NULL;
  v.s.text = format("%.5s %%3, %%2, %%0", t + 1);
  v.mem_aligned = v.mem_size == 16;
  set_ties(&v);
  return shared(&v);
}

Insn *new_insn(InsnKind kind, char *text, Type *ret, Node **args, Token *tok) {
  Insn in = {.kind = kind, .mem_modrm = -1};
  AsmOperand ops[INSN_MAXOPS] = {0};
  in.s.ops = ops;
  if (text[0] == '{' && text[1] == 'm' && target.arch == ARCH_X86_64) {
    char *p = text + 2;
    in.mem_aligned = *p == '}';
    in.mem_size = 16;
    if (isdigit((unsigned char)*p))
      in.mem_size = (int)strtol(p, &p, 10);
    else if (*p == 'u')
      p++;
    if (*p != '}')
      error_tok(tok, "invalid memory operand '{m' in the text of an instruction");
    for (text = p + 1; *text == ' '; text++)
      ;
  }
  in.s.text = text;
  in.s.tok = tok;
  int n = 0;
  if (ret)
    set_operand(&in, n++, ret, tok);
  int first = n + (kind != INSN_PURE);   // the first argument that is a value
  Node *next;
  for (Node *a = *args, **end = args; a; a = next, n++) {
    next = a->next;
    if (n == INSN_MAXOPS)
      error_tok(a->tok, "too many operands of an instruction");
    AsmOperand *op = &ops[n];
    if (n == first - 1 && kind != INSN_PURE) {
      Type *t = a->ty->base;       // the argument is the address
      *op = (AsmOperand){.tok = a->tok, .ty = t, .size = t->size, .kind = AO_MEM, .match = -1, .input = -1};
      in.nregs[n] = 1;
    } else if (is_integer(a->ty) && is_constant(a)) {
      *op = (AsmOperand){.tok = a->tok, .ty = a->ty, .size = a->ty->size, .kind = AO_IMM, .match = -1, .input = -1,
                         .has_imm = true, .imm_val = eval_int(a)};
      *end = next;
      continue;
    } else {
      set_operand(&in, n, a->ty, a->tok);
    }
    in.arg[in.nargs++] = n;
    end = &a->next;
  }
  in.s.nops = n;
  in.s.nout = ret != NULL;
  in.low = target.arch == ARCH_ARM64 ? by_half(text) : 0;
  in.is_move = !text[strspn(text, " ")];
  set_ties(&in);
  if (in.tied && (ops[first].cls != ops[0].cls || in.nregs[first] != in.nregs[0]) && !in.is_move)
    error_tok(tok, "operand %d of the instruction cannot have the register of the result", first);
  if (in.is_move && (!in.tied || ops[first].cls != ops[0].cls))
    error_tok(tok, "an instruction without a text needs an operand like the result");
  for (int i = 0; i < n; i++)
    in.wide |= ops[i].kind == AO_REG && ops[i].cls == AC_FP && ops[i].size == 32;
  if (in.wide && in.mem_size == 16 && in.nargs && ops[in.arg[in.nargs - 1]].size == 32)
    in.mem_size = 32;
  if (in.wide)
    write_vex(&in);
  asm_check_template(&in.s);
  return shared(&in);
}

void insn_emit(ObjFile *o, ObjSection *sec, Insn *in, const int *reg, Token *tok) {
  int n = in->s.nops;
  for (InsnCode *c = in->code; c; c = c->next)
    if (!memcmp(c->reg, reg, n * sizeof(int))) {
      buf_write(&sec->data, c->bytes, c->len);
      return;
    }
  if (in->is_move)
    return;
  AsmLoc loc[INSN_MAXOPS];
  for (int i = 0; i < n; i++) {
    AsmOperand *op = &in->s.ops[i];
    loc[i] = (AsmLoc){.kind = op->kind, .reg = reg[i], .base = reg[i], .index = -1, .val = op->imm_val};
  }
  size_t start = sec->data.len;
  int nrelocs = sec->nrelocs;
  AsmStmt s = in->s;
  s.tok = tok;
  asm_emit(o, sec, &s, loc, NULL, 0);
  if (sec->nrelocs != nrelocs)
    return;
  int len = (int)(sec->data.len - start);
  InsnCode *c = xcalloc(1, sizeof(InsnCode) + len);
  memcpy(c->reg, reg, n * sizeof(int));
  c->len = len;
  memcpy(c->bytes, sec->data.data + start, len);
  c->next = in->code;
  in->code = c;
}

void insn_direct_regs(Insn *in, int *reg) {
  static const int x86_int[] = {0, 1, 2, 6, 7, 8, 9, 10, 11};   // rax rcx rdx rsi rdi r8 ...
  bool arm = target.arch == ARCH_ARM64;
  int nint = 1, nlow = 0, nfp = in->kind == INSN_STORE ? 0 : in->nregs[0];
  bool tied = in->tied;
  for (int i = 0; i < in->s.nops; i++) {
    AsmOperand *op = &in->s.ops[i];
    reg[i] = 0;
    if (op->kind == AO_IMM || (i == 0 && in->kind != INSN_STORE))
      continue;
    if (op->kind == AO_REG && tied) {
      tied = false;       // the result's
    } else if (op->kind == AO_MEM || op->cls == AC_INT) {
      reg[i] = arm ? nint : x86_int[nint];
      nint++;
    } else {
      if (in->low >> i & 1) {   // one of the last registers below v8
        reg[i] = 8 - ++nlow;
        continue;
      }
      if (nfp < 8 && nfp + in->nregs[i] > 8 - __builtin_popcount(in->low))
        nfp = 16;                               // v8 to v15 are callee-saved
      reg[i] = nfp;
      nfp += in->nregs[i];
    }
  }
}
