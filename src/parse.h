// parse.h - what the C++ front end (cxx_*.c) shares with parse.c: attributes,
// node and object constructors, builtins, constant evaluation and the writer
// of static data.
#ifndef PARSE_H
#define PARSE_H
#include "andoc.h"

Type *usual_arith_type(Type *a, Type *b);   // type.c
Type *promoted_type(Type *ty);
Type *value_type(Node *n);
Type *decay_type(Type *ty);
extern Type *ty_int128;
extern Type *ty_uint128;

// How a structure lays out its bit-fields.
typedef enum {
  BITS_TARGET,   // as the target does
  BITS_GCC,      // __attribute__((gcc_struct)): System V
  BITS_MS,       // __attribute__((ms_struct)): Microsoft
} BitLayout;

// What the specifiers and attributes of a declaration say.
typedef struct {
  char **abi_tags;       // C++: ends with NULL
  bool has_abi_tag;
  int init_priority;
  bool is_typedef;
  bool is_static;
  bool is_extern;
  bool is_inline;
  bool is_tls;
  bool is_noreturn;
  bool is_weak;
  bool is_used;
  bool is_noinline;     // noinline / noipa
  bool no_optimization; // optnone, optimize("O0")
  bool is_always_inline;
  unsigned isa;         // ISA_KNOWN and what the function may use
  bool has_target;      // ... from an attribute
  bool is_gnu_inline;
  bool is_overloadable; // Clang's overloadable (see check_redeclaration)
  int enable_if;         // C++: how many of Clang's enable_if conditions hold
  bool enable_if_fails;  // one does not, or needs the arguments' values
  bool is_packed;
  BitLayout bit_layout; // ms_struct, gcc_struct
  bool is_overlapping; // C++: [[no_unique_address]]
  bool is_dllimport;  // __declspec(dllimport)
  bool is_dllexport;  // __declspec(dllexport)
  bool is_constexpr;  // C23 constexpr object (see check_constexpr_decl)
  bool is_auto;       // C23 `auto` storage class (type may be inferred)
  bool is_register;
  bool is_const_auto, is_volatile_auto, is_atomic_auto; // qualifiers of an inferred type
  bool is_transparent; // __attribute__((transparent_union))
  int align;          // 0: not specified
  Token *alignas_tok; // _Alignas: `align` comes from it
  char *nodiscard;    // message of [[nodiscard]] / [[deprecated]] ("" without one)
  char *deprecated;
  // where standard attributes that fit only some declarations were met
  Token *nodiscard_tok;
  Token *noreturn_tok;    // also _Noreturn
  Token *fallthrough_tok;
  Token *function_tok;   // unsequenced or reproducible: for function types
  Token *inline_tok;
  int mode_size;      // 0: no mode() attribute
  int visibility;     // 0 none, 1 default, 2 hidden, 3 protected
  int ctor_prio;      // 0: not a constructor
  int dtor_prio;      // 0: not a destructor
  // vector_size and the like, until vector_attribute() makes the type
  Token *vec_tok;
  int64_t vec_bytes;     // 0: vec_len counts
  int64_t vec_len;
  char *vec_name;        // "": NEON's name for the type, "p": for a vector of polynomials
  bool may_alias;
  char *section;
  char *alias;
  bool is_ifunc;     // alias is the function that chooses the address
  char *asm_name;
} Attr;

// Parser state
extern Obj *cur_fn;                 // function being parsed, NULL at file scope
extern Obj *cur_ref_owner;          // Obj whose refs[] record global references
extern char *gbuf;
extern Relocation *grel_head;
extern Relocation **grel_tail;
extern int pack_cur;               // 0 = default alignment
void set_register(Obj *o, Attr *a, Token *name);
Node *complex_part(Node *n, int k);
Node *new_complex_node(Node *re, Node *im, Token *tok);
Token *pragma_target(Token *tok);
extern int vis_cur;                // 0 default, 2 hidden (from #pragma GCC visibility)
extern int unique_counter;
extern int string_counter;
extern HashMap cur_labels;          // label name -> ND_LABEL, per function
extern Node *pending_gotos;         // ND_GOTO / ND_LABEL_VAL to resolve at function end
extern Obj *globals_head;
extern HashMap global_map;          // C name -> Obj, for find_global()

char *new_label(void);
Token *skip_parens(Token *tok);
Node *new_node(NodeKind kind, Token *tok);
Node *new_unary_node(NodeKind kind, Node *lhs, Token *tok);
Node *new_binary(NodeKind kind, Node *lhs, Node *rhs, Token *tok);
Node *new_comma(Node *a, Node *b, Token *tok);
Node *new_int_node(int64_t val, Type *ty, Token *tok);
Node *new_ulong_node(uint64_t val, Token *tok);
Node *new_float_node(long double val, Type *ty, Token *tok);
Node *new_var_node(Obj *var, Token *tok);
Node *dup_node(Node *n);
Obj *new_obj(char *name, Type *ty, Token *tok);
void add_global(Obj *o);
Obj *new_lvar(char *name, Type *ty, Token *tok);
Obj *new_anon_gvar(Type *ty, Token *tok);
Obj *string_object(char *s, Type *elem, Token *tok);
void add_ref(Obj *var);
Type *with_quals(Type *ty, bool c, bool v, bool a);
Type *unqualified(Type *ty);
char *tok_name(Token *tok);
bool name_is(Token *tok, char *s);
bool attr_is(Token *tok, char *s);
void parse_attributes(Token **rest, Token *tok, Attr *attr);
void init_attr(Attr *attr);
bool is_attr_list(Token *tok);

// Applies vector_size and the like to ty, the type of a declaration: to what
// it points to, has as elements or returns (as GCC does).
Type *vector_attribute(Type *ty, Attr *a);
// The type that a typedef with these attributes names.
Type *typedef_type(Type *ty, Attr *a);
Node *vector_element(Node *a, Node *i, Token *tok);   // a[i]
Token *pragma_pack(Token *tok);
Token *pragma_visibility(Token *tok);
Token *pragma_weak(Token *tok);
Token *pragma_fenv(Token *tok);
Obj *find_global_obj(char *name);
Token *concat_strings(Token **rest, Token *tok);
Node *string_node(Token *tok);
Node *builtin_expr(Token **rest, Token *tok);
Node *vector_builtin(Token **rest, Token *tok, char *nm);   // vector.c; NULL if nm is none
Node *builtin_arg(Token **rest, Token *tok);
Type *builtin_type_arg(Token **rest, Token *tok);
bool const_value(Node *n, Node **out);   // cxx_const.c
Node *cpu_builtin(char *nm, Node **a, int n, Token *tok);   // cpu_builtin.c
Node *member_node(Node *base, Member *m, Token *tok);
bool is_const_node(Node *n);
int64_t eval(Node *node);
int64_t eval_rel(Node *node, char ***label);
bool eval_truth(Node *node);
long double eval_fp(Node *node);
void write_scalar(Node *expr, Type *ty, int64_t off);
void put_bits(char *buf, int64_t pos, int64_t width, uint64_t val);
Node *expr_stmt(Node *e, Token *tok);
Node *asm_node(Token **rest, Token *tok);
Token *top_level_asm(Token *tok);
void add_top_level_asm(char *text, Token *tok);
Node *assign_to(Node *lhs, Node *rhs, Token *tok);
int bitfield_unit(Member *m, int size);

// Microsoft's layout of bit-fields: the unit that the next one may share.
typedef struct {
  int64_t size;          // of the declared type, in bits; 0: no unit is open
  int64_t start, next;   // bits from the start of the structure
} BitUnit;
int bitfield_align(Type *ty, int want, bool packed, int pack);
bool ms_bitfields(BitLayout layout);
bool place_ms_bitfield(BitUnit *u, Member *m, int64_t width, bool packed, int pack, int64_t *bits, int64_t *align);
Node *var_ref(Obj *var, Token *tok);
bool is_builtin_type_name(Token *tok);
Type *const_qualify(Type *ty);
int64_t truncate_int(int64_t v, Type *ty);
long double round_fp(long double x, Type *ty);
long double fp_at(Type *ty, char *p);
unsigned __int128 quad_of_number(Node *num);
unsigned __int128 quad_of_fp(long double v);
long double fp_of_quad_bits(unsigned __int128 x, Type *ty);
Node *quad_node(unsigned __int128 x, Type *ty, Token *tok);
unsigned __int128 quad_binary(NodeKind kind, unsigned __int128 x, unsigned __int128 y);
void resolve_gotos(void);
Node *generic_selection(Token **rest, Token *tok);
void parse_begin(void);
bool in_system_header(Token *tok);
Obj *parse_end(void);

// cxx_expr.c: operands in C++ mode
Node *cxx_operand(Token **rest, Token *tok);
Node *cxx_constant(Node *n);
Node *cxx_const_operand(Token **rest, Token *tok);
Type *cxx_type_name(Token **rest, Token *tok);
Node *cxx_library_call(Token **rest, Token *open, Obj *fn);

#endif
