// cxx.h - structures of the C++ front end (docs/CXX.md).
//
//   cxx_names.c   names, scopes, lookup, access
//   cxx_parse.c   declarations
//   cxx_stmt.c    function bodies and statements
//   cxx_conv.c    types, conversions, overload resolution
//   cxx_expr.c    expressions
//   cxx_init.c    initialization, temporaries, destruction
//   cxx_class.c   layout, special member functions, constructors, destructors
//   cxx_vtable.c  virtual tables, thunks, RTTI
//   cxx_const.c   constant evaluation
//   cxx_mangle.c  Itanium C++ ABI names
//   cxx_template.c  templates: parameters, specializations, instantiation, packs
//   cxx_deduce.c  patterns of template declarations, deduction, partial ordering
//   cxx_lambda.c  lambda-expressions
//   cxx_bind.c    structured bindings
//   cxx_compare.c operator<=> and defaulted comparisons
//   cxx_tls.c     dynamic initialization of thread_local variables
//
// The front end works on C++ types and lowers calls when it makes them: a
// reference is a pointer (Type.ref), `this` and the address of a class result
// are parameters. Obj.ty of a function is its lowered type; CxxFunc.ty is the
// C++ one.
#ifndef CXX_H
#define CXX_H
#include "andoc.h"
#include "parse.h"

typedef struct Name Name;
typedef struct Scope Scope;
typedef struct Decl Decl;
typedef struct CxxClass CxxClass;
typedef struct CxxFunc CxxFunc;
typedef struct Cleanup Cleanup;
typedef struct Jump Jump;
typedef struct Template Template;
typedef struct TArgs TArgs;
typedef struct TArg TArg;
typedef struct Formula Formula;
typedef struct Dep Dep;
typedef struct Lambda Lambda;
typedef struct Capture Capture;
typedef struct Binding Binding;

#define PUSH(arr, n, cap, x) \
  do { \
    if ((n) == (cap)) { \
      (cap) = (cap) ? (cap) * 2 : 8; \
      (arr) = realloc((arr), sizeof(*(arr)) * (cap)); \
    } \
    (arr)[(n)++] = (x); \
  } while (0)

//
// Tokens: Token.val of a keyword or punctuator is one of these ids
//

#define CXX_KEYWORDS(X) \
  X(ALIGNAS, "alignas") X(ALIGNOF, "alignof") X(ASM, "asm") X(AUTO, "auto") X(BOOL, "bool") X(BREAK, "break") \
  X(CASE, "case") X(CATCH, "catch") X(CHAR, "char") X(CHAR16, "char16_t") X(CHAR32, "char32_t") \
  X(CLASS, "class") X(CONST, "const") X(CONSTEXPR, "constexpr") X(CONST_CAST, "const_cast") \
  X(CONTINUE, "continue") X(DECLTYPE, "decltype") X(DEFAULT, "default") X(DELETE, "delete") X(DO, "do") \
  X(DOUBLE, "double") X(DYNAMIC_CAST, "dynamic_cast") X(ELSE, "else") X(ENUM, "enum") X(EXPLICIT, "explicit") \
  X(EXTERN, "extern") X(FALSE, "false") X(FLOAT, "float") X(FOR, "for") X(FRIEND, "friend") X(GOTO, "goto") \
  X(IF, "if") X(INLINE, "inline") X(INT, "int") X(LONG, "long") X(MUTABLE, "mutable") X(NAMESPACE, "namespace") \
  X(NEW, "new") X(NOEXCEPT, "noexcept") X(NULLPTR, "nullptr") X(OPERATOR, "operator") X(PRIVATE, "private") \
  X(PROTECTED, "protected") X(PUBLIC, "public") X(REGISTER, "register") X(REINTERPRET_CAST, "reinterpret_cast") \
  X(RETURN, "return") X(SHORT, "short") X(SIGNED, "signed") X(SIZEOF, "sizeof") X(STATIC, "static") \
  X(STATIC_ASSERT, "static_assert") X(STATIC_CAST, "static_cast") X(STRUCT, "struct") X(SWITCH, "switch") \
  X(TEMPLATE, "template") X(THIS, "this") X(THREAD_LOCAL, "thread_local") X(THROW, "throw") X(TRUE, "true") \
  X(TRY, "try") X(TYPEDEF, "typedef") X(TYPEID, "typeid") X(TYPENAME, "typename") X(UNION, "union") \
  X(UNSIGNED, "unsigned") X(USING, "using") X(VIRTUAL, "virtual") X(VOID, "void") X(VOLATILE, "volatile") \
  X(WCHAR, "wchar_t") X(WHILE, "while") X(CHAR8, "char8_t") X(CONSTEVAL, "consteval") X(CONSTINIT, "constinit") \
  X(ATTRIBUTE, "__attribute__") X(EXTENSION, "__extension__") X(RESTRICT, "__restrict") X(TYPEOF, "__typeof__") \
  X(INT128, "__int128") X(COMPLEX, "_Complex") X(REAL, "__real__") X(IMAG, "__imag__") X(VA_LIST, "__builtin_va_list") X(LABEL, "__label__")

#define CXX_PUNCTUATORS(X) \
  X(LPAREN, "(") X(RPAREN, ")") X(LBRACKET, "[") X(RBRACKET, "]") X(LBRACE, "{") X(RBRACE, "}") X(COMMA, ",") \
  X(SEMI, ";") X(COLON, ":") X(SCOPE, "::") X(QUESTION, "?") X(DOT, ".") X(DOT_STAR, ".*") X(ARROW, "->") \
  X(ARROW_STAR, "->*") X(ELLIPSIS, "...") X(TILDE, "~") X(NOT, "!") X(PLUS, "+") X(MINUS, "-") X(STAR, "*") \
  X(SLASH, "/") X(PERCENT, "%") X(CARET, "^") X(AND, "&") X(OR, "|") X(ASSIGN, "=") X(PLUS_EQ, "+=") \
  X(MINUS_EQ, "-=") X(STAR_EQ, "*=") X(SLASH_EQ, "/=") X(PERCENT_EQ, "%=") X(CARET_EQ, "^=") X(AND_EQ, "&=") \
  X(OR_EQ, "|=") X(EQ, "==") X(NE, "!=") X(LT, "<") X(GT, ">") X(LE, "<=") X(GE, ">=") X(SPACESHIP, "<=>") \
  X(ANDAND, "&&") X(OROR, "||") X(SHL, "<<") X(SHR, ">>") X(SHL_EQ, "<<=") X(SHR_EQ, ">>=") X(INC, "++") \
  X(DEC, "--") X(HASH, "#") X(HASHHASH, "##")

typedef enum {
  T_NONE,
#define X(id, s) T_##id,
  CXX_KEYWORDS(X) CXX_PUNCTUATORS(X)
#undef X
  // names of operator functions without a token of their own
  T_CALL, T_INDEX, T_NEW_ARRAY, T_DELETE_ARRAY, T_LITERAL, T_CONVERSION,
} TokenId;

#define is(tok, id) ((tok)->val == (id) && (tok)->kind <= TK_KEYWORD)

// An interned identifier or operator name: names are compared as pointers.
struct Name {
  char *s;
  int len;
  int kw;           // TokenId of a keyword or alternative spelling, else 0
  int op;           // TokenId of an operator function's name, else 0
  int trait;        // TraitId of a builtin type trait, else 0
};

Name *intern_name(char *s, int len);
Name *operator_name(int op);
static inline Name *name_of(Token *tok) { return (Name *)tok->str; }
Token *skip_tok(Token *tok, int id);          // error unless is(tok, id)
Token *skip_balanced(Token *tok);             // from '(', '[' or '{' to after its partner
char *token_spelling(int id);

//
// Scopes and declarations
//

typedef enum { SC_NAMESPACE, SC_CLASS, SC_BLOCK, SC_PARAMS, SC_ENUM, SC_TEMPLATE } ScopeKind;

struct Scope {
  bool is_joined;      // names of the scope above cannot be declared again here
  char **abi_tags;     // of an inline namespace, or NULL
  ScopeKind kind;
  Scope *parent;
  Name *name;          // NULL: unnamed namespace
  CxxClass *cls;       // SC_CLASS
  CxxFunc *fn;         // SC_BLOCK, SC_PARAMS: the function it is in
  Decl *decls, **tail; // everything declared here, in order (scope_next)
  Scope **usings;      // namespaces of using-directives, and inline ones
  int nusings;
  int *using_seqs;     // when
  bool is_inline;
  int mark;            // lookup: visited
  Scope *anon;         // the unnamed namespace in this one
  int nunnamed;        // unnamed types in it
  bool has_packs;      // parameter packs are bound here or further out
};

// D_TEMPLATE: a class, alias or variable template; a function template is a
// D_FUNC whose fn has a tmpl. D_PACK: a parameter pack.
typedef enum { D_VAR, D_FUNC, D_TYPE, D_ENUMERATOR, D_NAMESPACE, D_FIELD, D_TEMPLATE, D_PACK } DeclKind;
typedef enum { AC_PUBLIC, AC_PROTECTED, AC_PRIVATE } Access;

// As for nodes, the fields that few declarations have are in a DeclX: read them
// with dx(decl)->field, set them with dxw(decl)->field, and copy a declaration
// with copy_decl().
typedef struct DeclX {
  Decl *owner;
  char *deprecated;
  Decl *inner;         // D_FIELD of an anonymous union: the field there; `member` is the union
  Token *init_tok;     // static member: '=' or '{' of the initializer in the class, parsed on demand
  Scope *ns;           // D_NAMESPACE
  Decl *anon_field;    // D_VAR: member of an anonymous union in a function
  int discriminator;   // local entity: number among those of the same name in its function
  Scope *init_scope;   // where init_tok is parsed, if not in scope
  int init_seq;
  Decl **elems;        // D_PACK: a declaration for each element
  int nelems;
  Capture *capture;    // D_VAR: an init-capture
  Binding *binding;    // D_VAR: a name of a structured binding
  Decl **bindings;     // D_VAR: the variable of one: its names, then NULL
  char **abi_tags;     // class, enumeration, variable: ends with NULL, or NULL
  Attr *attr;          // D_VAR: those of a static member's declaration, or NULL
  int init_priority;   // D_VAR: the attribute's number, or 0
} DeclX;

struct Decl {
  DeclKind kind;
  int seq;             // position in the program: earlier declarations have smaller ones
  Access access;
  int visibility;      // what #pragma GCC visibility and what is around it say
  bool is_tag;         // D_TYPE: a class or enum itself, not a typedef
  bool is_injected;    // the class's name inside the class
  bool is_builtin;     // declared by the compiler
  bool is_tentative_auto;  // its initializer is being parsed
  bool is_param;
  bool is_hidden;      // declared only by a friend declaration: found through arguments only
  bool is_static_member;
  bool in_block;           // a function that is declared in a block
  bool is_extern_c;
  bool is_inline;
  bool is_constexpr;
  bool is_init;        // variable: has got its initializer
  bool is_defined;     // variable, enumeration
  bool is_internal;    // no linkage outside the file
  bool is_tls;
  bool is_gnu_tls;     // __thread: only constant initializers
  bool is_tls_dynamic; // initialized by __tls_init
  bool is_constinit;
  bool attr_used;
  bool is_mutable;     // field
  bool by_ptr;         // parameter or result object: var is its address
  bool in_template;    // D_VAR: specialization, or static member of one
  bool is_extern_inst; // D_VAR: an explicit instantiation elsewhere has it
  bool wanted;         // D_VAR: its definition is looked for at the end of the file
  bool is_type_pack;   // D_PACK: of types or templates
  bool is_template_pack;
  Decl *next;          // functions of the same name in the same scope
  Decl *scope_next;
  Name *name;
  Token *tok;
  Scope *scope;
  Decl *target;        // a using-declaration's: what it names
  Type *ty;            // variable, field, type
  Obj *var;            // D_VAR; the pointer for a parameter passed by address
  int64_t val;
  CxxFunc *fn;         // D_FUNC
  Member *member;      // D_FIELD
  Template *tmpl;      // D_TEMPLATE; D_VAR: the template it is a specialization of
  TArgs *targs;        // D_FUNC in the set of f<...>: the explicit arguments; D_VAR: of the specialization
  TArg *targ;          // D_ENUMERATOR that is a template parameter: its value
  Decl *pack;          // element of a pack in its expansion: the pack
  DeclX *x;            // the fields that few declarations have, or NULL
};

extern const DeclX no_decl_x;
static inline const DeclX *dx(const Decl *d) { return d->x ? d->x : &no_decl_x; }
DeclX *dxw(Decl *d);
void copy_decl(Decl *to, const Decl *from);

static inline Decl *real_decl(Decl *d) {
  while (d->target)
    d = d->target;
  return d;
}

typedef struct {
  Type *ty;            // as in the function's type: arrays and functions decayed
  Name *name;
  Token *tok;
  Token *def;          // default argument: first token after '=', parsed at each use
  Scope *def_scope;    // in this scope
  int def_seq;
  bool is_pack;        // pattern: followed by '...'
} Param;

typedef struct LocalName {
  struct LocalName *next;
  Name *name;
  Token *tok;          // NULL: counts the entities; else the closure at tok, whose number is n
  int n;               // entities of this name in the function, less one
  bool is_closure;     // the name stands for the parameters
} LocalName;

struct CxxFunc {
  Name *name;
  Token *tok;
  Scope *scope;        // namespace or class it belongs to
  CxxClass *cls;       // non-NULL: member function
  Type *ty;            // C++ function type, without `this`
  Param *params;
  int nparams;
  Decl **param_decls;      // while the body is parsed
  Decl *decl;

  bool is_static, is_virtual, is_pure, is_final, is_override, is_explicit, is_inline, is_constexpr, is_consteval;
  bool is_ctor, is_dtor, is_conversion;
  bool is_deleted;
  bool is_defaulted;       // explicitly or implicitly
  bool is_judged;          // defaulted comparison: is_deleted and the return type are known
  bool is_implicit;        // declared by the compiler
  bool is_trivial;         // special member that does nothing but copy or nothing
  bool is_user_provided;
  bool is_extern_c;
  bool is_auto;            // return type to be deduced from the body
  bool is_internal;        // internal linkage
  bool is_local;           // member of a class in a function, or a function declared in a block
  bool has_noexcept_spec;
  CxxFunc *inherited_from;

  Token *body;             // first token of the unparsed body: '{', ':' or 'try'
  Scope *body_scope;       // scope the body is parsed in
  int seq;                 // names declared after this are not visible in the body
  int adl_seq;             // of a closure in a template: what lookup through arguments sees
  bool is_inherited;       // a pattern that using Base::Base brought
  bool is_lowered_early;   // obj got its type when a class in fn's type was incomplete
  bool in_inst;            // of a closure: written in a template
  bool is_defined;
  bool is_used;            // a body is wanted: on the work list
  bool is_parsing;
  bool is_done;

  Attr *attrs;         // those that it has other than isa, or NULL: read with fn_attr()
  unsigned isa;        // with ISA_KNOWN once it is known
  Obj *obj;                // the function; base object constructor or destructor (C2, D2)
  bool for_whole, for_base; // obj is used for whole objects, for bases
  int vindex;              // virtual: index in the vtable of cls, from the address point
  LocalName *local_names;
  char **abi_tags;
  struct FnPack *packs;    // parameters that are the elements of packs

  Template *tmpl;          // a function template, or the one this is a specialization of
  bool is_pattern;         // it is the template itself
  bool is_guide;           // deduction guide that was written
  bool in_template;        // specialization, or member of one: weak, and parsed when used
  bool is_extern_inst;     // an explicit instantiation elsewhere has it
  bool is_inline_decl;     // declared inline, or defined in its class
  TArgs *targs;            // specialization of a template
  Token *noexcept_tok;     // unparsed noexcept(...): the '('
  Scope *noexcept_scope;
  Token *requires_tok;     // no specialization of a template: what follows `requires`, or NULL
  Scope *requires_scope;
  int requires_seq;           // what it can see of the namespaces
  bool is_satisfied, is_unsatisfied; // once that was evaluated
  bool has_normal;
  Formula *normal;
  Token *used_at;          // specialization: what asked for it first
};

extern const Attr no_attr;
static inline const Attr *fn_attr(const CxxFunc *fn) { return fn->attrs ? fn->attrs : &no_attr; }
void set_fn_attr(CxxFunc *fn, const Attr *a);
void add_fn_attr(CxxFunc *fn, Attr *a);

// Parameters first to first + n - 1 are the pack called name.
typedef struct FnPack {
  struct FnPack *next;
  Name *name;
  int first, n;
} FnPack;

typedef struct {
  CxxClass *cls;
  Type *ty;
  Access access;
  bool is_virtual;
  bool is_dependent;       // named with template parameters: unqualified names are not looked up in it
  Token *tok;
  int64_t offset;          // non-virtual: in this class
  Member *member;          // NULL: empty or virtual
} Base;

typedef struct {
  CxxClass *cls;
  int64_t offset;          // in a complete object
  int vcall;               // vtable offset (bytes from the address point) of its vbase offset
  bool is_placed;
} VBase;

typedef struct {
  Decl *decl;              // NULL: unnamed bit-field
  Member *member;
  Token *init;             // default member initializer: '=' or '{'
  bool is_mutable;
  bool is_overlapping;     // [[no_unique_address]]
  bool is_absent;          // a bit-field of width 0
  CxxClass *anon;          // anonymous union or struct
} Field;

struct CxxClass {
  Type *ty;
  Type *cv[4];             // ty with const (1) and volatile (2)
  Name *name;              // NULL: unnamed
  Token *tok;
  Decl *decl;
  Scope *scope;
  CxxClass *outer;         // enclosing class
  CxxFunc *fn;             // local class: its function
  bool is_class;           // `class`: private by default
  bool is_union, is_anonymous, is_final;
  bool is_internal;        // no linkage outside the file
  bool is_parsing;
  bool is_defined;         // the body has been parsed to its '}'
  bool is_complete;        // and laid out
  bool has_early_offset;   // a member's offset was used before that

  Base *bases;
  int nbases;
  VBase *vbases;           // all virtual bases, direct and indirect
  int nvbases;
  int *vorder;             // their order of construction
  Field *fields;
  int nfields, cap_fields;
  CxxFunc **funcs;         // all member functions, in order
  int nfuncs, cap_funcs;
  Decl *ctors;             // overload set
  Decl *dtor;
  CxxClass **friends;
  int nfriends, cap_friends;
  CxxFunc **friend_fns;
  int nfriend_fns, cap_friend_fns;

  // layout
  bool packed;             // attributes and #pragma pack
  int bit_layout;          // BitLayout: ms_struct, gcc_struct
  int pack, align;
  int visibility;
  unsigned isa;            // see Template
  int64_t dsize;           // without tail padding
  int64_t nvsize, nvalign; // without virtual bases
  bool is_empty, is_pod;   // is_pod: the ABI's "POD for the purposes of layout"
  bool is_nearly_empty;    // nothing but a vptr
  bool has_empty_part;     // it or a part of it is empty
  bool has_member_ptr;     // zero bytes are not its zero value
  bool is_dynamic;         // has a vptr
  bool is_abstract;
  bool has_vptr;           // introduces its own vptr at offset 0
  CxxClass *primary;       // base that shares its vptr
  bool primary_virtual;
  Type *base_ty;           // struct of dsize bytes, to copy a base subobject

  // properties
  bool has_user_ctor;      // any declared constructor
  bool has_direct_ctor;    // one that is not inherited
  bool has_odd_special;    // a special member that is not trivial, public and there
  bool is_aggregate;
  int end_seq;             // position of its '}'
  bool trivial_dtor, trivial_copy, trivial_move, trivial_assign, trivial_move_assign, trivial_default;
  bool by_address;         // passed and returned by address (non-trivial for the purposes of calls)

  Lambda *lambda;          // closure type

  // vtable
  CxxFunc **vfuncs;        // of the primary vtable: a slot each; a destructor has two
  int nvfuncs, cap_vfuncs;
  Obj *vtable, *vtt;
  struct VTableLayout *vlayout;

  // templates
  Template *tmpl;          // it is a specialization of this
  TArgs *targs;
  bool in_template;        // a specialization, or a member class of one
  bool is_explicit;        // explicit specialization: an ordinary class but for its name
  bool is_extern_inst;     // its members are instantiated elsewhere
  bool is_instantiating;
  Token *def_key, *def;    // body that waits: the class-key, and what follows the name
  int inst_seq;            // what its members can see of the namespaces around it
  Template *partial;       // the partial specialization it is made from
  TArgs *partial_args;     // that one's arguments
  struct PulledName *pulled;   // out-of-line definitions that were looked for
  bool has_dependent_base;
  Decl *hidden;            // friends found through arguments of this class only, linked by next
  Template **friend_tmpls;
  int nfriend_tmpls, cap_friend_tmpls;
};

//
// Templates
//

typedef enum { TP_TYPE, TP_VALUE, TP_TEMPLATE } TParamKind;

typedef struct TParams TParams;

typedef struct {
  TParamKind kind;
  bool is_pack;
  Name *name;              // may be NULL
  Token *tok;
  Token *type, *type_end;  // value: its declaration
  Token *def;              // default argument, or NULL
  TParams *def_names;      // the parameters whose names def uses
  Scope *def_scope;        // the scope around those
  int def_seq;             // names declared up to here are seen
  TParams *inner;          // template: its parameters
  Token *concept;          // type-constraint, or NULL
  Type *ty;                // value: its type, if that depends on nothing
} TParam;

struct TParams {
  int n;
  TParam *p;
  bool constrained;
  Token *requires_tok;     // what follows `requires`, or NULL
  Token *tok;
  Scope *scope;            // where they stand for themselves
};

// A template argument. In a pattern it can depend on parameters: a type is
// TY_DEPENDENT then, a value or template has `dep`.
struct TArg {
  Type *ty;                // the type, or the type of the value
  bool is_value;
  bool is_expansion;       // pattern: followed by '...'
  int64_t val;             // with obj: the offset
  Decl *obj;               // the value is the address of this, or a pointer to this member
  Node *node;              // value not yet converted to the parameter's type
  Template *tmpl;
  TArgs *pack;
  Dep *dep;
};

struct TArgs {
  int n;
  int cap;                 // room in args of a pack that is being deduced
  TArg *args;
};

typedef enum {
  DEP_PARAM,               // parameter `index`
  DEP_ID,                  // tmpl<args>
  DEP_TOKENS,              // anything else: the tokens from tok to end in scope
  DEP_EXPANSION,           // base...
} DepKind;

struct Dep {
  DepKind kind;
  int index;
  bool is_pack;
  bool is_class_param;     // of the class whose arguments are deduced: P&& is no forwarding reference
  Template *tmpl;
  TArgs *args;
  Token *tok, *end;
  Scope *scope;
  char *mangled;           // DEP_TOKENS: once it was compared
  Type *base;              // DEP_EXPANSION; DEP_TOKENS: what the alias stands for, or NULL
};

static inline bool is_dep(Type *ty) { return ty->kind == TY_DEPENDENT; }

typedef enum { TM_CLASS, TM_FUNC, TM_ALIAS, TM_VAR, TM_CONCEPT, TM_PARAM } TemplateKind;

// The definition outside of a class template of one of its members.
typedef struct OutOfLine {
  struct OutOfLine *next;
  Name *name;
  TParams *params;
  Token *tok;              // the declaration without the first template<...>
  Scope *scope;
  int seq;
} OutOfLine;

typedef struct Spec_ Specialization;
struct Spec_ {
  Specialization *next;
  uint64_t hash;
  TArgs *args;
  void *p;               // CxxClass, CxxFunc, Decl or Type; NULL: substitution failed
};

// One declaration of a template.
typedef struct {
  TParams *params;
  Token *tok;              // class: the class-key; alias: the type; else the declaration
  Scope *scope;            // around the parameters
  int seq;
} TDecl;

struct Template {
  TemplateKind kind;
  Name *name;
  Token *tok;
  Decl *decl;
  Scope *scope;            // that it is a member of
  TParams *params;         // of the first declaration; default arguments of all of them
  TDecl first, def;        // def.tok: NULL while it is not defined
  Token *def_name, *def_body;  // class: what follows the class's name in def; function: the body
  int pack;                // #pragma pack
  unsigned isa;            // the processor features in force at the definition
  int index;               // TM_PARAM: number of the parameter
  Specialization **table;
  int ntable, table_size;
  OutOfLine *members, **members_tail;

  // class and variable: partial specializations
  Template *primary;
  Template **partials;
  int npartials, cap_partials;
  TArgs *pattern_args;     // partial specialization
  Token *args_tok;         // the '<' before them
  bool must_check;         // the arguments must be compared after deduction
  Decl *guides;            // class: deduction guides
  Decl *ctor_guides;       // those made from its constructors
  bool has_ctor_guides;

  Formula *formula;        // concept: its definition
  bool has_normal;
  Formula *normal;         // its constraints

  // function: its type with placeholders for the parameters
  CxxFunc *fn;
  Template *inherited;     // constructor from using Base::Base
  bool is_guide;
  bool has_pattern, is_parsing_pattern;
  Token *trailing;         // what follows a `requires` after the declarator, or NULL
  Scope *trailing_scope;
  Type *pattern;
  Param *pparams;
  int npparams, nrequired;
  bool has_pack_param;
  bool uses_all;           // alias: every parameter occurs in the type
  Token **types;           // guide made from a constructor: the member types it uses
  int ntypes, cap_types;
  int nclass_params;       // and how many of the parameters are the class's
  Template *guide_for;     // and the class
};

//
// Nodes
//

enum { CAT_KIND, CAT_PRVALUE, CAT_LVALUE, CAT_XVALUE };

// What the front end keeps in the nodes no other module sees.
typedef struct CxxInfo {
  // ND_CXX_SET
  Decl *set;
  Node *object;            // of a member function, or NULL
  bool qualified;          // named with a class: no virtual call
  bool adl;                // an unqualified name: look in the arguments' namespaces too
  bool is_dtor;            // obj.~T()
  Scope *naming;           // class it was looked up in, for access
  Name *name;
  bool is_address;         // &f
  TArgs *targs;            // f<...>
  Node *pmf;               // object.*pmf
  // ND_CXX_PRV
  Node *init;              // void expression that constructs the object
  Node *dests;             // nodes in init, linked by `next`, that stand for the object
  // ND_CXX_LIST
  Node **elems;
  Name **names;            // of designated initializers, or NULL; each may be NULL
  int64_t *at;             // with names: array designators, or -1
  bool is_nested;          // from a designator with more than one part
  int n;
  // ND_LABEL
  Cleanup *cleanups;       // what is alive there
  // a captured variable: ND_MEMBER of the closure, or ND_DEREF of that
  Capture *capture;
  bool is_this;            // stands for *this
} CxxInfo;

//
// State. Everything that parsing one body or one expression changes is here,
// so that a nested body, or a template's replay, saves it by assignment.
//

typedef enum {
  CL_OBJECT,               // destroy obj
  CL_BASE,                 // destroy obj, which is a base of the current object
  CL_CATCH,                // __cxa_end_catch
} CleanupKind;

// Something to undo when a block is left: destruction of an object, or a mark
// that a jump may not pass because a variable was initialized.
struct Cleanup {
  Cleanup *up;
  Node *obj;
  Type *ty;                // NULL: only a mark
  Obj *flag;               // set when the object exists, or NULL
  CleanupKind kind;
  Obj *undone;             // set by a jump that has undone it, if what follows can throw
  bool end_throws;         // CL_CATCH: the exception object's destructor can throw
  bool may_throw;          // undoing it or something further out can throw
  Node **after;            // where the statements after its initialization go
  bool is_result;          // the variable is the function's result: `return` leaves it alone
  bool only_unwind;        // a part of an object under construction: only exceptions undo it
  Token *tok;
};

// A temporary of the full-expression being parsed.
typedef struct Temp Temp;
struct Temp {
  Temp *up;
  Obj *var;
  Type *ty;
  Node *source;            // the prvalue it was made for
  Obj *flag;               // set while it exists, or NULL
  Node *mark;              // where to set a flag if it needs one for exceptions, or NULL
  bool is_bound;           // a reference is bound to it
};

// Member functions defined in the classes being parsed: their bodies wait for
// the end of the outermost one.
typedef struct {
  CxxFunc **fns;
  int n, cap;
} BodyList;

// A default argument that is being parsed.
typedef struct DefaultArg {
  struct DefaultArg *up;
  Param *param;
  Token *call;
} DefaultArg;

typedef struct Cx {
  Scope *scope;
  Access access;           // of the members being declared
  bool linkage_c;          // in extern "C"
  bool linkage_outer;      // that is not one of the C++ library's own
  bool single_linkage;     // extern "C" without braces: declares only
  BodyList *bodies;
  DefaultArg *defaults;
  int conv_depth;          // user-defined conversions being looked for
  Node **stmts;            // where the next statement goes
  int seq_limit;           // names declared later are not visible
  CxxFunc *fn;             // whose body is being parsed
  Obj *this_obj;
  Obj *closure;            // body of a lambda: its `this`; this_cls is the enclosing function's
  CxxClass *this_cls;
  int this_cv;
  Obj *sret;               // address of the class result
  Obj *vtt;                // VTT parameter of a base object constructor or destructor
  Temp *temps;
  int cond;                // > 0: in an operand that may not be evaluated
  int uneval;              // > 0: in decltype, sizeof, noexcept, typeid
  int const_ctx;           // > 0: in a constant expression
  Cleanup *cleanups;
  Cleanup *body_cleanups;  // destructor: the members and bases, which `return` leaves to its end
  int try_depth;           // > 0: in the body of a try block
  Cleanup *try_cleanups;   // what was alive at its start
  bool rethrows;           // in a handler of a whole constructor or destructor
  char *brk_label, *cont_label;
  Cleanup *brk_cleanups, *cont_cleanups;
  Node *switch_node;
  Cleanup *switch_cleanups;
  Jump *jumps;
  Scope *body_scope;       // the outermost block
  Name *result_name;       // every `return` names this variable
  Decl *result;            // that variable: it is in the result's place
  bool sret_used;
  Type *declared_ret;      // with `auto`
  char *end_label;         // destructor: where `return` goes
  int in_ctor_init;
  int immediate;           // in `if consteval`: consteval functions are called like others
  Obj *func_str, *pretty_str;
  bool delay_access;       // the declarator tells from where names are used
  CxxFunc *access_fn;      // default argument: the function it belongs to
  int adl_limit;           // functions found through arguments may be declared up to here
  struct Instantiation *inst;  // what is being instantiated, innermost first
  bool pattern;            // template parameters stand for themselves
  bool no_gt;              // in a template argument, where '>' ends it
  bool expanding;          // in the pattern of a pack expansion
  int explicit_spec;       // template<>s before the declaration
  struct LambdaContext *context;   // what closures are named after, if not cx.fn
} Cx;

extern Cx cx;
extern Scope *global_ns;
extern Scope *std_ns;
extern Type *ty_auto;      // placeholder
extern int decl_seq;

// The rest of the parser state that parse.c owns.
typedef struct {
  Cx cx;
  Obj *cur_fn, *cur_ref_owner;
  HashMap cur_labels;
  Node *pending_gotos;
  int vis;
  unsigned isa;
} SavedState;
void save_state(SavedState *s);
void restore_state(SavedState *s);
void *constant_run(void);               // cxx_const.c: the evaluation in progress, or NULL
void end_constant_runs(void *until);    // those begun inside that one

// Calls f(arg); false if it reported an error, which is then not printed and
// leaves the parser's state as it was.
bool cxx_try(void (*f)(void *), void *arg);

//
// cxx_names.c, cxx_parse.c, cxx_stmt.c
//

void cxx_convert_tokens(Token *tok);
Scope *new_scope(ScopeKind kind, Scope *parent, Name *name);
Decl *new_decl(DeclKind kind, Name *name, Token *tok, Scope *scope);
void bind_decl(Scope *sc, Name *name, Decl *d);
enum { LK_ALL, LK_TYPE, LK_SCOPE };             // LK_SCOPE: what may precede ::
Decl *lookup(Name *name, int what);             // unqualified
Decl *lookup_in(Scope *sc, Name *name, int what); // qualified; bases of a class too
Decl *lookup_here(Scope *sc, Name *name, int what);
Scope *declaring_scope(Scope *qual, Name *name);
Decl *declared_here(Scope *sc, Name *name);     // hidden and later declarations too
extern bool lookup_ambiguous;                   // the last lookup found different entities
Decl *lookup_class(CxxClass *c, Name *name, int what);
void check_protected(Decl *d, CxxClass *obj, Token *tok);
void check_access(Decl *d, CxxClass *naming, Token *tok);
typedef struct {
  int first;
  bool was_delayed;
} AccessDelay;
AccessDelay delay_access(void);
void check_delayed_access(AccessDelay d, Scope *sc);
bool accessible(Decl *d, CxxClass *naming);
bool base_access_ok(CxxClass *c, CxxClass *base);
Scope *enclosing_ns(Scope *sc);
int complete_class_limit(Scope *sc, int seq);
CxxClass *current_class(void);
Scope *nested_name(Token **rest, Token *tok);   // A::B:: ; NULL if there is none
bool starts_type(Token *tok);
bool starts_declaration(Token *tok);
Type *parse_type_id(Token **rest, Token *tok);
Type *parse_type_id_new(Token **rest, Token *tok, bool parens, Node **count); // of a new-expression
Type *parse_type_specifiers(Token **rest, Token *tok);           // simple-type-specifier and the like
Type *try_type_specifier(Token **rest, Token *tok);              // one name; NULL if it is no type
Name *operator_id(Token **rest, Token *tok, Type **conv);        // after `operator`
void ensure_body(CxxFunc *fn);
void use_function(CxxFunc *fn);
void need_type(CxxFunc *fn, Token *tok);
Node *statement_expr_block(Token **rest, Token *tok);
void warn_if_deprecated(Decl *d, Token *tok);
void ensure_static_init(Decl *d);
CxxFunc *new_function(Name *name, Token *tok, Scope *scope, Type *ty);
Decl *add_function(Scope *sc, CxxFunc *fn);
Obj *func_obj(CxxFunc *fn);
void lower_again(CxxFunc *fn);
CxxFunc *declare_builtin_function(Name *name, Type *ret, Type **params, int n);
Obj *runtime_fn(char *name, Type *ret, int nparams, ...);
Obj *variant_obj(CxxFunc *fn, char *variant);
void begin_function(CxxFunc *fn, Obj *obj);
void set_return_type(Type *ty);
int local_discriminator(LocalName **names, Name *name);
Node *register_destructor(Obj *o, Type *ty, Token *tok);
bool uses_auto(Type *ty);
bool is_decltype_auto(Type *ty);
Decl *lookup_nonmember(Name *name);
void push(Node *n);
Node *new_block(Node *stmts, Token *tok);
Node *new_if(Node *cond, Node *then, Node *els, Token *tok);
void push_stmt(Node ***tail, Node *n);
void return_value(Node *v, Token *tok);          // of a function that the compiler writes
Node **pass_params(CxxFunc *fn, Token *tok);
void later(CxxFunc *fn);
void instantiate_variable(Decl *v);
void set_linkage(Obj *o, Decl *d, bool internal, bool is_weak_def);

//
// cxx_conv.c, cxx_expr.c
//

int cat_of(Node *n);
static inline bool is_glvalue(Node *n) { return cat_of(n) >= CAT_LVALUE; }
Node *set_cat(Node *n, int cat);

bool same_type(Type *a, Type *b);               // top-level cv counts
bool same_type_nocv(Type *a, Type *b);
bool same_params(Type *a, Type *b);
char *cxx_type_str(Type *ty);
char *func_str(CxxFunc *fn);
char *pretty_function(CxxFunc *fn);
char *enumerator_str(Type *ty, int64_t val);
Type *cv_type(Type *ty, bool c, bool v);        // adds qualifiers
Type *uncv(Type *ty);
Type *ref_to(Type *ty, int ref);                // with reference collapsing
static inline bool is_ref(Type *ty) { return ty->kind == TY_PTR && ty->ref; }
static inline Type *nonref(Type *ty) { return is_ref(ty) ? ty->base : ty; }
static inline bool is_class(Type *ty) { return ty->cls != NULL && ty->kind >= TY_STRUCT; }
static inline bool is_member_ptr(Type *ty) { return ty->mclass != NULL; }
Type *member_ptr_to(Type *ty, CxxClass *c);
Type *member_ptr_type(Type *ty, Type *cls);
Type *elem_type(Type *ty);                      // of an array, however many dimensions
bool is_const_type(Type *ty);                   // const, or an array of const

Node *parse_expr(Token **rest, Token *tok);
Node *parse_assign(Token **rest, Token *tok);
Node *parse_init_clause(Token **rest, Token *tok);  // assignment-expression or braced list
Node *parse_conditional(Token **rest, Token *tok);
int64_t parse_const_int(Token **rest, Token *tok, Type **ty);
int parse_args(Token **rest, Token *tok, Node ***args); // from '(' or '{'
Node *braced_list(Token **rest, Token *tok);

Node *num(int64_t v, Type *ty, Token *tok);
Node *load(Node *n);                            // lvalue-to-rvalue, array- and function-to-pointer
Node *addr_of(Node *n);
Node *deref(Node *p, Token *tok);               // an lvalue
Node *var_node(Obj *var, Token *tok);
Node *decl_expr(Decl *d, Token *tok);           // of a variable, by its C++ type
Node *this_expr(Token *tok);
Node *cast(Node *n, Type *ty);                  // no checks
Node *comma(Node *a, Node *b);
Node *assign_node(Node *dst, Node *val);
Node *arith(int op, Node *a, Node *b, Token *tok);  // built-in operator
Node *binary_op(int op, Node *a, Node *b, Token *tok);  // overloaded or built in
Node *unary_op(int op, Node *a, bool postfix, Token *tok);
Node *call_expr(Node *fn, Node **args, int n, Token *tok);
Decl *hidden_variable(Type *ty, Node *e, Token *tok);
Node *call_member(Node *obj, Name *name, Node **args, int n, Token *tok); // NULL: no such member
Node *call_function(CxxFunc *fn, Node *obj, Node **args, int n, bool direct, Token *tok);
Node *raw_call(Node *callee, Type *ret, Node **args, int n, Token *tok); // lowered arguments
Node *fn_ref(Obj *fn, Token *tok);
Type *lowered_type(CxxFunc *fn, Type *fty, CxxClass *this_cls, bool vtt);
bool returns_by_address(Type *ret);
Decl *adl_lookup(Name *name, Node **args, int n, Decl *found);

// Implicit conversion sequences
typedef struct Ics {
  int kind;                // ICS_*
  int rank;                // of the standard conversion (or of the second one)
  Type *from, *to;         // the standard conversion's types, for the tie-breakers
  bool ref_bind;
  bool binds_rvalue;       // an rvalue reference to an rvalue
  bool no_rvalue_pref;     // implicit object without a ref-qualifier
  int ref_cv;              // cv of the type referred to
  bool bool_conv;          // pointer to bool
  int depth;               // derived to base: how far
  bool to_void;
  CxxFunc *conv;           // user-defined conversion
  bool ambiguous;
  int list;                // of a braced list: 1 to a std::initializer_list, 2 to something else
} Ics;
enum { ICS_BAD, ICS_STD, ICS_USER, ICS_ELLIPSIS };
enum { RANK_EXACT, RANK_PROMOTION, RANK_CONVERSION };
Ics implicit_conversion(Node *e, Type *to, bool no_user);

CxxFunc *overload(Decl *set, Decl *set2, Node *obj, Node **args, int n, bool no_explicit, Token *tok, bool quiet);
int compare_ics(Ics *a, Ics *b);

// Converts e implicitly to ty (which may be a reference): what copy
// initialization does. The result is a prvalue of ty, or a glvalue.
Node *convert(Node *e, Type *ty, char *what, Token *tok);
Node *contextual_bool(Node *e);
bool cv_covers(Type *to, Type *from);
bool converts(Node *e, Type *ty);
CxxFunc *resolve_address(Node *set, Type *ty, bool *ambiguous);
Node *std_convert(Node *e, Type *ty, Token *tok);
enum { WANT_INTEGER, WANT_POINTER, WANT_ARITH, WANT_SCALAR, WANT_SWITCH };
Node *to_builtin(Node *e, int want, Token *tok);
Node *to_operand(Node *e, Node *other, int want, Token *tok);
Type *promote(Type *ty);
CxxFunc *single_function(Node *set);
Type *initializer_list_elem(Type *ty);
CxxFunc *list_ctor(CxxClass *c, Node *list, bool no_explicit, Token *tok, bool quiet);
Node *pick_operator(Decl *members, Decl *others, Node **all, int total, int op, Token *tok);
void operator_functions(int op, Node **all, int n, Decl **members, Decl **others);
bool has_operator(int op, Node **args, Token *tok);    // a function for the operands of the binary operator
Decl *find_conversion(CxxClass *c, Type *ty);
Node *convert_known(Node *e, Type *ty, char *what, Token *tok);
CxxFunc *explicit_conversion(Node *e, Type *ty, Token *tok);
Node *convert_direct(Node *e, Type *ty, Token *tok);

Node *fn_expr(CxxFunc *fn, Token *tok);
Node *pmf_value(Node *ptr, int64_t adj, Type *ty, Token *tok);
int64_t base_offset(CxxClass *c, CxxClass *base, Token *tok);
Node *retype(Node *n, Type *ty);
Node *view_as(Node *n, Type *ty);
Node *raw_member(Node *obj, Member *m);
Node *field_node(Node *obj, Member *m, bool is_mutable, Token *tok);
Node *member_function_ptr(CxxFunc *fn, Type *ty, Token *tok);
Node *member_ptr_truth(Node *e, Token *tok);
bool has_effects(Node *n);
bool calls_function(Node *n);
Node *zero_value(Type *ty, Token *tok);
Node *num_void(Token *tok);
Type *composite_pointer(Node *a, Node *b);
Node *as_void(Node *n, Token *tok);
Node *class_value(Node *e);
bool passes_nothing(Type *ty);
Node **convert_args(CxxFunc *fn, Node **args, int *n, Token *tok);
Node *make_call(Node *callee, Type *fty, CxxFunc *fn, Node *this_ptr, Node *vtt, Node **args, int n, Token *tok);
Node *function_set(Decl *d, Node *obj, Scope *naming, bool qualified, Token *tok);
Node *conditional(Node *c, Node *a, Node *b, Token *tok);
Node *discard(Node *e);
bool static_cast_fits(Node *e, Type *t);
Node *parse_unary_operand(Token **rest, Token *tok);
Node *upcast(Node *glvalue, CxxClass *to, Token *tok, bool unchecked);
Node *upcast_ptr(Node *p, CxxClass *to, Token *tok, bool unchecked);
Type *decltype_of(Node *e, bool paren);
bool parse_atom(Token *tok, Token *end);
bool is_null_constant(Node *e);
Node *copy_glvalue(Node *n);                    // the same lvalue, for a second use
Node *save_glvalue(Node *n, Node **pre);        // evaluated once, usable many times
Node *save_value(Node *n, Node **pre);

//
// cxx_init.c
//

// Expressions of type void that initialize the object dst (a glvalue whose
// evaluation has no side effects).
Node *init_default(Node *dst, Type *ty, Token *tok);
Node *init_value(Node *dst, Type *ty, Token *tok);              // T()
Node *init_direct(Node *dst, Type *ty, Node **args, int n, Token *tok); // T x(args)
Node *init_copy(Node *dst, Type *ty, Node *e, Token *tok);      // T x = e
Node *init_list(Node *dst, Type *ty, Node *list, bool copy, Token *tok);
Node *init_from_prvalue(Node *dst, Node *prv);
Node *copy_trivially(Node *dst, Node *src, Token *tok);
Node *zero_object(Node *dst, Token *tok);
Node *construct(Node *dst, CxxFunc *ctor, Node **args, int n, bool base, Token *tok);

Node *list_object(Type *ty, Node *list, Token *tok);  // std::initializer_list for a braced list
Node *init_array_list(Node *dst, Type **ty, Node *list, Token *tok);
Node *default_member_init(CxxClass *c, Field *f, Node *dst, Node *self);
Node *member_object(Node *obj, Member *m, Token *tok);
Node *init_members(Node **inits, Node **objs, Type **ty, int n, Token *tok); // one after the other
void check_narrowing(Node *e, Type *ty, Token *tok);
bool lists_lanes(Type *ty, Node *list);
Node *vector_list(Type *ty, Node *list, Token *tok);

bool is_hole(Node *n);
Node *new_prvalue(Type *ty, Token *tok, Node **dest);
Node *new_temp(Obj *t, Type *ty, Node *init, Token *tok); // init to be set by the caller
Node *as_prvalue(Node *n);
Node *materialize(Node *n);                     // a glvalue for any expression
Obj *plain_temp(Type *ty, Token *tok);          // for a scalar or an address

Node *destroy(Node *obj, Type *ty, Token *tok); // NULL if there is nothing to do
bool needs_destroy(Type *ty);
void check_dtor(Type *ty, Token *tok);
bool has_destroyed_temps(void);
Node *finish_expr(Node *e);                      // destroys the temporaries of a full-expression
Node *finish_init(Node *e, Node *dst, Type *ty); // the same for the initialization of dst
Node *full_expr_value(Node *e);
void extend_temps(bool is_static, Decl *owner, Node **pre);
Cleanup *push_cleanup(CleanupKind kind, Node *obj, Type *ty, Obj *flag, Token *tok);
bool is_active(Cleanup *c);
Node *run_cleanups(Cleanup *from, Cleanup *to, bool is_return); // statements
bool unwinding(void);
bool may_throw(Node *n);
Node *new_try(Node *body, Node *handler, Token *tok);
Node *cleanup_try(Node *body, Node *undo, Token *tok);
Node *try_expr(Node *e, Node *undo, Token *tok);
Node *noexcept_body(Node *body, Token *tok);
Node *call_runtime(char *name, Type *ret, Node *arg, Token *tok);
Node *throw_expr(Token **rest, Token *tok);
bool is_throw(Node *n);
void close_scope(Cleanup *to);
typedef enum { FORWARDS, BACKWARDS, CONSTRUCTS, DESTROYS } LoopKind;   // DESTROYS: BACKWARDS, all of them even if one throws
Node *array_loop(Node *arr, Node *n, Type *elem, LoopKind kind, Node *(*f)(Node *elem, void *arg), void *arg, Token *tok);

bool const_default_ok(Type *ty);
void check_abstract(Type *ty, Token *tok);
Node *new_expr(Token **rest, Token *tok, bool global);
Node *delete_expr(Token **rest, Token *tok, bool global);
Node *delete_object(Type *ty, Node *p, Token *tok);
extern Decl *align_val_decl;                    // std::align_val_t

//
// cxx_lambda.c
//

// A variable, or `this`, that a closure holds.
struct Capture {
  Capture *next;
  Decl *entity;            // the variable; NULL for `this` and an init-capture
  Decl *var;               // init-capture: its name in the body
  Token *tok;
  Member *member;
  Node *init;              // init-capture: void, constructs the member
  bool is_this;            // `this`, or the object it points to
  bool is_copy;
  bool is_implicit;
  int uses;                // implicit: how often more than its constant value is used
};

// The conversion of a closure to a pointer to a function, invoker, that calls op.
typedef struct ClosureConv {
  struct ClosureConv *next;
  CxxFunc *op, *invoker, *conversion;
} ClosureConv;

struct Lambda {
  CxxClass *cls;
  CxxFunc *op;
  ClosureConv *convs;      // a generic one has one for each type asked for
  Token *tok;
  int mode;                // T_ASSIGN, T_AND: the capture-default; else 0
  Capture *captures, **tail;
  CxxClass *this_cls;      // of the enclosing member function
  int this_cv;
  struct LambdaContext *context;
  int number;              // among the closures of its context with the same parameters
  Template *tmpl;          // generic: operator()
  Scope *names;            // generic: of the init-captures
  Capture *loose;          // generic: constants used in a body although they are not captured
};

// Where closures outside of function bodies are: they are numbered and named
// by it. It is made anew each time its tokens are parsed.
typedef struct LambdaContext {
  Decl *var;               // initializer of a variable or data member
  CxxFunc *fn;             // default argument `arg` of a function
  int arg;
  LocalName *names;
} LambdaContext;

Node *lambda_expr(Token **rest, Token *tok);
CxxFunc *generic_conversion(CxxClass *c, Type *to, Token *tok);  // of a generic closure, or NULL
CxxFunc *closure_invoker(CxxFunc *conversion);
Token *find_lambda_body(Token *tok);             // of a lambda-expression behind tok, or NULL
void number_closures(Token *tok, Token *end);    // in cx.fn, before they are parsed
void forget_local_names(CxxFunc *fn);
LambdaContext *closure_context(Scope *sc);       // what a closure outside of a function body is named after
LambdaContext *lambda_context(Decl *var, CxxFunc *fn, int arg);
Node *captured(Decl *d, Token *tok);             // NULL if d is no variable of an enclosing function
Node *captured_this(Token *tok);
Node *captured_constant(Node *n);                // n, or the value of the constant that it is
Lambda *lambda_of(CxxFunc *fn);                  // whose operator() fn is, or a specialization of it; or NULL
void check_captures(CxxFunc *fn);                // after the body of an operator()
void lambda_body(CxxFunc *fn);                   // of the functions besides operator()

//
// cxx_bind.c
//

Node *binding_expr(Decl *d, Token *tok);
bool is_automatic_binding(Decl *d);
Node *copy_bound_array(Node *dst, Type **ty, Node *e, Token *tok);
void bind_names(Decl **names, Decl *v);

//
// cxx_tls.c
//

Node *tls_variable(Decl *v, Token *tok);
Obj *tls_init_function(void);
void run_at_thread_start(Decl *v, Node *stmt);
void finish_tls(void);

//
// cxx_compare.c
//

Node *three_way(Node *a, Node *b, Token *tok);
bool is_rewritable(int op);
bool is_rewrite_target(CxxFunc *fn);
Node *rewritten(int op, Node *r, bool reversed, Token *tok);
CxxClass *compared_class(CxxFunc *fn);
bool comparison_exists(CxxFunc *fn);
void defaulted_comparison(CxxFunc *fn);
void implicit_equality(CxxClass *c);

//
// cxx_class.c
//

// inner: NULL, or for a specialization of a template, whose name is not
// declared, the scope with the parameters.
CxxClass *new_class(Name *name, Token *tok, Scope *parent, TypeKind kind, Scope *inner);
bool type_is_internal(Type *ty);
void number_unnamed(Decl *d, Scope *sc);
void layout_class(CxxClass *c);
bool early_offset(CxxClass *c, Member *m, int64_t *off);
bool is_complete(Type *ty, Token *tok);           // a class
void require_complete(Type *ty, Token *tok);
bool derived_from(CxxClass *c, CxxClass *base);  // c == base too
int base_path(CxxClass *c, CxxClass *base, Base **path, int max, bool *ambiguous); // -1: not a base
Decl *default_ctor(CxxClass *c);
bool constructs_empty(CxxClass *c, Token *tok);
CxxFunc *find_dtor(CxxClass *c);
bool is_copy_ctor(CxxFunc *fn, bool move);
bool is_defaultable(CxxFunc *fn);
bool same_signature(CxxFunc *a, CxxFunc *b);
Obj *ctor_obj(CxxFunc *fn);
Obj *dtor_obj(CxxFunc *fn, int kind);
void ctor_prologue(CxxFunc *fn, Token **rest, Token *tok, bool complete);
void dtor_prologue(CxxFunc *fn, bool complete);
Node *destroy_base(Node *obj, CxxClass *b, Token *tok);
void defaulted_body(CxxFunc *fn, bool complete);
Node *direct_base(Node *obj, Base *b, Token *tok);
Node *subobject(Node *obj, int64_t off, Type *ty, Token *tok);
Node *copy_array(Node *dst, Node *src, Type *ty, bool assign, bool move, Token *tok); // a void expression
bool is_polymorphic(CxxClass *c);
void init_traits(void);
int64_t type_trait(TraitId id, Type **ty, int n, Token *tok);

//
// cxx_vtable.c
//

void assign_vtable_slots(CxxClass *c);
void add_implicit_virtuals(CxxClass *c);
void find_abstract(CxxClass *c);
Obj *vtable_of(CxxClass *c);
Obj *vtt_of(CxxClass *c);
Obj *typeinfo_of(Type *ty, Token *tok);
bool emit_pending_vtables(void);
void finish_thunks(void);
CxxClass *vtable_class(Obj *o);                 // whose vtable o is, or NULL
bool vtable_entry(CxxClass *c, int64_t at, Obj **to, int64_t *val);
bool find_dynamic_cast(CxxClass *whole, int64_t at, Obj *from, Obj *to, int64_t *out);
void virtual_defined(CxxFunc *fn);
void set_vptrs(CxxClass *c, bool complete, Token *tok);
Node *vbase_glvalue(Node *obj, CxxClass *vb, Token *tok);
Node *virtual_callee(Node **this_ptr, CxxFunc *fn, Token *tok, int slot);
Node *ctor_vtt_arg(CxxClass *base, Token *tok);
Node *complete_object(Node *p, Token *tok);
Node *typeid_expr(Token **rest, Token *tok);
Node *dynamic_cast_expr(Node *e, Type *ty, Token *tok);

//
// cxx_const.c
//

bool const_value(Node *n, Node **out);           // out: an ND_NUM, or an address; n is left as it is
bool needs_constant_call(CxxFunc *fn);
Node *constant_call(CxxFunc *fn, Node *call, Node *dst, Token *tok);
bool const_call(Node *call, Obj *var, Node **out);
char *const_failure(Token *at);                 // ": reason", why the last one was not constant
Node *is_constant_evaluated(Token *tok);
bool const_object(Obj *var, Type *ty, Node *init); // runs init and stores the bytes in var; false if not constant
int64_t const_int(Node *n, char *what);

//
// cxx_template.c
//

// The specialization being made, for error messages.
typedef struct Instantiation {
  struct Instantiation *up;
  Token *tok;
  int depth;
  CxxClass *cls;
  CxxFunc *fn;
  Decl *var;
  Template *tmpl;          // while there is none of these: the template and its arguments
  TArgs *args;
} Instantiation;

Token *template_declaration(Token *tok, bool is_extern);
Token *plain_guide(Token *tok);
bool complete_class(CxxClass *c, Token *tok);      // instantiates it if that is possible; whether it is complete
void complete_function(CxxFunc *fn);               // finds the body of a member or specialization
void complete_static_member(Decl *v);
bool template_name(Token *tok, Decl *d);           // tok, which names d, starts a template-id
Token *skip_angles(Token *lt);                     // to the '>'; NULL if '<' is an operator
Token *after_name(Token *tok);                     // the token after the name at tok with its arguments
bool is_qualified(Token *tok);                     // a name followed by '::' starts at tok
Type *pack_element(Token **rest, Token *tok);      // __type_pack_element<...>
Decl *variable_specialization_of(Decl *d, TArgs *args, Token *tok);
Type *initializer_list_of(Type *elem, Token *tok);  // std::initializer_list<elem>
Type *deduce_class(Type *ty, Node **args, int n, bool copy, Token *tok);  // ty is a placeholder
Type *class_placeholder(Template *t);
Template *placeholder_template(Type *ty);          // or NULL
void need_noexcept(CxxFunc *fn);
Token *skip_type(Token *tok);                      // the token after the type specifier at tok
extern Scope *dependent_scope;                     // that nested_name returns for a dependent type
bool partial_fits(Template *p, TArgs *own, TArgs *args, Token *tok);
bool is_initializer_list(Template *t);
Type *template_type(Token **rest, Token *tok, Decl *d);  // of a class or alias template
Decl *variable_specialization(Token **rest, Token *tok, Decl *d);
TArgs *parse_template_args(Token **rest, Token *lt);
Decl *with_explicit_args(Decl *set, TArgs *args);
Type *class_specialization(Template *t, TArgs *args, Token *tok);
CxxFunc *function_specialization(Template *t, TArgs *args, Token *tok);  // NULL: substitution fails
Type *alias_specialization(Template *t, TArgs *args, Token *tok);
TArgs *complete_args(Template *t, TArgs *given, Scope **scope, Token *tok);
Scope *bind_params(TParams *ps, TArgs *args, Scope *parent);
TArgs *new_args(int n);
bool same_args(TArgs *a, TArgs *b);
bool same_arg(TArg *a, TArg *b);
char *arg_str(TArg *a);
char *args_str(TArgs *a);
Node *arg_value(TArg *a, Token *tok);
void push_instantiation(Instantiation *in, Token *tok);
void enter_template(Instantiation *in, Scope *scope, int seq, Token *tok);
Scope *skip_template_scopes(Scope *sc);
void print_instantiations(void);
bool names_template(Decl *d);
Token *skip_qualifiers(Token *tok);                // from the start of a name to after its last '::'
CxxFunc *specialized_function(Decl *set, Type *fty, TArgs *args, Token *tok);  // that a declaration means
Scope *rewrap(Scope *sc, Scope *cls);
void member_types(Template *guide, Scope *sc, TArgs *args);  // declares guide->types there
Token *split_gt(Token *tok);                       // '>' or the first half of '>>', else an error

// Pack expansion. An element of a list that ends with '...' is parsed once for
// each element of the packs in it:
//   if (begin_expansion(&x, tok)) while (next_element(&x)) parse from tok
// after which x.end is the token after the '...'.
typedef struct {
  Token *end;
  Decl *packs[16];
  int npacks;
  int n, i;
  Scope *saved;
  bool saved_expanding;
  bool is_expansion;       // pattern: the element is still one
} Expansion;
bool begin_expansion(Expansion *x, Token *tok);
bool find_expansion(Expansion *x, Token *tok);             // false too if no pack is before the '...'
void expand_range(Expansion *x, Token *tok, Token *end);   // the pattern is known already
bool has_pack(Expansion *x, Token *tok, Token *end);
bool next_element(Expansion *x);
Token *element_end(Token *tok, Token **ellipsis);          // the ',' or closing token after the element
int pack_size(Token *name);

//
// cxx_deduce.c
//

Type *dep_type(Dep *d);
Dep *new_dep(DepKind kind);
Type *dep_tokens(Token *tok, Token *end);
bool is_dependent(Type *ty);
bool arg_depends(TArg *a);
bool range_depends(Token *tok, Token *end);
bool same_dep(Dep *a, Dep *b);
void parse_pattern(Template *t);
TArgs *generic_args(TParams *ps);
TArg *generic_arg(TParam *p, int index);
bool match_partial(Template *partial, TArgs *args, TArgs **out, Token *tok);
bool more_specialized_class(Template *a, Template *b);
int compare_templates(Template *a, Template *b, int nargs);   // negative: a is more specialized
bool same_template(Template *a, Template *b);
CxxFunc *deduce_call(Decl *d, Node **args, int n, Token *tok);
CxxFunc *explicit_function_of(Decl *d, Token *tok);  // f<...> with all arguments given, or NULL
CxxFunc *deduce_address(Decl *d, Type *fty, Token *tok);
CxxFunc *deduce_conversion(CxxFunc *pattern, Type *to, Token *tok);
CxxFunc *deduce_declaration(Decl *d, Type *fty, TArgs *explicit_args, Token *tok);

//
// cxx_mangle.c
//

char *mangle_function(CxxFunc *fn, char *special); // special: "C1", "D0", ... or NULL
char *mangle_variable(Decl *d);
char *mangle_special(char *prefix, Type *ty);      // _ZTV, _ZTI, _ZTS, _ZTT
char *mangle_type(Type *ty);
char *mangle_ctor_vtable(CxxClass *c, int64_t offset, CxxClass *base);
char *mangle_thunk(char *target, int64_t this_adj, int64_t vcall, bool covariant, int64_t ret_adj, int64_t ret_vbase);
char *mangle_guard(Decl *d);
extern bool abi_tags_used;
char *mangle_tls(char *prefix, Decl *d);
CxxFunc *function_around(Scope *sc);   // whose local scope this is in, or NULL
char *mangle_ref_temp(Decl *d, int n);
char *mangle_params(Type *fty);

//
// cxx_concept.c
//

typedef struct {
  Token *first, **tail, *at;           // new tokens are at `at`
} TokenList;

bool is_requires(Token *tok);
bool is_concept_definition(Token *tok);
Token *skip_type_constraint(Token *tok);
bool is_constrained_auto(Token **rest, Token *tok);
Token *concept_definition(Token *tok, TParams *ps);
Token *skip_requires_clause(Token *tok);
bool concept_holds(Template *t, TArgs *args, Token *tok);
bool params_satisfied(TParams *ps, TArgs *args);
bool args_satisfy(Template *t, TDecl *decl, TArgs *args, Scope *sc, Token *tok);
void check_args(Template *t, TArgs *args, Scope *sc, Token *tok);
bool clause_holds(Token *tok, Scope *sc);
bool function_satisfied(CxxFunc *fn);
Token *token_before(Token *tok, Token *end);
Node *requires_expr(Token **rest, Token *tok);
int compare_constraints(Template *a, Template *b);
int compare_function_constraints(CxxFunc *a, CxxFunc *b);
bool same_clause(Token *a, Scope *as, Token *b, Scope *bs);
bool spells_same_clause(Token *a, Token *b);
bool same_constraints(TParams *a, TParams *b);
void add_tokens(TokenList *l, Token *tok, Token *end);
void add_id(TokenList *l, int id);
bool has_auto_param(Token *tok);
Token *name_auto_params(TokenList *head, TokenList *sig, Token *tok, int n);
Token *abbreviated_template(Token *tok, Token *own);

// cxx_template.c, for these
Token *walk_name(Token *tok, Token **after);
Token *logic_end(Token *tok);
uint64_t hash_args(TArgs *a);
Specialization *find_specialization(Template *t, TArgs *args, uint64_t hash);
void add_specialization(Template *t, TArgs *args, uint64_t hash, void *p);
Template *new_template(TemplateKind kind, Name *name, Token *tok, TParams *ps, Scope *sc);
Decl *declare_template(Template *t);

#endif
