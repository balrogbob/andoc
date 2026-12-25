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

int vector_regs(Type *ty, int *size) {
  if (ty->kind == TY_VECTOR) {
    *size = ty->size;
    return 1;
  }
  int n = 0;
  if (ty->kind == TY_ARRAY) {
    n = ty->array_len > 0 && ty->array_len <= 4 ? ty->array_len * vector_regs(ty->base, size) : 0;
  } else if (ty->kind == TY_STRUCT) {
    for (Member *m = ty->members; m; m = m->next) {
      int one = 0, k = vector_regs(m->ty, &one);
      if (!k || (n && one != *size) || m->offset != n * one)
        return 0;
      n += k;
      *size = one;
    }
  }
  return n <= 4 && n * *size == ty->size ? n : 0;
}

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
  if (k && (size == 8 || size == 16) && (k == 1 || target.arch == ARCH_ARM64)) {
    op->cls = AC_FP;
    op->size = size;
    in->nregs[n] = k;
  } else if (ty->kind == TY_FLOAT || ty->kind == TY_DOUBLE) {
    op->cls = AC_FP;
  } else if ((is_integer(ty) || ty->kind == TY_PTR) && ty->size <= 8) {
    op->cls = AC_INT;
  } else {
    error_tok(tok, "an operand of type '%s' does not fit a register of an instruction", type_str(ty));
  }
}

static void add_key(ByteBuf *b, int64_t v) { buf_write(b, &v, 8); }

Insn *new_insn(InsnKind kind, char *text, Type *ret, Node **args, Token *tok) {
  static HashMap seen;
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
  in.tied = ret && first < n && ops[first].kind == AO_REG && !names_operand(text, first);
  in.early = in.tied || strchr(text, ';') || strchr(text, '\n');
  if (in.tied && (ops[first].cls != ops[0].cls || in.nregs[first] != in.nregs[0]) && !in.is_move)
    error_tok(tok, "operand %d of the instruction cannot have the register of the result", first);
  if (in.is_move && (!in.tied || ops[first].cls != ops[0].cls))
    error_tok(tok, "an instruction without a text needs an operand like the result");
  asm_check_template(&in.s);

  ByteBuf key = {0};
  add_key(&key, kind | in.mem_size << 8 | in.mem_aligned << 16);
  for (int i = 0; i < n; i++) {
    add_key(&key, ops[i].kind | ops[i].cls << 4 | in.nregs[i] << 8 | (int64_t)ops[i].size << 16);
    add_key(&key, ops[i].kind == AO_IMM ? ops[i].imm_val : 0);
  }
  buf_write(&key, text, strlen(text));
  Insn *old = hashmap_get2(&seen, (char *)key.data, (int)key.len);
  if (old) {
    free(key.data);
    return old;
  }
  Insn *res = xcalloc(1, sizeof(Insn));
  *res = in;
  res->s.ops = xcalloc(n + 1, sizeof(AsmOperand));
  memcpy(res->s.ops, ops, n * sizeof(AsmOperand));
  hashmap_put2(&seen, (char *)key.data, (int)key.len, res);
  return res;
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
