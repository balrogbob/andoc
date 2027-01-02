// cpu_builtin.c - builtins about the processor that the program runs on:
// __builtin_cpu_init, __builtin_cpu_supports, __builtin_cpu_is,
// __builtin___clear_cache, and __builtin_ia32_crc32*.
//
// The names of features are in the tables here; the program only gets a number
// that says where the processor reports the feature, for a function in
// runtime/cpu.c.
#include "insn.h"
#include "parse.h"
#include <string.h>

// x86: the place of a bit that the cpuid instruction gives, and which registers
// the system must save (1: ymm, 2: zmm, 3: tmm). runtime/cpu.c has the same.
enum { L1, L7, L7_1, LD_1, L14, L19, LX1, LX8, LEVEL };
enum { EAX, EBX, ECX, EDX };
#define CPUID(leaf, reg, bit, state) ((leaf) << 9 | (state) << 7 | (reg) << 5 | (bit))

typedef struct {
  char *name;
  int code;
} CpuFeature;

static const CpuFeature x86_cpu[] = {
  {"cmov", CPUID(L1, EDX, 15, 0)}, {"mmx", CPUID(L1, EDX, 23, 0)}, {"sse", CPUID(L1, EDX, 25, 0)},
  {"sse2", CPUID(L1, EDX, 26, 0)}, {"fxsave", CPUID(L1, EDX, 24, 0)}, {"cmpxchg8b", CPUID(L1, EDX, 8, 0)},
  {"sse3", CPUID(L1, ECX, 0, 0)}, {"pclmul", CPUID(L1, ECX, 1, 0)}, {"ssse3", CPUID(L1, ECX, 9, 0)},
  {"fma", CPUID(L1, ECX, 12, 1)}, {"cmpxchg16b", CPUID(L1, ECX, 13, 0)}, {"sse4.1", CPUID(L1, ECX, 19, 0)},
  {"sse4.2", CPUID(L1, ECX, 20, 0)}, {"movbe", CPUID(L1, ECX, 22, 0)}, {"popcnt", CPUID(L1, ECX, 23, 0)},
  {"aes", CPUID(L1, ECX, 25, 0)}, {"xsave", CPUID(L1, ECX, 26, 0)}, {"osxsave", CPUID(L1, ECX, 27, 0)},
  {"avx", CPUID(L1, ECX, 28, 1)}, {"f16c", CPUID(L1, ECX, 29, 1)}, {"rdrnd", CPUID(L1, ECX, 30, 0)},
  {"fsgsbase", CPUID(L7, EBX, 0, 0)}, {"sgx", CPUID(L7, EBX, 2, 0)}, {"bmi", CPUID(L7, EBX, 3, 0)},
  {"hle", CPUID(L7, EBX, 4, 0)}, {"avx2", CPUID(L7, EBX, 5, 1)}, {"bmi2", CPUID(L7, EBX, 8, 0)},
  {"rtm", CPUID(L7, EBX, 11, 0)}, {"avx512f", CPUID(L7, EBX, 16, 2)}, {"avx512dq", CPUID(L7, EBX, 17, 2)},
  {"rdseed", CPUID(L7, EBX, 18, 0)}, {"adx", CPUID(L7, EBX, 19, 0)}, {"avx512ifma", CPUID(L7, EBX, 21, 2)},
  {"clflushopt", CPUID(L7, EBX, 23, 0)}, {"clwb", CPUID(L7, EBX, 24, 0)}, {"avx512pf", CPUID(L7, EBX, 26, 2)},
  {"avx512er", CPUID(L7, EBX, 27, 2)}, {"avx512cd", CPUID(L7, EBX, 28, 2)}, {"sha", CPUID(L7, EBX, 29, 0)},
  {"avx512bw", CPUID(L7, EBX, 30, 2)}, {"avx512vl", CPUID(L7, EBX, 31, 2)},
  {"prefetchwt1", CPUID(L7, ECX, 0, 0)}, {"avx512vbmi", CPUID(L7, ECX, 1, 2)}, {"pku", CPUID(L7, ECX, 3, 0)},
  {"waitpkg", CPUID(L7, ECX, 5, 0)}, {"avx512vbmi2", CPUID(L7, ECX, 6, 2)}, {"shstk", CPUID(L7, ECX, 7, 0)},
  {"gfni", CPUID(L7, ECX, 8, 0)}, {"vaes", CPUID(L7, ECX, 9, 1)}, {"vpclmulqdq", CPUID(L7, ECX, 10, 1)},
  {"avx512vnni", CPUID(L7, ECX, 11, 2)}, {"avx512bitalg", CPUID(L7, ECX, 12, 2)},
  {"avx512vpopcntdq", CPUID(L7, ECX, 14, 2)}, {"rdpid", CPUID(L7, ECX, 22, 0)}, {"cldemote", CPUID(L7, ECX, 25, 0)},
  {"movdiri", CPUID(L7, ECX, 27, 0)}, {"movdir64b", CPUID(L7, ECX, 28, 0)}, {"enqcmd", CPUID(L7, ECX, 29, 0)},
  {"avx5124vnniw", CPUID(L7, EDX, 2, 2)}, {"avx5124fmaps", CPUID(L7, EDX, 3, 2)}, {"uintr", CPUID(L7, EDX, 5, 0)},
  {"avx512vp2intersect", CPUID(L7, EDX, 8, 2)}, {"serialize", CPUID(L7, EDX, 14, 0)},
  {"tsxldtrk", CPUID(L7, EDX, 16, 0)}, {"pconfig", CPUID(L7, EDX, 18, 0)}, {"ibt", CPUID(L7, EDX, 20, 0)},
  {"amx-bf16", CPUID(L7, EDX, 22, 3)}, {"avx512fp16", CPUID(L7, EDX, 23, 2)}, {"amx-tile", CPUID(L7, EDX, 24, 3)},
  {"amx-int8", CPUID(L7, EDX, 25, 3)}, {"avxvnni", CPUID(L7_1, EAX, 4, 1)}, {"avx512bf16", CPUID(L7_1, EAX, 5, 2)},
  {"hreset", CPUID(L7_1, EAX, 22, 0)}, {"xsaveopt", CPUID(LD_1, EAX, 0, 0)}, {"xsavec", CPUID(LD_1, EAX, 1, 0)},
  {"xsaves", CPUID(LD_1, EAX, 3, 0)}, {"ptwrite", CPUID(L14, EBX, 4, 0)}, {"kl", CPUID(L19, EBX, 0, 0)},
  {"lahf_lm", CPUID(LX1, ECX, 0, 0)}, {"abm", CPUID(LX1, ECX, 5, 0)}, {"lzcnt", CPUID(LX1, ECX, 5, 0)},
  {"sse4a", CPUID(LX1, ECX, 6, 0)}, {"prfchw", CPUID(LX1, ECX, 8, 0)}, {"xop", CPUID(LX1, ECX, 11, 1)},
  {"lwp", CPUID(LX1, ECX, 15, 0)}, {"fma4", CPUID(LX1, ECX, 16, 1)}, {"tbm", CPUID(LX1, ECX, 21, 0)},
  {"mwaitx", CPUID(LX1, ECX, 29, 0)}, {"lm", CPUID(LX1, EDX, 29, 0)}, {"3dnowp", CPUID(LX1, EDX, 30, 0)},
  {"3dnow", CPUID(LX1, EDX, 31, 0)}, {"clzero", CPUID(LX8, EBX, 0, 0)}, {"wbnoinvd", CPUID(LX8, EBX, 9, 0)},
  {"x86-64", CPUID(LEVEL, 0, 1, 0)}, {"x86-64-v2", CPUID(LEVEL, 0, 2, 0)}, {"x86-64-v3", CPUID(LEVEL, 0, 3, 0)},
  {"x86-64-v4", CPUID(LEVEL, 0, 4, 0)}, {NULL, 0}};

// Vendors; the names of single processors are known, but none is recognized.
static const CpuFeature x86_vendors[] = {{"intel", 1}, {"amd", 2}, {NULL, 0}};

// arm64: a bit of getauxval(AT_HWCAP), or from 64 on of AT_HWCAP2 (Linux).
static const CpuFeature arm64_cpu[] = {
  {"fp", 0}, {"simd", 1}, {"aes", 3}, {"pmull", 4}, {"sha1", 5}, {"sha2", 6}, {"crc", 7}, {"lse", 8}, {"fp16", 10},
  {"rdm", 12}, {"rdma", 12}, {"jscvt", 13}, {"fcma", 14}, {"rcpc", 15}, {"dpb", 16}, {"sha3", 17}, {"sm4", 19},
  {"dotprod", 20}, {"sve", 22}, {"fp16fml", 23}, {"dit", 24}, {"rcpc2", 26}, {"flagm", 27}, {"ssbs", 28}, {"sb", 29},
  {"dpb2", 64}, {"sve2", 65}, {"flagm2", 71}, {"frintts", 72}, {"i8mm", 77}, {"bf16", 78}, {"dgh", 79}, {"rng", 80},
  {"bti", 81}, {"mte", 82}, {"memtag", 82}, {"sme", 87}, {NULL, 0}};

static Node *call(char *name, Type *ret, Node **a, int n, Token *tok) {
  Type *fty = func_type(ret), **param = &fty->params;
  Node *c = new_node(ND_FUNCALL, tok), **arg = &c->args;
  if (!cur_fn)
    error_tok(tok, "a call outside of a function");
  for (int i = 0; i < n; i++) {
    add_type(a[i]);
    *param = copy_type(a[i]->ty);
    (*param)->next = NULL;
    param = &(*param)->next;
    *arg = a[i];
    a[i]->next = NULL;
    arg = &a[i]->next;
  }
  c->lhs = new_var_node(runtime_function(name, fty, cur_fn, tok), tok);
  add_type(c->lhs);
  c->func_ty = fty;
  c->ty = ret;
  c->nothrow = true;
  return c;
}

static Node *crc32(char *kind, Node **a, int n, Token *tok) {
  int k = !strcmp(kind, "qi") ? 0 : !strcmp(kind, "hi") ? 1 : !strcmp(kind, "si") ? 2 : !strcmp(kind, "di") ? 3 : -1;
  if (k < 0 || n != 2)
    error_tok(tok, "unknown builtin function, or a wrong number of arguments");
  static char *text[] = {"crc32b %b2, %k0", "crc32w %w2, %k0", "crc32l %k2, %k0", "crc32q %q2, %q0"};
  Type *t = k == 3 ? ty_ullong : ty_uint;
  Node *x = new_cast(a[0], t), *y = new_cast(a[1], t);
  // Constants would become part of the text.
  if (is_const_node(x) || is_const_node(y)) {
    for (int i = 0; i < 2; i++) {
      Obj *v = new_lvar("", t, tok);
      Node *set = new_binary(ND_ASSIGN, new_var_node(v, tok), i ? y : x, tok);
      *(i ? &y : &x) = new_binary(ND_COMMA, set, new_var_node(v, tok), tok);
      add_type(i ? y : x);
    }
  }
  x->next = y;
  y->next = NULL;
  Node *r = new_node(ND_INSN, tok);
  r->args = x;
  nxw(r)->insn = new_insn(INSN_PURE, text[k], t, &r->args, tok);
  r->ty = t;
  return r;
}

// The call nm(a[0], ... a[n-1]) of one of the builtins above, or NULL.
Node *cpu_builtin(char *nm, Node **a, int n, Token *tok) {
  bool x86 = target.arch == ARCH_X86_64;
  nm += strlen("__builtin_");
  if (!strcmp(nm, "__clear_cache")) {
    if (n != 2)
      error_tok(tok, "'__builtin___clear_cache' needs two arguments");
    a[0] = new_cast(a[0], pointer_to(ty_void));
    a[1] = new_cast(a[1], pointer_to(ty_void));
    if (!x86)
      return call("__andoc_clear_cache", ty_void, a, n, tok);
    Node *r = new_binary(ND_COMMA, a[0], a[1], tok);   // nothing to do
    add_type(r);
    return new_cast(r, ty_void);
  }
  if (x86 && !strncmp(nm, "ia32_crc32", 10))
    return crc32(nm + 10, a, n, tok);
  if (!strcmp(nm, "cpu_init"))
    return new_int_node(0, ty_int, tok);     // done by the first question
  bool is = !strcmp(nm, "cpu_is");
  if (!is && strcmp(nm, "cpu_supports"))
    return NULL;
  Node *s = n == 1 ? a[0] : NULL;
  while (s && (s->kind == ND_CAST || s->kind == ND_ADDR))
    s = s->lhs;
  if (!s || s->kind != ND_VAR || !s->var->init_data || s->var->ty->kind != TY_ARRAY)
    error_tok(tok, "'__builtin_%s' needs a string literal", nm);
  char *name = s->var->init_data;
  const CpuFeature *f = !x86 ? arm64_cpu : is ? x86_vendors : x86_cpu;
  while (f->name && strcmp(f->name, name))
    f++;
  if (!f->name && !is)
    error_tok(tok, "unknown processor feature '%s'", name);
  if (!f->name || (is && !x86))
    return new_int_node(0, ty_int, tok);
  Node *code = new_int_node(f->code, ty_int, tok);
  return call(is ? "__andoc_cpu_is" : "__andoc_cpu_supports", ty_int, &code, 1, tok);
}
