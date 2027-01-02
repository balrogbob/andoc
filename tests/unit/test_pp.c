// test_pp.c - unit tests for tokenize.c and preprocess.c.
//
// Build (from the repository root):
//   cc -std=c11 -Isrc -o test_pp tests/unit/test_pp.c tests/unit/pp_stubs.c
//      src/tokenize.c src/preprocess.c src/util.c src/target.c
#include "andoc.h"
#include <fcntl.h>
#include <sys/wait.h>

static int npass, nfail;

// Spelling of a token list, one space between tokens.
static char *join(Token *tok) {
  ByteBuf b = {0};
  for (; tok->kind != TK_EOF; tok = tok->next) {
    if (b.len)
      buf_u8(&b, ' ');
    buf_write(&b, tok->loc, tok->len);
  }
  buf_u8(&b, 0);
  return (char *)b.data;
}

static void check(char *what, bool ok, char *got, char *want) {
  if (ok) {
    npass++;
    return;
  }
  nfail++;
  printf("FAIL %s\n  got:  %s\n  want: %s\n", what, got, want);
}

static void check_str(char *what, char *got, char *want) {
  check(what, !strcmp(got, want), got, want);
}

// Names the tests define. The macro table is global, so every check starts
// by undefining them (macros of the predefined set are left alone).
static char *test_names[] = {
  "x", "f", "g", "z", "h", "m", "w", "t", "p", "q", "r", "str", "F", "G", "H", "N",
  "W", "C", "V", "P", "E", "X", "a", "b", "foo", "cat", "cat3", "CAT", "obj", "pair",
  "A", "B", "D", "DG", "LN", "DO_PRAGMA", "INC_A", "GUARD_H", "HDR", "HV", "SO", "PO",
  "STR", "XSTR", "OPT", "NAME", "HASH", "WHERE", NULL,
};

static void reset_macros(void) {
  for (int i = 0; test_names[i]; i++)
    undef_macro(test_names[i]);
}

// Preprocesses src and compares the output spelling with want.
static void check_pp(char *src, char *want) {
  reset_macros();
  char *got = join(preprocess(tokenize_buffer("test.c", src)));
  check_str(src, got, want);
}

// Expands `#if expr` and checks which branch survived.
static void check_if(char *expr, bool want) {
  reset_macros();
  char *src = format("#if %s\nT\n#else\nF\n#endif\n", expr);
  char *got = join(preprocess(tokenize_buffer("test.c", src)));
  check(expr, !strcmp(got, want ? "T" : "F"), got, want ? "T" : "F");
}

// Tokenizes and converts (no preprocessing) for literal tests.
static Token *lex(char *src) {
  Token *t = tokenize_buffer("lex.c", src);
  convert_pp_tokens(t);
  return t;
}

static void check_num(char *src, Type *ty, int64_t val) {
  Token *t = lex(src);
  bool ok = t->kind == TK_NUM && t->ty == ty && t->val == val;
  check(src, ok, format("kind=%d val=%lld", t->kind, (long long)t->val), format("val=%lld", (long long)val));
}

//
// Macros
//

static void test_macros(void) {
  check_pp("#define X 1\nX + Y\n", "1 + Y");
  check_pp("#define F(a,b) a+b\nF(1,2) F (3,4) F\n", "1 + 2 3 + 4 F");
  check_pp("#define E\nx E y\n", "x y");
  check_pp("#define foo foo\nfoo\n", "foo");
  check_pp("#define a b\n#define b a\na b\n", "a b");
  check_pp("#define F(F) F\nF(2)\n", "2");
  check_pp("#define F(x) [x]\nF(F)(2)\n", "[ F ] ( 2 )");
  check_pp("#define G(x) x\nG(G)(1)\n", "G ( 1 )");
  check_pp("#define H() h\nH() H( ) H\n", "h h H");
  check_pp("#define obj(x) x\n#define pair (obj)\npair(3)\n", "( obj ) ( 3 )");

  // The examples of C11 6.10.3.5.
  check_pp("#define x 3\n#define f(a) f(x * (a))\n#undef x\n#define x 2\n"
           "#define g f\n#define z z[0]\n#define h g(~\n#define m(a) a(w)\n"
           "#define w 0,1\n#define t(a) a\n#define p() int\n#define q(x) x\n"
           "#define r(x,y) x ## y\n#define str(x) # x\n"
           "f(y+1) + f(f(z)) % t(t(g)(0) + t)(1);\n"
           "g(x+(3,4)-w) | h 5) & m\n(f)^m(m);\n"
           "p() i[q()] = { q(1), r(2,3), r(4,), r(,5), r(,) };\n"
           "char c[2][6] = { str(hello), str() };\n",
           "f ( 2 * ( y + 1 ) ) + f ( 2 * ( f ( 2 * ( z [ 0 ] ) ) ) ) % f ( 2 * ( 0 ) ) + t ( 1 ) ; "
           "f ( 2 * ( 2 + ( 3 , 4 ) - 0 , 1 ) ) | f ( 2 * ( ~ 5 ) ) & f ( 2 * ( 0 , 1 ) ) ^ m ( 0 , 1 ) ; "
           "int i [ ] = { 1 , 23 , 4 , 5 , } ; "
           "char c [ 2 ] [ 6 ] = { \"hello\" , \"\" } ;");
}

static void test_stringize_paste(void) {
  check_pp("#define str(x) #x\nstr(  a   +  \"b\\n\"  )\n",
           "\"a + \\\"b\\\\n\\\"\"");
  check_pp("#define str(x) #x\nstr('\"')\n", "\"'\\\"'\"");
  check_pp("#define cat(a,b) a ## b\ncat(x, 1) cat(,) cat(1,) cat(,2)\n", "x1 1 2");
  check_pp("#define cat3(a,b,c) a##b##c\ncat3(1,e,3) cat3(a,,c)\n", "1e3 ac");
  check_pp("#define P(a) a ## 1\nP(x)\n", "x1");
  check_pp("#define CAT(a,b) a##b\nCAT(-,>) CAT(<,<=)\n", "-> <<=");
  // Pasting an identifier and a number yields a single identifier.
  check_pp("#define V(n) var_##n\nV(3) V(x)\n", "var_3 var_x");
}

static void test_variadic(void) {
  check_pp("#define V(fmt, ...) f(fmt, ## __VA_ARGS__)\nV(a) V(a, 1, 2)\n",
           "f ( a ) f ( a , 1 , 2 )");
  check_pp("#define N(fmt, args...) g(fmt, ## args)\nN(a) N(a, b)\n", "g ( a ) g ( a , b )");
  check_pp("#define W(...) g(__VA_OPT__(x) __VA_ARGS__)\nW() W(1)\n", "g ( ) g ( x 1 )");
  check_pp("#define G(x, ...) x __VA_ARGS__\nG(1) G(1,2,3)\n", "1 1 2 , 3");
  check_pp("#define C(...) __VA_ARGS__ end\nC(a,b)\n", "a , b end");
  check_pp("#define E(...) [__VA_ARGS__]\nE() E(,)\n", "[ ] [ , ]");
}

static void test_dynamic_and_lines(void) {
  check_pp("\n\n__LINE__\n", "3");
  check_pp("__FILE__ __FILE_NAME__\n", "\"test.c\" \"test.c\"");
  check_pp("__INCLUDE_LEVEL__\n", "0");
  check_pp("#line 100 \"foo.c\"\n__LINE__ __FILE__\n", "100 \"foo.c\"");
  check_pp("#define A \\\n 1\nA __LINE__\n", "1 3");
  check_pp("#define B 2\r\nB\r\n", "2");
  check_pp("# 7 \"bar.h\" 1\n__LINE__ __FILE__\n", "7 \"bar.h\"");
  check_pp("#define LN __LINE__\nLN\n", "2");
}

static void test_conditionals(void) {
  check_pp("#if 0\nno\n#elif 1 + 1 == 2\nyes\n#else\nno2\n#endif\n", "yes");
  check_pp("#if 0\n#if 1\nbad\n#endif\n#else\nok\n#endif\n", "ok");
  check_pp("#ifdef NOPE\na\n#elifdef NOPE\nb\n#elifndef NOPE\nc\n#else\nd\n#endif\n", "c");
  check_pp("#define D\n#ifndef D\na\n#else\nb\n#endif\n", "b");
  check_pp("#define D\n#if defined D && defined(D) && !defined(E)\nok\n#endif\n", "ok");
  check_pp("#define D 1\n#if 0\n#error not here\n#elif D\nok\n#endif\n", "ok");
  check_pp("#if 1\nx\n#elif 1/0\ny\n#endif\n", "x");
}

static void test_if_expressions(void) {
  check_if("1 ? 2 : 3", true);
  check_if("-1 < 0u", false);
  check_if("-1 < 0", true);
  check_if("0x7fffffffffffffff > 0", true);
  check_if("1 << 63 < 0", true);
  check_if("18446744073709551615u > 0", true);
  check_if("~0u == 0xffffffff", false);
  check_if("(2 || 1/0) && !(0 && 1/0)", true);
  check_if("0 ? 1/0 : 5", true);
  check_if("true + false == 0", true);     // plain identifiers before C23
  opt_c_version = 202311;
  check_if("true + false == 1", true);
  opt_c_version = 201112;
  check_if("'\\377' < 0", true);
  check_if("'a' == 97 && '\\xff' == -1", true);
  check_if("1, 0", false);
  check_if("5 % 3 == 2 && 7 / 2 == 3", true);
  check_if("-7 / 2 == -3 && -7 % 2 == -1", true);
  check_if("UNDEFINED_ID == 0", true);
  check_if("1 == 1 == 1", true);
  check_if("3 > 2 > 1", false);
  check_if("__STDC_VERSION__ >= 201112L", true);
  check_if("defined(__x86_64__) || defined(__aarch64__)", true);
  check_if("!defined(__ANDROID__)", true);
  check_if("__has_builtin(__builtin_expect) && !__has_builtin(__builtin_nope)", true);
  check_if("__has_attribute(packed) && !__has_attribute(overloadable)", true);
  check_if("__has_attribute(enable_if) == 0", true);
  check_if("__has_attribute(__packed__) && __has_attribute(gnu::aligned)", true);
  check_if("__has_feature(c_static_assert) && !__has_feature(cxx_rtti)", true);
  check_if("__has_c_attribute(nodiscard) == 202003L", true);
  check_if("__is_identifier(int) == 0 && __is_identifier(foo) == 1", true);
  check_if("__has_warning(\"-Wfoo\") == 0", true);
  check_if("__has_include(\"does_not_exist.h\") == 0", true);
  check_if("__INT_MAX__ == 2147483647", true);
}

static void test_pragmas(void) {
  check_pp("#pragma pack(push, 4)\nx\n", "__andoc_pragma_pack ( push , 4 ) x");
  check_pp("#pragma pack()\n", "__andoc_pragma_pack ( )");
  check_pp("#pragma weak foo\n#pragma weak bar = baz\n",
           "__andoc_pragma_weak ( foo ) __andoc_pragma_weak ( bar , baz )");
  check_pp("#pragma GCC visibility push(hidden)\n#pragma GCC visibility pop\n",
           "__andoc_pragma_visibility ( push , hidden ) __andoc_pragma_visibility ( pop )");
  check_pp("#pragma something unknown\nok\n", "ok");
  check_pp("#define P 1\n#pragma push_macro(\"P\")\n#undef P\n#define P 2\nP\n"
           "#pragma pop_macro(\"P\")\nP\n", "2 1");
  check_pp("#define DO_PRAGMA(x) _Pragma(#x)\nDO_PRAGMA(pack(1)) end\n",
           "__andoc_pragma_pack ( 1 ) end");
  check_pp("_Pragma(\"pack(2)\") z\n", "__andoc_pragma_pack ( 2 ) z");
  check_pp("#ident \"x\"\n#\nok\n", "ok");
  // Unclosed quotes in skipped text are stray tokens, not errors.
  check_pp("#if 0\nit's \"broken\n#endif\nok\n", "ok");
}

//
// Tokens and literals
//

static void test_tokens(void) {
  // Digraphs, punctuators and preprocessing numbers.
  check_str("digraphs", join(lex("<: :> <% %> %:")), "<: :> <% %> %:");
  check_pp("%:define DG <: 1 :>\nDG\n", "<: 1 :>");
  check_str("punct", join(lex("a<<=b...c->d++ e##f")), "a <<= b ... c -> d ++ e ## f");
  check_str("ppnum", join(tokenize_buffer("n.c", "0x1p-3 1e+5 .5e-2 12abc")), "0x1p-3 1e+5 .5e-2 12abc");
  // Comments count as whitespace; line comment ends at newline.
  check_str("comments", join(lex("a/* x\n y */b // c\nd")), "a b d");
  // Line continuation splices.
  check_str("splice", join(lex("ab\\\ncd e")), "abcd e");
  // BOM and CRLF.
  check_str("bom", join(lex("\xef\xbb\xbfq\r\nr\rs")), "q r s");
  // Keywords.
  Token *t = lex("int x; bool true");
  check("keyword", t->kind == TK_KEYWORD, join(t), "int");
  check("ident", t->next->kind == TK_IDENT, join(t), "x");
  check("bool", t->next->next->next->kind == TK_IDENT, join(t), "bool");
  opt_c_version = 202311;
  t = lex("bool true");
  check("bool in C23", t->kind == TK_KEYWORD, join(t), "bool");
  opt_c_version = 201112;
}

static void test_numbers(void) {
  check_num("1", ty_int, 1);
  check_num("2147483648", ty_long, 2147483648LL);
  check_num("0x80000000", ty_uint, 0x80000000LL);
  check_num("0xffffffff", ty_uint, 0xffffffffLL);
  check_num("0xffffffffffffffff", ty_ulong, -1);
  check_num("1u", ty_uint, 1);
  check_num("1L", ty_long, 1);
  check_num("1ul", ty_ulong, 1);
  check_num("1lu", ty_ulong, 1);
  check_num("1ll", ty_llong, 1);
  check_num("1ull", ty_ullong, 1);
  check_num("1LLU", ty_ullong, 1);
  check_num("010", ty_int, 8);
  check_num("0b101", ty_int, 5);
  check_num("'a'", ty_int, 97);
  check_num("'\\xff'", ty_int, -1);
  check_num("'ab'", ty_int, 0x6162);
  check_num("u'x'", ty_ushort, 120);
  check_num("L'x'", ty_int, 120);
  check_num("'\\n'", ty_int, 10);

  Token *t = lex("1.5 1.5f 1.5L 0x1p3 2e3");
  check("double", t->ty == ty_double && token_fval(t) == 1.5L, join(t), "1.5");
  check("float", t->next->ty == ty_float, join(t), "1.5f");
  check("ldouble", t->next->next->ty == ty_ldouble, join(t), "1.5L");
  check("hexfloat", token_fval(t->next->next->next) == 8.0L, join(t), "0x1p3");
  check("exp", token_fval(t->next->next->next->next) == 2000.0L, join(t), "2e3");
}

static void test_strings(void) {
  Token *t = lex("\"ab\"");
  check("narrow", t->kind == TK_STR && t->ty->size == 3 && !memcmp(t->str, "ab\0", 3), join(t), "ab");

  t = lex("u\"ab\"");
  check("utf16", t->ty->size == 6 && t->str[0] == 'a' && t->str[2] == 'b' && t->str[4] == 0, join(t), "u\"ab\"");

  t = lex("U\"\\U0001F600\"");
  uint32_t u32;
  memcpy(&u32, t->str, 4);
  check("utf32", t->ty->size == 8 && u32 == 0x1F600, join(t), "U\"\\U0001F600\"");

  t = lex("u\"\\U0001F600\"");
  uint16_t hi, lo;
  memcpy(&hi, t->str, 2);
  memcpy(&lo, t->str + 2, 2);
  check("surrogates", t->ty->size == 6 && hi == 0xD83D && lo == 0xDE00, join(t), "u\"\\U0001F600\"");

  t = lex("L\"x\"");
  check("wide", t->ty->size == 8 && t->ty->base == ty_int, join(t), "L\"x\"");

  t = lex("u8\"\\xc3\\xa9\"");
  check("u8", t->ty->size == 3 && (unsigned char)t->str[0] == 0xc3 && (unsigned char)t->str[1] == 0xa9, join(t), "u8");

  t = lex("\"\\u00e9\"");
  check("ucn-narrow", t->ty->size == 3 && (unsigned char)t->str[0] == 0xc3 && (unsigned char)t->str[1] == 0xa9, join(t), "\\u00e9");

  t = lex("\"\\a\\b\\f\\n\\r\\t\\v\\e\\\\\\'\\\"\\?\\0\\101\\x41\"");
  char want[] = {7, 8, 12, 10, 13, 9, 11, 27, '\\', '\'', '"', '?', 0, 'A', 'A', 0};
  check("escapes", t->ty->size == 16 && !memcmp(t->str, want, 16), join(t), "escapes");

  t = lex("u\"\xc3\xa9\"");   // raw UTF-8 source bytes in a UTF-16 string
  check("utf8-source", t->ty->size == 4 && t->str[0] == (char)0xe9 && t->str[1] == 0, join(t), "u\"é\"");

  t = lex("\"a\" \"b\"");
  check("two strings", t->kind == TK_STR && t->next->kind == TK_STR, join(t), "\"a\" \"b\"");
}

//
// Includes
//

static void write_file(char *path, char *text) {
  FILE *fp = fopen(path, "w");
  if (!fp) {
    printf("cannot write %s\n", path);
    exit(2);
  }
  fputs(text, fp);
  fclose(fp);
}

static void test_includes(void) {
  char *tmp = getenv("TMPDIR");
  if (!tmp)
    tmp = "/tmp";
  char *dir = format("%s/andoc_pp_XXXXXX", tmp);
  if (!mkdtemp(dir)) {
    printf("cannot create temp dir\n");
    exit(2);
  }
  char *d1 = format("%s/d1", dir), *d2 = format("%s/d2", dir);
  mkdir(d1, 0700);
  mkdir(d2, 0700);
  write_file(format("%s/once.h", dir), "#pragma once\nint v = INC_A;\n");
  write_file(format("%s/guard.h", dir), "#ifndef GUARD_H\n#define GUARD_H\nvalue\n#endif\n");
  write_file(format("%s/inc2.h", dir), "inc2\n");
  write_file(format("%s/hdr.h", d1), "#include_next <hdr.h>\nd1\n");
  write_file(format("%s/hdr.h", d2), "d2\n");

  char *main_src = format("#define INC_A 7\n#include \"%s/once.h\"\n#include \"%s/once.h\"\n"
                          "#include \"%s/guard.h\"\n#include \"%s/guard.h\"\n"
                          "#define HDR \"%s/inc2.h\"\n#include HDR\n",
                          dir, dir, dir, dir, dir);
  char *got = join(preprocess(tokenize_buffer("main.c", main_src)));
  check_str("include once/guard/macro", got, "int v = 7 ; value inc2");

  // #include_next: d1/hdr.h continues the search after d1 and finds d2/hdr.h.
  strarray_push(&include_paths, d1);
  strarray_push(&include_paths, d2);
  got = join(preprocess(tokenize_buffer("main.c", "#include <hdr.h>\n")));
  check_str("include_next", got, "d2 d1");

  char *cond = format("#if __has_include(<hdr.h>) && __has_include_next(<hdr.h>) && "
                      "!__has_include(<nope_%s.h>)\nyes\n#endif\n", "x");
  got = join(preprocess(tokenize_buffer("main.c", cond)));
  check_str("__has_include", got, "yes");

  // __has_include with the operand coming from a macro, and __INCLUDE_LEVEL__
  // inside an included file.
  write_file(format("%s/lvl.h", dir), "level __INCLUDE_LEVEL__\n");
  char *mh = format("#define OPER(x) __has_include(x)\n#define NAME \"%s/once.h\"\n"
                    "#if OPER(NAME) && !OPER(\"%s/none.h\")\nyes\n#endif\n#include \"%s/lvl.h\"\n",
                    dir, dir, dir);
  got = join(preprocess(tokenize_buffer("main.c", mh)));
  check_str("__has_include via macro", got, "yes level 1");

  // included_files lists each file once.
  bool found = false;
  for (int i = 0; i < included_files.len; i++)
    if (strstr(included_files.data[i], "once.h"))
      found = true;
  check("included_files", found, "", "once.h listed");
}

//
// Real system headers (smoke test: must preprocess without errors).
//

static void test_system_headers(void) {
  char *gcc_inc = NULL;
  FILE *p = popen("gcc -print-file-name=include 2>/dev/null", "r");
  if (p) {
    char buf[4096];
    if (fgets(buf, sizeof(buf), p)) {
      buf[strcspn(buf, "\n")] = 0;
      gcc_inc = xstrndup(buf, strlen(buf));
    }
    pclose(p);
  }
  strarray_push(&system_include_paths, "/usr/include/x86_64-linux-gnu");
  strarray_push(&system_include_paths, "/usr/include");
  if (gcc_inc)
    strarray_push(&system_include_paths, gcc_inc);

  char *src = "#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n"
              "#include <math.h>\n#include <errno.h>\n#include <stdint.h>\n"
              "#include <limits.h>\n#include <pthread.h>\n#include <sys/types.h>\n"
              "#include <sys/stat.h>\n#include <unistd.h>\n#include <signal.h>\n"
              "int stdio_ok = EOF + INT_MAX + UINT8_MAX + (int)sizeof(struct stat) + (int)SIGINT;\n";
  Token *out = preprocess(tokenize_buffer("sys.c", src));
  int n = 0;
  for (Token *t = out; t->kind != TK_EOF; t = t->next)
    n++;
  check("system headers", n > 1000, format("%d tokens", n), "more than 1000 tokens");

  // Python.h needs the CPython include directory too (skipped without one).
  char *pydir = NULL;
  for (int minor = 20; minor >= 8 && !pydir; minor--) {
    char *d = format("/usr/include/python3.%d", minor);
    if (file_exists(format("%s/Python.h", d)))
      pydir = d;
  }
  if (!pydir) {
    printf("skip  python.h (no /usr/include/python3.*/Python.h)\n");
    return;
  }
  strarray_push(&system_include_paths, pydir);
  char *py = "#include <Python.h>\nint py_ok = PY_VERSION_HEX > 0;\n";
  out = preprocess(tokenize_buffer("py.c", py));
  n = 0;
  for (Token *t = out; t->kind != TK_EOF; t = t->next)
    n++;
  check("python.h", n > 1000, format("%d tokens", n), "more than 1000 tokens");
}


//
// Miscellaneous: #import, poison, -E output, targets.
//

static void test_misc(void) {
  check_pp("#if 0\n#foobar\n#endif\nok\n", "ok");
  check_pp("#warning just a note\nafter\n", "after");
  check_pp("#pragma GCC poison bad_word\nfine\n", "fine");
  check_pp("#ident \"v\"\n#sccs \"w\"\nz\n", "z");
  check_pp("#define BASE __BASE_FILE__\nBASE\n", "\"test.c\"");

  // #import includes a file once.
  char *tmp = getenv("TMPDIR");
  if (!tmp)
    tmp = "/tmp";
  char *dir = format("%s/andoc_pp_imp_XXXXXX", tmp);
  if (!mkdtemp(dir))
    exit(2);
  write_file(format("%s/imp.h", dir), "imp\n");
  char *src = format("#import \"%s/imp.h\"\n#import \"%s/imp.h\"\ndone\n", dir, dir);
  check_str("#import", join(preprocess(tokenize_buffer("i.c", src))), "imp done");

  // -E output: line markers and spacing, and that it reparses to the same tokens.
  Token *out = preprocess(tokenize_buffer("e.c", "int a;\n\nint b = 1 +\n2;\n"));
  char *path = format("%s/out.txt", dir);
  FILE *fp = fopen(path, "w");
  print_tokens(fp, out);
  fclose(fp);
  char *text = read_file_contents(path, NULL);
  check_str("-E output", text, "# 1 \"e.c\"\nint a;\n\nint b = 1 +\n2;\n");

  // Target-dependent predefined macros (aarch64 Android).
  Target saved = target;
  Target t;
  check("target_parse", target_parse("aarch64-linux-android24", &t), "", "parse");
  target = t;
  undef_macro("__gnu_linux__");   // defined by the host's init_macros()
  init_macros();
  reset_macros();
  check_if("__ANDROID__ && __ANDROID_API__ == 24 && __aarch64__", true);
  check_if("__CHAR_UNSIGNED__ && __ARM_ARCH == 8", true);
  check_pp("__WCHAR_TYPE__ __INT_MAX__ __LDBL_MANT_DIG__\n",
           "unsigned int 2147483647 113");
  check_pp("#ifdef __gnu_linux__\nbad\n#else\nno_gnu\n#endif\n", "no_gnu");
  check_num("L'x'", ty_uint, 120);
  check_num("'\\xff'", ty_int, 255);
  target = saved;
  // The Android-only macros must not leak into the host configuration.
  undef_macro("__ANDROID__");
  undef_macro("__ANDROID_API__");
  undef_macro("__ANDROID_MIN_SDK_VERSION__");
  undef_macro("__clang__");
  undef_macro("__clang_major__");
  undef_macro("__clang_minor__");
  undef_macro("__clang_patchlevel__");
  undef_macro("__clang_version__");
  init_macros();
  reset_macros();
}

//
// Regressions found by review (each item is one or more checks).
//

// Writes raw bytes (may contain NUL) to path.
static void write_bytes(char *path, char *buf, size_t len) {
  FILE *fp = fopen(path, "wb");
  if (!fp) {
    printf("cannot write %s\n", path);
    exit(2);
  }
  fwrite(buf, 1, len, fp);
  fclose(fp);
}

// Preprocesses src in a forked child (errors exit the process) with stderr
// going to a file. Returns the child's exit status; *err gets its stderr text.
static int run_in_child(char *src, char **err) {
  char *tmp = getenv("TMPDIR");
  if (!tmp)
    tmp = "/tmp";
  char *errfile = format("%s/andoc_pp_err_%d.txt", tmp, (int)getpid());
  fflush(stdout);
  fflush(stderr);
  pid_t pid = fork();
  if (pid == 0) {
    if (!freopen(errfile, "w", stderr))
      _exit(3);
    reset_macros();
    preprocess(tokenize_buffer("err.c", src));
    exit(0);
  }
  int status = 0;
  waitpid(pid, &status, 0);
  *err = read_file_contents(errfile, NULL);
  if (!*err)
    *err = "";
  return status;
}

// The source must fail with a diagnostic containing want_msg.
static void check_error(char *what, char *src, char *want_msg) {
  char *err;
  int status = run_in_child(src, &err);
  bool ok = WIFEXITED(status) && WEXITSTATUS(status) == 1 && strstr(err, want_msg);
  check(what, ok, err, want_msg);
}

static void test_regressions(void) {
  char *tmp = getenv("TMPDIR");
  if (!tmp)
    tmp = "/tmp";
  char *dir = format("%s/andoc_pp_reg_XXXXXX", tmp);
  if (!mkdtemp(dir)) {
    printf("cannot create temp dir\n");
    exit(2);
  }

  // 1. __FILE__, __LINE__, __INCLUDE_LEVEL__ in a macro defined in a header
  //    and used in the main file give the use site.
  write_file(format("%s/where.h", dir), "#define WHERE __FILE__ __LINE__ __INCLUDE_LEVEL__\n");
  char *src1 = format("#include \"%s/where.h\"\n\nWHERE\n", dir);
  check_str("header macro __FILE__/__LINE__", join(preprocess(tokenize_buffer("main.c", src1))),
            "\"main.c\" 3 0");

  // 2. Unsuffixed hex/octal constants in #if are intmax_t unless they do not fit.
  check_if("0xFFFFFFFF > -1", true);
  check_if("0x7FFFFFFF > -1", true);
  check_if("0xFFFFFFFFFFFFFFFF > -1", false);
  check_if("0xFFFFFFFFu > -1", false);
  check_if("017777777777 > -1", true);

  // 3. A negative shift count shifts the other way (as GCC does).
  check_if("(1 << -1) == 0", true);
  check_if("(4 >> -2) == 16", true);
  check_if("(1 << -1) == 0 && (8 << -2) == 2", true);

  // 4. Directives inside macro arguments are processed.
  check_pp("#define F(x) [x]\nF(a\n#ifdef NOPE\nb\n#else\nc\n#endif\n)\n", "[ a c ]");
  check_pp("#define F(x,y) [x|y]\nF(1\n#define Z 9\n,Z)\n", "[ 1 | 9 ]");

  // 5. Include nesting is limited to 200 levels.
  write_file(format("%s/self.h", dir), format("#include \"%s/self.h\"\n", dir));
  check_error("include nested too deeply",
              format("#include \"%s/self.h\"\n", dir), "nested too deeply");

  // 6. A '#' produced by a macro expansion does not start a directive.
  check_pp("#define HASH #\nHASH define X 1\nX\n", "# define X 1 X");

  // 7. __has_include(<NAME.h>) does not expand NAME inside <...>.
  check_pp("#define NAME stdio\n#if __has_include(<NAME.h>)\nT\n#else\nF\n#endif\n", "F");

  // 8. __VA_OPT__ with ##, and #__VA_OPT__ (C23), as GCC does.
  check_pp("#define HV(a,...) a ## __VA_OPT__(b)\nHV(x) HV(x,1)\n", "x xb");
  check_pp("#define SO(...) #__VA_OPT__(a b)\nSO(1) SO()\n", "\"a b\" \"\"");
  check_pp("#define PO(a,...) __VA_OPT__(a) ## x\nPO(q,1) PO(q)\n", "qx x");
  check_pp("#define STR(x) #x\n#define XSTR(x) STR(x)\n"
           "#define OPT(a, ...) a __VA_OPT__(- __VA_ARGS__ -) end\n"
           "XSTR(OPT(a, b)) XSTR(OPT(a))\n",
           "\"a - b - end\" \"a end\"");

  // 9. A NUL byte is skipped and the rest of the file is kept.
  char *nulpath = format("%s/nul.c", dir);
  write_bytes(nulpath, "int a;\0int b;\n", 14);
  Token *nul = tokenize_file(nulpath);
  check_str("NUL bytes ignored", join(preprocess(nul)), "int a ; int b ;");

  // 10. A hexadecimal or binary constant needs digits after its prefix.
  check_error("0x without digits", "0xu\n", "invalid numeric constant");
  check_error("0xL without digits", "0xL\n", "invalid numeric constant");
  check_error("0bu without digits", "0bu\n", "invalid digit in binary constant");

  // 11. Deep recursive macro chains (hidesets stay cheap).
  char *chain = "";
  for (int i = 1; i <= 2000; i++)
    chain = format("%s#define F%d(x) F%d(x)\n", chain, i, i - 1);
  chain = format("#define F0(x) x\n%sF2000(ok)\n", chain);
  check_pp(chain, "ok");

  // 12. A macro argument's expansion does not keep the macros it was expanded
  //     inside disabled (matches GCC and Clang).
  check_pp("#define A 2 y y g f )\n#define B A f ( A 2 g\n#define C(x, y) #y A y\n"
           "#define f ( ) f B\n#define g(x) z B y y\nC(g,(B))\n",
           "\"(B)\" 2 y y g ( ) f A f ( A 2 g ) ( 2 y y z 2 y y g ( ) f B ) ( ) f B "
           "( 2 y y g ( ) f B ) 2 g y y f B ) ( ) f B ( 2 y y z 2 y y g ( ) f B ) "
           "( ) f B ( 2 y y g ( ) f B ) 2 g y y f B ) 2 g )");
  check_pp("#define B g f\n#define f ( ) B\n#define g(x) z B\n#define C(x) x\nC(B)\n",
           "z g ( ) B B");

  // 13. Stringizing a lone backslash gives "" with a warning, as GCC does.
  check_pp("#define F(x) #x\nF(\\)\nF(a\\)\n", "\"\" \"a\"");

  // 14. #pragma message concatenates adjacent string literals.
  char *err;
  run_in_child("#pragma message(\"a\" \"b\")\nz\n", &err);
  check("#pragma message concatenates", strstr(err, "note: #pragma message: ab") != NULL, err,
        "note: #pragma message: ab");

  // 15. The __clang__ macros are defined only for Android targets.
  check_if("defined(__clang__)", false);

  // 16. SOURCE_DATE_EPOCH sets __DATE__, __TIME__ and __TIMESTAMP__.
  setenv("SOURCE_DATE_EPOCH", "0", 1);
  check_pp("__TIMESTAMP__ __DATE__ __TIME__\n", "\"Thu Jan  1 00:00:00 1970\" \"Jan  1 1970\" \"00:00:00\"");
  unsetenv("SOURCE_DATE_EPOCH");

  // 17. Include guards written as #if !defined(X) or #if !defined X.
  write_file(format("%s/g2.h", dir), "#if !defined(G2_H)\n#define G2_H\nbody\n#endif\n");
  write_file(format("%s/g3.h", dir), "#if !defined G3_H\n#define G3_H\nbody3\n#endif\n");
  write_file(format("%s/ng.h", dir), "#if !defined(NG_H)\nA\n#else\nB\n#endif\n");
  char *src17 = format("#include \"%s/g2.h\"\n#include \"%s/g2.h\"\n"
                       "#include \"%s/g3.h\"\n#include \"%s/g3.h\"\n"
                       "#include \"%s/ng.h\"\n#include \"%s/ng.h\"\n",
                       dir, dir, dir, dir, dir, dir);
  check_str("include guards #if !defined", join(preprocess(tokenize_buffer("g.c", src17))),
            "body body3 A A");
}

int main(void) {
  target_set_host_default(&target);
  init_macros();

  test_macros();
  test_stringize_paste();
  test_variadic();
  test_dynamic_and_lines();
  test_conditionals();
  test_if_expressions();
  test_pragmas();
  test_tokens();
  test_numbers();
  test_strings();
  test_includes();
  test_system_headers();
  test_misc();
  test_regressions();

  printf("pp tests: %d passed, %d failed\n", npass, nfail);
  return nfail != 0;
}
