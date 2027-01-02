// cxx_parse.c - declarations of C++: specifiers, declarators, namespaces,
// classes, enumerations, functions and variables.
#include "cxx.h"
#include "cxx_parse.h"
#ifndef _WIN32
#include <sys/resource.h>
#endif

static void inject_anonymous(Scope *sc, CxxClass *a, Member *m);

Type *ty_auto;
Decl *align_val_decl;
Type *ty_decltype_auto;
static HashMap c_functions;        // functions with C linkage, by name
// Runs the dynamic initializers of the file that have a priority.
typedef struct InitFn InitFn;
struct InitFn {
  InitFn *next;
  Obj *fn;
  Node **tail;
  int prio;
};
static InitFn *init_fns;
static CxxFunc **work;             // functions whose bodies are wanted
static int nwork, cap_work;
static Decl **wanted;              // static members of templates that were used before their definition
static int nwanted, cap_wanted;
static CxxFunc **inline_fns;       // functions of the program with a body not looked at yet
static int ninline, cap_inline;

static Type *class_specifier(Token **rest, Token *tok, Spec *s);
static void class_attributes(CxxClass *c, Attr *attr);
static Type *enum_specifier(Token **rest, Token *tok, Spec *s);

static bool is_type_keyword(Token *tok);
static void add_alias(Scope *sc, Decl *e, Decl *set);
static void add_using(Scope *sc, Scope *ns, int seq);
static Token *static_assertion(Token *tok);
static Token *skip_initializer_at(Token *tok);
static Token *pragma(Token *tok);
static Token *top_declaration(Token *tok);

bool in_system_header(Token *tok) {
  static File *last;
  static bool last_result;
  while (tok->origin)
    tok = tok->origin;
  if (tok->file == last)
    return last_result;
  last = tok->file;
  last_result = false;
  for (int i = 0; last->name && i < system_header_dirs.len && !last_result; i++) {
    size_t n = strlen(system_header_dirs.data[i]);
    last_result = n && startswith(last->name, system_header_dirs.data[i]) && is_path_sep(last->name[n]);
  }
  return last_result;
}

//
// Names of types
//

static Type *decltype_specifier(Token **rest, Token *tok);
static Token *closing(Token *tok);

// The namespace or class before a `::`, or NULL when tok does not start a
// nested-name-specifier. *rest is the token after the last `::`.
Scope *nested_name(Token **rest, Token *tok) {
  Scope *sc = NULL;
  if (is(tok, T_SCOPE)) {
    sc = global_ns;
    tok = tok->next;
  } else if (is(tok, T_DECLTYPE)) {
    Token *t = skip_balanced(tok->next);
    if (!is(t, T_SCOPE))
      return NULL;
    Type *ty = decltype_specifier(&t, tok);
    if (is_dep(ty)) {
      *rest = skip_qualifiers(t->next);
      return dependent_scope;
    }
    if (!is_class(ty))
      error_tok(tok, "'%s' is not a class", cxx_type_str(ty));
    require_complete(ty, tok);
    sc = ty->cls->scope;
    tok = t->next;
  } else if (!is_qualified(tok)) {
    return NULL;
  }
  bool after_template = false;
  for (;;) {
    if (sc && is(tok, T_TEMPLATE)) {
      after_template = true;
      tok = tok->next;
    }
    if (tok->kind != TK_IDENT)
      break;
    Type *ty;
    Token *end;
    if (is(tok->next, T_LT)) {
      Decl *d = sc ? lookup_in(sc, name_of(tok), LK_ALL) : lookup(name_of(tok), LK_ALL);
      if (!d || !(after_template ? names_template(d) : template_name(tok, d)))
        break;
      Token *gt = skip_angles(tok->next);
      if (!gt || !is(gt->next, T_SCOPE))
        break;
      if (d->kind == D_FUNC || (d->tmpl && d->tmpl->kind == TM_VAR))
        error_tok(tok, "'%s' is not a class or namespace", name_of(tok)->s);
      if (sc)
        check_access(d, sc->cls, tok);
      ty = uncv(template_type(&end, tok, d));
    } else {
      if (!is(tok->next, T_SCOPE))
        break;
      Decl *d = sc ? lookup_in(sc, name_of(tok), LK_SCOPE) : lookup(name_of(tok), LK_SCOPE);
      if (!d)
        error_tok(tok, "'%s' is not a namespace or class", name_of(tok)->s);
      if (d->kind == D_NAMESPACE) {
        sc = dx(d)->ns;
        tok = tok->next->next;
        continue;
      }
      if (sc)
        check_access(d, sc->cls, tok);
      ty = uncv(d->ty);
      end = tok->next;
    }
    if (is_dep(ty)) {
      *rest = skip_qualifiers(end->next);
      return dependent_scope;
    }
    if (is_class(ty)) {
      if (!ty->cls->is_defined && !ty->cls->is_parsing && !is(end->next, T_STAR) && !cx.explicit_spec)
        require_complete(ty, tok);
      sc = ty->cls->scope;
    } else if (ty->kind == TY_ENUM && ty->decl && dx(ty->decl)->ns) {
      sc = dx(ty->decl)->ns;
    } else {
      error_tok(tok, "'%s' is not a class or namespace", cx.inst ? cxx_type_str(ty) : name_of(tok)->s);
    }
    after_template = false;
    tok = end->next;
  }
  *rest = tok;
  return sc;
}

// Skips what nested_name() would read.
static Token *skip_nested_name(Token *tok) {
  return is(tok, T_SCOPE) || is_qualified(tok) ? skip_qualifiers(tok) : tok;
}

// The token after the type specifier at tok.
Token *skip_type(Token *tok) {
  if (is(tok, T_DECLTYPE) || is(tok, T_TYPEOF)) {
    Token *t = skip_balanced(tok->next);
    return is(t, T_SCOPE) ? after_name(t->next) : t;
  }
  if (is(tok, T_TYPENAME)) {
    tok = tok->next;
  } else if (tok->kind == TK_KEYWORD) {
    while (is_type_keyword(tok) && !is(tok, T_TYPENAME) && !is(tok, T_DECLTYPE))
      tok = tok->next;
    return tok;
  }
  return is(tok, T_DECLTYPE) ? skip_type(tok) : after_name(tok);
}

// The builtins that are used like templates.
static bool is_type_builtin(Token *tok) {
  return tok->len > 2 && *tok->loc == '_' && (equal(tok, "__type_pack_element") || equal(tok, "__make_integer_seq"));
}

static Type *decltype_specifier(Token **rest, Token *tok) {
  Token *t = skip_tok(tok->next, T_LPAREN);
  if (is(t, T_AUTO)) {
    *rest = skip_tok(t->next, T_RPAREN);
    return ty_decltype_auto;
  }
  if (t->kind == TK_IDENT && is(t->next, T_RPAREN)) {
    Decl *d = lookup(name_of(t), LK_ALL);
    // What a capture or structured binding stands for has another type.
    if (d && !lookup_ambiguous && real_decl(d)->kind == D_VAR && (cx.closure || dx(real_decl(d))->binding) &&
        !uses_auto(real_decl(d)->ty)) {
      *rest = t->next->next;
      return real_decl(d)->ty;
    }
  }
  Token *end = skip_balanced(tok->next);
  if (cx.pattern && range_depends(t, end)) {
    *rest = end;
    return dep_tokens(tok, end);
  }
  bool no_gt = cx.no_gt;
  cx.no_gt = false;
  cx.uneval++;
  bool paren = is(t, T_LPAREN) && is(skip_balanced(t), T_RPAREN);
  Node *e = parse_expr(&end, t);
  Type *ty = decltype_of(e, paren);
  cx.uneval--;
  cx.no_gt = no_gt;
  *rest = skip_tok(end, T_RPAREN);
  return ty;
}

// A type named at tok (a qualified name, decltype or typeof), or NULL.
Type *try_type_specifier(Token **rest, Token *tok) {
  if (is(tok, T_DECLTYPE) && !is(skip_balanced(tok->next), T_SCOPE))
    return decltype_specifier(rest, tok);
  if (is(tok, T_TYPEOF)) {
    Token *t = skip_tok(tok->next, T_LPAREN);
    if (cx.pattern && range_depends(t, skip_balanced(tok->next))) {
      *rest = skip_balanced(tok->next);
      return dep_tokens(tok, *rest);
    }
    Type *ty;
    bool no_gt = cx.no_gt;
    cx.no_gt = false;
    cx.uneval++;
    if (starts_type(t))
      ty = nonref(parse_type_id(&t, t));
    else
      ty = nonref(decltype_of(parse_expr(&t, t), false));
    cx.uneval--;
    cx.no_gt = no_gt;
    *rest = skip_tok(t, T_RPAREN);
    return ty;
  }
  Token *start = tok;
  bool type_name = is(tok, T_TYPENAME);
  if (type_name)
    tok = tok->next;
  Decl *d;
  if (is(tok, T_SCOPE) || is_qualified(tok) || is(tok, T_DECLTYPE)) {
    Scope *sc = nested_name(&tok, tok);
    if (sc == dependent_scope) {
      *rest = tok->kind == TK_IDENT ? after_name(tok) : tok;
      return type_name && tok->kind == TK_IDENT ? dep_tokens(start, *rest) : NULL;
    }
    if (tok->kind != TK_IDENT || !sc)
      return NULL;
    d = lookup_in(sc, name_of(tok), LK_ALL);
    if (type_name && d && d->kind != D_TYPE && d->kind != D_TEMPLATE)
      d = lookup_in(sc, name_of(tok), LK_TYPE);
    if (d && d->kind != D_TYPE && !(d->kind == D_TEMPLATE && d->tmpl->kind != TM_VAR))
      return NULL;
    if (!d) {
      if (type_name || sc->kind != SC_CLASS)
        error_tok(tok, "no type '%s' in '%s'", name_of(tok)->s,
                  sc->kind == SC_CLASS ? cxx_type_str(sc->cls->ty) : sc->name ? sc->name->s : "the global namespace");
      return NULL;
    }
    check_access(d, sc->cls, tok);
  } else {
    if (tok->kind != TK_IDENT)
      return NULL;
    if (name_of(tok)->s[0] == '_' && is(tok->next, T_LPAREN) && equal(tok, "__underlying_type")) {
      Token *t = skip_balanced(tok->next);
      if (cx.pattern && range_depends(tok->next->next, t)) {
        *rest = t;
        return dep_tokens(start, t);
      }
      Type *ty = parse_type_id(&t, tok->next->next);
      if (ty->kind != TY_ENUM || !tx(ty)->enum_base)
        error_tok(tok, "'%s' is not a complete enumeration", cxx_type_str(ty));
      *rest = skip_tok(t, T_RPAREN);
      return tx(ty)->enum_base;
    }
    if (is(tok->next, T_LT) && is_type_builtin(tok))
      return pack_element(rest, tok);
    d = lookup(name_of(tok), LK_ALL);
    if (!d || (d->kind != D_TYPE && !(d->kind == D_TEMPLATE && d->tmpl->kind != TM_VAR)))
      return NULL;
    check_access(d, NULL, tok);
  }
  if (lookup_ambiguous)
    error_tok(tok, "reference to '%s' is ambiguous", name_of(tok)->s);
  warn_if_deprecated(d, start);
  if (d->kind == D_TEMPLATE || (is(tok->next, T_LT) && template_name(tok, d)))
    return template_type(rest, tok, d);
  *rest = tok->next;
  if (d->ty && d->ty->kind == TY_HALF)
    have_halfs = true;
  return d->ty;
}

static bool is_type_keyword(Token *tok) {
  if (tok->kind != TK_KEYWORD)
    return false;
  switch (tok->val) {
  case T_VOID: case T_BOOL: case T_CHAR: case T_SHORT: case T_INT: case T_LONG: case T_FLOAT: case T_DOUBLE:
  case T_SIGNED: case T_UNSIGNED: case T_WCHAR: case T_CHAR8: case T_CHAR16: case T_CHAR32: case T_INT128:
  case T_COMPLEX: case T_VA_LIST: case T_STRUCT: case T_CLASS: case T_UNION: case T_ENUM: case T_CONST: case T_VOLATILE:
  case T_AUTO: case T_TYPENAME: case T_DECLTYPE: case T_TYPEOF: case T_RESTRICT:
    return true;
  }
  return false;
}

static bool is_type_decl(Decl *d) {
  return d && (d->kind == D_TYPE || (d->kind == D_PACK && d->is_type_pack) || (d->kind == D_TEMPLATE && d->tmpl->kind != TM_VAR && d->tmpl->kind != TM_CONCEPT));
}

static bool names_type(Token *tok) {
  if (tok->kind != TK_IDENT && !is(tok, T_SCOPE) && !is(tok, T_DECLTYPE))
    return false;
  Token *t;
  if (is_constrained_auto(&t, tok))
    return true;
  if (tok->kind == TK_IDENT && !is_qualified(tok))
    return is_type_decl(lookup(name_of(tok), LK_ALL)) || (is(tok->next, T_LPAREN) && equal(tok, "__underlying_type")) ||
           (is(tok->next, T_LT) && is_type_builtin(tok));
  Scope *sc = nested_name(&t, tok);
  if (!sc || sc == dependent_scope || t->kind != TK_IDENT)
    return false;
  Decl *d = lookup_in(sc, name_of(t), LK_ALL);
  if (d && d->kind == D_TEMPLATE)
    return d->tmpl->kind != TM_VAR && d->tmpl->kind != TM_CONCEPT;
  if (d && d->kind == D_TYPE)   // A::A names the constructor, unless something follows that a type can have
    return !(sc->cls && d->is_injected && is(t->next, T_LPAREN));
  return false;
}

// Whether a type starts at tok.
bool starts_type(Token *tok) {
  if (is(tok, T_DECLTYPE) && is(skip_balanced(tok->next), T_SCOPE))
    return names_type(tok);
  return is_type_keyword(tok) || names_type(tok);
}

static bool is_decl_keyword(Token *tok) {
  if (tok->kind != TK_KEYWORD)
    return false;
  switch (tok->val) {
  case T_TYPEDEF: case T_STATIC: case T_EXTERN: case T_INLINE: case T_CONSTEXPR: case T_CONSTEVAL: case T_CONSTINIT:
  case T_THREAD_LOCAL: case T_REGISTER: case T_MUTABLE: case T_VIRTUAL: case T_EXPLICIT: case T_FRIEND:
  case T_USING: case T_NAMESPACE: case T_STATIC_ASSERT: case T_ALIGNAS: case T_ATTRIBUTE: case T_EXTENSION:
    return true;
  }
  return false;
}

typedef struct {
  Token *tok;
} TryDecl;

static void try_declaration(void *arg) {
  Token *tok = ((TryDecl *)arg)->tok;
  Spec s;
  parse_specifiers(&tok, tok, &s, IN_BLOCK);
  Declarator d;
  parse_declarator(&tok, tok, &d, s.ty, NAMED | MAY_INIT);
  switch (tok->kind == TK_PUNCT ? tok->val : is(tok, T_ASM) ? T_SEMI : 0) {
  case T_SEMI: case T_ASSIGN: case T_COMMA: case T_LBRACE: case T_COLON:
    return;
  case T_LPAREN:
    if (d.ty->kind != TY_FUNC)
      return;
  }
  error_tok(tok, "not a declaration");
}

// Whether a statement that starts at tok is a declaration. A type followed by
// '(' can also start an expression: T(a).f(), T(5). It is a declaration if it
// reads as one.
bool starts_declaration(Token *tok) {
  while (is(tok, T_EXTENSION))
    tok = tok->next;
  if (is_decl_keyword(tok))
    return true;
  if (!starts_type(tok))
    return is_attr_list(tok) && !is(skip_attributes(tok), T_SEMI) && starts_declaration(skip_attributes(tok));
  Token *t = tok;
  if (is(t, T_CONST) || is(t, T_VOLATILE) || is(t, T_STRUCT) || is(t, T_CLASS) || is(t, T_UNION) || is(t, T_ENUM) ||
      is(t, T_AUTO))
    return !(is(t, T_AUTO) && (is(t->next, T_LPAREN) || is(t->next, T_LBRACE)));
  if (is(t, T_DECLTYPE) || is(t, T_TYPEOF)) {
    t = skip_type(t);
  } else if (is_type_keyword(t) && !is(t, T_TYPENAME)) {
    while (is_type_keyword(t))
      t = t->next;
  } else {
    t = skip_type(t);
  }
  if (is(t, T_LBRACE))
    return false;
  if (!is(t, T_LPAREN))
    return true;
  TryDecl arg = {tok};
  return cxx_try(try_declaration, &arg);
}

Token *skip_attributes(Token *tok) {
  for (;;) {
    if (is_attr_list(tok))
      tok = skip_balanced(tok);
    else if (is(tok, T_ATTRIBUTE))
      tok = skip_balanced(tok->next);
    else
      return tok;
  }
}

//
// Specifiers
//

static void parse_alignas(Token **rest, Token *tok, Attr *attr) {
  tok = skip_tok(tok->next, T_LPAREN);
  int64_t n;
  if (starts_type(tok)) {
    Type *ty = parse_type_id(&tok, tok);
    require_complete(ty, tok);
    n = nonref(ty)->align;
  } else {
    n = parse_const_int(&tok, tok, NULL);
  }
  if (n < 0 || (n & (n - 1)))
    error_tok(tok, "requested alignment is not a power of 2");
  attr->align = MAX(attr->align, (int)n);
  *rest = skip_tok(tok, T_RPAREN);
}

void any_attributes(Token **rest, Token *tok, Attr *attr) {
  for (;; ) {
    if (is_attr_list(tok) || is(tok, T_ATTRIBUTE))
      parse_attributes(&tok, tok, attr);
    else if (is(tok, T_ALIGNAS))
      parse_alignas(&tok, tok, attr);
    else
      break;
  }
  *rest = tok;
}

enum { SP_SIGNED = 1, SP_UNSIGNED = 2, SP_SHORT = 4, SP_LONG = 8, SP_LLONG = 16, SP_INT = 32, SP_CHAR = 64,
       SP_DOUBLE = 128, SP_INT128 = 256 };

static Type *arithmetic_type(int f, Token *tok) {
  bool u = f & SP_UNSIGNED;
  switch (f & ~(SP_SIGNED | SP_UNSIGNED | SP_INT)) {
  case 0: return u ? ty_uint : ty_int;
  case SP_SHORT: return u ? ty_ushort : ty_short;
  case SP_LONG: return u ? ty_ulong : ty_long;
  case SP_LLONG: return u ? ty_ullong : ty_llong;
  }
  if (f & SP_INT)
    error_tok(tok, "invalid type");
  switch (f) {
  case SP_CHAR: return ty_char;
  case SP_CHAR | SP_SIGNED: return ty_schar;
  case SP_CHAR | SP_UNSIGNED: return ty_uchar;
  case SP_DOUBLE: return ty_double;
  case SP_DOUBLE | SP_LONG: return ty_ldouble;
  case SP_INT128: case SP_INT128 | SP_SIGNED: return ty_int128;
  case SP_INT128 | SP_UNSIGNED: return ty_uint128;
  }
  error_tok(tok, "invalid type");
}

// Whether the declaration at tok names a constructor, destructor or
// conversion function, which have no type specifier.
static bool names_ctor(Token *tok) {
  Scope *here = skip_template_scopes(cx.scope);
  CxxClass *c = here->kind == SC_CLASS ? here->cls : NULL;
  if (is(tok, T_TILDE) || is(tok, T_OPERATOR))
    return true;
  if (c && tok->kind == TK_IDENT && name_of(tok) == c->name) {
    Token *t = tok->next;
    if (is(t, T_LT) && skip_angles(t))
      t = skip_angles(t)->next;
    if (is(t, T_LPAREN)) {   // C (*p)(int), C (&f()), C (C::*m), C (f)(int) are declarators
      if (t->next->kind == TK_IDENT && is(t->next->next, T_RPAREN) && !names_type(t->next))
        return false;
      if (is(skip_balanced(t), T_LPAREN))
        return false;
      t = is_qualified(t->next) ? skip_qualifiers(t->next) : t->next;
      return !is(t, T_STAR) && !is(t, T_AND) && !is(t, T_ANDAND);
    }
  }
  if (!is_qualified(tok) && !is(tok, T_SCOPE))
    return false;
  Token *t = skip_qualifiers(tok);
  if (is(t, T_TILDE) || is(t, T_OPERATOR))
    return is(t, T_TILDE) || !starts_type(tok);
  if (t->kind != TK_IDENT || !is(t->next, T_LPAREN))
    return false;
  Scope *sc = nested_name(&t, tok);
  return sc && sc->kind == SC_CLASS && sc->cls->name == name_of(t);
}

void parse_specifiers(Token **rest, Token *tok, Spec *s, int where) {
  memset(s, 0, sizeof(*s));
  s->is_type_id = where == IN_TYPE_ID;
  s->start = tok;
  int f = 0;
  bool c = false, v = false, complex = false;
  Type *ty = NULL;
  for (;; tok = tok->next) {
    if (tok->kind == TK_KEYWORD) {
      switch (tok->val) {
      case T_TYPEDEF: s->is_typedef = true; continue;
      case T_STATIC: s->is_static = true; continue;
      case T_EXTERN:
        if (tok->next->kind == TK_STR)
          error_tok(tok, "a linkage specification is not allowed here");
        s->is_extern = true;
        continue;
      case T_INLINE: s->is_inline = true; continue;
      case T_CONSTEVAL: s->is_consteval = true; /* fallthrough */
      case T_CONSTEXPR: s->is_constexpr = true; continue;
      case T_CONSTINIT: s->is_constinit = true; continue;
      case T_VIRTUAL: s->is_virtual = true; continue;
      case T_EXPLICIT:
        s->is_explicit = true;
        if (is(tok->next, T_LPAREN) && opt_cxx_version >= 202002) {
          Token *t = closing(tok->next);
          s->is_explicit = !(cx.pattern && range_depends(tok->next->next, t)) && parse_const_int(&t, tok->next->next, NULL);
          if (!is(t, T_RPAREN))
            error_tok(t, "expected ')'");
          tok = t;
        }
        continue;
      case T_FRIEND: s->is_friend = true; continue;
      case T_MUTABLE: s->is_mutable = true; continue;
      case T_THREAD_LOCAL:
        s->is_tls = true;
        s->attr.is_tls = tok->len == 8;        // __thread
        continue;
      case T_REGISTER: s->is_register = true; continue;
      case T_EXTENSION: case T_RESTRICT: continue;
      case T_CONST: c = true; continue;
      case T_VOLATILE: v = true; continue;
      case T_ATTRIBUTE: case T_ALIGNAS: {
        Token *t;
        any_attributes(&t, tok, &s->attr);
        tok = t;
        goto again;
      }
      case T_VOID: if (ty || f) goto two; ty = ty_void; continue;
      case T_BOOL: if (ty || f) goto two; ty = ty_bool; continue;
      case T_FLOAT: if (ty || f) goto two; ty = ty_float; continue;
      case T_WCHAR: if (ty || f) goto two; ty = ty_wchar; continue;
      case T_CHAR8: if (ty || f) goto two; ty = ty_char8; continue;
      case T_CHAR16: if (ty || f) goto two; ty = ty_char16; continue;
      case T_CHAR32: if (ty || f) goto two; ty = ty_char32; continue;
      case T_VA_LIST: if (ty || f) goto two; ty = va_list_type(); continue;
      case T_AUTO:
        if (ty || f)
          goto two;
        ty = ty_auto;
        s->has_auto = true;
        continue;
      case T_CHAR: f |= SP_CHAR; continue;
      case T_INT: f |= SP_INT; continue;
      case T_DOUBLE: f |= SP_DOUBLE; continue;
      case T_SHORT: f |= SP_SHORT; continue;
      case T_LONG: f = f & SP_LONG ? (f & ~SP_LONG) | SP_LLONG : f | SP_LONG; continue;
      case T_SIGNED: f |= SP_SIGNED; continue;
      case T_UNSIGNED: f |= SP_UNSIGNED; continue;
      case T_INT128: f |= SP_INT128; continue;
      case T_COMPLEX: complex = true; continue;
      case T_CLASS: case T_STRUCT: case T_UNION: case T_ENUM: {
        if (ty || f)
          goto two;
        Token *t;
        ty = is(tok, T_ENUM) ? enum_specifier(&t, tok, s) : class_specifier(&t, tok, s);
        tok = t;
        goto again;
      }
      case T_DECLTYPE: case T_TYPEOF: case T_TYPENAME: {
        if (ty || f)
          break;
        Token *t = tok;
        ty = try_type_specifier(&t, tok);
        if (!ty)
          error_tok(tok, "expected a type");
        s->has_auto |= ty == ty_decltype_auto;
        tok = t;
        goto again;
      }
      }
      break;
    }
    if (is_attr_list(tok)) {
      any_attributes(&tok, tok, &s->attr);
      goto again;
    }
    if (ty || f || complex || (tok->kind != TK_IDENT && !is(tok, T_SCOPE)))
      break;
    if (where != IN_TYPE_ID && where != IN_PARAM && names_ctor(tok))
      break;
    Token *t = tok;
    if (is_constrained_auto(&t, tok)) {
      tok = t;
      goto again;
    }
    Type *t2 = names_type(tok) ? try_type_specifier(&t, tok) : NULL;
    if (!t2)
      break;
    ty = t2;
    tok = t;
  again:
    // tok is already the next token: undo the loop's step
    ;
    static Token before[1];
    before->next = tok;
    before->kind = TK_EOF;
    tok = before;
  }
  if (f && ty)
    goto two;
  if (f)
    ty = arithmetic_type(f, tok);
  if (complex) {
    if (ty && (!is_real(ty) || ty->kind == TY_BOOL || ty->kind == TY_HALF || ty->kind == TY_ENUM))
      error_tok(tok, "_Complex cannot be applied to '%s'", cxx_type_str(ty));
    ty = complex_type(ty ? ty : ty_double);
  }
  if (ty)
    ty = vector_attribute(cv_type(ty, c, v), &s->attr);
  s->ty = ty;
  *rest = tok;
  return;
two:
  if (s->defines_type)
    error_tok(tok, "expected ';' after the type's definition");
  error_tok(tok, "two or more data types in declaration");
}

// A type at the start of a functional cast or in decltype: one simple type.
Type *parse_type_specifiers(Token **rest, Token *tok) {
  if (is_type_keyword(tok) && !is(tok, T_DECLTYPE) && !is(tok, T_TYPENAME) && !is(tok, T_TYPEOF)) {
    int f = 0;
    static struct { int id, flag; } flags[] = {
      {T_CHAR, SP_CHAR}, {T_INT, SP_INT}, {T_DOUBLE, SP_DOUBLE}, {T_SHORT, SP_SHORT}, {T_SIGNED, SP_SIGNED},
      {T_UNSIGNED, SP_UNSIGNED}, {T_INT128, SP_INT128}, {T_LONG, SP_LONG}};
    for (bool any = true; any; ) {
      any = false;
      for (size_t i = 0; i < sizeof(flags) / sizeof(*flags); i++)
        if (is(tok, flags[i].id)) {
          f = flags[i].flag == SP_LONG && (f & SP_LONG) ? (f & ~SP_LONG) | SP_LLONG : f | flags[i].flag;
          tok = tok->next;
          any = true;
          break;
        }
    }
    if (f) {
      *rest = tok;
      return arithmetic_type(f, tok);
    }
    *rest = tok->next;
    switch (tok->val) {
    case T_VOID: return ty_void;
    case T_BOOL: return ty_bool;
    case T_FLOAT: return ty_float;
    case T_WCHAR: return ty_wchar;
    case T_CHAR8: return ty_char8;
    case T_CHAR16: return ty_char16;
    case T_CHAR32: return ty_char32;
    case T_VA_LIST: return va_list_type();
    case T_AUTO: return ty_auto;
    }
    error_tok(tok, "expected a simple type");
  }
  return try_type_specifier(rest, tok);
}

//
// Declarators
//

typedef enum { OP_PTR, OP_LREF, OP_RREF, OP_MPTR, OP_ARRAY, OP_FUNC } DopKind;

// One operator of a declarator. The list goes from the specifier's type
// outwards to the type of the name.
typedef struct Dop Dop;
struct Dop {
  Dop *next;
  DopKind kind;
  Token *tok;
  bool c, v;
  Type *cls;
  int64_t len;         // -1: []
  Dep *dep;            // the length or the operand of noexcept, if it depends on template parameters
  Node *count;         // new-expression: a length that is no constant
  Param *params;
  int nparams;
  FnPack *packs;
  bool variadic, is_noexcept;
  int ref;
  Type *trailing;
};

static bool ptr_operator(Token **rest, Token *tok, Dop *op) {
  op->tok = tok;
  if (is(tok, T_STAR)) {
    op->kind = OP_PTR;
  } else if (is(tok, T_AND)) {
    op->kind = OP_LREF;
  } else if (is(tok, T_ANDAND)) {
    op->kind = OP_RREF;
  } else if (is(tok, T_SCOPE) || is_qualified(tok)) {
    Token *star = skip_nested_name(tok);
    if (!is(star, T_STAR))
      return false;
    Token *start = tok;
    Scope *sc = nested_name(&tok, tok);
    op->kind = OP_MPTR;
    if (sc == dependent_scope) {
      // The name without its last `::`.
      Token head, *last = &head;
      for (tok = start; tok->next != star; tok = tok->next) {
        Token *copy = xcalloc(1, sizeof(Token));
        *copy = *tok;
        last = last->next = copy;
      }
      last->next = star;
      Token *end;
      op->cls = try_type_specifier(&end, head.next);
      if (!op->cls || end != star)
        op->cls = dep_tokens(start, tok);
      tok = star;
    } else {
      if (sc->kind != SC_CLASS)
        error_tok(tok, "a pointer to a member needs a class");
      op->cls = sc->cls->ty;
    }
  } else {
    return false;
  }
  tok = tok->next;
  for (;;) {
    if (is(tok, T_CONST))
      op->c = true;
    else if (is(tok, T_VOLATILE))
      op->v = true;
    else if (is_attr_list(tok) || is(tok, T_ATTRIBUTE)) {
      tok = skip_attributes(tok);
      continue;
    } else if (!is(tok, T_RESTRICT))
      break;
    tok = tok->next;
  }
  *rest = tok;
  return true;
}

typedef struct {
  Token *tok, *end;
  int allow;
} TryParams;

static void try_params(void *arg) {
  TryParams *p = arg;
  int n;
  bool variadic;
  FnPack *packs;
  Token *t;
  Scope *saved = cx.scope;
  cx.scope = new_scope(SC_PARAMS, cx.scope, NULL);
  AccessDelay delay = delay_access();          // checked when they are parsed again
  parse_params(&t, p->tok, &n, &variadic, &packs);
  check_delayed_access(delay, NULL);
  cx.scope = saved;
  p->end = t;
  if (is(t, T_LPAREN) || (t->kind != TK_PUNCT && t->kind != TK_KEYWORD && !is_requires(t)) || is(t, T_DOT) || is(t, T_INC))
    error_tok(t, "not a parameter list");
}

// Whether the '(' at tok after a declarator's name starts a parameter list and
// not an initializer.
static bool is_param_list(Token *tok) {
  Token *t = tok->next;
  if (is(t, T_RPAREN) || is(t, T_ELLIPSIS))
    return true;
  if (!starts_type(t) && !is(t, T_REGISTER) && !is(t, T_ATTRIBUTE) && !is_attr_list(t))
    return false;
  TryParams p = {tok};
  return cxx_try(try_params, &p);
}

bool is_noexcept_spec(Token **rest, Token *tok) {
  if (is(tok, T_THROW)) {
    tok = tok->next;
    bool none = is(tok, T_LPAREN) && is(tok->next, T_RPAREN);
    if (!none && opt_cxx_version >= 201703)
      error_tok(tok, "dynamic exception specifications are not allowed in C++17");
    *rest = skip_balanced(tok);
    return none;
  }
  tok = tok->next;
  if (!is(tok, T_LPAREN)) {
    *rest = tok;
    return true;
  }
  if ((is(tok->next, T_TRUE) || is(tok->next, T_FALSE)) && is(tok->next->next, T_RPAREN)) {
    *rest = tok->next->next->next;
    return is(tok->next, T_TRUE);
  }
  cx.uneval++;
  int64_t v = parse_const_int(&tok, tok->next, NULL);
  cx.uneval--;
  *rest = skip_tok(tok, T_RPAREN);
  return v != 0;
}

// The template parameter between tok and end, if there is nothing else, or
// these tokens.
static Dep *dep_value(Token *tok, Token *end) {
  Decl *d = tok->kind == TK_IDENT && tok->next == end ? lookup(name_of(tok), LK_ALL) : NULL;
  return d && d->targ && d->targ->dep ? d->targ->dep : dep_tokens(tok, end)->dep;
}

// The ']' or ')' that closes the bracket at tok.
static Token *closing(Token *tok) {
  Token *end = skip_balanced(tok);
  while (tok->next != end)
    tok = tok->next;
  return tok;
}

// The suffixes of a declarator: parameter lists and array bounds. *out is the
// first in reading order.
static Dop *suffixes(Token **rest, Token *tok, Declarator *d, int mode) {
  Dop *list = NULL;
  for (;;) {
    if (!is(tok, T_LBRACKET) && !is(tok, T_LPAREN))
      break;
    Dop *op = arena_alloc(sizeof(Dop));
    op->tok = tok;
    if (is(tok, T_LBRACKET) && !is(tok->next, T_LBRACKET)) {
      op->kind = OP_ARRAY;
      Token *in = tok->next;
      while (is(in, T_RESTRICT))     // int fd[_Nonnull 2]
        in = in->next;
      if (is(in, T_RBRACKET)) {
        op->len = -1;
        tok = in->next;
      } else if (mode & NEW_TYPE && !(list && list->kind == OP_ARRAY)) {
        op->count = parse_expr(&tok, in);
        tok = skip_tok(tok, T_RBRACKET);
      } else if (cx.pattern && range_depends(in, closing(tok))) {
        op->len = 1;
        op->dep = dep_value(in, closing(tok));
        tok = skip_balanced(tok);
      } else {
        Token *at = in;
        Type *ty;
        bool no_gt = cx.no_gt;
        cx.no_gt = false;
        op->len = parse_const_int(&tok, at, &ty);
        cx.no_gt = no_gt;
        if (op->len < 0 || op->len > INT32_MAX)
          error_tok(at, "the size of an array is negative or too large");
        tok = skip_tok(tok, T_RBRACKET);
      }
    } else if (is(tok, T_LPAREN) && !(mode & NEW_TYPE) && (!(mode & MAY_INIT) || is_param_list(tok))) {
      op->kind = OP_FUNC;
      Scope *saved = cx.scope;
      cx.scope = new_scope(SC_PARAMS, cx.scope, NULL);
      op->params = parse_params(&tok, tok, &op->nparams, &op->variadic, &op->packs);
      for (;;) {
        if (is(tok, T_CONST))
          op->c = true;
        else if (is(tok, T_VOLATILE))
          op->v = true;
        else if (is(tok, T_AND) || is(tok, T_ANDAND))
          op->ref = is(tok, T_AND) ? 1 : 2;
        else
          break;
        tok = tok->next;
      }
      while (is(tok, T_NOEXCEPT) || is(tok, T_THROW)) {
        d->has_noexcept = true;
        bool computed = is(tok, T_NOEXCEPT) && is(tok->next, T_LPAREN) && !is(tok->next->next, T_TRUE) &&
                        !is(tok->next->next, T_FALSE);
        if (computed && cx.pattern) {
          if (range_depends(tok->next->next, closing(tok->next)) && !(mode & DIRECT))
            op->dep = dep_value(tok->next->next, closing(tok->next));
          tok = skip_balanced(tok->next);
        } else if (computed && cx.inst && (mode & DIRECT)) {
          d->noexcept_tok = tok->next;
          d->noexcept_scope = cx.scope;
          tok = skip_balanced(tok->next);
        } else {
          op->is_noexcept = is_noexcept_spec(&tok, tok);
        }
      }
      if (is_attr_list(tok))
        any_attributes(&tok, tok, &d->attr);
      if (is(tok, T_ARROW))
        op->trailing = parse_type_id(&tok, tok->next);
      if (is_requires(tok)) {
        d->requires_tok = tok->next;
        d->requires_scope = cx.scope;
        tok = skip_requires_clause(tok->next);
      }
      cx.scope = saved;
    } else {
      break;
    }
    op->next = list;       // read outside in: the last suffix applies first
    list = op;
  }
  *rest = tok;
  return list;
}

static void declarator_id_in(Token **rest, Token *tok, Declarator *d) {
  if (is(tok, T_SCOPE) || is_qualified(tok)) {
    d->qual = nested_name(&tok, tok);
    if (d->qual == dependent_scope)
      error_tok(tok, "the qualifier depends on template parameters");
    if (d->qual->kind == SC_NAMESPACE && (tok->kind == TK_IDENT || is(tok, T_OPERATOR))) {
      Token *t = tok;
      Type *conversion;
      d->qual = declaring_scope(d->qual, is(tok, T_OPERATOR) ? operator_id(&t, tok->next, &conversion) : name_of(tok));
    }
    cx.scope = rewrap(cx.scope, d->qual);
  }
  Scope *sc = skip_template_scopes(cx.scope);
  d->scope = cx.scope;
  d->tok = tok;
  if (is(tok, T_TILDE)) {
    CxxClass *c = sc->cls;
    if (sc->kind != SC_CLASS || tok->next->kind != TK_IDENT ||
        (name_of(tok->next) != c->name && !is_class(lookup(name_of(tok->next), LK_TYPE) ? lookup(name_of(tok->next), LK_TYPE)->ty : ty_int)))
      error_tok(tok, "expected the name of the class after '~'");
    d->is_dtor = true;
    d->name = c->name;
    tok = tok->next->next;
    *rest = is(tok, T_LT) && skip_angles(tok) ? skip_angles(tok)->next : tok;
    return;
  }
  if (is(tok, T_OPERATOR)) {
    d->name = operator_id(&tok, tok->next, &d->conversion);
    if (is(tok, T_LT) && skip_angles(tok))
      d->targs = parse_template_args(&tok, tok);
    *rest = tok;
    return;
  }
  if (tok->kind != TK_IDENT)
    error_tok(tok, "expected a name");
  d->name = name_of(tok);
  if (sc->kind == SC_CLASS && d->name == sc->cls->name && !d->typed)
    d->is_ctor = true;
  tok = tok->next;
  if (is(tok, T_LT) && skip_angles(tok)) {
    if (d->is_ctor)
      tok = skip_angles(tok)->next;
    else
      d->targs = parse_template_args(&tok, tok);
  }
  *rest = tok;
}

static void declarator_id(Token **rest, Token *tok, Declarator *d) {
  Scope *here = cx.scope;
  declarator_id_in(rest, tok, d);
  // After a friend of a namespace around the class, names are still looked up
  // where the friend is declared.
  if (d->qual && d->qual->kind == SC_NAMESPACE && skip_template_scopes(here)->kind == SC_CLASS)
    for (Scope *sc = here; sc; sc = sc->parent)
      if (sc == d->qual)
        cx.scope = here;
}

static bool starts_declarator_id(Token *tok) {
  return tok->kind == TK_IDENT || is(tok, T_SCOPE) || is(tok, T_OPERATOR) || is(tok, T_TILDE);
}

static Dop *declarator_ops(Token **rest, Token *tok, Declarator *d, int mode) {
  Dop *head = NULL, **tail = &head;
  tok = skip_attributes(tok);
  for (;;) {
    Dop one = {0};
    if (!ptr_operator(&tok, tok, &one))
      break;
    Dop *op = arena_alloc(sizeof(Dop));
    *op = one;
    *tail = op;
    tail = &op->next;
  }
  if (is(tok, T_ELLIPSIS) && (mode & NAMED)) {
    if (!cx.expanding && !cx.pattern)
      error_tok(tok, "expected a name");
    tok = tok->next;
  }

  Dop *inner = NULL;
  int suffix_mode = mode;
  if (is(tok, T_LPAREN) && !(mode & NEW_TYPE) &&
      !((mode & ABSTRACT) && (is(tok->next, T_RPAREN) || is(tok->next, T_ELLIPSIS) || starts_type(tok->next)) &&
        !is(skip_nested_name(tok->next), T_STAR))) {
    inner = declarator_ops(&tok, tok->next, d, mode & ~MAY_INIT);
    tok = skip_tok(tok, T_RPAREN);
    if (!d->name)
      suffix_mode &= ~MAY_INIT;
  } else if ((mode & NAMED) && starts_declarator_id(tok)) {
    if ((mode & ABSTRACT) && (is(tok, T_SCOPE) || is_qualified(tok)))
      error_tok(tok, "the name of a parameter cannot be qualified");
    declarator_id(&tok, tok, d);
    any_attributes(&tok, tok, &d->attr);
    if (d->is_ctor || d->is_dtor || d->conversion)
      suffix_mode &= ~MAY_INIT;
    suffix_mode |= DIRECT;
  } else if (!(mode & ABSTRACT)) {
    error_tok(tok, "expected a name");
  }
  *tail = suffixes(&tok, tok, d, suffix_mode);
  while (*tail)
    tail = &(*tail)->next;
  *tail = inner;
  *rest = tok;
  return head;
}

static Type *function_type(Type *ret, Dop *op) {
  Type *f = func_type(ret);
  Type **tail = &f->params;
  for (int i = 0; i < op->nparams; i++) {
    Type *p = copy_type(uncv(op->params[i].ty));
    p->next = NULL;
    p->is_pack = op->params[i].is_pack;
    *tail = p;
    tail = &p->next;
  }
  f->is_variadic = op->variadic;
  f->is_const = op->c;
  f->is_volatile = op->v;
  f->ref = op->ref;
  f->is_noexcept = op->is_noexcept;
  f->dep = op->dep;
  return f;
}

static Type *apply_ops(Type *ty, Dop *op, Declarator *d) {
  for (; op; op = op->next) {
    switch (op->kind) {
    case OP_PTR:
      if (is_ref(ty))
        error_tok(op->tok, "pointer to a reference");
      ty = cv_type(pointer_to(ty), op->c, op->v);
      break;
    case OP_LREF:
    case OP_RREF:
      if (ty->kind == TY_VOID && !uses_auto(ty))
        error_tok(op->tok, "reference to void");
      ty = ref_to(ty, op->kind == OP_LREF ? 1 : 2);
      break;
    case OP_MPTR:
      if (is_ref(ty) || ty->kind == TY_VOID)
        error_tok(op->tok, "pointer to a member of type '%s'", cxx_type_str(ty));
      ty = cv_type(member_ptr_type(ty, op->cls), op->c, op->v);
      break;
    case OP_ARRAY:
      if (is_ref(ty) || ty->kind == TY_FUNC || (ty->kind == TY_VOID && !uses_auto(ty)))
        error_tok(op->tok, "array of '%s'", cxx_type_str(ty));
      if (ty->kind == TY_ARRAY && ty->array_len < 0)
        error_tok(op->tok, "array of arrays of unknown size");
      if (op->count) {
        d->count = op->count;
        ty = array_of(ty, -1);
        break;
      }
      if (is_class(ty))
        require_complete(ty, op->tok);
      if (op->len > 0 && ty->size > 0 && op->len > INT32_MAX / ty->size)
        error_tok(op->tok, "the array is too large");
      ty = array_of(ty, op->len);
      ty->dep = op->dep;
      break;
    case OP_FUNC:
      if (ty->kind == TY_FUNC || ty->kind == TY_ARRAY)
        error_tok(op->tok, "a function cannot return '%s'", cxx_type_str(ty));
      if (op->trailing) {
        if (uncv(ty) != ty_auto)
          error_tok(op->tok, "a trailing return type needs 'auto'");
        ty = op->trailing;
      }
      if (!op->next && d) {
        d->params = op->params;
        d->nparams = op->nparams;
        d->packs = op->packs;
      }
      ty = function_type(ty, op);
      break;
    }
  }
  return ty;
}

void parse_declarator(Token **rest, Token *tok, Declarator *d, Type *base, int mode) {
  memset(d, 0, sizeof(*d));
  d->typed = base != NULL;
  Scope *saved = cx.scope;
  Dop *ops = declarator_ops(rest, tok, d, mode);
  cx.scope = saved;
  if (!base)
    base = d->conversion ? d->conversion : ty_void;
  d->ty = vector_attribute(apply_ops(base, ops, d), &d->attr);
  if (!d->tok)
    d->tok = tok;
}

Type *parse_type_id(Token **rest, Token *tok) {
  Spec s;
  parse_specifiers(&tok, tok, &s, IN_TYPE_ID);
  if (!s.ty)
    error_tok(tok, "expected a type");
  Declarator d;
  parse_declarator(rest, tok, &d, s.ty, ABSTRACT);
  return d.ty;
}

Type *parse_type_id_new(Token **rest, Token *tok, bool parens, Node **count) {
  Spec s;
  parse_specifiers(&tok, tok, &s, IN_TYPE_ID);
  if (!s.ty)
    error_tok(tok, "expected a type");
  Declarator d;
  bool full = parens && is(tok, T_LPAREN);
  parse_declarator(rest, tok, &d, s.ty, full ? ABSTRACT : ABSTRACT | NEW_TYPE);
  *count = d.count;
  return d.ty;
}

static Type *conversion_type_id(Token **rest, Token *tok) {
  Spec s;
  parse_specifiers(&tok, tok, &s, IN_TYPE_ID);
  if (!s.ty)
    error_tok(tok, "expected a type");
  Dop *head = NULL, **tail = &head;
  for (;;) {
    Dop one = {0};
    if (!ptr_operator(&tok, tok, &one))
      break;
    Dop *op = arena_alloc(sizeof(Dop));
    *op = one;
    *tail = op;
    tail = &op->next;
  }
  *rest = tok;
  return apply_ops(s.ty, head, NULL);
}

// What follows `operator`: its name, or the type of a conversion function.
Name *operator_id(Token **rest, Token *tok, Type **conv) {
  int op = 0;
  if (tok->kind == TK_STR) {
    // operator""_x, or operator"" _x
    if (tok->ty->array_len != 1)
      error_tok(tok, "expected an empty string literal after 'operator'");
    char *p = tok->loc + tok->len;
    char *q = p;
    while (q[-1] != '"')
      q--;
    int len = p - q;
    tok = tok->next;
    if (!len) {
      if (tok->kind != TK_IDENT && tok->kind != TK_KEYWORD)
        error_tok(tok, "expected a literal suffix");
      q = tok->loc;
      len = tok->len;
      tok = tok->next;
    }
    *rest = tok;
    char *s = format("operator\"\"%.*s", len, q);
    Name *n = intern_name(s, strlen(s));
    n->op = T_LITERAL;
    return n;
  }
  if (is(tok, T_NEW) || is(tok, T_DELETE)) {
    op = tok->val;
    tok = tok->next;
    if (is(tok, T_LBRACKET)) {
      op = op == T_NEW ? T_NEW_ARRAY : T_DELETE_ARRAY;
      tok = skip_tok(tok->next, T_RBRACKET);
    }
  } else if (is(tok, T_LPAREN)) {
    op = T_CALL;
    tok = skip_tok(tok->next, T_RPAREN);
  } else if (is(tok, T_LBRACKET)) {
    op = T_INDEX;
    tok = skip_tok(tok->next, T_RBRACKET);
  } else if (tok->kind == TK_PUNCT && ((tok->val >= T_TILDE && tok->val <= T_DEC) || is(tok, T_COMMA) ||
                                       is(tok, T_ARROW) || is(tok, T_ARROW_STAR))) {
    op = tok->val;
    tok = tok->next;
  } else {
    *conv = conversion_type_id(rest, tok);
    return operator_name(T_CONVERSION);
  }
  *rest = tok;
  return operator_name(op);
}

static Token *parse_param(Token *tok, Param *p) {
  Token *at = tok;
  Spec s;
  parse_specifiers(&tok, tok, &s, IN_PARAM);
  if (!s.ty)
    error_tok(tok, "expected a type");
  if (s.is_typedef || s.is_static || s.is_extern || s.is_inline || s.is_virtual)
    error_tok(at, "invalid specifier for a parameter");
  if (s.has_auto)
    error_tok(at, "a parameter declared with 'auto' is not supported yet");
  Declarator d;
  parse_declarator(&tok, tok, &d, s.ty, NAMED | ABSTRACT);
  tok = skip_attributes(tok);
  *p = (Param){0};
  p->ty = d.ty;
  if (p->ty->kind == TY_ARRAY)
    p->ty = pointer_to(p->ty->base);
  else if (p->ty->kind == TY_FUNC)
    p->ty = pointer_to(p->ty);
  else if (p->ty->kind == TY_VOID)
    error_tok(d.tok, "a parameter of type void");
  p->name = d.name;
  p->tok = d.tok;
  return tok;
}

// A parameter's name is visible to later parameters and to a trailing return
// type.
static Decl *param_decl(Param *p, Scope *sc) {
  Decl *v = new_decl(D_VAR, p->name, p->tok, sc);
  v->ty = p->ty;
  v->is_param = true;
  return v;
}

Param *parse_params(Token **rest, Token *tok, int *n, bool *variadic, FnPack **packs) {
  tok = skip_tok(tok, T_LPAREN);
  Param *params = NULL;
  int cap = 0;
  bool no_gt = cx.no_gt;
  *n = 0;
  *variadic = false;
  *packs = NULL;
  if (is(tok, T_VOID) && is(tok->next, T_RPAREN)) {
    *rest = tok->next->next;
    return NULL;
  }
  cx.no_gt = false;
  for (bool first = true; !is(tok, T_RPAREN); first = false) {
    if (!first) {
      if (is(tok, T_ELLIPSIS)) {
        *variadic = true;
        tok = tok->next;
        break;
      }
      tok = skip_tok(tok, T_COMMA);
    }
    if (is(tok, T_ELLIPSIS)) {
      *variadic = true;
      tok = tok->next;
      break;
    }
    Param p;
    Expansion x;
    if (cx.scope->has_packs && find_expansion(&x, tok)) {
      FnPack *fp = xcalloc(1, sizeof(FnPack));
      fp->first = *n;
      Token *end = x.end;
      fp->name = end->kind == TK_IDENT ? name_of(end) : NULL;
      Decl *d = xcalloc(1, sizeof(Decl));
      d->kind = D_PACK;
      d->name = fp->name;
      d->tok = end;
      d->scope = cx.scope;
      dxw(d)->elems = xcalloc(x.n + 1, sizeof(Decl *));
      Scope *sc = cx.scope;
      if (end->kind == TK_IDENT)
        end = skip_attributes(end->next);
      while (next_element(&x)) {
        end = parse_param(tok, &p);
        p.is_pack = x.is_expansion;
        Decl *v = param_decl(&p, sc);
        v->pack = d;
        dx(d)->elems[dxw(d)->nelems++] = v;
        PUSH(params, *n, cap, p);
      }
      fp->n = dx(d)->nelems;
      fp->next = *packs;
      *packs = fp;
      if (d->name) {
        bind_decl(sc, d->name, d);
        sc->has_packs = true;
      }
      tok = end;
      continue;
    }
    tok = parse_param(tok, &p);
    if (p.name && cx.scope->kind == SC_PARAMS) {
      if (!error_trap && lookup_here(cx.scope, p.name, LK_ALL))
        error_tok(p.tok, "redefinition of parameter '%s'", p.name->s);
      bind_decl(cx.scope, p.name, param_decl(&p, cx.scope));
    }
    if (is(tok, T_ASSIGN)) {
      p.def = tok->next;
      p.def_scope = cx.scope;
      p.def_seq = ++decl_seq;
      tok = element_end(tok->next, NULL);
      if (!is(tok, T_COMMA) && !is(tok, T_RPAREN))
        error_tok(tok, "expected ')'");
    }
    PUSH(params, *n, cap, p);
  }
  cx.no_gt = no_gt;
  *rest = skip_tok(tok, T_RPAREN);
  return params;
}

//
// Placeholders
//

bool uses_auto(Type *ty) {
  for (; ty; ty = ty->kind == TY_FUNC ? ty->return_ty : ty->base) {
    Type *t = ty;
    while (t->origin)
      t = t->origin;
    if (t == ty_auto || t == ty_decltype_auto)
      return true;
  }
  return false;
}

bool is_decltype_auto(Type *ty) {
  while (ty->origin)
    ty = ty->origin;
  return ty == ty_decltype_auto;
}

bool is_plain_auto(Type *ty) {
  while (ty->origin)
    ty = ty->origin;
  return ty == ty_auto;
}

// Matches the declared type p with the type a; *found is what stands for auto.
static bool match_auto(Type *p, Type *a, Type **found) {
  if (is_plain_auto(p)) {
    Type *t = a;
    if (p->is_const || p->is_volatile)     // const auto: a's own qualifiers go into p's
      t = uncv(a);
    if (*found && !same_type(*found, t))
      return false;
    *found = t;
    return true;
  }
  if (p->kind != a->kind || p->mclass != a->mclass)
    return false;
  if (p->kind == TY_FUNC) {
    Type *x = p->params, *y = a->params;
    for (; x && y; x = x->next, y = y->next)
      if (!same_type(x, y))
        return false;
    return !x && !y && match_auto(p->return_ty, a->return_ty, found);
  }
  if (p->base && a->base)
    return match_auto(p->base, a->base, found);
  return same_type(p, a);
}

static Type *substitute_auto(Type *p, Type *with) {
  if (is_plain_auto(p))
    return cv_type(with, p->is_const, p->is_volatile);
  if (!uses_auto(p))
    return p;
  Type *t;
  if (p->kind == TY_FUNC) {
    t = copy_type(p);
    t->origin = NULL;
    t->return_ty = substitute_auto(p->return_ty, with);
  } else if (p->mclass) {
    t = member_ptr_to(substitute_auto(p->base, with), p->mclass->cls);
  } else if (p->kind == TY_ARRAY) {
    t = array_of(substitute_auto(p->base, with), p->array_len);
  } else {
    Type *b = substitute_auto(p->base, with);
    t = p->ref ? ref_to(b, p->ref) : pointer_to(b);
  }
  return cv_type(t, p->is_const && p->kind != TY_FUNC, p->is_volatile && p->kind != TY_FUNC);
}

// What the last deduction put in the place of `auto`.
Type *deduced_auto;

// The variables of one declaration must agree in that.
void check_same_auto(Spec *s, Declarator *d, Type **same) {
  if (!s->has_auto || !deduced_auto)
    return;
  if (*same && !same_type(*same, deduced_auto))
    error_tok(d->tok, "'auto' is deduced as '%s' here and as '%s' before", cxx_type_str(deduced_auto), cxx_type_str(*same));
  *same = deduced_auto;
}

// The type of a variable declared as ty and initialized with e, which starts at
// tok.
Type *deduce_auto(Type *ty, Node *e, Token *tok) {
  Type *root = ty;
  while (root->origin)
    root = root->origin;
  deduced_auto = NULL;
  if (placeholder_template(nonref(ty)))
    return deduce_class(ty, &e, 1, true, tok);
  if (root == ty_decltype_auto)
    return decltype_of(e, is(tok, T_LPAREN) && (is(skip_balanced(tok), T_SEMI) || is(skip_balanced(tok), T_COMMA)));
  if (e->kind == ND_CXX_LIST) {
    if (!is_plain_auto(nonref(ty)))
      error_tok(tok, "cannot deduce '%s' from a braced list", cxx_type_str(ty));
    if (!e->cxx->n)
      error_tok(tok, "cannot deduce 'auto' from an empty list");
    Type *elem = NULL;
    for (int i = 0; i < e->cxx->n; i++) {
      if (e->cxx->elems[i]->kind == ND_CXX_LIST)
        continue;                      // says nothing of the type
      Type *t = deduce_auto(ty_auto, e->cxx->elems[i], tok);
      if (elem && !same_type(elem, t))
        error_tok(tok, "cannot deduce 'auto' from a list of '%s' and '%s'", cxx_type_str(elem), cxx_type_str(t));
      elem = t;
    }
    if (!elem)
      error_tok(tok, "cannot deduce 'auto' from a list of lists");
    return substitute_auto(ty, initializer_list_of(elem, tok));
  }
  if (e->ty == ty_void && e->kind != ND_CXX_SET)
    error_tok(tok, "'auto' deduced as void");
  Type *found = NULL;
  Type *a = e->ty;
  if (e->kind == ND_CXX_SET) {
    CxxFunc *fn = single_function(e);
    if (!fn || (fn->cls && !fn->is_static))
      error_tok(tok, "cannot deduce 'auto' from an overloaded function");
    need_type(fn, tok);
    a = fn->ty;
  }
  Type *p = ty;
  if (is_ref(p)) {
    if (p->ref == 2 && is_plain_auto(p->base) && !p->base->is_const && !p->base->is_volatile) {  // forwarding reference
      deduced_auto = a;
      return ref_to(a, cat_of(e) == CAT_LVALUE ? 1 : 2);
    }
    p = p->base;
    if (is_plain_auto(p) && !p->is_const && !p->is_volatile)
      found = a;
    else if (!match_auto(p, a, &found))
      error_tok(tok, "cannot deduce '%s' from '%s'", cxx_type_str(ty), cxx_type_str(a));
  } else {
    if (a->kind == TY_ARRAY)
      a = pointer_to(a->base);
    else if (a->kind == TY_FUNC)
      a = pointer_to(a);
    a = uncv(a);
    if (!match_auto(p, a, &found))
      error_tok(tok, "cannot deduce '%s' from '%s'", cxx_type_str(ty), cxx_type_str(a));
  }
  deduced_auto = found ? found : a;
  return substitute_auto(ty, deduced_auto);
}

//
// Functions
//

CxxFunc *new_function(Name *name, Token *tok, Scope *scope, Type *ty) {
  CxxFunc *fn = arena_alloc(sizeof(CxxFunc));
  fn->name = name ? name : intern_name("", 0);
  fn->tok = tok;
  fn->scope = scope;
  fn->cls = scope->kind == SC_CLASS ? scope->cls : NULL;
  fn->ty = ty;
  fn->body_scope = scope;
  fn->isa = (fn->cls ? fn->cls->isa : opt_isa) | ISA_KNOWN;     // implicit members are made late
  return fn;
}

// The function is defined where these features are in force, which may not be
// so where it was declared.
void defined_with(CxxFunc *fn, unsigned isa) {
  if (fn_attr(fn)->has_target)
    return;
  fn->isa = isa | ISA_KNOWN;
  if (fn->obj)
    fn->obj->isa = isa;
}

Decl *add_function(Scope *sc, CxxFunc *fn) {
  Decl *d = new_decl(D_FUNC, fn->name, fn->tok, sc);
  d->fn = fn;
  d->ty = fn->ty;
  d->is_extern_c = fn->is_extern_c;
  if (!fn->decl)
    fn->decl = d;
  if (fn->cls && sc == fn->scope) {
    PUSH(fn->cls->funcs, fn->cls->nfuncs, fn->cls->cap_funcs, fn);
    d->is_static_member = fn->is_static;
  }
  if (fn->is_ctor && sc == fn->scope) {
    Decl **p = &fn->cls->ctors;
    while (*p)
      p = &(*p)->next;
    *p = d;
  } else if (fn->is_dtor) {
    fn->cls->dtor = d;
  } else {
    bind_decl(sc, fn->name, d);
  }
  return d;
}

bool is_internal_scope(Scope *sc) {
  for (; sc; sc = sc->parent)
    if ((sc->kind == SC_NAMESPACE && !sc->name && sc->parent) || (sc->kind == SC_CLASS && sc->cls->is_internal))
      return true;
  return false;
}

// Applies what the attributes of a declaration say about its symbol.
static void fn_symbol_attributes(Obj *o, CxxFunc *fn);

void symbol_attributes(Obj *o, Attr *a) {
  o->is_weak |= a->is_weak;
  o->is_weak_attr |= a->is_weak;
  o->is_used_attr |= a->is_used;
  o->is_noinline |= a->is_noinline;
  o->fenv_access |= a->no_optimization;
  o->is_always_inline |= a->is_always_inline;
  if (a->isa) {
    o->isa = a->isa & ~ISA_KNOWN;
    o->has_target = a->has_target;
  }
  o->is_noreturn |= a->is_noreturn;
  o->constructor_prio = MAX(o->constructor_prio, a->ctor_prio);
  o->destructor_prio = MAX(o->destructor_prio, a->dtor_prio);
  if (a->visibility)
    o->is_hidden = a->visibility == 2;
  if (a->visibility == 3)
    o->is_protected = true;
  if (a->section)
    o->section = a->section;
  if (a->is_dllexport)
    o->is_dllexport = true;
  if (a->alias) {
    o->alias_target = a->alias;
    o->is_ifunc = a->is_ifunc;
    o->is_definition = true;
  }
}

void set_linkage(Obj *o, Decl *d, bool internal, bool is_weak_def) {
  if (internal) {
    o->is_static = true;
  } else if (is_weak_def) {
    o->is_weak = true;
  }
  if (!internal && (d->visibility == 2 || (!d->visibility && opt_visibility_hidden)))
    o->is_hidden = true;
}

// The object of a function: its symbol and lowered type. Constructors and
// destructors get that of the base object variant.
static bool names_incomplete(Type *fty) {
  bool found = is_class(fty->return_ty) && !fty->return_ty->cls->is_complete;
  for (Type *p = fty->params; p; p = p->next)
    found |= is_class(p) && !p->cls->is_complete;
  return found;
}

// How a class is passed is known when it is complete, which can be after the
// function was first named. Nodes share the type, so it changes in place.
void lower_again(CxxFunc *fn) {
  if (!fn->is_lowered_early)
    return;
  *fn->obj->ty = *lowered_type(fn, fn->ty, fn->cls, fn->is_ctor || fn->is_dtor);
  fn->is_lowered_early = names_incomplete(fn->ty);
}

Obj *func_obj(CxxFunc *fn) {
  if (fn->obj) {
    lower_again(fn);
    return fn->obj;
  }
  char *name = fn->is_extern_c ? fn->name->s
               : mangle_function(fn, fn->is_ctor ? "C2" : fn->is_dtor ? "D2" : NULL);
  Type *ty = lowered_type(fn, fn->ty, fn->cls, fn->is_ctor || fn->is_dtor);
  Obj *o = find_global_obj(name);
  if (o && o->is_placeholder)
    o->ty = ty;
  if (!o) {
    o = new_obj(name, ty, fn->tok);
    add_global(o);
  }
  o->is_placeholder = false;
  o->is_function = true;
  if (fn_attr(fn)->asm_name)
    o->asm_name = fn_attr(fn)->asm_name;
  fn->obj = o;
  fn->is_lowered_early = names_incomplete(fn->ty) && o->ty == ty;
  o->fn = fn;
  bool is_extern = fn->is_extern_inst;
  set_linkage(o, fn->decl, fn->is_internal, (fn->is_inline || fn->in_template) && !is_extern);
  o->is_inline |= fn->is_inline && !is_extern;
  if (opt_visibility_inlines_hidden && o->is_inline && !fn->is_internal && !fn->decl->visibility)
    o->is_hidden = true;
  fn_symbol_attributes(o, fn);
  return o;
}

// Another symbol of a constructor or destructor: C1, D1 or D0.
Obj *variant_obj(CxxFunc *fn, char *variant) {
  Obj *base = func_obj(fn);
  char *name = mangle_function(fn, variant);
  Obj *o = find_global_obj(name);
  if (!o) {
    o = new_obj(name, lowered_type(fn, fn->ty, fn->cls, false), fn->tok);
    add_global(o);
  }
  o->fn = fn;
  o->is_function = true;
  o->is_static = base->is_static;
  o->is_weak = base->is_weak;
  o->is_inline = base->is_inline;
  o->is_hidden = base->is_hidden;
  return o;
}

void later(CxxFunc *fn) {
  if (fn->is_used)
    return;
  fn->is_used = true;
  if ((fn->is_defined || fn->in_template) && !fn->is_done && !fn->is_extern_inst)
    PUSH(work, nwork, cap_work, fn);
}

void use_function(CxxFunc *fn) {
  if (fn->is_deleted || cx.uneval || cx.const_ctx)
    return;
  later(fn);
}

CxxFunc *declare_builtin_function(Name *name, Type *ret, Type **params, int n) {
  Type *ty = func_type(ret);
  Type **tail = &ty->params;
  CxxFunc *fn = new_function(name, NULL, global_ns, ty);
  fn->params = xcalloc(n, sizeof(Param));
  fn->nparams = n;
  for (int i = 0; i < n; i++) {
    fn->params[i].ty = params[i];
    *tail = copy_type(params[i]);
    tail = &(*tail)->next;
  }
  static Token none;
  none.loc = name->s;
  none.len = name->len;
  none.filename = "<builtin>";
  static File file = {.name = "<builtin>", .contents = "\n", .display_name = "<builtin>"};
  none.file = &file;
  fn->tok = &none;
  add_function(global_ns, fn);
  return fn;
}

// A function of the runtime library.
Obj *runtime_fn(char *name, Type *ret, int nparams, ...) {
  Obj *o = find_global_obj(name);
  if (!o) {
    Type *ty = func_type(ret);
    Type **tail = &ty->params;
    va_list ap;
    va_start(ap, nparams);
    for (int i = 0; i < nparams; i++) {
      *tail = copy_type(va_arg(ap, Type *));
      tail = &(*tail)->next;
    }
    va_end(ap);
    o = new_obj(name, ty, NULL);
    o->is_function = true;
    o->is_extern = true;
    o->is_placeholder = true;
    static char *noret[] = {"__cxa_throw", "__cxa_rethrow", "__cxa_throw_bad_array_new_length", "__cxa_bad_cast",
                            "__cxa_bad_typeid"};
    for (int i = 0; i < 5; i++)
      o->is_noreturn |= !strcmp(name, noret[i]);
    add_global(o);
  }
  return o;
}

// Makes the specialization fn, or member of one, that of an explicit
// specialization's declaration.
static void explicit_function(CxxFunc *fn, Spec *s, Declarator *d) {
  if (!fn->in_template)
    return;                      // declared again
  fn->in_template = fn->is_defined = fn->is_deleted = fn->is_defaulted = false;
  fn->is_user_provided = true;
  fn->body = NULL;
  fn->is_inline = fn->is_inline_decl = s->is_inline || s->is_constexpr;
  fn->is_constexpr = s->is_constexpr;
  fn->is_consteval = s->is_consteval;
  fn->is_auto = uses_auto(d->ty->return_ty);
  Param *old = fn->params;
  fn->ty = d->ty;
  fn->params = d->params;
  for (int i = 0; i < d->nparams && i < fn->nparams; i++) {
    fn->params[i].def = old[i].def;
    fn->params[i].def_scope = old[i].def_scope;
    fn->params[i].def_seq = old[i].def_seq;
  }
  fn->packs = d->packs;
  fn->tok = d->tok;
  fn->noexcept_tok = d->noexcept_tok;
  fn->noexcept_scope = d->noexcept_scope;
  add_fn_attr(fn, &s->attr);
  add_fn_attr(fn, &d->attr);
  if (fn->obj) {
    fn->obj->is_weak = fn->is_inline;
    fn->obj->is_inline = fn->is_inline;
  }
}

// Whether the token is from a header of the C++ library.
static bool in_cxx_library(Token *tok) {
  static File *last;
  static bool result;
  while (tok->origin)
    tok = tok->origin;
  if (tok->file != last) {
    size_t n = strlen(andoc_resource_dir);
    char *dir = format("%s%sinclude/c++", andoc_resource_dir, n && is_path_sep(andoc_resource_dir[n - 1]) ? "" : "/");
    last = tok->file;
    result = last->name && startswith(last->name, dir) && is_path_sep(last->name[strlen(dir)]);
  }
  return result;
}

// The C++ library's headers work in a program's extern "C" too.
static bool has_c_linkage(Token *tok) {
  return cx.linkage_c && !(cx.linkage_outer && in_cxx_library(tok));
}

// Up to where the code being read can see the namespaces around it.
static int visible_seq(void) {
  return cx.inst ? cx.seq_limit : decl_seq;
}

// Whether a special member function does not count as one of the class, because
// its constraints do not hold or because another destructor's do.
static bool is_ineligible(CxxFunc *fn) {
  CxxClass *c = fn->cls;
  if (!fn->requires_tok)
    return fn->is_dtor && c->dtor && c->dtor->fn->requires_tok;
  Type *p = fn->nparams ? nonref(fn->params[0].ty) : NULL;
  bool special = fn->is_dtor || (fn->is_ctor && !p) ||
                 ((fn->is_ctor || fn->name->op == T_ASSIGN) && p && is_class(p) && p->cls == c);
  return special && !function_satisfied(fn);
}

// Gives the declaration at `d` its place: a new function, or an earlier
// declaration of the same one.
CxxFunc *declare_function(Spec *s, Declarator *d) {
  Scope *sc = d->qual ? d->qual : skip_template_scopes(cx.scope);
  Scope *bind = sc;
  if (s->is_friend && !d->qual)
    sc = bind = enclosing_ns(cx.scope);
  if (sc->kind == SC_BLOCK || sc->kind == SC_PARAMS) {
    sc = enclosing_ns(sc);
  }
  CxxClass *c = sc->kind == SC_CLASS ? sc->cls : NULL;
  // Clang gives an overloadable function a C++ name even in extern "C". Those
  // with enable_if are overloads of the one without. Bionic uses both.
  bool c_linkage = has_c_linkage(d->tok) && !c && !s->attr.is_overloadable && !d->attr.is_overloadable;
  int enable_if = s->attr.enable_if + d->attr.enable_if;
  bool is_main = sc == global_ns && !strcmp(d->name->s, "main") && !c;

  if (d->is_ctor || d->is_dtor) {
    if (s->ty)
      error_tok(d->tok, "a constructor or destructor has no return type");
    if (d->is_dtor && d->nparams)
      error_tok(d->tok, "a destructor has no parameters");
    if (d->ty->is_const || d->ty->is_volatile || d->ty->ref)
      error_tok(d->tok, "a constructor or destructor cannot have cv- or ref-qualifiers");
  } else if (!s->ty && !d->conversion && !is_main) {
    error_tok(d->tok, "a declaration needs a type");
  }
  if (is_main && !same_type(d->ty->return_ty, ty_int))
    error_tok(d->tok, "main must return int");

  Decl *set = d->is_ctor ? c->ctors : d->is_dtor ? c->dtor : declared_here(sc, d->name);
  if (set && set->kind != D_FUNC) {
    if (set->is_tag)
      set = NULL;
    else
      error_tok(d->tok, "redeclaration of '%s' as a different kind of entity", d->name->s);
  }
  CxxFunc *fn = NULL;
  CxxClass *here = cx.scope->kind == SC_CLASS ? cx.scope->cls : NULL;
  bool hidden = s->is_friend && d->defines && here && here->in_template;   // each specialization has its own
  if (d->targs) {
    fn = specialized_function(set ? set : lookup_in(sc, d->name, LK_ALL), d->ty, d->targs, d->tok);
    if (!fn)
      error_tok(d->tok, "no function template '%s' matches this declaration", d->name->s);
    set = NULL;
  }
  for (Decl *e = set; e && !fn && !hidden; e = e->next) {
    CxxFunc *f = e->fn;
    if (e->target || f->is_pattern || f->inherited_from || fn_attr(f)->enable_if != enable_if ||
        !spells_same_clause(f->requires_tok, d->requires_tok))
      continue;
    if (c_linkage && f->is_extern_c && !c) {
      if (!same_params(f->ty, d->ty))
        error_tok(d->tok, "conflicting declaration of '%s' with C linkage", d->name->s);
      fn = f;
    } else if (same_params(f->ty, d->ty) && f->ty->is_const == d->ty->is_const &&
               f->ty->is_volatile == d->ty->is_volatile && f->ty->ref == d->ty->ref &&
               (!d->conversion || same_type(f->ty->return_ty, d->ty->return_ty))) {
      fn = f;
    } else if (is_main) {
      error_tok(d->tok, "main cannot be overloaded");
    }
  }
  if (!fn && set && (cx.explicit_spec || (s->is_friend && d->qual)))
    fn = specialized_function(set, d->ty, NULL, d->tok);
  if (fn && cx.explicit_spec && !s->is_friend) {
    explicit_function(fn, s, d);
    return fn;
  }
  if (fn && (fn->tmpl || hidden))
    return fn;
  if (fn) {
    if (!same_type(fn->ty->return_ty, d->ty->return_ty) && !fn->is_auto && !uses_auto(d->ty->return_ty)) {
      if (fn->decl->is_builtin)
        fn->ty = d->ty;
      else
        error_tok(d->tok, "'%s' is redeclared with the return type '%s'", func_str(fn), cxx_type_str(d->ty->return_ty));
    }
    if (c && !d->qual && !s->is_friend)
      error_tok(d->tok, "'%s' cannot be overloaded with an equal declaration", func_str(fn));
  } else {
    if (d->qual && !(s->is_friend && !c))
      error_tok(d->tok, "no member function or function '%s' matches this declaration", d->name->s);
    fn = new_function(d->name, d->tok, sc, d->ty);
    fn->is_user_provided = true;
    fn->params = d->params;
    fn->nparams = d->nparams;
    fn->packs = d->packs;
    fn->in_template = hidden || (c && c->in_template);
    fn->noexcept_tok = d->noexcept_tok;
    fn->noexcept_scope = d->noexcept_scope;
    fn->requires_tok = d->requires_tok;
    fn->requires_scope = d->requires_scope;
    fn->requires_seq = visible_seq();
    fn->used_at = d->tok;
    if (!d->nparams && d->ty->params) {          // its type has a name
      int cap = 0;
      for (Type *t = d->ty->params; t; t = t->next) {
        Param p = {.ty = t};
        PUSH(fn->params, fn->nparams, cap, p);
      }
    }
    fn->is_ctor = d->is_ctor;
    fn->is_dtor = d->is_dtor;
    fn->is_conversion = d->conversion != NULL;
    fn->is_extern_c = c_linkage || is_main;
    fn->is_static = c && (s->is_static || d->name->op == T_NEW || d->name->op == T_DELETE ||
                          d->name->op == T_NEW_ARRAY || d->name->op == T_DELETE_ARRAY);
    fn->is_internal = is_internal_scope(sc) || (!c && s->is_static);
    if (c_linkage && !s->is_static)
      fn->is_internal = false;
    fn->is_auto = uses_auto(d->ty->return_ty);
    fn->is_local = c && c->fn;
    if (c_linkage) {
      // The same C function may be declared in several namespaces.
      CxxFunc *same = hashmap_get(&c_functions, d->name->s);
      if (same && same_params(same->ty, d->ty)) {
        fn = same;
      } else {
        hashmap_put(&c_functions, d->name->s, fn);
      }
    }
    if (d->name->op && !c && !d->conversion && d->name->op != T_LITERAL) {
      bool ok = d->name->op == T_NEW || d->name->op == T_DELETE || d->name->op == T_NEW_ARRAY || d->name->op == T_DELETE_ARRAY;
      for (int i = 0; i < d->nparams && !ok; i++) {
        Type *t = nonref(d->params[i].ty);
        ok = is_class(t) || t->kind == TY_ENUM;
      }
      if (!ok)
        error_tok(d->tok, "an operator function needs a parameter of class or enumeration type");
      if (d->name->op == T_ASSIGN || d->name->op == T_CALL || d->name->op == T_INDEX || d->name->op == T_ARROW)
        error_tok(d->tok, "'%s' must be a member function", d->name->s);
    }
    Decl *dl;
    if (c && is_ineligible(fn)) {
      fn->decl = dl = new_decl(D_FUNC, fn->name, fn->tok, sc);
      dl->fn = fn;
      dl->ty = fn->ty;
    } else if (hidden) {
      fn->decl = dl = new_decl(D_FUNC, fn->name, fn->tok, sc);
      dl->fn = fn;
      dl->ty = fn->ty;
      dl->next = here->hidden;
      here->hidden = dl;
    } else {
      dl = add_function(bind == cx.scope && bind->kind != SC_CLASS && bind->kind != SC_NAMESPACE ? cx.scope : sc, fn);
    }
    if (s->is_friend && !d->qual)
      dl->is_hidden = true;
    if (cx.scope->kind == SC_CLASS && !s->is_friend)
      dl->access = cx.access;
    if (!c && bind->kind != sc->kind) {
      dl->scope = sc;
      dl->in_block = true;
    }
  }
  if (cx.scope->kind == SC_BLOCK && !c && !s->is_friend && !lookup_here(cx.scope, d->name, LK_ALL)) {
    Decl *dl = add_function(cx.scope, fn);   // the namespace's may come after the place looked from
    dl->scope = sc;
    dl->in_block = true;
  }
  if (!s->is_friend && !d->is_ctor && !d->is_dtor)
    for (Decl *e = d->is_ctor || d->is_dtor ? NULL : declared_here(sc, d->name); e; e = e->next)
      if (e->fn == fn)
        e->is_hidden = false;

  fn->is_inline_decl |= s->is_inline || s->is_constexpr;
  fn->is_inline |= s->is_inline || s->is_constexpr || fn->in_template;
  if (fn->is_inline && fn->obj && !fn->is_internal && !fn->is_extern_inst) {   // used before it was known to be
    fn->obj->is_inline = fn->obj->is_weak = true;
    if (opt_visibility_inlines_hidden && !fn->decl->visibility)
      fn->obj->is_hidden = true;
  }
  fn->is_constexpr |= s->is_constexpr;
  fn->is_consteval |= s->is_consteval;
  fn->is_explicit |= s->is_explicit;
  fn->is_virtual |= s->is_virtual;
  if (fn->is_virtual && fn->is_static)
    error_tok(d->tok, "a static member function cannot be virtual");
  fn->has_noexcept_spec |= d->has_noexcept;
  if (d->has_noexcept)
    fn->ty->is_noexcept |= d->ty->is_noexcept;
  if (s->attr.deprecated)
    SET_X(dx, fn->decl, deprecated, s->attr.deprecated);
  else if (d->attr.deprecated)
    SET_X(dx, fn->decl, deprecated, d->attr.deprecated);

  // Default arguments accumulate over the declarations of one scope.
  if (d->params != fn->params)
    for (int i = 0; i < d->nparams; i++) {
      if (d->params[i].def) {
        if (fn->params[i].def && !s->is_friend)
          error_tok(d->params[i].tok, "redefinition of a default argument");
        fn->params[i].def = d->params[i].def;
        fn->params[i].def_scope = d->params[i].def_scope;
        fn->params[i].def_seq = d->params[i].def_seq;
      }
    }
  for (int i = 1; i < fn->nparams; i++)
    if (fn->params[i - 1].def && !fn->params[i].def)
      error_tok(fn->params[i].tok, "a default argument is missing for parameter %d", i + 1);
  add_fn_attr(fn, &s->attr);
  add_fn_attr(fn, &d->attr);
  fn->abi_tags = fn_attr(fn)->abi_tags;
  if (fn->obj)
    fn_symbol_attributes(fn->obj, fn);
  return fn;
}

// From the '<' of a member initializer's template arguments to after the '>'.
// Only brackets count: the names may not be declared yet.
static Token *skip_init_args(Token *lt) {
  int depth = 0;
  for (Token *t = lt; t->kind != TK_EOF && !is(t, T_SEMI) && !is(t, T_RPAREN) && !is(t, T_RBRACE);) {
    bool open = is(t, T_LPAREN) || is(t, T_LBRACKET) || is(t, T_LBRACE);
    depth += is(t, T_LT) - is(t, T_GT) - 2 * is(t, T_SHR);
    t = open ? skip_balanced(t) : t->next;
    if (depth <= 0)
      return t;
  }
  return lt->next;
}

// From the ':' or '{' of a function's body to after its '}'.
Token *skip_body(Token *tok) {
  bool has_handlers = is(tok, T_TRY);
  if (has_handlers)
    tok = tok->next;
  if (is(tok, T_COLON)) {
    tok = tok->next;
    for (;;) {
      while (!is(tok, T_LPAREN) && !is(tok, T_LBRACE)) {
        if (tok->kind == TK_EOF || is(tok, T_SEMI))
          error_tok(tok, "expected a member initializer");
        tok = is(tok, T_LT) ? skip_init_args(tok) : is(tok, T_DECLTYPE) ? skip_balanced(tok->next) : tok->next;
      }
      tok = skip_balanced(tok);
      if (is(tok, T_ELLIPSIS))
        tok = tok->next;
      if (!is(tok, T_COMMA))
        break;
      tok = tok->next;
    }
  }
  if (!is(tok, T_LBRACE))
    error_tok(tok, "expected '{'");
  tok = skip_balanced(tok);
  if (has_handlers && !is(tok, T_CATCH))
    error_tok(tok, "expected 'catch'");
  while (has_handlers && is(tok, T_CATCH)) {
    skip_tok(tok->next, T_LPAREN);
    tok = skip_balanced(tok->next);
    skip_tok(tok, T_LBRACE);
    tok = skip_balanced(tok);
  }
  return tok;
}

static void function_ready(CxxFunc *fn);

static void function_ready(CxxFunc *fn);

// The definition of fn, whose body starts at tok: "= default", "= delete" or
// a body that is parsed later.
static void function_body(Token **rest, Token *tok, CxxFunc *fn, Declarator *d) {
  if (fn->is_defined || fn->is_deleted)
    error_tok(d->tok, "redefinition of '%s'", func_str(fn));
  fn->packs = d->packs;
  // The definition's parameter names are those the body uses.
  for (int i = 0; i < fn->nparams && fn->params != d->params; i++) {
    fn->params[i].name = d->params[i].name;
    fn->params[i].tok = d->params[i].tok;
    fn->params[i].ty = d->params[i].ty;
  }
  if (is(tok, T_ASSIGN) && is(tok->next, T_DELETE)) {
    fn->is_deleted = true;
    fn->is_user_provided = false;
    *rest = skip_tok(tok->next->next, T_SEMI);
    return;
  }
  if (is(tok, T_ASSIGN) && is(tok->next, T_DEFAULT)) {
    if (!is_defaultable(fn))
      error_tok(tok, "'%s' cannot be defaulted", func_str(fn));
    fn->is_defaulted = true;
    fn->is_defined = true;
    defined_with(fn, opt_isa);
    fn->is_constexpr |= compared_class(fn) != NULL;
    if (cx.scope->kind == SC_CLASS) {
      fn->is_inline = true;
      fn->is_user_provided = false;
      fn->is_inline_decl = true;
    }
    fn->seq = visible_seq();
    *rest = skip_tok(tok->next->next, T_SEMI);
    if (cx.scope->kind != SC_CLASS && fn->cls && !fn->is_inline)
      function_ready(fn);              // other files count on it
    return;
  }
  fn->tok = d->tok;
  fn->body = tok;
  fn->body_scope = d->scope;           // a friend defined in a class sees that
  if (cx.scope->kind == SC_CLASS)
    fn->is_inline = fn->is_inline_decl = true;
  fn->is_defined = true;
  defined_with(fn, opt_isa);
  fn->seq = visible_seq();
  *rest = skip_body(tok);
  if (cx.scope->kind == SC_CLASS) {
    PUSH(cx.bodies->fns, cx.bodies->n, cx.bodies->cap, fn);
    return;
  }
  function_ready(fn);
}

// A function whose definition has been read. An inline one is parsed when
// somebody uses it, or at the end of the file to find its errors.
static void function_ready(CxxFunc *fn) {
  if (fn->in_template) {       // when it is used it is on the work list already
    fn->used_at = fn->used_at ? fn->used_at : fn->tok;
    return;
  }
  if (!fn->is_inline || fn_attr(fn)->is_used) {
    if (fn->obj)
      fn->obj->is_inline = false;
    fn->is_used = true;
    ensure_body(fn);
    return;
  }
  if (fn->is_used)
    PUSH(work, nwork, cap_work, fn);
  else if (!in_system_header(fn->tok))
    PUSH(inline_fns, ninline, cap_inline, fn);
}

// Parses the body of fn if that has not been done.
void ensure_body(CxxFunc *fn) {
  if (fn->is_done || fn->is_parsing || fn->is_deleted)
    return;
  if (!fn->is_defined && fn->in_template)
    complete_function(fn);
  if (!fn->is_defined)
    return;
  fn->is_parsing = true;
  parse_body(fn);
  fn->is_parsing = false;
  fn->is_done = true;
}

// A use of fn whose type must be known: deduces an `auto` return type.
void need_type(CxxFunc *fn, Token *tok) {
  if (!fn->is_auto)
    return;
  if (!fn->is_parsing)
    ensure_body(fn);
  if (fn->is_auto && !cx.pattern)
    error_tok(tok, "use of '%s' before its return type is deduced", fn->name->s);
}

// The tags of an entity after another declaration of it.
static char **add_abi_tags(char **tags, Attr *a) {
  int n = 0, k = 0;
  while (tags && tags[n])
    n++;
  while (a->abi_tags && a->abi_tags[k])
    k++;
  if (!k)
    return tags;
  abi_tags_used = true;
  char **all = xcalloc(n + k + 1, sizeof(char *));
  if (n)
    memcpy(all, tags, n * sizeof(char *));
  memcpy(all + n, a->abi_tags, k * sizeof(char *));
  return all;
}

void merge_attributes(Attr *to, Attr *a) {
  to->is_weak |= a->is_weak;
  to->is_used |= a->is_used;
  to->is_noinline |= a->is_noinline;
  to->no_optimization |= a->no_optimization;
  to->is_always_inline |= a->is_always_inline;
  if (a->isa && (a->has_target || !to->has_target)) {
    to->isa = a->isa;
    to->has_target = a->has_target;
  }
  to->is_noreturn |= a->is_noreturn;
  to->is_dllexport |= a->is_dllexport;
  to->enable_if = MAX(to->enable_if, a->enable_if);
  to->enable_if_fails |= a->enable_if_fails;
  to->visibility = a->visibility ? a->visibility : to->visibility;
  to->ctor_prio = MAX(to->ctor_prio, a->ctor_prio);
  to->dtor_prio = MAX(to->dtor_prio, a->dtor_prio);
  to->section = a->section ? a->section : to->section;
  to->alias = a->alias ? a->alias : to->alias;
  to->is_ifunc |= a->is_ifunc;
  to->asm_name = a->asm_name ? a->asm_name : to->asm_name;
  to->nodiscard = a->nodiscard ? a->nodiscard : to->nodiscard;
  to->align = MAX(to->align, a->align);
  to->init_priority = a->init_priority ? a->init_priority : to->init_priority;
  to->abi_tags = add_abi_tags(to->abi_tags, a);
}

const Attr no_attr;

void set_fn_attr(CxxFunc *fn, const Attr *a) {
  Attr own;
  memcpy(&own, a, sizeof(own));
  fn->isa = own.isa;
  own.isa = 0;
  if (!memcmp(&own, fn_attr(fn), sizeof(own)))
    return;
  if (!fn->attrs)
    fn->attrs = arena_alloc(sizeof(Attr));
  memcpy(fn->attrs, &own, sizeof(own));
}

void add_fn_attr(CxxFunc *fn, Attr *a) {
  Attr all;
  memcpy(&all, fn_attr(fn), sizeof(all));
  all.isa = fn->isa;
  merge_attributes(&all, a);
  set_fn_attr(fn, &all);
}

static void fn_symbol_attributes(Obj *o, CxxFunc *fn) {
  Attr all = *fn_attr(fn);
  all.isa = fn->isa;
  symbol_attributes(o, &all);
}

// asm("name") and attributes after a declarator.
Token *declarator_end(Token *tok, Declarator *d) {
  for (;;) {
    if (is(tok, T_ASM)) {
      tok = skip_tok(tok->next, T_LPAREN);
      if (tok->kind != TK_STR)
        error_tok(tok, "expected a string literal");
      d->attr.asm_name = concat_strings(&tok, tok)->str;
      tok = skip_tok(tok, T_RPAREN);
    } else if (is(tok, T_ATTRIBUTE) || is_attr_list(tok)) {
      any_attributes(&tok, tok, &d->attr);
      if (d->ty)
        d->ty = vector_attribute(d->ty, &d->attr);
    } else {
      return tok;
    }
  }
}

//
// Variables with static storage
//

// The function that initializes the file's variables of a priority at start-up.
static InitFn *init_function(int prio) {
  InitFn *f = init_fns;
  while (f && f->prio != prio)
    f = f->next;
  if (!f) {
    f = xcalloc(1, sizeof(InitFn));
    f->fn = new_obj(".cxx_init", func_type(ty_void), NULL);
    f->fn->is_function = true;
    f->fn->is_static = true;
    f->fn->body = new_node(ND_BLOCK, NULL);
    f->tail = &f->fn->body->body;
    f->prio = prio;
    f->next = init_fns;
    init_fns = f;
  }
  return f;
}

static void run_at_start(Node *stmts, int prio) {
  InitFn *f = init_function(prio);
  if (!f->fn->is_definition) {
    f->fn->is_definition = true;
    f->fn->constructor_prio = prio;
    f->fn->name = prio == 65535 ? "_GLOBAL__sub_I_init" : format("_GLOBAL__sub_I.%05d_init", prio);
  }
  *f->tail = stmts;
  while (*f->tail)
    f->tail = &(*f->tail)->next;
}

// The object of a variable with linkage or static storage.
Obj *var_obj(Decl *v) {
  while (v->target)
    v = v->target;
  if (v->var)
    return v->var;
  char *name = v->is_extern_c ? v->name->s : mangle_variable(v);
  Obj *o = find_global_obj(name);
  if (!o) {
    o = new_obj(name, v->ty, v->tok);
    add_global(o);
  }
  v->var = o;
  o->cxx_decl = v;
  o->is_tls |= v->is_tls;
  set_linkage(o, v, v->is_internal, false);
  if (dx(v)->attr) {
    if (dx(v)->attr->asm_name)
      o->asm_name = dx(v)->attr->asm_name;
    symbol_attributes(o, dx(v)->attr);
    o->align = MAX(o->align, dx(v)->attr->align);
  }
  return o;
}

static bool is_const_object(Type *ty) {
  ty = elem_type(ty);
  return ty->is_const && !ty->is_volatile;
}

// Makes obj, whose initializer starts at tok, a definition with the bytes of
// its value or with code that initializes it. With `constant`, it must be a
// constant expression. In a function the code is left in *code.
static Node *static_init(Decl *v, Token **rest, Token *tok, bool constant, Node **undo) {
  Obj *o = v->var;
  Obj *saved_owner = cur_ref_owner;
  cur_ref_owner = o;
  Temp *temps = cx.temps;
  cx.temps = NULL;
  Type *ty = v->ty;
  Node *dst = var_node(o, v->tok);
  dst->ty = ty;
  v->is_tentative_auto = uses_auto(ty);
  bool is_list;
  Token *start = tok;
  LambdaContext *context = cx.context;
  if (!v->scope->fn)
    cx.context = lambda_context(v, NULL, 0);
  Node *init = parse_initializer(&tok, tok, dst, &ty, &is_list);
  cx.context = context;
  *rest = tok;
  v->is_tentative_auto = false;
  v->ty = ty;
  o->ty = ty;
  o->align = MAX(o->align, ty->align);
  Node *pre = NULL;
  extend_temps(true, v, &pre);
  init = comma(pre, init);
  if (init && has_destroyed_temps())
    init = finish_expr(init);
  bool is_const = const_object(o, ty, init);
  char *reason = is_const ? "" : const_failure(is(start, T_SEMI) || is(start, T_COMMA) ? v->tok : start);
  if (!is_const && constant)
    error_tok(is(start, T_SEMI) || is(start, T_COMMA) ? v->tok : start,
              "the initializer of '%s' is not a constant expression%s", v->name->s, reason);
  if (is_const && !is_const_object(ty) && !is_ref(ty)) {
    o->cval = NULL;
    o->is_constant = false;
  }
  Node *code = NULL;
  if (!is_const && init) {
    code = finish_expr(init);
    o->init_data = NULL;
    o->rel = NULL;
  }
  cx.temps = temps;
  cur_ref_owner = saved_owner;
  *undo = NULL;
  if (needs_destroy(ty) && !o->is_no_destroy && !(v->is_constexpr && is_const))
    *undo = register_destructor(o, ty, v->tok);
  return code;
}

static void define_static(Decl *v, Token **rest, Token *tok, bool constant) {
  Obj *saved_fn = cur_fn, *saved_owner = cur_ref_owner;
  int prio = dx(v)->init_priority ? dx(v)->init_priority : 65535;
  cur_fn = cur_ref_owner = v->is_tls ? tls_init_function() : init_function(prio)->fn;
  Obj *o = var_obj(v);
  Node *undo;
  Node *code = static_init(v, rest, tok, constant, &undo);
  v->is_init = true;
  if (code || undo) {
    add_ref(o);
    if (v->is_gnu_tls)
      error_tok(v->tok, "the initialization or destruction of the __thread variable '%s' needs code", v->name->s);
    Node *b = new_block(NULL, v->tok);
    Node **tail = &b->body;
    if (code)
      push_stmt(&tail, expr_stmt(code, v->tok));
    if (undo)
      push_stmt(&tail, expr_stmt(undo, v->tok));
    if (v->is_inline && !v->is_internal) {
      // Another file may have the same variable: whoever comes first does it.
      Obj *g = new_obj(mangle_guard(v), ty_llong, v->tok);
      g->is_definition = true;
      g->is_weak = true;
      g->is_tls = v->is_tls;
      add_global(g);
      Node *flag = cast(var_node(g, v->tok), ty_char);
      Node *set = assign_node(deref(cast(addr_of(var_node(g, v->tok)), pointer_to(ty_char)), v->tok),
                              num(1, ty_char, v->tok));
      Node *then = expr_stmt(set, v->tok);
      then->next = b;
      b = new_if(arith(T_EQ, flag, num(0, ty_char, v->tok), v->tok), new_block(then, v->tok), NULL, v->tok);
    }
    if (v->is_tls)
      run_at_thread_start(v, b);
    else
      run_at_start(b, prio);
    cx.temps = NULL;
  }
  cur_fn = saved_fn;
  cur_ref_owner = saved_owner;
  // Constants and inline variables are emitted when something uses them.
  if ((v->is_inline || v->is_internal) && !code && !undo && !v->attr_used)
    o->emit_on_use = !o->is_definition;
  else
    o->is_definition = true;
}

// Code that has the object destroyed at exit.
Node *register_destructor(Obj *o, Type *ty, Token *tok) {
  Type *vp = pointer_to(ty_void);
  Type *fp = pointer_to(func_type(ty_void));
  Obj *handle = find_global_obj("__dso_handle");
  if (!handle) {
    handle = new_obj("__dso_handle", ty_char, tok);
    handle->is_hidden = true;
    handle->is_extern = true;
    add_global(handle);
  }
  Node *args[3];
  if (ty->kind != TY_ARRAY) {
    CxxFunc *d = find_dtor(ty->cls);
    check_access(d->decl, NULL, tok);
    use_function(d);
    args[0] = cast(fn_ref(dtor_obj(d, 1), tok), fp);
    args[1] = cast(addr_of(var_node(o, tok)), vp);
  } else {
    // A function that destroys the elements.
    Obj *fn = new_obj(format("__tcf_%d", unique_counter++), func_type(ty_void), tok);
    fn->ty->params = copy_type(vp);
    fn->is_function = fn->is_static = fn->is_definition = true;
    SavedState s;
    save_state(&s);
    cx.temps = NULL;
    cx.cleanups = NULL;
    cx.cond = 0;
    cur_fn = cur_ref_owner = fn;
    fn->params = new_lvar("", vp, tok);
    fn->body = new_block(expr_stmt(destroy(var_node(o, tok), ty, tok), tok), tok);
    restore_state(&s);
    add_global(fn);
    args[0] = cast(fn_ref(fn, tok), fp);
    args[1] = num(0, vp, tok);
  }
  args[2] = cast(addr_of(var_node(handle, tok)), vp);
  Obj *f = o->is_tls ? runtime_fn("__cxa_thread_atexit", ty_int, 3, fp, vp, vp)
                     : runtime_fn("__cxa_atexit", ty_int, 3, fp, vp, vp);
  return raw_call(fn_ref(f, tok), ty_int, args, 3, tok);
}

// A variable of function f with static storage: code that initializes it the
// first time control gets there, or NULL.
Node *local_static(Decl *v, Token **rest, Token *tok, bool constant) {
  Obj *o = v->var;
  Node *undo;
  Node *code = static_init(v, rest, tok, constant, &undo);
  o->is_definition = true;
  if (!code && !undo)
    return NULL;
  Obj *g = new_obj(mangle_guard(v), ty_llong, v->tok);
  g->is_definition = true;
  g->is_static = o->is_static;
  g->is_weak = o->is_weak;
  g->is_hidden = o->is_hidden;
  g->is_tls = o->is_tls;
  add_global(g);
  Token *t = v->tok;
  Type *gp = pointer_to(ty_llong);
  Node *body = new_block(NULL, t);
  Node **tail = &body->body;
  if (o->is_tls) {
    push_stmt(&tail, expr_stmt(assign_node(var_node(g, t), num(1, ty_llong, t)), t));
    if (code)
      push_stmt(&tail, expr_stmt(code, t));
    if (undo)
      push_stmt(&tail, expr_stmt(undo, t));
    return new_if(arith(T_EQ, load(var_node(g, t)), num(0, ty_llong, t), t), body, NULL, t);
  }
  Node *arg = addr_of(var_node(g, t));
  if (code && unwinding() && may_throw(code)) {
    Node *abort = addr_of(var_node(g, t));
    code = try_expr(code, raw_call(fn_ref(runtime_fn("__cxa_guard_abort", ty_void, 1, gp), t), ty_void, &abort, 1, t), t);
  }
  if (code)
    push_stmt(&tail, expr_stmt(code, t));
  if (undo)
    push_stmt(&tail, expr_stmt(undo, t));
  push_stmt(&tail, expr_stmt(raw_call(fn_ref(runtime_fn("__cxa_guard_release", ty_void, 1, gp), t), ty_void, &arg, 1, t), t));
  Node *arg2 = addr_of(var_node(g, t));
  Node *acquire = raw_call(fn_ref(runtime_fn("__cxa_guard_acquire", ty_int, 1, gp), t), ty_int, &arg2, 1, t);
  Node *inner = new_if(acquire, body, NULL, t);
  Node *first = new_node(ND_ATOMIC_LOAD, t);    // the ABI's flag is the first byte
  first->lhs = cast(addr_of(var_node(g, t)), pointer_to(ty_uchar));
  first->ty = ty_uchar;
  return new_if(arith(T_EQ, first, num(0, ty_uchar, t), t), new_block(inner, t), NULL, t);
}

static bool starts_initializer(Token *tok) {
  return is(tok, T_ASSIGN) || is(tok, T_LBRACE) || is(tok, T_LPAREN);
}

static void variable(Token **rest, Token *tok, Spec *s, Declarator *d) {
  Scope *sc = d->qual ? d->qual : skip_template_scopes(cx.scope);
  Type *ty = d->ty;
  if (ty->kind == TY_VOID && !uses_auto(ty))
    error_tok(d->tok, "variable '%s' has type void", d->name->s);
  if (d->name->op)
    error_tok(d->tok, "'%s' is not a variable's name", d->name->s);
  if (s->is_constexpr)
    ty = cv_type(ty, !is_ref(ty), false);
  bool has_init = starts_initializer(tok);
  Decl *v = declared_here(sc, d->name);
  if (v && v->is_tag)
    v = NULL;
  if (v && v->target && !d->qual)
    v = NULL;
  if (v && v->kind == D_TEMPLATE && d->targs && cx.explicit_spec)
    v = variable_specialization_of(v, d->targs, d->tok);
  if (v && cx.explicit_spec && v->in_template) {
    v->in_template = v->is_inline = v->is_init = v->is_defined = v->is_constexpr = false;
    SET_X(dx, v, init_tok, NULL);
    v->ty = ty;
    if (v->var)
      v->var->is_weak = false;
    if (d->qual && !has_init) {          // a declaration only
      *rest = tok;
      return;
    }
  }
  if (d->qual && (!v || v->kind != D_VAR))
    error_tok(d->tok, "no variable '%s' in '%s'", d->name->s, sc->name ? sc->name->s : "the global namespace");
  if (v) {
    if (v->kind != D_VAR)
      error_tok(d->tok, "redeclaration of '%s' as a different kind of entity", d->name->s);
    bool same = same_type(v->ty, ty) || uses_auto(ty) ||
                (v->ty->kind == TY_ARRAY && ty->kind == TY_ARRAY && same_type(v->ty->base, ty->base) &&
                 (v->ty->array_len < 0 || ty->array_len < 0));
    if (!same)
      error_tok(d->tok, "'%s' is redeclared with the type '%s'", d->name->s, cxx_type_str(ty));
    if (ty->kind != TY_ARRAY || ty->array_len >= 0)
      v->ty = ty;
    if (v->is_defined && !s->is_extern && !(v->is_static_member && v->is_inline && !has_init))
      error_tok(d->tok, "redefinition of '%s'", d->name->s);
  } else {
    v = new_decl(D_VAR, d->name, d->tok, sc);
    v->ty = ty;
    SET_X(dx, v, bindings, d->bindings);
    bool c_linkage = has_c_linkage(d->tok);
    v->is_extern_c = c_linkage && !d->bindings;
    v->is_internal = is_internal_scope(sc) || s->is_static ||
                     (is_const_object(ty) && !s->is_extern && !s->is_inline && !c_linkage);
    if (c_linkage && !s->is_static)
      v->is_internal = false;
    v->is_tls = s->is_tls || s->attr.is_tls;
    v->is_gnu_tls = s->attr.is_tls;
    bind_decl(sc, d->name, v);
  }
  v->is_inline |= s->is_inline;
  v->is_constexpr |= s->is_constexpr;
  v->is_constinit |= s->is_constinit;
  if (s->attr.deprecated || d->attr.deprecated)
    SET_X(dx, v, deprecated, s->attr.deprecated ? s->attr.deprecated : d->attr.deprecated);
  Attr attr = s->attr;
  merge_attributes(&attr, &d->attr);
  if (!v->var)
    SET_X(dx, v, abi_tags, attr.abi_tags);
  Obj *o = var_obj(v);
  if (attr.asm_name)
    o->asm_name = attr.asm_name;
  symbol_attributes(o, &attr);
  o->align = MAX(o->align, attr.align);
  o->is_tls |= v->is_tls;
  v->attr_used |= attr.is_used;
  SET_X(dx, v, init_priority, attr.init_priority);
  if (dx(v)->init_priority && !is_class(elem_type(v->ty)))
    error_tok(d->tok, "init_priority is for an object of a class at namespace scope");
  if (v->is_inline && !v->is_internal)
    o->is_weak = true;
  if (s->is_extern && !has_init) {
    o->is_extern = !v->is_defined;
    if (o->ty->size < 0 || o->ty->array_len < 0)
      o->ty = v->ty;
    *rest = tok;
    return;
  }
  if (v->is_static_member && v->is_init && !has_init) {   // the value was given in the class
    o->is_definition = true;
    v->is_defined = true;
    *rest = tok;
    return;
  }
  if (!uses_auto(v->ty) && !(v->ty->kind == TY_ARRAY && has_init))
    require_complete(v->ty, d->tok);
  v->is_defined = true;
  Scope *saved = cx.scope;
  cx.scope = d->scope;
  define_static(v, rest, tok, s->is_constexpr || s->is_constinit);
  cx.scope = saved;
}

// next is the token after the declarator.
void declare_typedef(Spec *s, Declarator *d, Token *next) {
  Attr attr = s->attr;
  merge_attributes(&attr, &d->attr);
  d->ty = typedef_type(d->ty, &attr);
  if (d->qual)
    error_tok(d->tok, "a typedef name cannot be qualified");
  Decl *old = declared_here(cx.scope, d->name);
  if (old && (old->kind != D_TYPE || !same_type(old->ty, d->ty)))
    error_tok(d->tok, "redeclaration of '%s'", d->name->s);
  if (old && !old->is_injected)
    return;
  Decl *t = new_decl(D_TYPE, d->name, d->tok, cx.scope);
  t->ty = d->ty;
  t->access = cx.access;
  SET_X(dx, t, deprecated, s->attr.deprecated);
  // typedef struct { } T: the class gets the name T.
  Type *ty = d->ty;
  if (is_class(ty) && !ty->cls->name && !ty->cls->is_anonymous && s->defines_type) {
    ty->cls->name = d->name;
  } else if (ty->kind == TY_ENUM && ty->decl && !ty->decl->name && s->defines_type) {
    ty->decl->name = d->name;
  }
  bind_decl(cx.scope, d->name, t);
}

//
// Enumerations
//

static Type *integral_base(int64_t lo, uint64_t hi) {
  // The first of these that holds every value (what g++ chooses).
  if (lo >= 0)
    return hi <= UINT32_MAX ? ty_uint : target.long_size == 8 ? ty_ulong : ty_ullong;
  return lo >= INT32_MIN && hi <= INT32_MAX ? ty_int : target.long_size == 8 ? ty_long : ty_llong;
}

static void set_enum_type(Type *ty, Type *base) {
  txw(ty)->enum_base = base;
  ty->size = base->size;
  ty->align = base->align;
  ty->is_unsigned = base->is_unsigned;
  ty->array_len = 0;
  complete_copies(ty);
}

static Type *enum_specifier(Token **rest, Token *tok, Spec *s) {
  tok = tok->next;
  bool scoped = is(tok, T_CLASS) || is(tok, T_STRUCT);
  if (scoped)
    tok = tok->next;
  Attr attr;
  init_attr(&attr);
  any_attributes(&tok, tok, &attr);
  Scope *qual = NULL;
  Token *name = NULL;
  if (is(tok, T_SCOPE) || is_qualified(tok))
    qual = nested_name(&tok, tok);
  if (tok->kind == TK_IDENT) {
    name = tok;
    tok = tok->next;
  }
  Type *base = NULL;
  if (is(tok, T_COLON)) {
    Spec bs;
    parse_specifiers(&tok, tok->next, &bs, IN_TYPE_ID);
    if (!bs.ty || !is_integer(bs.ty) || bs.ty->kind == TY_ENUM)
      error_tok(tok, "the underlying type of an enumeration must be an integer type");
    base = uncv(bs.ty);
  } else if (scoped) {
    base = ty_int;
  }
  bool defines = is(tok, T_LBRACE);
  bool declares = is(tok, T_SEMI) && base;
  Scope *sc = qual ? qual : cx.scope;
  while (!qual && (sc->kind == SC_PARAMS || sc->kind == SC_TEMPLATE))
    sc = sc->parent;
  Type *ty = NULL;
  if (name) {
    Decl *d = defines || declares ? NULL : qual ? lookup_in(sc, name_of(name), LK_TYPE) : lookup(name_of(name), LK_TYPE);
    if (defines || declares) {
      Decl *e = lookup_here(sc, name_of(name), LK_TYPE);
      d = e && e->is_tag ? e : NULL;
    }
    if (d) {
      ty = d->ty;
      if (ty->kind != TY_ENUM)
        error_tok(name, "'%s' is not an enumeration", name_of(name)->s);
    } else if (!defines && !declares) {
      error_tok(name, "use of undeclared enumeration '%s'", name_of(name)->s);
    }
  } else if (!defines) {
    error_tok(tok, "expected an enumeration's name or '{'");
  }
  if (!defines && !declares) {
    *rest = tok;
    return ty;
  }
  s->defines_type = true;
  Decl *d;
  if (!ty) {
    ty = enum_type();
    d = new_decl(D_TYPE, name ? name_of(name) : NULL, name ? name : tok, sc);
    d->is_tag = true;
    d->ty = ty;
    d->access = cx.access;
    dxw(d)->ns = new_scope(SC_ENUM, sc, d->name);
    SET_X(dx, d, deprecated, attr.deprecated);
    SET_X(dx, d, abi_tags, add_abi_tags(NULL, &attr));
    ty->decl = d;
    ty->is_scoped = scoped;
    if (!d->name)
      number_unnamed(d, sc);
    bind_decl(sc, d->name, d);
    if (base) {
      set_enum_type(ty, base);
      txw(ty)->is_enum_fixed = true;
    }
  } else {
    d = ty->decl;
    if (ty->is_scoped != scoped || (base && tx(ty)->enum_base && !same_type(base, tx(ty)->enum_base)))
      error_tok(name, "'%s' is redeclared differently", name_of(name)->s);
    if (defines && ty->decl->is_defined)
      error_tok(name, "redefinition of '%s'", name_of(name)->s);
  }
  if (!defines) {
    *rest = tok;
    return ty;
  }
  ty->decl->is_defined = true;

  // Until the closing brace the enumerators have the type of their values.
  tok = tok->next;
  int64_t val = 0, lo = 0;
  uint64_t hi = 0;
  bool is_unsigned = false;
  Decl **list = NULL;
  int n = 0, cap = 0;
  Scope *saved = cx.scope;
  cx.scope = dx(d)->ns;
  while (!is(tok, T_RBRACE)) {
    if (tok->kind != TK_IDENT)
      error_tok(tok, "expected an enumerator");
    Token *nm = tok;
    Attr a;
    init_attr(&a);
    any_attributes(&tok, tok->next, &a);
    if (is(tok, T_ASSIGN)) {
      Type *vt;
      Token *at = tok->next;
      val = parse_const_int(&tok, at, &vt);
      is_unsigned = vt->is_unsigned && val < 0;
      if (base && truncate_int(val, base) != val && !(base->is_unsigned && base->size == 8))
        error_tok(at, "the enumerator's value does not fit in '%s'", cxx_type_str(base));
    }
    if (val < 0 && !is_unsigned)
      lo = MIN(lo, val);
    else
      hi = MAX(hi, (uint64_t)val);
    Decl *e = new_decl(D_ENUMERATOR, name_of(nm), nm, dx(d)->ns);
    e->val = val;
    e->ty = base ? base : is_unsigned ? (target.long_size == 8 ? ty_ulong : ty_ullong)
            : val >= INT32_MIN && val <= INT32_MAX ? ty_int : target.long_size == 8 ? ty_long : ty_llong;
    SET_X(dx, e, deprecated, a.deprecated);
    e->access = cx.access;
    if (declared_here(dx(d)->ns, e->name) || (!scoped && declared_here(sc, e->name) && !declared_here(sc, e->name)->is_tag))
      error_tok(nm, "redefinition of '%s'", e->name->s);
    bind_decl(dx(d)->ns, e->name, e);
    if (!scoped) {
      Decl *u = xcalloc(1, sizeof(Decl));
      copy_decl(u, e);
      u->scope = sc;
      u->scope_next = NULL;
      u->target = e;
      bind_decl(sc, e->name, u);
      PUSH(list, n, cap, u);
    }
    PUSH(list, n, cap, e);
    val++;
    is_unsigned = is_unsigned && val != 0;
    if (!is(tok, T_COMMA))
      break;
    tok = tok->next;
  }
  cx.scope = saved;
  tok = skip_tok(tok, T_RBRACE);
  any_attributes(&tok, tok, &attr);
  ty->is_small = !base && (hi <= INT32_MAX || (hi > UINT32_MAX && hi <= INT64_MAX) || (lo < 0 && hi <= INT64_MAX));
  if (!base)
    set_enum_type(ty, attr.is_packed ? lo >= 0 && hi <= 255 ? ty_uchar : lo >= -128 && hi <= 127 ? ty_schar
                                       : lo >= 0 && hi <= 65535 ? ty_ushort : lo >= -32768 && hi <= 32767 ? ty_short
                                       : integral_base(lo, hi)
                                     : integral_base(lo, hi));
  for (int i = 0; i < n; i++)
    list[i]->ty = ty;
  free(list);
  *rest = tok;
  return ty;
}

//
// Classes
//

// Whether a template parameter is named between tok and end.
static bool names_parameter(Token *tok, Token *end) {
  for (; tok != end; tok = tok->next) {
    Decl *d = tok->kind == TK_IDENT ? lookup(name_of(tok), LK_ALL) : NULL;
    if (d && d->scope->kind == SC_TEMPLATE)
      return true;
  }
  return false;
}

static Token *base_specifier(Token *tok, CxxClass *c, int *cap) {
  Base b = {0};
  b.access = c->is_class ? AC_PRIVATE : AC_PUBLIC;
  tok = skip_attributes(tok);
  for (;; tok = tok->next) {
    if (is(tok, T_VIRTUAL))
      b.is_virtual = true;
    else if (is(tok, T_PUBLIC))
      b.access = AC_PUBLIC;
    else if (is(tok, T_PROTECTED))
      b.access = AC_PROTECTED;
    else if (is(tok, T_PRIVATE))
      b.access = AC_PRIVATE;
    else
      break;
  }
  b.tok = tok;
  Type *ty = try_type_specifier(&tok, tok);
  if (!ty || !is_class(ty))
    error_tok(b.tok, "expected the name of a class");
  if (c->in_template)
    b.is_dependent = names_parameter(b.tok, tok);
  ty = uncv(ty);
  require_complete(ty, b.tok);
  if (ty->cls->is_union || ty->cls->is_final)
    error_tok(b.tok, "'%s' cannot be a base class", cxx_type_str(ty));
  if (c->is_union)
    error_tok(b.tok, "a union cannot have base classes");
  b.cls = ty->cls;
  b.ty = ty;
  for (int i = 0; i < c->nbases; i++)
    if (c->bases[i].cls == b.cls)
      error_tok(b.tok, "'%s' is a direct base more than once", cxx_type_str(ty));
  PUSH(c->bases, c->nbases, *cap, b);
  return tok;
}

static void base_clause(Token **rest, Token *tok, CxxClass *c) {
  int cap = 0;
  do {
    tok = tok->next;
    Expansion x;
    if (cx.scope->has_packs && begin_expansion(&x, tok)) {
      while (next_element(&x))
        base_specifier(tok, c, &cap);
      tok = x.end;
    } else {
      tok = base_specifier(tok, c, &cap);
    }
  } while (is(tok, T_COMMA));
  *rest = tok;
}

static void add_field(CxxClass *c, Spec *s, Declarator *d, Token *width, Token *init) {
  Type *ty = d->ty;
  Token *at = d->tok;
  if (ty->kind == TY_FUNC || ty->kind == TY_VOID)
    error_tok(at, "member '%s' has the type '%s'", d->name ? d->name->s : "", cxx_type_str(ty));
  if (uses_auto(ty))
    error_tok(at, "a member cannot be declared 'auto'");
  bool flexible = ty->kind == TY_ARRAY && ty->array_len < 0;
  if (!flexible)
    require_complete(ty, at);
  if (is_class(elem_type(ty)) && elem_type(ty)->cls->is_abstract)
    error_tok(at, "member of the abstract type '%s'", cxx_type_str(ty));
  if (c->is_union && is_ref(ty))
    error_tok(at, "a union cannot have a reference member");
  if (s->is_static || s->is_virtual)
    error_tok(at, "invalid specifier for a member");
  if (s->is_mutable && (ty->is_const || is_ref(ty)))
    error_tok(at, "a const member or a reference cannot be mutable");
  Member *m = xcalloc(1, sizeof(Member));
  m->ty = ty;
  m->tok = at;
  m->name = d->name ? d->tok : NULL;
  m->align = MAX(s->attr.align, d->attr.align);
  m->is_packed_member = s->attr.is_packed || d->attr.is_packed;
  Field f = {0};
  f.member = m;
  f.init = init;
  f.is_mutable = s->is_mutable;
  f.is_overlapping = (s->attr.is_overlapping || d->attr.is_overlapping) && is_class(ty) && !c->is_union;
  if (width) {
    if (!is_integer(ty))
      error_tok(at, "a bit-field needs an integer type");
    Token *t;
    int64_t w = parse_const_int(&t, width, NULL);
    if (w < 0 || (w == 0 && d->name))
      error_tok(width, "invalid width of a bit-field");
    m->is_bitfield = true;
    m->bit_width = MIN(w, 65535);
  }
  if (d->name) {
    Decl *old = declared_here(c->scope, d->name);
    if (old && !old->is_tag && !(old->is_injected && !c->ctors))
      error_tok(at, "duplicate member '%s'", d->name->s);
    Decl *e = new_decl(D_FIELD, d->name, at, c->scope);
    e->ty = ty;
    e->member = m;
    e->access = cx.access;
    e->is_mutable = s->is_mutable;
    SET_X(dx, e, deprecated, s->attr.deprecated);
    bind_decl(c->scope, d->name, e);
    f.decl = e;
  } else if (!width) {
    error_tok(at, "expected a member's name");
  }
  PUSH(c->fields, c->nfields, c->cap_fields, f);
}

// The names of an anonymous union or struct belong to the class around it.
static void add_anonymous(CxxClass *c, Type *ty, Token *tok) {
  Member *m = xcalloc(1, sizeof(Member));
  m->ty = ty;
  m->tok = tok;
  Field f = {.member = m, .anon = ty->cls};
  PUSH(c->fields, c->nfields, c->cap_fields, f);
  inject_anonymous(c->scope, ty->cls, m);
}

static void inject_anonymous(Scope *sc, CxxClass *a, Member *m) {
  a->is_anonymous = true;
  for (Decl *d = a->scope->decls; d; d = d->scope_next) {
    if (d->kind != D_FIELD || !d->name)
      continue;
    if (declared_here(sc, d->name) && !declared_here(sc, d->name)->is_tag)
      error_tok(d->tok, "duplicate member '%s'", d->name->s);
    Decl *e = xcalloc(1, sizeof(Decl));
    copy_decl(e, d);
    e->next = NULL;
    e->scope_next = NULL;
    e->scope = sc;
    e->access = cx.access;
    e->member = m;
    dxw(e)->inner = d;
    bind_decl(sc, d->name, e);
  }
}

static void static_member(Token **rest, Token *tok, CxxClass *c, Spec *s, Declarator *d) {
  Type *ty = d->ty;
  if (s->is_constexpr)
    ty = cv_type(ty, true, false);
  Decl *old = declared_here(c->scope, d->name);
  if (old && !old->is_tag)
    error_tok(d->tok, "duplicate member '%s'", d->name->s);
  Decl *v = new_decl(D_VAR, d->name, d->tok, c->scope);
  v->ty = ty;
  v->access = cx.access;
  v->is_static_member = true;
  v->is_inline = s->is_inline || s->is_constexpr;     // before C++17 too, where a definition may follow
  v->is_constexpr = s->is_constexpr;
  v->is_internal = c->is_internal || is_internal_scope(c->scope);
  v->is_tls = s->is_tls;
  v->is_gnu_tls = s->attr.is_tls;
  v->is_constinit = s->is_constinit;
  Attr all;
  memcpy(&all, &s->attr, sizeof(all));
  merge_attributes(&all, &d->attr);
  Attr *attr = &all;
  all.is_static = all.is_inline = all.is_constexpr = false;     // seen to above
  if (memcmp(attr, &no_attr, sizeof(all))) {
    attr = xcalloc(1, sizeof(Attr));
    *attr = all;
    dxw(v)->attr = attr;
  }
  v->attr_used = attr->is_used;
  SET_X(dx, v, abi_tags, attr->abi_tags);
  SET_X(dx, v, deprecated, s->attr.deprecated);
  bind_decl(c->scope, d->name, v);
  if (c->in_template) {          // initialized when it is used
    v->in_template = true;
    v->is_inline = true;
    dxw(v)->init_scope = c->scope;
    dxw(v)->init_seq = cx.seq_limit;
    if (s->is_inline || starts_initializer(tok))
      SET_X(dx, v, init_tok, tok);
    *rest = starts_initializer(tok) ? skip_initializer_at(tok) : tok;
    return;
  }
  if (starts_initializer(tok)) {
    if (!v->is_inline && !is_const_object(ty))
      error_tok(tok, "a static member that is not inline is initialized outside of the class");
    if (v->is_inline && !v->is_constexpr) {     // may use members declared later
      SET_X(dx, v, init_tok, tok);
      *rest = skip_initializer_at(tok);
      return;
    }
    Obj *o = var_obj(v);
    o->is_weak = v->is_inline && !v->is_internal;
    define_static(v, rest, tok, true);
    if (!v->is_inline)
      o->is_definition = o->emit_on_use = false;
    else
      v->is_defined = true;
    return;
  }
  if (v->is_inline) {
    if (s->is_constexpr)
      error_tok(d->tok, "a constexpr static member needs an initializer");
    SET_X(dx, v, init_tok, tok);
  }
  *rest = tok;
}

// Defines a static member or variable template's specialization whose
// initializer waited for the end of the class, or for its first use.
void ensure_static_init(Decl *v) {
  if (!dx(v)->init_tok) {
    if (v->in_template && !v->is_defined && !v->is_extern_inst && !v->wanted && !v->tmpl) {
      complete_static_member(v);
      if (!v->is_defined && !cx.uneval) {
        v->wanted = true;
        PUSH(wanted, nwanted, cap_wanted, v);
      }
    }
    return;
  }
  Token *t = dx(v)->init_tok;
  SET_X(dx, v, init_tok, NULL);
  SavedState saved;
  save_state(&saved);
  jmp_buf *trap = error_trap;
  error_trap = NULL;
  Instantiation in = {.var = v};
  enter_template(&in, dx(v)->init_scope ? dx(v)->init_scope : v->scope, v->in_template ? dx(v)->init_seq : INT32_MAX,
                 v->in_template ? v->tok : NULL);
  cx.uneval = 0;
  cx.pattern = false;
  Obj *o = var_obj(v);
  o->is_weak = !v->is_internal;
  o->is_tls |= v->is_tls;
  if (dx(v)->attr) {
    symbol_attributes(o, dx(v)->attr);
    o->align = MAX(o->align, dx(v)->attr->align);
  }
  v->is_defined = true;
  if (!uses_auto(v->ty) && v->ty->kind != TY_ARRAY)
    require_complete(v->ty, v->tok);
  define_static(v, &t, t, v->is_constexpr);
  error_trap = trap;
  restore_state(&saved);
}

// For an explicit instantiation.
void instantiate_variable(Decl *v) {
  ensure_static_init(v);
  if (!v->is_defined)
    return;
  Obj *o = var_obj(v);
  o->is_weak = !v->is_internal;
  o->is_definition = true;
  o->emit_on_use = false;
  add_ref(o);
}

static void define_inline_members(CxxClass *c) {
  if (c->in_template)
    return;
  for (Decl *v = c->scope->decls; v; v = v->scope_next)
    if (v->kind == D_VAR && !v->target)
      ensure_static_init(v);
}

// using Base::Base for a constructor template of the base.
static void inherit_template(CxxClass *c, Decl *d, Token *tok) {
  Template *t = xcalloc(1, sizeof(Template));
  *t = *d->fn->tmpl;
  t->inherited = d->fn->tmpl;
  t->scope = c->scope;
  t->name = c->name;
  t->table = NULL;
  t->table_size = t->ntable = 0;
  t->has_pattern = false;
  CxxFunc *fn = xcalloc(1, sizeof(CxxFunc));
  *fn = *d->fn;
  fn->name = c->name;
  fn->scope = c->scope;
  fn->cls = c;
  fn->tmpl = t;
  fn->is_inherited = true;
  t->fn = fn;
  Decl *e = new_decl(D_FUNC, c->name, tok, c->scope);
  e->fn = fn;
  e->ty = fn->ty;
  e->access = d->access;
  fn->decl = t->decl = e;
  Decl **p = &c->ctors;
  while (*p)
    p = &(*p)->next;
  *p = e;
}

static void add_friend_class(CxxClass *c, CxxClass *f) {
  PUSH(c->friends, c->nfriends, c->cap_friends, f);
}

CxxFunc *inherited_ctor(CxxClass *c, CxxFunc *f, Token *tok) {
  CxxFunc *g = new_function(c->name, tok, c->scope, f->ty);
  g->params = f->params;
  g->nparams = f->nparams;
  g->packs = f->packs;
  g->is_ctor = true;
  g->is_inline = g->is_inline_decl = true;
  g->is_internal = c->is_internal;
  g->is_explicit = f->is_explicit;
  g->is_constexpr = f->is_constexpr;
  g->is_deleted = f->is_deleted;
  g->is_defined = true;
  g->is_user_provided = true;
  g->inherited_from = f;
  g->in_template = c->in_template;
  g->seq = decl_seq;
  return g;
}

// using Base::Base: a constructor here for each of the base's.
static void inherit_ctors(CxxClass *c, CxxClass *b, Token *tok) {
  bool direct = false;
  for (int i = 0; i < c->nbases; i++)
    direct |= c->bases[i].cls == b;
  if (!direct)
    error_tok(tok, "'%s' is not a direct base", b->name->s);
  for (Decl *d = b->ctors; d; d = d->next) {
    CxxFunc *f = d->fn;
    if (f->is_pattern) {
      inherit_template(c, d, tok);
      continue;
    }
    if (is_copy_ctor(f, false) || is_copy_ctor(f, true))
      continue;
    add_function(c->scope, inherited_ctor(c, f, tok))->access = d->access;
  }
}

// One name of a using-declaration in the scope `scope`.
static Token *using_name(Token *tok, Scope *scope) {
  if (is(tok, T_TYPENAME))
    tok = tok->next;
  Token *start = tok;
  Scope *sc = nested_name(&tok, tok);
  if (!sc)
    error_tok(tok, "expected a qualified name");
  CxxClass *here = scope->kind == SC_CLASS ? scope->cls : NULL;
  Token *at = tok;
  Name *name;
  if (is(tok, T_OPERATOR)) {
    Type *conv = NULL;
    name = operator_id(&tok, tok->next, &conv);
  } else {
    if (tok->kind != TK_IDENT)
      error_tok(tok, "expected a name");
    name = name_of(tok);
    tok = tok->next;
  }
  // Base::Base, where Base can be another name of the class.
  bool is_ctor = here && sc->kind == SC_CLASS && name == sc->cls->name;
  if (here && sc->kind == SC_CLASS && at->kind == TK_IDENT && !is_ctor) {
    Token *last = NULL;
    for (Token *t = start; t != at; t = is(t, T_LT) && skip_angles(t) ? skip_angles(t)->next : t->next)
      if (t->kind == TK_IDENT)
        last = t;
    is_ctor = last && name_of(last) == name;
  }
  if (is_ctor) {
    inherit_ctors(here, sc->cls, at);
    return tok;
  }
  Decl *d = lookup_in(sc, name, LK_ALL);
  if (!d)
    error_tok(at, "'%s' is not declared there", name->s);
  if (here && (sc->kind != SC_CLASS || !derived_from(here, sc->cls)) && d->kind != D_ENUMERATOR)
    error_tok(at, "a using-declaration in a class must name a member of a base class");
  if (!here && sc->kind == SC_CLASS && d->kind != D_ENUMERATOR)
    error_tok(at, "a using-declaration for a member needs a class");
  check_access(d, sc->cls, at);
  for (Decl *e = d; e; e = e->next)
    add_alias(scope, e, d);
  Decl *tag = lookup_in(sc, name, LK_TYPE);
  if (tag && tag != d)
    add_alias(scope, tag, tag);
  return tok;
}

static Token *using_declaration(Token *tok) {
  tok = tok->next;
  if (is(tok, T_NAMESPACE)) {
    Token *t = tok->next;
    Scope *sc = NULL;
    if (is(t, T_SCOPE) || is_qualified(t))
      sc = nested_name(&t, t);
    if (t->kind != TK_IDENT)
      error_tok(t, "expected a namespace's name");
    Decl *d = sc ? lookup_in(sc, name_of(t), LK_SCOPE) : lookup(name_of(t), LK_SCOPE);
    if (!d || d->kind != D_NAMESPACE)
      error_tok(t, "'%s' is not a namespace", name_of(t)->s);
    add_using(cx.scope, dx(d)->ns, ++decl_seq);
    return skip_tok(skip_attributes(t->next), T_SEMI);
  }
  if (is(tok, T_ENUM)) {
    Token *t;
    Type *ty = try_type_specifier(&t, tok->next);
    if (!ty || ty->kind != TY_ENUM || !ty->decl)
      error_tok(tok, "expected an enumeration's name");
    for (Decl *e = dx(ty->decl)->ns->decls; e; e = e->scope_next)
      add_alias(cx.scope, e, e);
    return skip_tok(t, T_SEMI);
  }
  if (tok->kind == TK_IDENT && (is(tok->next, T_ASSIGN) || is_attr_list(tok->next) || is(tok->next, T_ATTRIBUTE))) {
    Token *name = tok;
    Spec s = {0};
    any_attributes(&tok, tok->next, &s.attr);
    tok = skip_tok(tok, T_ASSIGN);
    s.is_typedef = true;
    Declarator d = {0};
    s.defines_type = (is(tok, T_STRUCT) || is(tok, T_CLASS) || is(tok, T_UNION) || is(tok, T_ENUM)) && is(tok->next, T_LBRACE);
    d.ty = parse_type_id(&tok, tok);
    d.name = name_of(name);
    d.tok = name;
    declare_typedef(&s, &d, tok);
    return skip_tok(tok, T_SEMI);
  }
  for (;;) {
    Expansion x;
    if (cx.scope->has_packs && begin_expansion(&x, tok)) {
      Scope *here = cx.scope;
      while (next_element(&x))
        using_name(tok, here);
      tok = x.end;
    } else {
      tok = using_name(tok, cx.scope);
    }
    if (!is(tok, T_COMMA))
      break;
    tok = tok->next;
  }
  return skip_tok(tok, T_SEMI);
}

// Declares in sc what e declares elsewhere.
static void add_alias(Scope *sc, Decl *e, Decl *set) {
  while (e->target && e->kind != D_ENUMERATOR)
    e = e->target;
  Decl *old = declared_here(sc, e->name);
  if (old && e->kind != D_FUNC) {
    Decl *o = old;
    while (o->target)
      o = o->target;
    if (o == e || (e->kind == D_TYPE && old->kind == D_TYPE && same_type(e->ty, old->ty)))
      return;
    if (!old->is_tag && !e->is_tag)
      error_tok(e->tok, "'%s' conflicts with a declaration in this scope", e->name->s);
  }
  for (Decl *o = old; o; o = o->next)
    if (o->kind == D_FUNC && e->kind == D_FUNC && o->fn == e->fn)
      return;
  Decl *a = xcalloc(1, sizeof(Decl));
  copy_decl(a, e);
  a->target = e;
  a->next = NULL;
  a->scope_next = NULL;
  a->scope = sc->kind == SC_CLASS ? sc : e->scope;
  a->seq = sc->fn ? 0 : ++decl_seq;
  a->is_hidden = false;
  a->access = cx.access;
  bind_decl(sc, e->name, a);
}

static void add_using(Scope *sc, Scope *ns, int seq) {
  for (int i = 0; i < sc->nusings; i++)
    if (sc->usings[i] == ns)
      return;
  sc->usings = realloc(sc->usings, sizeof(Scope *) * (sc->nusings + 1));
  sc->using_seqs = realloc(sc->using_seqs, sizeof(int) * (sc->nusings + 1));
  sc->using_seqs[sc->nusings] = seq;
  sc->usings[sc->nusings++] = ns;
}

static void virt_specifiers(Token **rest, Token *tok, CxxFunc *fn) {
  while (tok->kind == TK_IDENT && (equal(tok, "override") || equal(tok, "final"))) {
    if (equal(tok, "override"))
      fn->is_override = true;
    else
      fn->is_final = true;
    tok = tok->next;
  }
  *rest = tok;
}

static bool is_pure_spec(Token *tok) {
  return is(tok, T_ASSIGN) && tok->next->kind == TK_NUM && tok->next->len == 1 && *tok->next->loc == '0' &&
         (is(tok->next->next, T_SEMI) || is(tok->next->next, T_COMMA));
}

// A declaration in a class. Returns the token after it.
static Token *member_declaration(Token *tok, CxxClass *c) {
  while (is(tok, T_EXTENSION))
    tok = tok->next;
  if (is(tok, T_SEMI))
    return tok->next;
  if (is(tok, T_USING))
    return using_declaration(tok);
  if (is(tok, T_STATIC_ASSERT))
    return static_assertion(tok);
  if (is(tok, T_TEMPLATE))
    return template_declaration(tok, false);
  Token *t = opt_cxx_version >= 202002 ? abbreviated_template(tok, NULL) : NULL;
  if (t)
    return template_declaration(t, false);
  Spec s;
  parse_specifiers(&tok, tok, &s, IN_CLASS);
  if (is(tok, T_SEMI)) {
    if (s.is_friend) {
      if (!s.ty || !is_class(s.ty))
        error_tok(tok, "expected a class after 'friend'");
      add_friend_class(c, s.ty->cls);
    } else if (is_class(s.ty ? s.ty : ty_int) && !s.ty->cls->name && s.defines_type) {
      if (s.ty->cls->is_union || s.ty->cls->is_defined)
        add_anonymous(c, s.ty, tok);
    }
    return tok->next;
  }
  for (bool first = true;; first = false) {
    Declarator d;
    if (is(tok, T_COLON) && s.ty) {          // unnamed bit-field
      memset(&d, 0, sizeof(d));
      d.ty = s.ty;
      d.tok = tok;
    } else {
      parse_declarator(&tok, tok, &d, s.ty, NAMED);
    }
    tok = declarator_end(tok, &d);
    if (s.is_typedef) {
      declare_typedef(&s, &d, tok);
    } else if (d.ty->kind == TY_FUNC) {
      d.defines = is(tok, T_LBRACE) || is(tok, T_TRY);
      CxxFunc *fn = declare_function(&s, &d);
      if (s.is_friend) {
        PUSH(c->friend_fns, c->nfriend_fns, c->cap_friend_fns, fn);
      } else {
        if (d.qual)
          error_tok(d.tok, "a member's declaration cannot be qualified");
        virt_specifiers(&tok, tok, fn);
        tok = declarator_end(tok, &d);
        if (is_pure_spec(tok)) {
          fn->is_pure = true;
          tok = tok->next->next;
        }
      }
      if (is(tok, T_LBRACE) || is(tok, T_COLON) || is(tok, T_TRY) ||
          (is(tok, T_ASSIGN) && (is(tok->next, T_DEFAULT) || is(tok->next, T_DELETE)))) {
        if (!first)
          error_tok(tok, "expected ';'");
        function_body(&tok, tok, fn, &d);
        return is(tok, T_SEMI) ? tok->next : tok;
      }
    } else if (s.is_static) {
      static_member(&tok, tok, c, &s, &d);
    } else {
      if (s.is_friend)
        error_tok(d.tok, "a friend must be a class or a function");
      if (d.is_ctor || !s.ty)
        error_tok(d.tok, "a declaration needs a type");
      Token *width = NULL, *init = NULL;
      if (is(tok, T_COLON)) {
        width = tok->next;
        cx.uneval++;
        Token *t;
        parse_const_int(&t, width, NULL);
        cx.uneval--;
        any_attributes(&tok, t, &d.attr);
      }
      if (is(tok, T_ASSIGN) || is(tok, T_LBRACE)) {
        init = tok;
        tok = skip_initializer_at(tok);
      }
      add_field(c, &s, &d, width, init);
    }
    if (!is(tok, T_COMMA))
      break;
    tok = tok->next;
  }
  return skip_tok(tok, T_SEMI);
}

// From an initializer's '=' or '{' to the ',' or ';' after it.
static Token *skip_initializer_at(Token *tok) {
  if (!is(tok, T_ASSIGN))
    return skip_balanced(tok);
  tok = element_end(tok->next, NULL);
  if (!is(tok, T_COMMA) && !is(tok, T_SEMI))
    error_tok(tok, "expected ';'");
  return tok;
}

static void class_body(Token **rest, Token *tok, CxxClass *c) {
  SavedState saved;
  save_state(&saved);
  // The functions of nested classes wait for the outermost class.
  BodyList *bodies = NULL;
  if (!cx.bodies || cx.scope->kind == SC_BLOCK)
    bodies = cx.bodies = xcalloc(1, sizeof(BodyList));
  int limit = cx.inst ? cx.seq_limit : 0;
  cx.scope = c->scope;
  cx.delay_access = false;
  cx.temps = NULL;
  cx.access = c->is_class ? AC_PRIVATE : AC_PUBLIC;
  cx.linkage_c = false;
  tok = skip_tok(tok, T_LBRACE);
  while (!is(tok, T_RBRACE)) {
    if ((is(tok, T_PUBLIC) || is(tok, T_PROTECTED) || is(tok, T_PRIVATE)) && is(tok->next, T_COLON)) {
      cx.access = is(tok, T_PUBLIC) ? AC_PUBLIC : is(tok, T_PROTECTED) ? AC_PROTECTED : AC_PRIVATE;
      tok = tok->next->next;
      continue;
    }
    if (tok->kind == TK_EOF)
      error_tok(tok, "expected '}'");
    if (tok->kind == TK_IDENT && startswith(tok->loc, "__andoc_pragma_")) {
      tok = pragma(tok);
      continue;
    }
    tok = member_declaration(tok, c);
  }
  implicit_equality(c);
  c->is_defined = true;
  c->end_seq = limit ? limit : decl_seq;
  Attr attr;
  init_attr(&attr);
  any_attributes(&tok, tok->next, &attr);
  c->packed |= attr.is_packed;
  if (attr.bit_layout)
    c->bit_layout = attr.bit_layout;
  c->align = MAX(c->align, attr.align);
  cx.access = AC_PUBLIC;
  layout_class(c);
  define_inline_members(c);
  restore_state(&saved);
  if (bodies) {
    // Now the classes are complete, and so is what their functions can see.
    for (int i = 0; i < bodies->n; i++) {
      bodies->fns[i]->seq = limit ? limit : decl_seq;
      function_ready(bodies->fns[i]);
    }
    free(bodies->fns);
    free(bodies);
  }
  *rest = tok;
}

static Type *class_specifier(Token **rest, Token *tok, Spec *s) {
  Token *key = tok;
  TypeKind kind = is(tok, T_UNION) ? TY_UNION : TY_STRUCT;
  Attr attr;
  init_attr(&attr);
  any_attributes(&tok, tok->next, &attr);
  Scope *qual = NULL;
  Token *name = NULL;
  Token *start = tok;
  if (is(tok, T_SCOPE) || is_qualified(tok)) {
    AccessDelay delay = delay_access();
    qual = nested_name(&tok, tok);
    Token *end = tok->next;
    if (is(end, T_LT) && skip_angles(end))
      end = skip_angles(end)->next;
    // A member class that is defined outside may be named by private names.
    bool outside = qual != dependent_scope && (is(end, T_LBRACE) || is(end, T_COLON) || equal(end, "final"));
    check_delayed_access(delay, outside ? qual : cx.scope);
  }
  Type *special = NULL;
  if (tok->kind == TK_IDENT) {
    name = tok;
    tok = tok->next;
    if (qual && qual != dependent_scope)
      qual = declaring_scope(qual, name_of(name));
    if (is(tok, T_LT)) {
      Decl *d = qual ? lookup_in(qual, name_of(name), LK_ALL) : lookup(name_of(name), LK_ALL);
      if (!d || !template_name(name, d))
        error_tok(name, "no class template '%s' was declared", name_of(name)->s);
      if (qual == dependent_scope || cx.pattern)
        special = try_type_specifier(&tok, start);
      else
        special = template_type(&tok, name, d);
      if (is_dep(special) || !is_class(special)) {
        *rest = tok;
        return special;
      }
    } else if (qual == dependent_scope) {
      *rest = tok;
      return dep_tokens(start, tok);
    }
  }
  Token *after = tok;
  bool is_final = tok->kind == TK_IDENT && equal(tok, "final") && (is(tok->next, T_LBRACE) || is(tok->next, T_COLON));
  if (is_final)
    tok = tok->next;
  bool defines = is(tok, T_LBRACE) || is(tok, T_COLON);
  if (is(tok, T_COLON) && name && tok->next->kind == TK_NUM)
    defines = false;
  bool declares = is(tok, T_SEMI) && !s->is_friend && !s->is_type_id;
  if (special && (defines || declares) && !cx.explicit_spec)
    error_tok(name, "an explicit specialization needs 'template<>'");
  Scope *sc = qual ? qual : cx.scope;
  if (!qual) {
    while (sc->kind == SC_PARAMS || sc->kind == SC_ENUM || sc->kind == SC_TEMPLATE)
      sc = sc->parent;
    if (!defines && !declares)
      while (sc->kind == SC_CLASS || sc->kind == SC_TEMPLATE)
        sc = sc->parent;
  }
  Type *ty = special;
  if (special) {
    ty = uncv(special);
  } else if (name) {
    Decl *d;
    if (defines || declares) {
      if (qual && qual->kind == SC_CLASS)
        complete_class(qual->cls, name);
      d = lookup_here(sc, name_of(name), LK_TYPE);
      if (d && d->kind == D_TYPE && !d->is_tag && !d->is_injected)
        error_tok(name, "redeclaration of '%s' as a different kind of entity", name_of(name)->s);
      if (d && d->is_injected)
        d = NULL;
      if (d && d->kind != D_TYPE)
        error_tok(name, "redeclaration of '%s' as a different kind of entity", name_of(name)->s);
    } else {
      d = qual ? lookup_in(sc, name_of(name), LK_TYPE) : lookup(name_of(name), LK_TYPE);
      if (!d && cx.seq_limit != INT32_MAX) {
        // It would declare the class: one declared since the template is the same.
        int limit = cx.seq_limit;
        cx.seq_limit = INT32_MAX;
        d = lookup_here(sc, name_of(name), LK_TYPE);
        cx.seq_limit = limit;
      }
    }
    if (d) {
      ty = uncv(d->ty);
      if (ty->kind != kind)
        error_tok(name, "'%s' was declared as another kind of type", name_of(name)->s);
    } else if (qual) {
      error_tok(name, "no class '%s' there", name_of(name)->s);
    }
  } else if (!defines) {
    error_tok(tok, "expected a class's name or '{'");
  }
  CxxClass *c = ty ? ty->cls : NULL;
  if (!c) {
    c = new_class(name ? name_of(name) : NULL, name ? name : key, sc, kind, NULL);
    c->decl->access = cx.access;
    c->is_internal = is_internal_scope(sc);
    c->in_template = sc->kind == SC_CLASS && sc->cls->in_template;
    c->visibility = vis_cur;
    if (s->is_friend)
      c->decl->is_hidden = false;
    ty = c->ty;
  }
  *rest = tok;
  if (cx.explicit_spec && (special || qual) && (defines || declares) && c->in_template) {
    if (c->is_defined || c->is_parsing)
      error_tok(name, "'%s' is specialized after it was instantiated", cxx_type_str(ty));
    c->in_template = false;
    c->is_explicit = true;
    c->def = c->def_key = NULL;
    // The names of the template's parameters mean nothing in it.
    while (special && c->scope->parent->kind == SC_TEMPLATE)
      c->scope->parent = c->scope->parent->parent;
  }
  if (!defines) {
    class_attributes(c, &attr);
    return ty;
  }
  if (c->is_defined || c->is_parsing || c->def)
    error_tok(name ? name : key, "redefinition of '%s'", cxx_type_str(ty));
  s->defines_type = true;
  c->tok = name ? name : key;
  if (qual)
    c->scope->parent = rewrap(cx.scope, sc);
  if (c->in_template && name && !qual) {     // a member class: defined when it is used
    c->def_key = key;
    c->def = after;
    c->is_class = is(key, T_CLASS);
    c->pack = pack_cur;
    c->inst_seq = cx.seq_limit;
    while (!is(tok, T_LBRACE))
      tok = is(tok, T_LPAREN) ? skip_balanced(tok) : tok->next;
    *rest = skip_attributes(skip_balanced(tok));
    return ty;
  }
  c->pack = pack_cur;
  define_class(rest, after, c, key);
  return ty;
}

static void class_attributes(CxxClass *c, Attr *attr) {
  if (attr->deprecated)
    SET_X(dx, c->decl, deprecated, attr->deprecated);
  if (attr->nodiscard)
    txw(c->ty)->nodiscard = attr->nodiscard;
  c->packed |= attr->is_packed;
  if (attr->bit_layout)
    c->bit_layout = attr->bit_layout;
  c->align = MAX(c->align, attr->align);
  if (attr->visibility)
    c->visibility = attr->visibility;
  SET_X(dx, c->decl, abi_tags, add_abi_tags(dx(c->decl)->abi_tags, attr));
}

// The definition of c, from what follows its name on.
void define_class(Token **rest, Token *tok, CxxClass *c, Token *key) {
  Attr attr;
  init_attr(&attr);
  Token *t;
  any_attributes(&t, key->next, &attr);
  class_attributes(c, &attr);
  c->is_parsing = true;
  c->is_class = is(key, T_CLASS);
  c->is_final = tok->kind == TK_IDENT && equal(tok, "final");
  if (c->is_final)
    tok = tok->next;
  if (is(tok, T_COLON)) {
    Scope *saved = cx.scope;
    if (c->scope->parent->kind == SC_TEMPLATE || c->scope->parent->kind == SC_CLASS)
      cx.scope = c->scope->parent;
    base_clause(&tok, tok, c);
    cx.scope = saved;
  }
  int explicit_spec = cx.explicit_spec;
  cx.explicit_spec = 0;
  int vis = vis_cur;
  vis_cur = c->visibility;
  c->isa = opt_isa;
  class_body(rest, tok, c);
  vis_cur = vis;
  cx.explicit_spec = explicit_spec;
  c->is_parsing = false;
}

//
// Namespace scope
//

static Token *static_assertion(Token *tok) {
  Token *start = tok;
  tok = skip_tok(tok->next, T_LPAREN);
  cx.const_ctx++;
  Node *e = contextual_bool(parse_conditional(&tok, tok));
  int64_t v = const_int(e, "the condition of static_assert");
  cx.const_ctx--;
  char *msg = NULL;
  if (is(tok, T_COMMA)) {
    tok = tok->next;
    if (tok->kind != TK_STR)
      error_tok(tok, "expected a string literal");
    msg = concat_strings(&tok, tok)->str;
  }
  if (!v)
    error_tok(start, "static assertion failed%s%s", msg ? ": " : "", msg ? msg : "");
  return skip_tok(skip_tok(tok, T_RPAREN), T_SEMI);
}

static Token *pragma(Token *tok) {
  if (equal(tok, "__andoc_pragma_pack"))
    return pragma_pack(tok);
  if (equal(tok, "__andoc_pragma_visibility"))
    return pragma_visibility(tok);
  if (equal(tok, "__andoc_pragma_weak"))
    return pragma_weak(tok);
  if (equal(tok, "__andoc_pragma_fenv"))
    return pragma_fenv(tok);
  if (equal(tok, "__andoc_pragma_target"))
    return pragma_target(tok);
  return NULL;
}

static Token *declaration_list(Token *tok, int end) {
  while (!is(tok, end)) {
    if (tok->kind == TK_EOF)
      error_tok(tok, "expected '%s'", token_spelling(end));
    tok = top_declaration(tok);
  }
  return tok->next;
}

static Token *namespace_definition(Token *tok) {
  bool is_inline = is(tok, T_INLINE);
  if (is_inline)
    tok = tok->next;
  Attr attr;
  init_attr(&attr);
  any_attributes(&tok, tok->next, &attr);
  Scope *saved = cx.scope;
  if (tok->kind == TK_IDENT && is(skip_attributes(tok->next), T_ASSIGN)) {     // alias
    Token *name = tok;
    Token *t = skip_attributes(tok->next)->next;
    Scope *sc = NULL;
    if (is(t, T_SCOPE) || is_qualified(t))
      sc = nested_name(&t, t);
    Decl *d = t->kind == TK_IDENT ? sc ? lookup_in(sc, name_of(t), LK_SCOPE) : lookup(name_of(t), LK_SCOPE) : NULL;
    if (!d || d->kind != D_NAMESPACE)
      error_tok(t, "expected a namespace's name");
    Decl *old = declared_here(cx.scope, name_of(name));
    if (old && (old->kind != D_NAMESPACE || dx(old)->ns != dx(d)->ns))
      error_tok(name, "redeclaration of '%s'", name_of(name)->s);
    if (!old) {
      Decl *a = new_decl(D_NAMESPACE, name_of(name), name, cx.scope);
      dxw(a)->ns = dx(d)->ns;
      bind_decl(cx.scope, a->name, a);
    }
    return skip_tok(t->next, T_SEMI);
  }
  for (;;) {
    Scope *outer = cx.scope;
    if (is(tok, T_INLINE)) {
      is_inline = true;
      tok = tok->next;
    }
    if (tok->kind != TK_IDENT) {
      if (!outer->anon) {
        outer->anon = new_scope(SC_NAMESPACE, outer, NULL);
        add_using(outer, outer->anon, 0);
      }
      cx.scope = outer->anon;
      break;
    }
    Decl *d = declared_here(outer, name_of(tok));
    if (d && d->kind != D_NAMESPACE)
      error_tok(tok, "'%s' is not a namespace", name_of(tok)->s);
    if (!d) {
      d = new_decl(D_NAMESPACE, name_of(tok), tok, outer);
      dxw(d)->ns = new_scope(SC_NAMESPACE, outer, d->name);
      dx(d)->ns->is_inline = is_inline;
      bind_decl(outer, d->name, d);
      if (is_inline)
        add_using(outer, dx(d)->ns, 0);
      if (outer == global_ns && !strcmp(d->name->s, "std"))
        std_ns = dx(d)->ns;
    }
    is_inline = false;
    cx.scope = dx(d)->ns;
    any_attributes(&tok, tok->next, &attr);
    if (attr.has_abi_tag && !attr.abi_tags) {   // its own name
      attr.abi_tags = xcalloc(2, sizeof(char *));
      attr.abi_tags[0] = d->name->s;
    }
    if (!dx(d)->ns->abi_tags)
      dx(d)->ns->abi_tags = add_abi_tags(NULL, &attr);
    if (!is(tok, T_SCOPE))
      break;
    tok = tok->next;
  }
  int vis = vis_cur;
  if (attr.visibility)
    vis_cur = attr.visibility;
  tok = declaration_list(skip_tok(tok, T_LBRACE), T_RBRACE);
  vis_cur = vis;
  cx.scope = saved;
  return tok;
}

// Declarations that namespaces and blocks have in common.
Token *common_declaration(Token *tok) {
  switch (tok->kind == TK_KEYWORD ? tok->val : 0) {
  case T_USING:
    return using_declaration(tok);
  case T_STATIC_ASSERT:
    return static_assertion(tok);
  case T_NAMESPACE:
    if (cx.scope->kind != SC_NAMESPACE && !is(tok->next->next, T_ASSIGN))
      error_tok(tok, "a namespace cannot be defined in a function");
    return namespace_definition(tok);
  case T_TEMPLATE:
    return template_declaration(tok, false);
  }
  if (tok->kind == TK_IDENT && startswith(tok->loc, "__andoc_pragma_"))
    return pragma(tok);
  return NULL;
}

static Token *top_declaration(Token *tok) {
  if (is(tok, T_SEMI))
    return tok->next;
  while (is(tok, T_EXTENSION))
    tok = tok->next;
  Token *t = common_declaration(tok);
  if (t)
    return t;
  t = plain_guide(tok);
  if (t)
    return t;
  t = opt_cxx_version >= 202002 ? abbreviated_template(tok, NULL) : NULL;
  if (t)
    return template_declaration(t, false);
  if (is(tok, T_INLINE) && is(tok->next, T_NAMESPACE))
    return namespace_definition(tok);
  if (is(tok, T_ASM))
    return top_level_asm(tok);
  if (is(tok, T_EXTERN) && is(tok->next, T_TEMPLATE))
    return template_declaration(tok->next, true);
  if (is(tok, T_EXTERN) && tok->next->kind == TK_STR) {
    bool saved = cx.linkage_c;
    if (!strcmp(tok->next->str, "C")) {
      cx.linkage_c = true;
      cx.linkage_outer = !in_cxx_library(tok);
    } else if (!strcmp(tok->next->str, "C++"))
      cx.linkage_c = false;
    else
      error_tok(tok->next, "unknown linkage");
    tok = tok->next->next;
    if (is(tok, T_LBRACE)) {
      tok = declaration_list(tok->next, T_RBRACE);
    } else {
      cx.single_linkage = true;
      tok = top_declaration(tok);
      cx.single_linkage = false;
    }
    cx.linkage_c = saved;
    return tok;
  }

  Spec s;
  bool only_declares = cx.single_linkage;
  cx.single_linkage = false;
  AccessDelay delay = delay_access();
  parse_specifiers(&tok, tok, &s, IN_NAMESPACE);
  if (is(tok, T_SEMI)) {
    check_delayed_access(delay, cx.scope);
    if (!s.ty && s.start != tok && !is_attr_list(s.start) && !is(s.start, T_ATTRIBUTE))
      error_tok(s.start, "a declaration that declares nothing");
    if (s.ty && is_class(s.ty) && !s.ty->cls->name && s.ty->cls->is_union && s.is_static && s.defines_type)
      error_tok(s.start, "anonymous unions at namespace scope are not supported yet");
    return tok->next;
  }
  if (only_declares && !s.is_static)
    s.is_extern = true;
  if (s.is_friend || s.is_virtual || s.is_mutable || s.is_explicit || s.is_register)
    error_tok(s.start, "invalid specifier at namespace scope");
  if (starts_binding(tok)) {
    check_delayed_access(delay, cx.scope);
    Declarator d;
    Decl **names = parse_binding(&tok, tok, &s, &d);
    variable(&tok, tok, &s, &d);
    Decl *v = declared_here(cx.scope, d.name);
    bind_names(names, v);
    return skip_tok(tok, T_SEMI);
  }
  Type *same = NULL;
  for (bool first = true;; first = false) {
    Declarator d;
    deduced_auto = NULL;
    if (!first)
      delay = delay_access();
    parse_declarator(&tok, tok, &d, s.ty, NAMED | MAY_INIT);
    Scope *from = cx.explicit_spec || cx.inst ? NULL : d.scope;
    if (d.ty->kind != TY_FUNC || s.is_typedef)
      check_delayed_access(delay, from);
    if (cx.explicit_spec && d.qual && d.qual->kind == SC_CLASS)
      complete_class(d.qual->cls, d.tok);
    tok = declarator_end(tok, &d);
    if (!d.typed && d.ty->kind != TY_FUNC)
      error_tok(d.tok, "'%s' does not name a type", d.name->s);
    if (s.is_typedef) {
      if (starts_initializer(tok))
        error_tok(tok, "a typedef cannot be initialized");
      declare_typedef(&s, &d, tok);
    } else if (d.ty->kind == TY_FUNC) {
      CxxFunc *fn = declare_function(&s, &d);
      if (from) {
        from = new_scope(SC_PARAMS, from, NULL);
        from->fn = fn;                 // it may be a friend
      }
      check_delayed_access(delay, from);
      if (is(tok, T_LBRACE) || is(tok, T_COLON) || is(tok, T_TRY) || is(tok, T_ASSIGN)) {
        if (!first)
          error_tok(tok, "expected ';'");
        if (d.qual && d.qual->kind == SC_CLASS && !fn->cls->is_defined && !fn->tmpl)
          error_tok(d.tok, "the class is not complete");
        function_body(&tok, tok, fn, &d);
        return tok;
      }
      if (d.qual && !fn->is_defined && !fn->is_extern_c && d.qual->kind == SC_CLASS && !cx.explicit_spec)
        error_tok(d.tok, "a declaration of '%s' outside of its class must define it", d.name->s);
    } else {
      if (only_declares && starts_initializer(tok))
        s.is_extern = false;
      variable(&tok, tok, &s, &d);
      check_same_auto(&s, &d, &same);
    }
    if (!is(tok, T_COMMA))
      break;
    tok = tok->next;
  }
  return skip_tok(tok, T_SEMI);
}

Token *replay_declaration(Token *tok) {
  Scope *sc = skip_template_scopes(cx.scope);
  return sc->kind == SC_CLASS && cx.scope == sc ? member_declaration(tok, sc->cls) : top_declaration(tok);
}

static void declare_builtins(void) {
  static struct { char *name; Type **ty; } types[] = {{"__int128_t", &ty_int128}, {"__uint128_t", &ty_uint128},
                                                  {"_Float16", &ty_half[HALF_FLOAT16]},
                                                  {"__fp16", &ty_half[HALF_FP16]}, {"__bf16", &ty_half[HALF_BF16]}};
  size_t n = sizeof(types) / sizeof(*types) - (target.arch == ARCH_ARM64 ? 0 : 2);
  for (size_t i = 0; i < n; i++) {
    Decl *d = new_decl(D_TYPE, intern_name(types[i].name, strlen(types[i].name)), NULL, global_ns);
    d->ty = *types[i].ty;
    bind_decl(global_ns, d->name, d);
  }
  Decl *std = new_decl(D_NAMESPACE, intern_name("std", 3), NULL, global_ns);
  std_ns = dxw(std)->ns = new_scope(SC_NAMESPACE, global_ns, std->name);
  bind_decl(global_ns, std->name, std);
  Type *vp = pointer_to(ty_void);
  align_val_decl = new_decl(D_TYPE, intern_name("align_val_t", 11), NULL, std_ns);
  align_val_decl->is_tag = true;
  align_val_decl->ty = enum_type();
  align_val_decl->ty->decl = align_val_decl;
  align_val_decl->ty->is_scoped = true;
  dxw(align_val_decl)->ns = new_scope(SC_ENUM, std_ns, align_val_decl->name);
  set_enum_type(align_val_decl->ty, ty_uintptr);
  bind_decl(std_ns, align_val_decl->name, align_val_decl);
  for (int k = 0; k < 2; k++) {
    declare_builtin_function(operator_name(k ? T_NEW_ARRAY : T_NEW), vp, &ty_uintptr, 1);
    CxxFunc *d = declare_builtin_function(operator_name(k ? T_DELETE_ARRAY : T_DELETE), ty_void, &vp, 1);
    d->ty->is_noexcept = true;
    if (opt_cxx_version >= 201402) {
      Type *ps[] = {vp, ty_uintptr};
      declare_builtin_function(d->name, ty_void, ps, 2)->ty->is_noexcept = true;
    }
    if (opt_cxx_version >= 201703) {
      Type *a = align_val_decl->ty;
      Type *n2[] = {ty_uintptr, a}, *d2[] = {vp, a}, *d3[] = {vp, ty_uintptr, a};
      declare_builtin_function(operator_name(k ? T_NEW_ARRAY : T_NEW), vp, n2, 2);
      declare_builtin_function(d->name, ty_void, d2, 2)->ty->is_noexcept = true;
      declare_builtin_function(d->name, ty_void, d3, 3)->ty->is_noexcept = true;
    }
  }
  for (Decl *d = global_ns->decls; d; d = d->scope_next)
    d->is_builtin = true;
}

Obj *cxx_parse(Token *tok) {
  cxx_convert_tokens(tok);
#ifndef _WIN32
  // Instantiations nest deeply.
  struct rlimit stack;
  if (!getrlimit(RLIMIT_STACK, &stack) && stack.rlim_cur != RLIM_INFINITY && stack.rlim_cur < 128 << 20) {
    stack.rlim_cur = stack.rlim_max == RLIM_INFINITY ? 128 << 20 : MIN(stack.rlim_max, 128 << 20);
    setrlimit(RLIMIT_STACK, &stack);
  }
#endif
  parse_begin();
  error_context = print_instantiations;
  ty_auto = copy_type(ty_void);
  ty_decltype_auto = copy_type(ty_void);
  ty_auto->origin = ty_decltype_auto->origin = NULL;
  global_ns = new_scope(SC_NAMESPACE, NULL, NULL);
  cx.scope = global_ns;
  cx.seq_limit = cx.adl_limit = INT32_MAX;
  dependent_scope = new_scope(SC_TEMPLATE, NULL, NULL);
  dependent_scope->name = intern_name("a dependent type", 16);
  declare_builtins();
  while (tok->kind != TK_EOF)
    tok = top_declaration(tok);

  // Bodies that are used, what these use in turn, and vtables, which use the
  // virtual functions. Then the inline functions that nothing uses.
  for (int checked = 0, missing = 0, i = 0;
       i < nwork || emit_pending_vtables() || missing < nwanted || checked < ninline;) {
    if (i < nwork)
      ensure_body(work[i++]);
    else if (missing < nwanted)
      complete_static_member(wanted[missing++]);
    else if (checked < ninline)
      ensure_body(inline_fns[checked++]);
  }
  for (InitFn *f = init_fns; f; f = f->next)
    if (f->fn->is_definition)                 // runs after __attribute__((constructor))
      add_global(f->fn);
  finish_tls();
  finish_thunks();
  // One symbol stands for the constructor of whole objects and that of bases.
  // If another file has them, only the one that is meant may exist.
  for (Obj *o = globals_head; o; o = o->next) {
    CxxFunc *fn = o->fn;
    if (o->is_function && !o->is_definition && fn && fn->obj == o && fn->for_whole && !fn->for_base && !o->asm_name)
      o->asm_name = mangle_function(fn, fn->is_ctor ? "C1" : "D1");
  }
  return parse_end();
}
