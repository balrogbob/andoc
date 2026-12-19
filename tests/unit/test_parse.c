// test_parse.c - unit tests for type.c and parse.c.
//
// Build (from the repository root):
//   cc -std=c11 -Isrc -o test_parse tests/unit/test_parse.c tests/unit/parse_stubs.c \
//      src/type.c src/parse.c src/tokenize.c src/preprocess.c src/util.c src/target.c src/obj.c
//
// Run:            ./test_parse               (unit tests)
//                 ./test_parse <header.h>    (parse a system header; exit 0 on success)
//
// Expected values for layouts and sizes were measured with gcc 13 on x86_64.
#include "andoc.h"

static int npass, nfail;

static void check_long(char *what, long got, long want) {
  if (got == want) {
    npass++;
    return;
  }
  nfail++;
  printf("FAIL %s: got %ld, want %ld\n", what, got, want);
}

static void check_bool(char *what, bool ok) {
  if (ok) {
    npass++;
    return;
  }
  nfail++;
  printf("FAIL %s\n", what);
}

static Obj *find_obj(Obj *list, char *name) {
  for (Obj *o = list; o; o = o->next)
    if (!strcmp(o->name, name))
      return o;
  return NULL;
}

// Reads the initial value of a scalar global as a signed 64-bit integer.
static long init_value(Obj *o) {
  long v = 0;
  if (!o || !o->init_data)
    return 0;
  memcpy(&v, o->init_data, o->ty->size);
  if (o->ty->size < 8 && !o->ty->is_unsigned && (v >> (8 * o->ty->size - 1)) & 1)
    v |= ~0L << (8 * o->ty->size);
  return v;
}

static Obj *parse_src(char *src) {
  Token *tok = tokenize_buffer("test.c", src);
  tok = preprocess(tok);
  return parse(tok);
}

static void set_target(void) {
  target_parse("x86_64-linux-gnu", &target);
  init_types();
  init_macros();   // the target's predefined macros, as the driver does
}

static char *src_layout =
    "struct A { char c; int i; char d; };\n"
    "struct B { char c; long l; short s; };\n"
    "union U { char c[5]; int i; };\n"
    "struct BF { int a:3; int b:5; char c; };\n"
    "enum E { X = 5, Y };\n"
    "long sa = sizeof(struct A);\n"
    "long sb = sizeof(struct B);\n"
    "long su = sizeof(union U);\n"
    "long sbf = sizeof(struct BF);\n"
    "long ocbf = __builtin_offsetof(struct BF, c);\n"
    "long ab = _Alignof(struct B);\n"
    "long se = sizeof(enum E);\n"
    "long ldsz = sizeof(long double);\n";

static char *src_consts =
    "int e1 = 3*4 + (1<<4);\n"
    "int neg = -7 / 2;\n"
    "unsigned long big = 0xFFFFFFFFul + 1;\n"
    "int ev = 6 * (3 > 2) + 1;\n"
    "int tern = 1 ? 10 : 20;\n"
    "int arr[] = {1, 2, 3};\n"
    "long arrsz = sizeof(arr);\n"
    "char hi_char = 'A' + 1;\n"
    "int sh = -16 >> 2;\n"
    "enum E { X = 5, Y };\n"
    "int ev2 = Y;\n"
    "char *s = \"hi\";\n";

static char *src_funcs =
    "static int h(void) { return 0; }\n"
    "static int dead(void) { return 1; }\n"
    "int g(int a) { return h() + a; }\n"
    "int main(void) { return g(1); }\n";

static void test_layout(void) {
  Obj *p = parse_src(src_layout);
  check_long("sizeof(struct A)", init_value(find_obj(p, "sa")), 12);
  check_long("sizeof(struct B)", init_value(find_obj(p, "sb")), 24);
  check_long("sizeof(union U)", init_value(find_obj(p, "su")), 8);
  check_long("sizeof(struct BF)", init_value(find_obj(p, "sbf")), 4);
  check_long("offsetof(struct BF, c)", init_value(find_obj(p, "ocbf")), 1);
  check_long("_Alignof(struct B)", init_value(find_obj(p, "ab")), 8);
  check_long("sizeof(enum E)", init_value(find_obj(p, "se")), 4);
  check_long("sizeof(long double)", init_value(find_obj(p, "ldsz")), 16);
}

static void test_consts(void) {
  Obj *p = parse_src(src_consts);
  check_long("3*4+(1<<4)", init_value(find_obj(p, "e1")), 28);
  check_long("-7/2", init_value(find_obj(p, "neg")), -3);
  check_long("0xFFFFFFFFul+1", init_value(find_obj(p, "big")), 0x100000000L);
  check_long("bool arithmetic", init_value(find_obj(p, "ev")), 7);
  check_long("ternary", init_value(find_obj(p, "tern")), 10);
  check_long("sizeof(arr) from initializer", init_value(find_obj(p, "arrsz")), 12);
  check_long("char arithmetic", init_value(find_obj(p, "hi_char")), 'B');
  check_long("-16>>2", init_value(find_obj(p, "sh")), -4);
  check_long("enumerator", init_value(find_obj(p, "ev2")), 6);
  Obj *s = find_obj(p, "s");
  check_bool("string pointer has a relocation", s && s->rel && s->rel->label);
}

static void test_functions(void) {
  Obj *p = parse_src(src_funcs);
  Obj *h = find_obj(p, "h");
  Obj *dead = find_obj(p, "dead");
  Obj *g = find_obj(p, "g");
  Obj *m = find_obj(p, "main");
  check_bool("h defined", h && h->is_definition && h->body);
  check_bool("g has one parameter", g && g->params && !g->params->next);
  check_bool("g is a root", g && g->is_root && g->is_live);
  check_bool("main is a root", m && m->is_root && m->is_live);
  check_bool("static h is live via g", h && h->is_live);
  check_bool("unused static is dead", dead && !dead->is_live);
  check_bool("find_global finds g", find_global("g") == g);
  check_bool("find_global finds dead", find_global("dead") == dead);
}

static char *src_stmts =
    "int counter(int n) {\n"
    "  static int calls;\n"
    "  int total = 0;\n"
    "  calls++;\n"
    "  for (int i = 0; i < n; i++) {\n"
    "    if (i == 3) continue;\n"
    "    if (i > 7) break;\n"
    "    total += i;\n"
    "  }\n"
    "  switch (n) {\n"
    "  case 1 ... 2: total++; break;\n"
    "  case 5: total--; break;\n"
    "  default: total = -total;\n"
    "  }\n"
    "  do { total++; } while (total < 0);\n"
    "  while (total > 100) total /= 2;\n"
    "again:\n"
    "  if (total < 0) { total = 0; goto again; }\n"
    "  return total;\n"
    "}\n"
    "int vla(int n) {\n"
    "  int a[n];\n"
    "  a[0] = n;\n"
    "  return sizeof a + a[0];\n"
    "}\n"
    "int fnname(void) { return __func__[0]; }\n"
    "int stmt_expr(void) { return ({ int x = 2; x * 3; }); }\n"
    "int oldstyle(a, b) int a; char b; { return a + b; }\n";

static void test_statements(void) {
  Obj *p = parse_src(src_stmts);
  Obj *c = find_obj(p, "counter");
  check_bool("counter has a body", c && c->body);
  check_bool("counter has locals", c && c->locals);
  Obj *v = find_obj(p, "vla");
  check_bool("vla body parsed", v && v->body);
  check_bool("fnname parsed", find_obj(p, "fnname") != NULL);
  check_bool("stmt expr parsed", find_obj(p, "stmt_expr") != NULL);
  Obj *o = find_obj(p, "oldstyle");
  check_bool("K&R definition has two params", o && o->params && o->params->next &&
                                                  !o->params->next->next);
  check_bool("main-less file has no main", find_obj(p, "main") == NULL);
}

// Parse one system header; any diagnostic exits the process with status 1.
static void parse_header(char *name) {
  static char *dirs[] = {"/usr/include/x86_64-linux-gnu", "/usr/include",
                         "/usr/include/python3.13",
                         "/usr/lib/gcc/x86_64-linux-gnu/13/include"};
  for (int i = 0; i < 4; i++)
    strarray_push(&system_include_paths, dirs[i]);
  // Predefined macros come from a file so the list matches gcc's (run from the repo root).
  size_t len;
  char *predefs = read_file_contents("tests/unit/parse_predefs.h", &len);
  if (!predefs)
    error("cannot read tests/unit/parse_predefs.h (run from the repository root)");
  char *src = name[0] == '/' ? format("%s\n#include \"%s\"\n", predefs, name)
                             : format("%s\n#include <%s>\n", predefs, name);
  parse_src(src);
}

int main(int argc, char **argv) {
  set_target();
  if (argc > 1) {
    parse_header(argv[1]);
    return 0;
  }
  test_layout();
  test_consts();
  test_functions();
  test_statements();
  printf("%d passed, %d failed\n", npass, nfail);
  return nfail ? 1 : 0;
}
