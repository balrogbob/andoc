// andoc.h - shared definitions for every AndoC module.
//
// AndoC is a C11 compiler (with the GNU and Clang extensions that real-world
// headers and Python extension modules use) that runs on Android and Linux
// and produces ELF code for aarch64 and x86_64.
//
// Pipeline (see docs/DESIGN.md):
//
//   tokenize.c   source bytes  -> Token list
//   preprocess.c Token list    -> macro-expanded Token list
//   parse.c      Token list    -> Obj list (functions and globals, typed AST)
//   type.c       type constructors, add_type(), usual arithmetic conversions
//   codegen_x86_64.c / codegen_arm64.c
//                Obj list      -> ObjFile (sections + symbols + relocations)
//   elf_write.c  ObjFile       -> ELF relocatable file (.o)
//   elf_read.c   .o / .a / .so -> ObjFile / archive members / dynamic symbols
//   link.c       ObjFiles + shared libs -> ELF shared object or executable
//   main.c       gcc-compatible driver (cc, ld, ar modes)
//
// Ownership rule: this header is owned by the orchestrator. Module authors
// must not change existing declarations; module-private helpers stay static
// in their own .c file.
//
// Memory: the compiler is a short-lived process. Allocate with calloc /
// malloc / strdup and never free.

#ifndef ANDOC_H
#define ANDOC_H

#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#ifdef __APPLE__
#define _DARWIN_C_SOURCE   // _POSIX_C_SOURCE alone hides parts of the macOS headers
#endif
#ifdef _WIN32
#define __USE_MINGW_ANSI_STDIO 1   // C99 printf formats (%zu, %lld)
#endif
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdnoreturn.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

// Host portability. The compiler builds on Linux, Android, macOS and Windows
// (mingw-w64); what differs is kept to this block, util.c and main.c.
#ifdef _WIN32
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#define realpath(p, r) _fullpath((r), (p), 4096)
#endif
// printf-style checking: mingw's plain `printf` archetype is the Microsoft
// one, but __USE_MINGW_ANSI_STDIO makes the formats the C99 ones.
#ifdef __MINGW32__
#define ANDOC_PRINTF gnu_printf
#else
#define ANDOC_PRINTF printf
#endif
#ifndef O_BINARY
#define O_BINARY 0
#endif

#define ANDOC_VERSION "0.1.0"

#define MAX(x, y) ((x) < (y) ? (y) : (x))
#define MIN(x, y) ((x) < (y) ? (x) : (y))

#ifndef __GNUC__
#define __attribute__(x)
#endif

typedef struct Type Type;
typedef struct Node Node;
typedef struct Member Member;
typedef struct Enumerator Enumerator;
typedef struct Relocation Relocation;
typedef struct Hideset Hideset;
typedef struct Obj Obj;
typedef struct Token Token;
typedef struct File File;

//
// util.c - strings, vectors, hash map, diagnostics
//

typedef struct {
  char **data;
  int capacity;
  int len;
} StringArray;

void strarray_push(StringArray *arr, char *s);
extern StringArray dll_exports;   // names of the __declspec(dllexport) definitions of the last parse()
char *format(char *fmt, ...) __attribute__((format(ANDOC_PRINTF, 1, 2)));
char *xstrndup(const char *s, size_t n);
void *xcalloc(size_t n, size_t size);   // aborts on out-of-memory
void *arena_alloc(size_t size);         // zeroed memory that is never freed
bool startswith(const char *p, const char *q);
bool endswith(const char *p, const char *q);
uint64_t align_to(uint64_t n, uint64_t align);   // align must be a power of 2 (or 0/1)
char *read_file_contents(char *path, size_t *len); // NULL if unreadable; "-" = stdin
bool file_exists(char *path);
// Paths of the host: on Windows '\\' separates too, and "C:..." is absolute.
bool is_path_sep(char c);
char *last_path_sep(char *path);        // NULL if there is none
bool is_absolute_path(char *path);
bool glob_match(const char *pat, const char *s);
void write_output_file(const char *path, const void *data, size_t len, bool executable);

// Growable byte buffer used for section contents and output files.
typedef struct {
  uint8_t *data;
  size_t len;
  size_t cap;
} ByteBuf;

void buf_reserve(ByteBuf *b, size_t extra);
void buf_write(ByteBuf *b, const void *p, size_t n);
void buf_u8(ByteBuf *b, uint8_t v);
void buf_u16(ByteBuf *b, uint16_t v);   // little-endian
void buf_u32(ByteBuf *b, uint32_t v);
void buf_u64(ByteBuf *b, uint64_t v);
void buf_zero(ByteBuf *b, size_t n);
void buf_align(ByteBuf *b, size_t align); // pad with zeros
void buf_patch_u32(ByteBuf *b, size_t off, uint32_t v);
void buf_patch_u64(ByteBuf *b, size_t off, uint64_t v);
uint32_t buf_read_u32(ByteBuf *b, size_t off);

// String-keyed hash map (keys are not copied).
typedef struct {
  char *key;
  int keylen;
  void *val;
} HashEntry;

typedef struct {
  HashEntry *buckets;
  int capacity;
  int used;
} HashMap;

void *hashmap_get(HashMap *map, char *key);
void *hashmap_get2(HashMap *map, char *key, int keylen);
void hashmap_put(HashMap *map, char *key, void *val);
void hashmap_put2(HashMap *map, char *key, int keylen, void *val);
void hashmap_delete(HashMap *map, char *key);
void hashmap_delete2(HashMap *map, char *key, int keylen);
// Iterate: for (int i = 0; i < map->capacity; i++) if (hashmap_slot_used(map, i)) ...
bool hashmap_slot_used(HashMap *map, int i);

// Diagnostics. error* print "file:line:col: error: msg", the source line and
// a caret, then exit(1). warn_tok prints a warning and continues.
noreturn void error(char *fmt, ...) __attribute__((format(ANDOC_PRINTF, 1, 2)));
noreturn void error_at(char *loc, char *fmt, ...) __attribute__((format(ANDOC_PRINTF, 2, 3)));
noreturn void error_tok(Token *tok, char *fmt, ...) __attribute__((format(ANDOC_PRINTF, 2, 3)));
int token_column(Token *tok);         // counts from 1
void warn_tok(Token *tok, char *fmt, ...) __attribute__((format(ANDOC_PRINTF, 2, 3)));
extern bool opt_quiet_warnings;   // -w
extern void (*before_leave)(void); // called first, if set
extern jmp_buf *error_trap;       // when set, error_tok jumps there and prints nothing (C++: cxx_try)
extern void (*error_context)(void);  // called after an error's message
void note_tok(Token *tok, char *fmt, ...) __attribute__((format(printf, 2, 3)));

// Diagnostics with a -W name. The level is what happens without options:
// DG_OFF nothing, DG_WARN a warning, DG_ERROR an error. -W<opt>, -Wno-<opt>,
// -Werror=<opt>, -Wno-error=<opt>, -fpermissive and #pragma GCC diagnostic
// change it, and nothing is reported in system headers. Returns normally
// unless it was an error.
enum { DG_OFF, DG_WARN, DG_ERROR };
#define DG_C23 (opt_c_version >= 202311 ? DG_ERROR : DG_WARN)
#define DG_C99 (opt_c_version >= 199901 ? DG_ERROR : DG_WARN)
void diag_tok(Token *tok, int level, char *opt, char *fmt, ...) __attribute__((format(ANDOC_PRINTF, 4, 5)));
void diag_option(char *arg);                 // a -W..., -pedantic or -fpermissive argument
bool diag_known(char *a);                  // whether it names a warning that andoc has
void diag_pragma(Token *at, char *action, char *opt); // "push", "pop", "ignored", "warning", "error"
extern StringArray system_header_dirs;       // files below these are system headers

//
// target.c - description of the machine we generate code for
//

typedef enum { ARCH_X86_64, ARCH_ARM64 } Arch;
typedef enum { OS_ANDROID, OS_LINUX, OS_WINDOWS } TargetOS;

typedef struct {
  Arch arch;
  TargetOS os;
  int api_level;            // Android API level (__ANDROID_API__); 0 on Linux
  char *triple;             // e.g. "aarch64-linux-android24"
  bool char_is_unsigned;    // true on aarch64
  int long_double_size;     // 16 everywhere we support
  bool long_double_is_quad; // IEEE binary128 (Android, aarch64 Linux); false = x87 80-bit (x86_64 Linux)
  bool pic;                 // generate position-independent code (always true for Android)
  // Windows (x86_64 only). Two flavours share the PE linker and the MS x64
  // calling convention:
  //   x86_64-windows        native: LLP64 (long is 4 bytes), ucrtbase.dll
  //   x86_64-windows-posix  POSIX layer: LP64 (long is 8 bytes), andoc-posix.dll
  bool posix;               // the -posix flavour (meaningful only on OS_WINDOWS)
  bool ms_abi;              // Microsoft x64 calling convention (OS_WINDOWS)
  int long_size;            // sizeof(long): 8, or 4 on native Windows
  bool long_double_is_double; // long double has the format and size of double (Windows)
} Target;

// Instructions beyond the base architecture that code may use without asking
// (-msse4.1, -march=...).
enum {
  ISA_SSE3 = 1 << 0, ISA_SSSE3 = 1 << 1, ISA_SSE41 = 1 << 2, ISA_SSE42 = 1 << 3, ISA_POPCNT = 1 << 4,
  ISA_CRC32 = 1 << 5, ISA_AES = 1 << 6, ISA_PCLMUL = 1 << 7, ISA_SHA = 1 << 8, ISA_BMI = 1 << 9, ISA_BMI2 = 1 << 10,
  ISA_LZCNT = 1 << 11, ISA_MOVBE = 1 << 12, ISA_ADX = 1 << 13, ISA_RDRND = 1 << 14, ISA_RDSEED = 1 << 15,
  ISA_PRFCHW = 1 << 16, ISA_LAHF = 1 << 17, ISA_XSAVE = 1 << 18, ISA_AVX = 1 << 19, ISA_AVX2 = 1 << 20,
  ISA_FMA = 1 << 21, ISA_F16C = 1 << 22,
  ISA_ARM_CRC = 1 << 0, ISA_ARM_LSE = 1 << 1, ISA_ARM_RDMA = 1 << 2, ISA_ARM_AES = 1 << 3, ISA_ARM_SHA2 = 1 << 4,
  ISA_ARM_CRYPTO = 1 << 5, ISA_ARM_SHA3 = 1 << 6, ISA_ARM_SM4 = 1 << 7, ISA_ARM_FP16 = 1 << 8, ISA_ARM_FP16FML = 1 << 9,
  ISA_ARM_DOTPROD = 1 << 10, ISA_ARM_RCPC = 1 << 11, ISA_ARM_I8MM = 1 << 12, ISA_ARM_BF16 = 1 << 13,
  ISA_ARM_FCMA = 1 << 14, ISA_ARM_JCVT = 1 << 15, ISA_ARM_FRINT = 1 << 16,
  ISA_MISSING = 1 << 30,  // a feature that andoc has no functions for: such a function is an error
  ISA_KNOWN = 1u << 31,   // Attr.isa is set
};
// Those of the function that is compiled, or of the file (or the last #pragma GCC target).
extern unsigned opt_isa;
void isa_default(void);
bool isa_option(char *a);
void isa_macros(void (*define)(char *name, char *value));
// What the argument of __attribute__((target(...))) makes of isa. Returns false
// if it is no such argument.
bool isa_target(char *s, unsigned *isa);
// The macros that change with the features.
void isa_change_macros(unsigned from, unsigned to, void (*define)(char *name, char *value), void (*undef)(char *name));

extern Target target;   // the single global target, set by the driver before anything else
// Parse "aarch64-linux-android24", "x86_64-linux-android", "aarch64-linux-gnu",
// "x86_64-pc-linux-gnu", "arm64", "x86_64"... Returns false if unknown.
bool target_parse(char *triple, Target *out);
void target_set_host_default(Target *out);  // the machine andoc itself runs on
// Bytes of a long double constant in the target's format (see target.c).
void ldouble_target_bytes(long double v, uint8_t out[16]);
// Bits of a float or double constant. A signaling NaN (__builtin_nans) cannot
// be carried by a host value, which a conversion would quiet; snan_value() is
// a quiet NaN that stands for it and that these functions recognize.
uint32_t float_const_bits(long double v);
uint64_t double_const_bits(long double v);
long double snan_value(void);
bool is_snan_value(long double v);
// The value of a floating constant's text in an IEEE format of 2, 4, 8 or 16
// bytes, or in the x87 one of 10 (parse.c).
void literal_bytes(char *text, int len, int size, uint8_t out[16]);
bool ldouble_literal_bits(Node *node, uint64_t *lo, uint64_t *hi); // parse.c: exact literal on binary128 targets

//
// tokenize.c
//

typedef enum {
  TK_IDENT,   // identifiers
  TK_PUNCT,   // punctuators
  TK_KEYWORD, // keywords
  TK_STR,     // string literals
  TK_NUM,     // numeric literals (after convert_pp_tokens)
  TK_PP_NUM,  // preprocessing numbers
  TK_EOF,     // end of file
  TK_EMBED,   // #embed data: a comma-separated list of the val bytes at str
} TokenKind;

struct File {
  char *name;
  int file_no;
  char *contents;   // NUL-terminated, newline-terminated, line continuations already removed
  // For #line
  char *display_name;
  int line_delta;
};

struct Token {
  TokenKind kind;
  int len;          // of the spelling, at loc
  Token *next;
  int64_t val;      // TK_NUM integer value
  char *loc;        // points into File.contents
  Type *ty;         // TK_NUM / TK_STR type
  const long double *fval; // TK_NUM of a floating type: the value (token_fval)
  uint64_t *wide;   // TK_NUM of a _BitInt type wider than 64 bits: its limbs (ty->size bytes)
  char *str;        // TK_STR contents, already decoded, with terminating NUL(s);
                    // C++: the Name of an identifier, the ud-suffix of a TK_NUM

  File *file;
  Hideset *hideset; // for macro expansion
  Token *origin;    // if expanded from a macro, the original token
  char *filename;   // display name (honours #line)
  int line_no;
  int line_delta;
  bool at_bol;      // first token on its line
  bool has_space;   // preceded by whitespace
};

long double token_fval(const Token *tok);
void set_token_fval(Token *tok, long double v);

// The language version selected with -std=, as in __STDC_VERSION__ (199000 for
// C90); 201112 without -std=. Rules that conflict with older code apply only
// when it is at least 202311.
extern int opt_c_version;
extern int opt_cxx_version;   // C++: 201103, 201402, 201703 or 202002; 0 in C
extern bool opt_exceptions;   // C++: not -fno-exceptions
extern bool opt_non_call_exceptions;   // a signal handler may throw

bool same_text(Token *tok, char *op);
// tok's text == op. Most calls are told apart by the first character (but a
// punctuator can have another spelling, see same_text).
static inline bool equal(Token *tok, char *op) {
  char c = *tok->loc;
  if (tok->len > 0 && c != *op &&
      (tok->kind != TK_PUNCT || !(c == '<' || c == ':' || c == '%' || (unsigned)((c | 32) - 'a') < 26)))
    return false;
  return same_text(tok, op);
}
Token *skip(Token *tok, char *op);          // error unless equal(tok, op)
bool consume(Token **rest, Token *tok, char *str);
void convert_pp_tokens(Token *tok);         // TK_PP_NUM -> TK_NUM, idents -> keywords
File **get_input_files(void);
File *new_file(char *name, int file_no, char *contents);
Token *tokenize_string_literal(Token *tok, Type *basety);
Token *tokenize(File *file);
Token *tokenize_file(char *filename);       // NULL if the file can't be read
Token *tokenize_buffer(char *name, char *contents); // contents need not end in '\n'
bool unicode_is_xid(uint32_t cp, bool start);   // unicode_id.c
// Tokenize generated text (pasted/stringized tokens) without registering a file.
Token *tokenize_scratch(char *name, char *text, File *origin);

#define unreachable() error("internal error at %s:%d", __FILE__, __LINE__)

//
// preprocess.c
//

extern StringArray include_paths;        // -I, then system dirs, searched by <...>
extern StringArray quote_include_paths;  // -iquote dirs, searched first by "..."
extern StringArray system_include_paths; // -isystem / -idirafter, searched after -I
extern StringArray included_files;       // every file opened, for -M/-MD output

extern StringArray embed_paths;          // --embed-dir, for #embed after the include dirs
void split_embed(Token *t, int64_t n);   // t := its first n bytes; ',' and the rest follow
void embed_first(Token *t);              // t := the number of its first byte; the rest follows

int math_function(char *name);           // of __builtin_NAME: the number of arguments

extern bool opt_pp_asm;                  // assembler-with-cpp: looser rules for tokens and '#' lines
extern bool opt_preprocess_only;         // -E: preprocess() leaves pp-numbers and names alone

void init_macros(void);                  // predefined macros for `target`
void define_macro(char *name, char *buf);// buf is the replacement text
void undef_macro(char *name);
Token *preprocess(Token *tok);           // runs the preprocessor, then convert_pp_tokens
// Write the preprocessed token stream as text (-E), with line markers.
void print_tokens(FILE *out, Token *tok);
// print_tokens with line markers optional (-E -P passes false).
void print_tokens_ex(FILE *out, Token *tok, bool linemarkers);
void tokens_text(ByteBuf *out, Token *tok, bool linemarkers);
// Write the macros in effect as "#define" lines, sorted by name (-dM).
void dump_macros(FILE *out);

//
// parse.c
//

// Variable or function
struct Obj {
  Obj *next;
  char *name;      // C name
  char *asm_name;  // symbol name from `__asm__("x")` labels, or NULL (use name)
  Type *ty;
  Token *tok;      // representative token
  bool is_local;   // local or global/function
  int align;       // alignment

  // Local variable
  int offset;      // frame offset; codegen assigns it (parser leaves 0)

  // Global variable or function
  bool is_function;
  unsigned isa;        // function: the processor features it is compiled for (ISA_*)
  bool has_target;     // ... which an attribute says
  Token *avx_tok;      // what needs AVX in a function without it, or NULL
  bool is_definition;
  bool is_static;
  bool is_extern;
  bool is_weak;        // __attribute__((weak)) or #pragma weak; C++: also what any file may define
  bool is_weak_attr;   // ... and the attribute says so
  bool is_dllexport;   // __declspec(dllexport): listed in the object's .andoc.exports
  bool is_dllimport;   // __declspec(dllimport) data: used as *__imp_<name>
  bool is_hidden;      // visibility("hidden"/"internal") or -fvisibility=hidden default
  bool has_visibility; // some declaration has the visibility attribute
  bool is_protected;   // visibility("protected")
  char *section;       // __attribute__((section("name"))), or NULL
  bool is_string;      // the characters of a string literal, or of __func__
  char *alias_target;  // __attribute__((alias("sym"))), or NULL
  bool is_ifunc;       // __attribute__((ifunc("sym"))): alias_target chooses the address at load time
  bool is_used_attr;   // __attribute__((used)): always emit
  bool addr_taken;     // locals of _BitInt type, set by bitint.c: its address is used
  bool is_noinline;    // __attribute__((noinline)) / noipa: never inlined
  struct LazyBody *lazy;  // the body, not parsed yet (parse.c)
  bool fenv_access;    // #pragma STDC FENV_ACCESS ON, or optnone: no optimization, not inlined
  bool is_always_inline; // __attribute__((always_inline)): inlined past size limits
  bool is_gnu_inline;  // __attribute__((gnu_inline)): `extern inline` only serves inlining
  bool is_placeholder; // declared by the compiler (a builtin, an implicit declaration):
                       // the first real declaration replaces the type
  bool is_register;    // declared with `register`: has no address
  char *asm_reg;       // register long x asm("r10"): the register, for asm operands
  uint32_t asm_clobber[2];   // function: integer and vector registers in the clobber lists of its asm statements
  bool is_literal;     // the object of a compound literal
  bool is_auto_literal;// a compound literal with automatic storage duration, kept static
                       // because it is a static object's initializer: no address constant
  char *nodiscard;     // [[nodiscard]] / [[deprecated]] message ("" without one), or NULL
  char *deprecated;
  struct ConstexprVal *constval; // value of a constexpr object (parse.c), or NULL
  Node *cval;          // C++: value of a constant variable of scalar type, or NULL
  bool is_constant;    // C++: init_data and rel are its value for good
  bool emit_on_use;    // C++: a definition once something refers to it
  bool is_no_destroy;  // C++: [[clang::no_destroy]]
  bool is_by_ptr;      // C++: parameter that is the address of its object
  struct CxxFunc *fn;  // C++: the function this is a symbol of
  struct Decl *cxx_decl;  // C++: the variable with linkage
  void *eval;          // C++: the object in the constant evaluation that is running

  // Global variable
  bool is_tentative;
  bool is_tls;         // _Thread_local / __thread
  bool is_common;      // tentative definition with -fcommon (default: off)
  char *init_data;     // initial bytes (ty->size of them), NULL = zero-filled (.bss)
  Relocation *rel;     // pointers inside init_data

  // Function
  bool is_inline;
  bool is_noreturn;
  bool is_variadic_def; // defined with ...
  Obj *params;         // in declaration order
  Node *body;
  Obj *locals;         // all locals including params (parser order; params first is not guaranteed)
  Obj *va_area;        // NULL; backends allocate their own register save area
  Obj *alloca_bottom;  // NULL unless the function calls alloca or has a VLA
  bool calls_alloca;   // __builtin_alloca is used: that storage lasts until the return
  int stack_size;      // set by codegen
  int constructor_prio; // >0: __attribute__((constructor[(prio)])) ; 65535 when no prio given
  int destructor_prio;  // likewise for destructor

  // Static inline function liveness: emit a function only if it is live.
  bool is_live;
  bool is_root;        // non-static, or address taken from a live root, or used attribute
  StringArray refs;    // names of functions/globals this function references
};

// Global variable can be initialized either by a constant expression
// or a pointer to another global variable plus an addend. This struct
// represents the latter.
struct Relocation {
  Relocation *next;
  int offset;      // byte offset inside init_data
  char **label;    // points at the target Obj's name (resolve with asm_name rules)
  int64_t addend;
};

typedef enum {
  ND_NULL_EXPR, // Do nothing
  ND_ADD,       // +
  ND_SUB,       // -
  ND_MUL,       // *
  ND_DIV,       // /
  ND_NEG,       // unary -
  ND_MOD,       // %
  ND_BITAND,    // &
  ND_BITOR,     // |
  ND_BITXOR,    // ^
  ND_SHL,       // <<
  ND_SHR,       // >> (arithmetic if lhs signed, logical otherwise)
  ND_EQ,        // ==
  ND_NE,        // !=
  ND_LT,        // <
  ND_LE,        // <=
  ND_ASSIGN,    // =
  ND_COND,      // ?:
  ND_COMMA,     // ,
  ND_MEMBER,    // . (struct member access)
  ND_ADDR,      // unary &
  ND_DEREF,     // unary *
  ND_NOT,       // !
  ND_BITNOT,    // ~
  ND_LOGAND,    // &&
  ND_LOGOR,     // ||
  ND_RETURN,    // "return"
  ND_IF,        // "if"
  ND_FOR,       // "for" or "while"
  ND_DO,        // "do"
  ND_SWITCH,    // "switch"
  ND_CASE,      // "case"
  ND_BLOCK,     // { ... }
  ND_GOTO,      // "goto"
  ND_GOTO_EXPR, // "goto *expr" (computed goto)
  ND_LABEL,     // Labeled statement
  ND_LABEL_VAL, // &&label (labels-as-values)
  ND_FUNCALL,   // Function call
  ND_EXPR_STMT, // Expression statement
  ND_STMT_EXPR, // GNU statement expression ({ ... })
  ND_VAR,       // Variable
  ND_VLA_PTR,   // VLA designator
  ND_NUM,       // Integer or floating constant
  ND_CAST,      // Type cast
  ND_MEMZERO,   // Zero-clear a stack variable
  ND_ASM,       // Inline assembly (see Node.asm_stmt)
  ND_CAS,       // __atomic_compare_exchange / __sync_bool_compare_and_swap
  ND_EXCH,      // __atomic_exchange
  ND_ATOMIC_RMW,// __atomic_fetch_op / __atomic_op_fetch / __sync_* (see Node.atomic_op)
  ND_ATOMIC_LOAD,  // __atomic_load_n(lhs ptr)
  ND_ATOMIC_STORE, // __atomic_store_n(lhs ptr, rhs val)
  ND_FENCE,     // __atomic_thread_fence / __sync_synchronize
  ND_VA_START,  // va_start(lhs ap)   lhs: pointer to va_list object
  ND_VA_ARG,    // va_arg(lhs ap, T) lhs: pointer to va_list; node->ty is pointer_to(T);
                //   the value is the address of the argument; the parser wraps the
                //   node in ND_DEREF
  ND_VA_COPY,   // va_copy(lhs dst, rhs src) both pointers to va_list objects
  ND_ALLOCA,    // __builtin_alloca(lhs size) -> void*
  ND_BUILTIN,   // other builtins, see BuiltinKind; operands in args/lhs/rhs
  ND_TRY,       // then = body, els = handler for exceptions that leave a call in it (docs/CXX.md)
  ND_EH_SEL,    // int: the selector value of the type_info object var (NULL: catch (...))
  ND_EH_RESUME, // goes on with the exception outside the ND_TRY whose handler this is in
  ND_COMPLEX,   // the complex value with the parts lhs and rhs; complex.c replaces it
  // Vectors. vector.c replaces them, and most operators on vectors, except ND_INSN.
  ND_VSPLAT,    // the vector whose elements are all lhs
  ND_VLANES,    // the vector of the elements args
  ND_VELEM,     // element rhs of the vector lhs: an lvalue when lhs is one
  ND_VSHUF,     // the elements `lanes` of lhs and rhs (one after the other); -1: any value
  ND_VSHUFV,    // the same with the vector cond instead of constants; rhs may be NULL
  ND_VCONV,     // each element of lhs converted
  ND_INSN,      // an instruction with the operands args (insn.h)
  // C++ expressions that exist only inside the front end (cxx.h)
  ND_CXX_SET,   // names a set of overloaded functions, or a member function of lhs
  ND_CXX_PRV,   // class prvalue without an object yet
  ND_CXX_LIST,  // braced initializer list
} NodeKind;

typedef enum {
  BI_TRAP,          // __builtin_trap / __builtin_unreachable (emits a trap instruction)
  BI_CLZ,           // __builtin_clz/clzl/clzll (lhs; node->ty int; operand size from lhs->ty)
  BI_CTZ,
  BI_POPCOUNT,
  BI_FFS,           // ffs semantics: 1 + index of lowest set bit, 0 if none
  BI_PARITY,
  BI_BSWAP16, BI_BSWAP32, BI_BSWAP64,
  BI_CLRSB,
  BI_FRAME_ADDRESS, // __builtin_frame_address(0)
  BI_RETURN_ADDRESS,// __builtin_return_address(0)
  BI_ADD_OVERFLOW,  // __builtin_{add,sub,mul}_overflow(lhs a, rhs b, cond=ptr): result bool
  BI_SUB_OVERFLOW,
  BI_MUL_OVERFLOW,
  BI_PREFETCH,      // no-op (operands still evaluated)
  BI_SETJMP,        // reserved
  BI_UMULH,         // high 64 bits of the product of two unsigned 64-bit values (lhs, rhs)
  BI_UNREACHABLE,   // __builtin_unreachable (IR_UNREACHABLE; the old backends trap like BI_TRAP)
} BuiltinKind;

typedef enum { AT_ADD, AT_SUB, AT_AND, AT_OR, AT_XOR, AT_NAND } AtomicOp;

// AST node conventions (parser and backends rely on these):
// * Pointer arithmetic is already scaled by the parser (ptr + n*size; ptr-ptr
//   divided); backends do plain integer arithmetic on pointers.
// * Loops (ND_FOR, ND_DO) and ND_SWITCH carry brk_label/cont_label. `break` and
//   `continue` are ND_GOTO whose unique_label is that string. ND_GOTO and
//   ND_LABEL use unique_label as the label key.
// * ND_SWITCH: cond = value, then = body, case_next = chain of ND_CASE nodes,
//   default_case = the default ND_CASE (or NULL). ND_CASE: label key in
//   unique_label (fallback: label), range begin..end, statement in lhs.
// * ND_CAS: cas_addr = pointer, cas_old = pointer to expected value,
//   cas_new = desired value; result bool. ND_EXCH / ND_ATOMIC_RMW /
//   ND_ATOMIC_STORE: lhs = pointer, rhs = operand. ND_ATOMIC_LOAD: lhs = pointer.
// * ND_VLA_PTR: var = the VLA variable; as a value it is the VLA's data
//   pointer (stored in the variable's slot); as an lvalue, the slot itself.
// * Obj.params is a tail of the function's Obj.locals list (shared `next`).
// * Locals (including ret_buffer temps) arrive with offset 0; backends assign.
// A file has millions of nodes, and most of them need few of the fields; the
// others are in a NodeX, which a node has once one of them is set. Read them
// with nx(node)->field and set them with nxw(node)->field. Copy a node with
// copy_node(), or the copies would share their NodeX.
typedef struct NodeX {
  Node *owner;

  // "if" or "for" statement
  Node *cond;
  Node *then;
  Node *els;
  Node *init;
  Node *inc;

  // "break" and "continue" labels
  char *brk_label;
  char *cont_label;

  // Goto or labeled statement, or labels-as-values
  char *label;
  char *unique_label;
  Node *goto_next;

  // Switch
  Node *case_next;
  Node *default_case;

  // Case
  int64_t begin;
  int64_t end;  // case ranges (GNU "case 1 ... 5"); begin == end for plain cases

  // "asm" statement (asm_stmt.h). A register operand is a value in asm_inputs
  // and a local variable in asm_outputs; a memory operand is an address in
  // asm_inputs. asm_labels are the ND_GOTO of asm goto.
  union {
    struct AsmStmt *asm_stmt;
    struct Insn *insn;   // ND_INSN
    int8_t *lanes;       // ND_VSHUF: ty->array_len of them
  };
  Node *asm_outputs;   // ND_VAR nodes (via next)
  Node *asm_inputs;    // (via next)
  Node *asm_labels;    // (via next)

  // Atomic operation
  Node *cas_addr;
  Node *cas_old;   // pointer to expected value (written back on failure)
  Node *cas_new;
  AtomicOp atomic_op;

  // C++ exceptions (ND_TRY)
  int eh_ntypes;
  Obj *eh_ptr;      // local that receives the exception's pointer
  Obj *eh_sel;      // local int that receives the selector
  Obj **eh_types;   // type_info objects caught, in order; NULL for catch (...)

  // Labels, gotos, switches: the innermost declaration of a variably modified
  // type in scope here (parse.c)
  struct VmDecl *vm_scope;

  // Numeric literal
  uint64_t *wide;   // ND_NUM of a _BitInt type wider than 64 bits: its limbs (ty->size bytes)
  long double fval;
} NodeX;

struct Node {
  NodeKind kind;
  BuiltinKind builtin;
  Node *next;    // Next node (statement lists, argument lists)
  Type *ty;      // Type, e.g. int or pointer to int
  Token *tok;    // Representative token
  union {
    Node *lowered; // bitint.c: this node's replacement, once made
    Node *half;    // half.c: likewise, later
    Node *vec;     // vector.c: likewise, after that
  };
  Node *cx;      // complex.c: likewise

  Node *lhs;
  Node *rhs;
  Node *body;    // Block or statement expression
  Member *member; // Struct member access
  Obj *var;      // Variable
  int64_t val;   // Numeric literal

  // Function call
  Type *func_ty;
  Node *args;       // argument expressions, already converted to parameter types
  Obj *ret_buffer;  // local temp for struct/union return values (any size)

  struct CxxInfo *cxx; // C++ nodes that no other module sees
  NodeX *x;            // the fields that few nodes have, or NULL

  bool cx_limited;  // * and / of complex numbers under CX_LIMITED_RANGE ON
  int8_t expect;    // __builtin_expect(this, c): 1 expected zero, 2 nonzero
  bool vla_storage; // ND_ALLOCA of a VLA declaration, freed with its block
  bool atomic_fetch_first; // true: __atomic_fetch_add (returns old); false: __atomic_add_fetch (returns new)
  bool eh_cleanup;  // ND_TRY: the handler also runs for exceptions that others catch
  bool nothrow;     // ND_FUNCALL: cannot throw
  bool eh_terminate; // ND_TRY: catches everything, and the handler only calls std::terminate
  bool exact;       // ND_DIV: a pointer difference, which has no remainder
  bool is_literal;  // ND_COMMA(initialization, object) of a compound literal: an lvalue
  uint8_t cat;      // C++: value category if it is not the one of the kind (cxx.h)
};

extern const NodeX no_node_x;
static inline const NodeX *nx(const Node *n) { return n->x ? n->x : &no_node_x; }
NodeX *nxw(Node *n);
void copy_node(Node *to, const Node *from);

Node *new_cast(Node *expr, Type *ty);
int64_t const_expr(Token **rest, Token *tok);
typedef struct TopAsm {   // a top-level asm declaration
  struct TopAsm *next;
  Token *tok;             // its text
} TopAsm;
extern TopAsm *top_asms;

Obj *parse(Token *tok);   // returns the list of globals and functions
Obj *cxx_parse(Token *tok);   // the same for C++

// The builtin type traits: those from SAME to NOTHROW_ASSIGNABLE take two
// types, the CONSTRUCTIBLE ones any number and the others one.
#define CXX_TRAITS(X) \
  X(SAME, "is_same") X(BASE_OF, "is_base_of") X(CONVERTIBLE, "is_convertible") X(CONVERTIBLE_TO, "is_convertible_to") \
  X(ASSIGNABLE, "is_assignable") X(TRIVIALLY_ASSIGNABLE, "is_trivially_assignable") \
  X(NOTHROW_ASSIGNABLE, "is_nothrow_assignable") \
  X(CONSTRUCTIBLE, "is_constructible") X(TRIVIALLY_CONSTRUCTIBLE, "is_trivially_constructible") \
  X(NOTHROW_CONSTRUCTIBLE, "is_nothrow_constructible") \
  X(CLASS, "is_class") X(UNION, "is_union") X(ENUM, "is_enum") X(EMPTY, "is_empty") X(POLYMORPHIC, "is_polymorphic") \
  X(ABSTRACT, "is_abstract") X(FINAL, "is_final") X(AGGREGATE, "is_aggregate") X(POD, "is_pod") X(TRIVIAL, "is_trivial") \
  X(TRIVIALLY_COPYABLE, "is_trivially_copyable") X(STANDARD_LAYOUT, "is_standard_layout") \
  X(LITERAL_TYPE, "is_literal_type") X(DESTRUCTIBLE, "is_destructible") \
  X(NOTHROW_DESTRUCTIBLE, "is_nothrow_destructible") X(TRIVIALLY_DESTRUCTIBLE, "is_trivially_destructible") \
  X(TRIVIAL_DTOR, "has_trivial_destructor") X(VIRTUAL_DTOR, "has_virtual_destructor") \
  X(TRIVIAL_COPY, "has_trivial_copy") X(TRIVIAL_CTOR, "has_trivial_constructor") \
  X(TRIVIAL_ASSIGN, "has_trivial_assign") X(UNIQUE, "has_unique_object_representations")

typedef enum {
  TR_NONE,
#define X(id, s) TR_##id,
  CXX_TRAITS(X)
#undef X
  TR_COUNT,
} TraitId;

extern char *cxx_trait_names[];  // C++: "__is_same" at TR_SAME, ...
// Look up a global by C name after parse() (used by codegen for refs).
Obj *find_global(char *name);
extern bool opt_fcommon;          // -fcommon
extern bool opt_visibility_hidden;// -fvisibility=hidden
extern bool opt_visibility_inlines_hidden; // -fvisibility-inlines-hidden: C++ inline functions
// -O level: 0 uses the direct backend only; 1 and above compile each
// function through the IR (ir.h) when it can. -Os/-Oz count as 2, -Ofast as 3.
// The environment variable ANDOC_OPT_LEVEL overrides the command line.
extern int opt_level;
extern bool opt_fast_math;        // -ffast-math / -Ofast: fp reassociation allowed
extern bool opt_exe;                // the object becomes part of an executable (default), not of a shared library (-fPIC)
extern bool opt_strict_aliasing;    // -fstrict-aliasing (default): an object is only accessed as its own type (see alias_class)
extern bool opt_delete_null_checks; // -fdelete-null-pointer-checks (default): a dereferenced pointer is non-null
extern bool opt_eh_syntax;          // -fandoc-eh: syntax for exceptions in C, for runtime/cxx and tests (see eh_syntax_stmt)
extern bool opt_dump_ir;          // -fdump-ir: print the IR (or why a function fell back) to stderr

//
// vector.c
//

// The operands of the operator n, one of them a vector, made alike; sets n->ty.
void vector_operator(Node *n);
bool vector_convertible(Type *to, Type *from);   // without a cast
void vector_constant(Node *n, char *out);        // the bytes of a constant
void scalar_constant(Node *n, Type *ty, char *out);   // parse.c: the same for a number
void lower_vectors(Obj *prog);

//
// type.c
//

typedef enum {
  TY_VOID,
  TY_BOOL,
  TY_CHAR,
  TY_SHORT,
  TY_INT,
  TY_LONG,
  TY_LLONG,   // same size as long (LP64) but a distinct type for _Generic
  TY_INT128,  // __int128 (supported by the frontend; backend codegen in progress)
  TY_BITINT,  // _BitInt(N); parse() replaces the kind before code generation (see bitint.c)
  TY_HALF,    // _Float16 and the like, by Type.half
  TY_FLOAT,
  TY_DOUBLE,
  TY_LDOUBLE,
  TY_VECTOR,  // array_len elements of type base (see docs/SIMD.md)
  TY_COMPLEX, // `base` _Complex; parse() replaces the kind before code generation (see complex.c)
  TY_ENUM,
  TY_PTR,
  TY_FUNC,
  TY_ARRAY,
  TY_VLA,     // variable-length array
  TY_STRUCT,
  TY_UNION,
  TY_DEPENDENT, // C++: depends on template parameters; only in the front end's patterns
} TypeKind;

// As for nodes, the fields that few types have are in a TypeX of their own: read
// them with tx(type)->field, set them with txw(type)->field, and copy a type
// with copy_type(). SET_X(tx, type, field, value) makes none for a zero.
#define SET_X(read, p, field, value) \
  do { \
    if ((value) || read(p)->field) \
      read##w(p)->field = (value); \
  } while (0)

typedef struct TypeX {
  Type *owner;
  Type *copies;        // incomplete tagged type: its copies (via next_copy), completed with it
  Type *next_copy;

  char *vec_name;      // TY_VECTOR: its name in the ABI if that is not made from base and array_len
  int half;            // TY_HALF: which (HALF_FLOAT16...)
  bool may_alias;      // TY_VECTOR: an access through a pointer to it may be to any object

  // Variable-length array
  Node *vla_len;       // # of elements
  Obj *vla_size;       // sizeof() value

  // Enumeration
  bool is_enum_fixed;  // declared with ": type" (C23)
  Type *enum_base;     // the compatible integer type; NULL while incomplete
  Enumerator *enumerators;

  // Attributes of a tagged type: the message ("" without one), or NULL
  char *nodiscard;
  char *deprecated;

  Type *next_bitint;   // list of every TY_BITINT type
  Type *next_complex;  // list of every TY_COMPLEX type
} TypeX;

struct Type {
  TypeKind kind;
  int size;           // sizeof() value
  int align;          // alignment
  bool is_unsigned;   // unsigned or signed
  bool is_atomic;     // true if _Atomic
  bool is_const;
  bool is_volatile;
  bool is_restrict;
  bool is_nullptr;    // nullptr_t: represented as a TY_PTR to void, but a type of its own

  // Struct
  bool in_definition;  // its member list is being parsed
  bool is_transparent; // __attribute__((transparent_union))
  bool is_flexible;
  bool is_packed;
  bool is_complex;     // `_Complex` base; stays set when the kind has become TY_STRUCT. Of a
                       // complex type, `base` is the type of the parts and `members` are the parts.

  // Function type
  bool is_variadic;
  bool is_oldstyle;    // K&R "int f()" declaration: unknown parameters

  // C++ (cxx.h). A reference is a TY_PTR; a member function's type has its cv
  // in is_const and is_volatile.
  uint8_t ref;         // 1: lvalue reference, 2: rvalue reference; TY_FUNC: ref-qualifier
  uint8_t chr;         // wchar_t (1), char8_t (2), char16_t (3), char32_t (4)
  bool is_scoped;      // enum class
  bool is_small;       // enum without ": type" that is promoted to a signed type
  bool is_noexcept;    // TY_FUNC
  bool is_sret;        // TY_FUNC, lowered: the first parameter is the address of the result
  bool is_pack;        // in the parameters of a dependent TY_FUNC: followed by '...'

  int array_len;       // Array
  int bit_width;       // Bit-precise integer: the N of _BitInt(N), else 0

  TypeX *x;            // the fields that few types have, or NULL
  Type *origin;        // for type compatibility check

  // Pointer-to or array-of type. We intentionally use the same member
  // to represent pointer/array duality in C.
  Type *base;

  // Declaration
  Token *name;
  Token *name_pos;

  Member *members;   // Struct

  // Function type
  Type *return_ty;
  Type *params;      // linked via next
  Type *next;

  struct CxxClass *cls;  // TY_STRUCT, TY_UNION
  struct Decl *decl;     // TY_ENUM: its name
  struct Dep *dep;       // TY_DEPENDENT: what it is; TY_ARRAY, TY_FUNC: bound or noexcept that depends
                         // on parameters; a placeholder for a class template: which
  Type *mclass;      // pointer to member of this class; `base` is the member's type
};

extern const TypeX no_type_x;
static inline const TypeX *tx(const Type *ty) { return ty->x ? ty->x : &no_type_x; }
TypeX *txw(Type *ty);

struct Enumerator {
  Enumerator *next;
  Token *name;
  int64_t val;
  bool is_unsigned;  // val is a uint64_t above INT64_MAX
};

// Struct member
struct Member {
  Member *next;
  Type *ty;
  Token *tok; // for error message
  Token *name;
  int idx;
  int align;
  int offset;

  // Bitfield
  bool is_bitfield;
  bool is_packed_member;   // C++: declared packed
  char *deprecated;  // [[deprecated]] message, or NULL
  int bit_offset;  // bit offset inside the storage unit starting at `offset`
  int bf_unit;     // bytes one access reads or writes; 0: byte by byte
  int bit_width;
  Type *qualified[3];  // ty as a member of a const, volatile or const volatile object
};

extern Type *ty_void;
extern Type *ty_bool;

extern Type *ty_char;     // plain char: signedness follows target.char_is_unsigned
extern Type *ty_schar;
extern Type *ty_short;
extern Type *ty_int;
extern Type *ty_long;
extern Type *ty_llong;

extern Type *ty_uchar;
extern Type *ty_ushort;
extern Type *ty_uint;
extern Type *ty_ulong;
extern Type *ty_ullong;
extern Type *ty_intptr;    // pointer-sized integers: long on LP64, long long on native Windows
extern Type *ty_uintptr;

extern Type *ty_float;
extern Type *ty_double;
extern Type *ty_ldouble;
extern Type *ty_nullptr;   // nullptr_t (C23)
extern Type *ty_wchar;     // the distinct types of C++
extern Type *ty_char8;
extern Type *ty_char16;
extern Type *ty_char32;

// Type.array_len of a struct, union or enum that has no definition yet.
#define INCOMPLETE_TAG (-2)

void init_types(void);   // must run after `target` is set (char signedness)
bool is_integer(Type *ty);
bool is_flonum(Type *ty);
bool is_numeric(Type *ty);   // arithmetic: integer, floating or complex
bool is_real(Type *ty);      // arithmetic, but not complex
bool is_compatible(Type *t1, Type *t2);
bool same_quals(Type *t1, Type *t2);           // const/volatile/restrict/_Atomic, array elements' for arrays
bool same_definition(Type *t1, Type *t2);      // two definitions of one tag are compatible (C23 6.2.7)
bool is_incomplete(Type *ty);                  // void, an undefined tag, or an array of unknown size
void complete_copies(Type *ty);                // after a tagged type was completed
bool is_struct_or_union(Type *ty);
Type *copy_type(Type *ty);
Type *pointer_to(Type *base);
Type *func_type(Type *return_ty);
Type *vector_of(Type *base, int len, char *name);   // one object per type
Type *int_promote(Type *ty);
Type *arith_common(Type *a, Type *b);
bool is_vector(Type *ty);
// _Float16; __fp16, which becomes a float in every operation; __bf16, which has none.
enum { HALF_FLOAT16, HALF_FP16, HALF_BF16, HALF_NUM };
extern Type *ty_half[HALF_NUM];
extern Type *half_element[HALF_NUM];  // the same as elements of vectors (see half.c)
extern bool have_halfs;        // the file uses one
Type *canonical(Type *ty);     // the type that ty is a (qualified) copy of
void lower_halfs(Obj *prog);
uint16_t half_bits(long double v);        // rounded once
long double half_value(uint16_t bits);
extern bool have_vectors;      // vector_of() was called
Type *array_of(Type *base, int size);
Type *vla_of(Type *base, Node *expr);
Type *enum_type(void);
Type *struct_type(void);
#define BITINT_MAXWIDTH 65535
Type *bitint_type(int width, bool is_unsigned);   // _BitInt(width), one object per type
extern Type *bitint_types;                        // every TY_BITINT type made so far
int int_width(Type *ty);                          // width in bits of an integer type
static inline bool is_bitint(Type *ty) { return ty && ty->kind == TY_BITINT; }
static inline bool is_wide_bitint(Type *ty) { return is_bitint(ty) && ty->bit_width > 64; }
Type *complex_type(Type *base);                   // one object per component type
extern Type *complex_types;                       // every TY_COMPLEX type made so far
// Whether v is a variable that this unit defines for an executable: no other
// module's definition can take its place, so it needs no GOT entry.
static inline bool exe_variable(Obj *v) { return opt_exe && v->is_definition && !v->is_function; }

static inline bool is_complex(Type *ty) { return ty && ty->kind == TY_COMPLEX; }
Type *va_list_type(void);  // target-specific __builtin_va_list
void add_type(Node *node);

//
// bitint.c - bit-precise integers: constant evaluation and lowering
//

bool convert_bitint_constant(Token *tok, char *p, char *end, int base); // wb and uwb literals
// 64 bits are not enough for a value of these types: _BitInt over 64 bits, __int128.
bool is_wide_int(Type *ty);
// Constant evaluation of an integer expression, for expressions in which some
// type is_wide_int: its value in `n` limbs, extended from the expression's type.
void wide_eval(Node *node, uint64_t *out, int n);
bool wide_is_zero(Node *node);
bool wide_representable(Node *node, Type *ty);   // whether node's value is a value of ty
int wide_compare(Node *node);                    // ND_EQ/NE/LT/LE of wide operands
long double wide_to_ldouble(Node *node, Type *ty); // rounded once, to the precision of ty
// The value rounded to prec bits (at most 113): m * 2^*exp. Returns the sign.
int wide_round(Node *node, int prec, uint64_t m[2], int *exp);
// Rewrites every use of _BitInt in prog's functions into operations on
// ordinary integers and runtime calls (runtime/bitint.c), and turns the
// TY_BITINT types into types the code generators know. Called by parse()
// when the file has any.
void lower_bitints(Obj *prog);

//
// complex.c - complex numbers: lowering to operations on their parts
//

// Rewrites every use of complex values in prog's functions into operations on
// the parts and runtime calls (runtime/complex.c), and turns the TY_COMPLEX
// types into structures of two members. Called by parse() when the file has
// any, after lower_bitints().
void lower_complex(Obj *prog);
extern bool opt_fp_contract;        // -ffp-contract=fast: a * b + c is rounded once where the machine can
extern bool opt_cx_limited_range;   // -fcx-limited-range, -ffast-math: textbook * and /
extern bool opt_cx_fortran_rules;   // -fcx-fortran-rules: textbook *

// parse.c, used by bitint.c and complex.c
int64_t eval_int(Node *node);                    // constant expression of at most 64 bits
long double eval_float(Node *node);
bool is_constant(Node *node);
bool constant_limbs(Node *node, uint64_t *out, int n); // constexpr object or part of one, of wide type
bool complex_constant(Node *n, char *out);       // the bytes of a complex constant, or false
long double constant_part(char *bytes, Type *base);
Obj *new_local_in(Obj *fn, Type *ty, Token *tok);
Obj *new_const_object(Type *ty, char *data, Obj *fn, Token *tok);
Obj *runtime_function(char *name, Type *fty, Obj *fn, Token *tok);

//
// check.c - constraints on conversions and operands
//

char *type_str(Type *ty);   // C spelling, for messages
void check_conversion(Node *e, Type *to, Token *tok, char *what);
void check_scalar(Node *e, Token *tok);
void check_comparison(Node *l, Node *r, bool eq, Token *tok);
Type *conditional_type(Node *then, Node *els, Token *tok);
bool is_null_pointer_constant(Node *e);   // parse.c

//
// obj.c - in-memory object file (the codegen output and linker input)
//

// ELF machine and relocation constants (values from the ELF specs).
#define EM_X86_64 62
#define EM_AARCH64 183

// x86_64 relocations
#define R_X86_64_NONE 0
#define R_X86_64_64 1
#define R_X86_64_PC32 2
#define R_X86_64_GOT32 3
#define R_X86_64_PLT32 4
#define R_X86_64_COPY 5
#define R_X86_64_GLOB_DAT 6
#define R_X86_64_JUMP_SLOT 7
#define R_X86_64_RELATIVE 8
#define R_X86_64_GOTPCREL 9
#define R_X86_64_32 10
#define R_X86_64_32S 11
#define R_X86_64_16 12
#define R_X86_64_PC16 13
#define R_X86_64_8 14
#define R_X86_64_PC8 15
#define R_X86_64_DTPMOD64 16
#define R_X86_64_DTPOFF64 17
#define R_X86_64_TPOFF64 18
#define R_X86_64_TLSGD 19
#define R_X86_64_TLSLD 20
#define R_X86_64_DTPOFF32 21
#define R_X86_64_GOTTPOFF 22
#define R_X86_64_TPOFF32 23
#define R_X86_64_PC64 24
#define R_X86_64_GOTOFF64 25
#define R_X86_64_GOTPC32 26
#define R_X86_64_SIZE32 32
#define R_X86_64_SIZE64 33
#define R_X86_64_GOTPC32_TLSDESC 34
#define R_X86_64_TLSDESC_CALL 35
#define R_X86_64_TLSDESC 36
#define R_X86_64_IRELATIVE 37
#define R_X86_64_GOTPCRELX 41
#define R_X86_64_REX_GOTPCRELX 42

// aarch64 relocations
#define R_AARCH64_NONE 0
#define R_AARCH64_ABS64 257
#define R_AARCH64_ABS32 258
#define R_AARCH64_ABS16 259
#define R_AARCH64_PREL64 260
#define R_AARCH64_PREL32 261
#define R_AARCH64_PREL16 262
#define R_AARCH64_ADR_PREL_PG_HI21 275
#define R_AARCH64_ADD_ABS_LO12_NC 277
#define R_AARCH64_LDST8_ABS_LO12_NC 278
#define R_AARCH64_CONDBR19 280
#define R_AARCH64_JUMP26 282
#define R_AARCH64_CALL26 283
#define R_AARCH64_LDST16_ABS_LO12_NC 284
#define R_AARCH64_LDST32_ABS_LO12_NC 285
#define R_AARCH64_LDST64_ABS_LO12_NC 286
#define R_AARCH64_LDST128_ABS_LO12_NC 299
#define R_AARCH64_ADR_GOT_PAGE 311
#define R_AARCH64_LD64_GOT_LO12_NC 312
#define R_AARCH64_TLSDESC_ADR_PAGE21 562
#define R_AARCH64_TLSDESC_LD64_LO12 563
#define R_AARCH64_TLSDESC_ADD_LO12 564
#define R_AARCH64_TLSDESC_CALL 569
#define R_AARCH64_COPY 1024
#define R_AARCH64_GLOB_DAT 1025
#define R_AARCH64_JUMP_SLOT 1026
#define R_AARCH64_RELATIVE 1027
#define R_AARCH64_TLS_DTPMOD64 1028
#define R_AARCH64_TLS_DTPREL64 1029
#define R_AARCH64_TLS_TPREL64 1030
#define R_AARCH64_TLSDESC 1031
#define R_AARCH64_IRELATIVE 1032

typedef enum { SEC_PROGBITS, SEC_NOBITS, SEC_INIT_ARRAY, SEC_FINI_ARRAY, SEC_NOTE } SecKind;

// Section flags (same values as ELF SHF_*)
#define SECF_WRITE 0x1
#define SECF_ALLOC 0x2
#define SECF_EXEC 0x4
#define SECF_MERGE 0x10
#define SECF_STRINGS 0x20
#define SECF_TLS 0x400

typedef struct ObjSection ObjSection;
typedef struct ObjSymbol ObjSymbol;
typedef struct ObjReloc ObjReloc;

struct ObjReloc {
  uint64_t offset;   // in the section
  int type;          // R_X86_64_* or R_AARCH64_*
  ObjSymbol *sym;
  int64_t addend;    // explicit addend (we always use RELA)
};

struct ObjSection {
  char *name;        // ".text", ".data", ".bss", ".rodata", ".init_array", ".tdata", ".tbss", ...
  SecKind kind;
  uint64_t flags;    // SECF_*
  uint64_t align;
  ByteBuf data;      // contents (empty for SEC_NOBITS)
  uint64_t size;     // for SEC_NOBITS; for others equals data.len (kept in sync by obj_*)
  uint64_t entsize;
  ObjReloc *relocs;
  int nrelocs, cap_relocs;
  int index;         // assigned by elf_write / linker
  void *link_data;   // linker scratch
  void *asm_data;    // the assembler's view of it
  int64_t asm_unique; // sections of one name that an assembly file keeps apart
  char *comdat_sig;  // COMDAT group signature (sections of one group share it), or NULL
  uint32_t sh_type;  // original ELF sh_type when read from a file (0 = derive from kind)
};

typedef enum { SB_LOCAL, SB_GLOBAL, SB_WEAK, SB_GNU_UNIQUE } SymBind;
typedef enum { ST_NOTYPE, ST_OBJECT, ST_FUNC, ST_SECTION, ST_FILE, ST_TLS, ST_GNU_IFUNC } SymType;
typedef enum { SV_DEFAULT, SV_INTERNAL, SV_HIDDEN, SV_PROTECTED } SymVis;

struct ObjSymbol {
  char *name;
  ObjSection *sec;   // NULL = undefined (or absolute/common, see below)
  uint64_t value;    // offset inside sec
  uint64_t size;
  SymBind bind;
  SymType type;
  SymVis vis;
  bool is_common;    // value = alignment, size = size (SHN_COMMON)
  bool is_abs;       // SHN_ABS
  uint8_t st_other;  // full ELF st_other as read (visibility is also in vis)
  int index;         // assigned by elf_write / linker
  void *link_data;   // linker scratch
};

typedef struct {
  int machine;       // EM_X86_64 or EM_AARCH64
  char *name;        // file name for diagnostics
  ObjSection **secs; int nsecs, cap_secs;
  HashMap sectab;    // name -> the first ObjSection* of that name
  ObjSymbol **syms;  int nsyms, cap_syms;
  HashMap symtab;    // name -> ObjSymbol* for non-local symbols
  struct Asm *as;    // see asm_of() in asm.h
} ObjFile;

ObjFile *obj_new(int machine, char *name);
// Returns the section with this name, creating it with the given kind/flags/align.
ObjSection *obj_section(ObjFile *o, char *name, SecKind kind, uint64_t flags, uint64_t align);
// Always create a new section, even if one with this name exists (object
// files read from disk may repeat section names).
ObjSection *obj_section_new(ObjFile *o, char *name, SecKind kind, uint64_t flags, uint64_t align);
// Get or create a non-local symbol by name (created as undefined global NOTYPE).
ObjSymbol *obj_symbol(ObjFile *o, char *name);
// Create a local symbol (never merged by name).
ObjSymbol *obj_local_symbol(ObjFile *o, char *name, ObjSection *sec, uint64_t value);
// Define sym at the current end of sec (or at `value`).
void obj_define(ObjSymbol *sym, ObjSection *sec, uint64_t value, uint64_t size, SymType type);
void obj_reloc(ObjSection *sec, uint64_t offset, int type, ObjSymbol *sym, int64_t addend);
int data_reloc_type(void);                     // R_X86_64_64 or R_AARCH64_ABS64
uint64_t obj_sec_size(ObjSection *sec);
void obj_sec_reserve_bss(ObjSection *sec, uint64_t size, uint64_t align); // grow a NOBITS section

//
// codegen_*.c
//

// Generate machine code for every live function and every global in `prog`
// into `out` (which must use the target's machine). Symbol names use
// Obj.asm_name when set. Both backends must follow the platform C ABI
// (SysV AMD64 psABI; AAPCS64) so code mixes with clang/gcc-built libraries.
void codegen_x86_64(Obj *prog, ObjFile *out);
void codegen_arm64(Obj *prog, ObjFile *out);
bool arm64_ret_indirect(Type *ty);
void codegen(Obj *prog, ObjFile *out);   // dispatches on target.arch (in codegen_common.c)
// Helpers shared by both backends (codegen_common.c)
char *obj_symbol_name(Obj *var);              // asm_name or name
ObjSection *text_section(ObjFile *out, Obj *fn); // the section for the code of fn
void emit_global_data(Obj *prog, ObjFile *out); // .data/.bss/.rodata/.tdata + data relocs

// Windows x64 unwind information (target.ms_abi; codegen_common.c). A back end
// records the prologue's operations in order, each with the offset just past
// its instruction, then win_unwind_emit writes the UNWIND_INFO to .xdata and
// a RUNTIME_FUNCTION to .pdata. Those image-relative fields are R_X86_64_32
// relocations, which the PE linker treats as IMAGE_REL_AMD64_ADDR32NB in
// .pdata and .xdata (see docs/DESIGN.md).
enum { WU_PUSH, WU_ALLOC, WU_SET_FPREG, WU_SAVE, WU_SAVE_XMM };
typedef struct {
  int op;            // WU_*
  int end;           // offset from the function start just past the instruction
  int reg;           // pushed/saved register (x86 number), xmm number for WU_SAVE_XMM
  uint32_t val;      // WU_ALLOC: bytes; WU_SAVE*: offset from the frame base
} WinUnwOp;
typedef struct {
  WinUnwOp ops[40];
  int nops;
  int frame_reg;     // 0 = none, else the frame register (WU_SET_FPREG)
  int frame_off;     // frame register = rsp + frame_off at WU_SET_FPREG (multiple of 16, <= 240)
} WinUnwind;
void win_unwind_op(WinUnwind *u, int op, int end, int reg, uint32_t val);
// eh: the function's C++ tables (eh_win_table), or NULL.
struct EhFunc;
void win_unwind_emit(ObjFile *o, ObjSection *text, uint64_t begin, uint64_t end, WinUnwind *u, struct EhFunc *eh);

//
// eh_frame.c
//

// Write .eh_frame (and .gcc_except_table for functions with an ND_TRY): the
// default for C++, -fexceptions, -funwind-tables, -fasynchronous-unwind-tables.
extern bool opt_unwind_tables;

typedef struct {     // a landing pad: where the unwinder enters a function
  int *types;        // selector values of the types caught here or further out, in order
  int ntypes;
  bool cleanup;      // entered for every exception that is caught somewhere
  uint64_t pos;      // in the text section
} EhPad;

typedef struct { uint64_t at; int op, reg; int64_t off, slot; } EhCfi;
typedef struct { uint64_t begin, end; EhPad *pad; } EhCall;

typedef struct EhFunc {   // the tables of one function
  bool on;           // tables are wanted; the functions below do nothing otherwise
  uint64_t begin;
  EhCfi *cfi;        // what the prologue does
  int ncfi, cap_cfi;
  EhCall *calls;     // the calls that can throw, in order
  int ncalls, cap_calls;
  bool has_pads;     // there is a table of the calls
  bool apart;        // the last call must not be in an entry with the next one
} EhFunc;

int eh_type_id(Obj *type);                       // the selector value of a type_info (NULL: catch (...))
Obj *eh_type_obj(int id);                        // the inverse
void eh_no_entry(EhFunc *f);                     // a call is in no entry, so that an exception ends the program
bool eh_catches_all(EhPad *p);                   // whether p has a catch (...)
void eh_pad_types(EhPad *p, Obj **types, int n); // appends types to p
void eh_pad_add(EhPad *p, EhPad *outer);         // appends what the pad further out catches
void eh_start(EhFunc *f, uint64_t begin);        // keeps the arrays of the last function
// From offset `at` on, the CFA (the stack pointer before the call) is reg + off.
void eh_cfa(EhFunc *f, uint64_t at, int reg, int64_t off);
// ... the CFA is off above the address at reg + slot.
void eh_cfa_kept(EhFunc *f, uint64_t at, int reg, int64_t slot, int64_t off);
// From offset `at` on, the caller's reg is at CFA + off.
void eh_saved(EhFunc *f, uint64_t at, int reg, bool fp, int64_t off);
void eh_call(EhFunc *f, uint64_t begin, uint64_t end, EhPad *pad);   // pad NULL: no handler here
void eh_emit(ObjFile *o, ObjSection *text, EhFunc *f, uint64_t end);
// Windows: the symbol and offset of the .gcc_except_table of f, or NULL.
ObjSymbol *eh_win_table(ObjFile *o, ObjSection *text, EhFunc *f, uint64_t *off);
void eh_finish(void);                            // after the last function: the type tables

//
// elf_write.c / elf_read.c
//

void elf_write_object(ObjFile *o, char *path);   // writes ET_REL; "-" = stdout
// Read a relocatable ELF file. Returns NULL (with a message on stderr) on failure.
ObjFile *elf_read_object(char *name, uint8_t *data, size_t len);

typedef struct {
  char *name;      // member name
  uint8_t *data;
  size_t len;
} ArchiveMember;

// Read a System V / GNU "ar" archive. Returns the number of members.
int ar_read(uint8_t *data, size_t len, ArchiveMember **members);
// Thin archives as well: their members have no data, only the name of a file,
// which is relative to the folder of the archive.
int ar_read_any(uint8_t *data, size_t len, ArchiveMember **members);
bool ar_is_thin(uint8_t *data, size_t len);
// Write an archive with a GNU symbol index for the ELF members.
void ar_write(char *path, ArchiveMember *members, int n);

typedef struct {
  char *path;
  char *soname;        // DT_SONAME, or basename of path
  StringArray defined; // dynamic symbols this shared library defines
  StringArray undefined; // and those that it expects from another module
} SharedLib;

// Read an ELF shared object's dynamic symbol table. NULL if not an ELF .so.
SharedLib *elf_read_shared(char *path, uint8_t *data, size_t len);

//
// link.c
//

typedef struct {
  bool shared;           // -shared (otherwise a PIE executable)
  char *output;          // -o
  char *soname;          // -soname / -h
  char *entry;           // -e, default "_start" for executables
  StringArray inputs;    // .o/.a/.so files and -lfoo entries in command-line order ("-lfoo")
  StringArray lib_paths; // -L
  StringArray rpaths;    // -rpath (DT_RUNPATH)
  bool bsymbolic;        // -Bsymbolic
  bool no_icf;           // --icf=none: keep every one of equal functions
  bool allow_undefined;  // shared libs: undefined symbols are resolved at load time (default)
  bool no_undefined;     // -z defs / --no-undefined
  bool as_needed;        // --as-needed (drop DT_NEEDED for unused libs)
  bool export_dynamic;   // -E / --export-dynamic
  bool strip_all;        // -s
  char *version_script;  // --version-script: only local:/global: lists are honoured
  char *dynamic_linker;  // -dynamic-linker (executables)
  uint64_t page_size;    // max page size; default 0x10000 (64 KiB, safe for 16 KiB-page Android)
  // Windows (PE) output only:
  int subsystem;         // IMAGE_SUBSYSTEM_*: 0 = default (console), 2 = GUI, 3 = console
  bool export_all;       // --export-all-symbols: every global definition of the objects
  char *out_def;         // --output-def / --out-implib: write a .def for the DLL here
  uint64_t image_base;   // --image-base, 0 = default (0x140000000 exe, 0x180000000 dll)
  uint64_t stack_reserve, stack_commit;  // --stack, 0 = 1 MiB / 4 KiB
  uint64_t heap_reserve, heap_commit;    // --heap, 0 = 1 MiB / 4 KiB
  bool no_dynamic_base;  // --disable-dynamicbase
  bool no_startfiles;    // -nostartfiles: do not pull the C runtime startup for the entry
  StringArray hidden_libs; // --exclude-libs: archives whose symbols are not exported ("ALL": every one)
} LinkOptions;

// Link; returns 0 on success. Diagnostics go to stderr.
int link_main(LinkOptions *opts);

//
// main.c
//

extern char *base_file;        // the .c file currently being compiled
extern char *andoc_resource_dir; // directory holding andoc's own include/ and lib/

#endif
