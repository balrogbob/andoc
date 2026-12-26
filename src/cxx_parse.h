// cxx_parse.h - what cxx_parse.c and cxx_stmt.c share: declaration
// specifiers and declarators.
#ifndef CXX_PARSE_H
#define CXX_PARSE_H
#include "cxx.h"

typedef struct {
  Token *start;
  Type *ty;              // NULL: none (constructor, destructor, conversion function)
  Attr attr;
  bool is_typedef, is_static, is_extern, is_inline, is_constexpr, is_consteval, is_constinit, is_virtual, is_explicit;
  bool is_friend, is_mutable, is_tls, is_register;
  bool has_auto;
  bool is_type_id;
  bool defines_type;     // a class or enumeration is declared in it
} Spec;

typedef struct {
  Type *ty;
  Name *name;            // NULL: abstract
  Token *tok;
  Scope *qual;           // the scope named before it, or NULL
  bool typed;            // there was a type specifier
  bool is_ctor, is_dtor;
  bool defines;          // function: its body follows
  Type *conversion;      // conversion function: its type
  Decl **bindings;       // the names of a structured binding, then NULL
  Param *params;         // of the function that the name is
  int nparams;
  FnPack *packs;
  bool has_noexcept;
  Token *noexcept_tok;   // it waits: the '('
  Scope *noexcept_scope;
  Token *requires_tok;   // what follows `requires`, or NULL
  Scope *requires_scope;
  Scope *scope;          // that what follows the name is in
  TArgs *targs;          // after the name, or NULL
  Attr attr;
  Node *count;           // new-expression: the first bound of an array
} Declarator;

enum { IN_NAMESPACE, IN_BLOCK, IN_CLASS, IN_PARAM, IN_TYPE_ID };         // parse_specifiers
enum { NAMED = 1, ABSTRACT = 2, MAY_INIT = 4, NEW_TYPE = 8, DIRECT = 16 }; // parse_declarator

extern Type *ty_decltype_auto;

void parse_specifiers(Token **rest, Token *tok, Spec *s, int where);
void parse_declarator(Token **rest, Token *tok, Declarator *d, Type *base, int mode);
Token *skip_attributes(Token *tok);
void any_attributes(Token **rest, Token *tok, Attr *attr);
Param *parse_params(Token **rest, Token *tok, int *n, bool *variadic, FnPack **packs);
bool is_noexcept_spec(Token **rest, Token *tok);
bool is_plain_auto(Type *ty);
extern Type *deduced_auto;
void check_same_auto(Spec *s, Declarator *d, Type **same);
Type *deduce_auto(Type *ty, Node *e, Token *tok);

// A declaration that is no function definition and no block-scope variable.
// Returns the token after it, or NULL if tok starts something else.
Token *common_declaration(Token *tok);
CxxFunc *declare_function(Spec *s, Declarator *d);
void declare_typedef(Spec *s, Declarator *d, Token *next);
Obj *var_obj(Decl *v);
void symbol_attributes(Obj *o, Attr *a);
void merge_attributes(Attr *to, Attr *a);
void defined_with(CxxFunc *fn, unsigned isa);
Node *parse_initializer(Token **rest, Token *tok, Node *dst, Type **ty, bool *is_list); // cxx_stmt.c
typedef struct {
  Scope *scope;
  Node **stmts;
  Cleanup *cleanups;
  Node *block;
} Block;

void check_redeclared(Name *name, Token *tok);
bool starts_binding(Token *tok);                                       // cxx_bind.c
Decl **parse_binding(Token **rest, Token *tok, Spec *s, Declarator *d);

void enter_block(Block *b, Token *tok);
Node *leave_block(Block *b);
void compound(Token **rest, Token *tok);
bool is_movable(Node *e);
void try_statement(Token **rest, Token *tok);                          // cxx_except.c
void handlers(Token **rest, Token *tok, Node *n, bool again);
void parse_body(CxxFunc *fn);                                          // cxx_stmt.c
Node *local_static(Decl *v, Token **rest, Token *tok, bool constant);
Token *declarator_end(Token *tok, Declarator *d);
Token *replay_declaration(Token *tok);             // in cx.scope, which may be SC_TEMPLATE
void define_class(Token **rest, Token *tok, CxxClass *c, Token *key);  // tok follows the name
Token *skip_body(Token *tok);
void guide_declarator(Token **rest, Token *tok, Declarator *d);
void merge_attributes(Attr *to, Attr *a);
bool is_internal_scope(Scope *sc);
CxxFunc *inherited_ctor(CxxClass *c, CxxFunc *f, Token *tok);

#endif
