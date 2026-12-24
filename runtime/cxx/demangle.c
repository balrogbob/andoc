// demangle.c - __cxa_demangle for the Itanium C++ ABI. The name is parsed into
// a tree and the tree printed, in the form that c++filt gives. Any input is
// safe: the depth of the tree, its size and the output are all bounded.
#include "cxxabi.h"

void *realloc(void *, size_t);

enum {
  MAX_DEPTH = 1024,        // of recursion, when parsing and when printing
  MAX_NODES = 1 << 17,
  MAX_OUTPUT = 1 << 20,
  MAX_STEPS = 1 << 21,     // of printing: substitutions can repeat a subtree
};

// What a node is; the comments give its members.
typedef enum {
  N_NAME,         // text
  N_SPECIAL,      // text, then a; b follows "-in-"
  N_QUAL_NAME,    // a::b
  N_LOCAL,        // a::b, a being a function
  N_TEMPLATE,     // a<list b>
  N_LIST,         // item a, rest b
  N_PACK,         // list a
  N_EXPANSION,    // pattern a
  N_PARAM_REF,    // template parameter num
  N_CTOR,         // of the class a
  N_DTOR,         // of the class a
  N_CONVERSION,   // operator a
  N_LITERAL_OP,   // operator"" a
  N_ABI_TAG,      // a[abi:b]
  N_LAMBDA,       // {lambda(list a)#num}
  N_UNNAMED,      // {unnamed type#num}
  N_BINDING,      // [list a]
  N_DEFAULT_ARG,  // {default arg#num}::a
  N_ENCODING,     // function a: name, return type b, parameters c, qualifiers num
  N_QUAL,         // a with the qualifiers num
  N_VENDOR_QUAL,  // a b
  N_SUFFIX,       // a followed by text
  N_POINTER,      // a*
  N_LREF,         // a&
  N_RREF,         // a&&
  N_MEMBER_PTR,   // b a::*
  N_ARRAY,        // b [a]
  N_VECTOR,       // b __vector(a)
  N_FUNCTION,     // return b, parameters c, qualifiers num, exception spec a
  N_NOEXCEPT,     // noexcept(a)
  N_THROW_SPEC,   // throw(list a)
  N_DECLTYPE,     // decltype (a)
  N_LITERAL,      // value text of type a; num: negative
  N_PARAM,        // {parm#num}, 0: this
  N_UNARY,        // text a
  N_POSTFIX,      // a text
  N_BINARY,       // a text b
  N_TERNARY,      // a ? b : c
  N_CALL,         // a(list b)
  N_CAST,         // (a)b, or (a)(list b) if num
  N_NAMED_CAST,   // text<a>(b)
  N_BRACED,       // a{list b}
  N_NEW,          // new a with placement list b, initializer list c
  N_FOLD,         // text, operands a and b; num: 'l', 'r', 'L' or 'R'
  N_SIZEOF_PACK,  // sizeof...(a)
  N_REQUIRES,     // the name a, constrained by b
} Kind;

enum { Q_RESTRICT = 1, Q_VOLATILE = 2, Q_CONST = 4, Q_LREF = 8, Q_RREF = 16 };

typedef struct Node {
  unsigned char kind;
  int num;
  const char *text;
  size_t len;
  struct Node *a, *b, *c;
} Node;

typedef struct Block {
  struct Block *next;
  int used;
  Node node[64];
} Block;

typedef struct {
  Node **at;
  size_t n, cap;
} Vec;

typedef struct {
  const char *p, *end;
  Block *blocks;
  int nodes, depth;
  bool nomem;
  Vec subs;               // substitution candidates
  int conversion;         // parsing the type of a conversion operator
  Node *constraint;       // the requires-clause of the template arguments
} Parser;

static Node *make(Parser *ps, Kind kind, Node *a, Node *b) {
  if (ps->nodes >= MAX_NODES)
    return NULL;
  if (!ps->blocks || ps->blocks->used == 64) {
    Block *k = malloc(sizeof *k);
    if (!k) {
      ps->nomem = true;
      return NULL;
    }
    k->next = ps->blocks;
    k->used = 0;
    ps->blocks = k;
  }
  Node *n = &ps->blocks->node[ps->blocks->used++];
  ps->nodes++;
  memset(n, 0, sizeof *n);
  n->kind = (unsigned char)kind;
  n->a = a;
  n->b = b;
  return n;
}

static Node *make_text(Parser *ps, Kind kind, const char *text, size_t len) {
  Node *n = make(ps, kind, NULL, NULL);
  if (n) {
    n->text = text;
    n->len = len;
  }
  return n;
}
static Node *name_of(Parser *ps, const char *s) { return make_text(ps, N_NAME, s, strlen(s)); }

// A node that needs its operand: none if the operand could not be parsed.
static Node *wrap(Parser *ps, Kind kind, Node *a) { return a ? make(ps, kind, a, NULL) : NULL; }
static Node *pair(Parser *ps, Kind kind, Node *a, Node *b) {
  return a && b ? make(ps, kind, a, b) : NULL;
}

static bool push(Parser *ps, Vec *v, Node *n) {
  if (!n)
    return false;
  if (v->n == v->cap) {
    size_t cap = v->cap ? v->cap * 2 : 32;
    Node **at = realloc(v->at, cap * sizeof *at);
    if (!at) {
      ps->nomem = true;
      return false;
    }
    v->at = at;
    v->cap = cap;
  }
  v->at[v->n++] = n;
  return true;
}

static char peek(const Parser *ps) { return ps->p < ps->end ? *ps->p : 0; }
static char peek2(const Parser *ps) { return ps->end - ps->p > 1 ? ps->p[1] : 0; }
static bool eat(Parser *ps, char c) {
  if (peek(ps) != c || !c)
    return false;
  ps->p++;
  return true;
}
static bool eat2(Parser *ps, const char *s) {
  if (peek(ps) != s[0] || peek2(ps) != s[1])
    return false;
  ps->p += 2;
  return true;
}
static bool digit(char c) { return c >= '0' && c <= '9'; }

// <number>, without its sign; -1 if there is none or it is absurd.
static long number(Parser *ps) {
  if (!digit(peek(ps)))
    return -1;
  long v = 0;
  while (digit(peek(ps))) {
    v = v * 10 + (*ps->p++ - '0');
    if (v > 1 << 28)
      return -1;
  }
  return v;
}
// [<number>] _, as in T_ and Ut_: no number is 0, a number n is n + 1.
static long index_(Parser *ps) {
  if (eat(ps, '_'))
    return 0;
  long n = number(ps);
  return n >= 0 && eat(ps, '_') ? n + 1 : -1;
}

static Node *type(Parser *ps);
static Node *expression(Parser *ps);
static Node *encoding(Parser *ps);
static Node *name(Parser *ps, bool tag, int *quals);
static Node *template_args(Parser *ps, bool tag);
static Node *template_arg(Parser *ps);
static Node *unqualified(Parser *ps, Node *scope);

// Items until `stop` (consumed), as a list in *out. False on a bad item.
static bool list_until(Parser *ps, char stop, Node *(*item)(Parser *), Node **out) {
  Node **tail = out;
  *out = NULL;
  while (!eat(ps, stop)) {
    Node *x = item(ps);
    Node *l = x ? make(ps, N_LIST, x, NULL) : NULL;
    if (!l)
      return false;
    *tail = l;
    tail = &l->b;
  }
  return true;
}

static Node *source_name(Parser *ps) {
  long n = number(ps);
  if (n <= 0 || n > ps->end - ps->p)
    return NULL;
  const char *s = ps->p;
  ps->p += n;
  if (n >= 10 && !strncmp(s, "_GLOBAL_", 8) && (s[8] == '.' || s[8] == '_' || s[8] == '$') &&
      s[9] == 'N')
    return name_of(ps, "(anonymous namespace)");
  return make_text(ps, N_NAME, s, (size_t)n);
}

static const struct Op {
  char code[3];
  char args;               // operands in an expression
  const char *name;
} ops[] = {
    {"aN", 2, "&="},  {"aS", 2, "="},       {"aa", 2, "&&"},  {"ad", 1, "&"},
    {"an", 2, "&"},   {"aw", 1, "co_await "}, {"cl", 2, "()"}, {"cm", 2, ","},
    {"co", 1, "~"},   {"dV", 2, "/="},      {"da", 1, "delete[] "}, {"de", 1, "*"},
    {"dl", 1, "delete "}, {"ds", 2, ".*"},  {"dt", 2, "."},   {"dv", 2, "/"},
    {"eO", 2, "^="},  {"eo", 2, "^"},       {"eq", 2, "=="},  {"ge", 2, ">="},
    {"gt", 2, ">"},   {"ix", 2, "[]"},      {"lS", 2, "<<="}, {"le", 2, "<="},
    {"ls", 2, "<<"},  {"lt", 2, "<"},       {"mI", 2, "-="},  {"mL", 2, "*="},
    {"mi", 2, "-"},   {"ml", 2, "*"},       {"mm", 1, "--"},  {"na", 3, "new[]"},
    {"ne", 2, "!="},  {"ng", 1, "-"},       {"nt", 1, "!"},   {"nw", 3, "new"},
    {"oR", 2, "|="},  {"oo", 2, "||"},      {"or", 2, "|"},   {"pL", 2, "+="},
    {"pl", 2, "+"},   {"pm", 2, "->*"},     {"pp", 1, "++"},  {"ps", 1, "+"},
    {"pt", 2, "->"},  {"qu", 3, "?"},       {"rM", 2, "%="},  {"rS", 2, ">>="},
    {"rm", 2, "%"},   {"rs", 2, ">>"},      {"ss", 2, "<=>"},
};

static const struct Op *find_op(const Parser *ps) {
  for (size_t i = 0; i < sizeof ops / sizeof *ops; i++)
    if (peek(ps) == ops[i].code[0] && peek2(ps) == ops[i].code[1])
      return &ops[i];
  return NULL;
}

// <operator-name>, as the name of a function.
static Node *operator_name(Parser *ps) {
  if (eat2(ps, "cv")) {
    ps->conversion++;
    Node *t = type(ps);
    ps->conversion--;
    return wrap(ps, N_CONVERSION, t);
  }
  if (eat2(ps, "li"))
    return wrap(ps, N_LITERAL_OP, source_name(ps));
  if (peek(ps) == 'v' && digit(peek2(ps))) {
    ps->p += 2;
    return wrap(ps, N_CONVERSION, source_name(ps));
  }
  const struct Op *op = find_op(ps);
  if (!op)
    return NULL;
  ps->p += 2;
  Node *n = name_of(ps, op->name);
  if (n)
    n->num = 1;            // an operator: printed after "operator"
  return n;
}

// <discriminator>, which is not printed.
static void discriminator(Parser *ps) {
  if (peek(ps) != '_')
    return;
  if (digit(peek2(ps))) {
    ps->p += 2;
  } else if (peek2(ps) == '_') {
    ps->p += 2;
    number(ps);
    eat(ps, '_');
  }
}

// The class's own name, for its constructors and destructor.
static Node *base_name(Node *n) {
  for (int i = 0; n && i < MAX_DEPTH; i++) {
    if (n->kind == N_QUAL_NAME || n->kind == N_LOCAL)
      n = n->b;
    else if (n->kind == N_TEMPLATE || n->kind == N_ABI_TAG)
      n = n->a;
    else
      return n;
  }
  return n;
}

// A closure's or unnamed type: Ut [n] _ or Ul <types> E [n] _.
static Node *unnamed(Parser *ps) {
  Node *n;
  if (eat2(ps, "Ut")) {
    n = make(ps, N_UNNAMED, NULL, NULL);
  } else if (eat2(ps, "Ul")) {
    Node *params;
    bool ok = list_until(ps, 'E', type, &params);
    n = ok && params ? make(ps, N_LAMBDA, params, NULL) : NULL;
  } else {
    return NULL;
  }
  long i = index_(ps);
  if (!n || i < 0)
    return NULL;
  n->num = (int)i + 1;
  return n;
}

// <unqualified-name> with its ABI tags; scope is what it is a member of.
static Node *unqualified(Parser *ps, Node *scope) {
  Node *n;
  char c = peek(ps);
  if (digit(c)) {
    n = source_name(ps);
  } else if (c == 'L') {   // local to the file
    ps->p++;
    n = source_name(ps);
    discriminator(ps);
  } else if (c == 'C') {
    ps->p++;
    bool inherited = eat(ps, 'I');
    if (!scope || peek(ps) < '1' || peek(ps) > '5')
      return NULL;
    ps->p++;
    // An inheriting constructor is named after the class it comes from.
    if (inherited && !(scope = type(ps)))
      return NULL;
    n = wrap(ps, N_CTOR, base_name(scope));
  } else if (c == 'D' && peek2(ps) >= '0' && peek2(ps) <= '5') {
    ps->p += 2;
    n = wrap(ps, N_DTOR, base_name(scope));
  } else if (eat2(ps, "DC")) {
    Node *names;
    n = list_until(ps, 'E', source_name, &names) && names ? make(ps, N_BINDING, names, NULL)
                                                          : NULL;
  } else if (c == 'U') {
    n = unnamed(ps);
  } else {
    n = operator_name(ps);
  }
  while (n && eat(ps, 'B'))
    n = pair(ps, N_ABI_TAG, n, source_name(ps));
  return n;
}

// S_, S<seq>_ and the abbreviations of std's names.
static Node *substitution(Parser *ps) {
  if (!eat(ps, 'S'))
    return NULL;
  char c = peek(ps);
  if (c == '_' || digit(c) || (c >= 'A' && c <= 'Z')) {
    size_t id = 0;
    if (c != '_') {
      for (; digit(c) || (c >= 'A' && c <= 'Z'); c = peek(ps)) {
        id = id * 36 + (size_t)(digit(c) ? c - '0' : c - 'A' + 10);
        if (id > ps->subs.n)
          return NULL;
        ps->p++;
      }
      id++;
    }
    return eat(ps, '_') && id < ps->subs.n ? ps->subs.at[id] : NULL;
  }
  static const struct {
    char code;
    const char *brief, *full, *base;
  } std_names[] = {
      {'t', "std", "std", "std"},
      {'a', "std::allocator", "std::allocator", "allocator"},
      {'b', "std::basic_string", "std::basic_string", "basic_string"},
      {'s', "std::string",
       "std::basic_string<char, std::char_traits<char>, std::allocator<char> >",
       "basic_string"},
      {'i', "std::istream", "std::basic_istream<char, std::char_traits<char> >",
       "basic_istream"},
      {'o', "std::ostream", "std::basic_ostream<char, std::char_traits<char> >",
       "basic_ostream"},
      {'d', "std::iostream", "std::basic_iostream<char, std::char_traits<char> >",
       "basic_iostream"},
  };
  for (size_t i = 0; i < sizeof std_names / sizeof *std_names; i++)
    if (std_names[i].code == c) {
      ps->p++;
      // The constructors and destructor are named after the template.
      if (peek(ps) == 'C' || peek(ps) == 'D') {
        Node *full = name_of(ps, std_names[i].full);
        if (full)
          full->a = name_of(ps, std_names[i].base);
        return full;
      }
      Node *n = name_of(ps, std_names[i].brief);
      if (n && c != 't')
        n->a = name_of(ps, std_names[i].base);
      while (n && eat(ps, 'B')) {
        n = pair(ps, N_ABI_TAG, n, source_name(ps));
        push(ps, &ps->subs, n);
      }
      return n;
    }
  return NULL;
}

// T [<number>] _. What it stands for is known when printing: a substitution
// can bring it into another template's arguments.
static Node *template_param(Parser *ps) {
  if (!eat(ps, 'T'))
    return NULL;
  long i = index_(ps);
  Node *n = i < 0 ? NULL : make(ps, N_PARAM_REF, NULL, NULL);
  if (n)
    n->num = (int)i;
  return n;
}

// I <template-arg>+ E. With tag, these belong to the name of an encoding.
static Node *template_args(Parser *ps, bool tag) {
  if (!eat(ps, 'I'))
    return NULL;
  // They are not part of a conversion operator's type.
  int conversion = ps->conversion;
  ps->conversion = 0;
  Node *args = NULL, **tail = &args;
  bool ok = true;
  while (ok && !eat(ps, 'E')) {
    if (eat(ps, 'Q')) {    // after the arguments: their constraint
      Node *constraint = expression(ps);
      if (tag)
        ps->constraint = constraint;
      ok = constraint && eat(ps, 'E');
      break;
    }
    Node *l = wrap(ps, N_LIST, template_arg(ps));
    if (l) {
      *tail = l;
      tail = &l->b;
    }
    ok = l != NULL;
  }
  ps->conversion = conversion;
  if (!ok)
    return NULL;
  if (!args)
    args = make(ps, N_LIST, NULL, NULL);
  return args;
}

static Node *template_arg(Parser *ps) {
  if (++ps->depth > MAX_DEPTH)
    return NULL;
  Node *n;
  if (eat(ps, 'X')) {
    n = expression(ps);
    if (!eat(ps, 'E'))
      n = NULL;
  } else if (eat(ps, 'J')) {
    Node *items;
    n = list_until(ps, 'E', template_arg, &items) ? make(ps, N_PACK, items, NULL) : NULL;
  } else if (peek(ps) == 'L') {
    n = expression(ps);
  } else {
    n = type(ps);
  }
  ps->depth--;
  return n;
}

// N [<qualifiers>] [<ref>] <prefix> <unqualified-name> E
static Node *nested_name(Parser *ps, bool tag, int *quals) {
  int q = 0;
  if (eat(ps, 'r'))
    q |= Q_RESTRICT;
  if (eat(ps, 'V'))
    q |= Q_VOLATILE;
  if (eat(ps, 'K'))
    q |= Q_CONST;
  if (eat(ps, 'R'))
    q |= Q_LREF;
  else if (eat(ps, 'O'))
    q |= Q_RREF;
  if (quals)
    *quals = q;
  Node *n = NULL;
  bool added = false;      // the last step made a substitution candidate
  while (!eat(ps, 'E')) {
    char c = peek(ps);
    added = false;
    if (c == 'M' && n) {   // the scope of a member's initializer
      ps->p++;
      added = true;
      continue;
    }
    if (c == 'I') {
      if (!n || n->kind == N_TEMPLATE)
        return NULL;
      n = pair(ps, N_TEMPLATE, n, template_args(ps, tag));
    } else if (c == 'S' && !n) {
      n = substitution(ps);
      if (!n)
        return NULL;
      continue;
    } else if (c == 'T' && !n) {
      n = template_param(ps);
    } else if (c == 'D' && (peek2(ps) == 't' || peek2(ps) == 'T') && !n) {
      n = type(ps);
      if (!n)
        return NULL;
      continue;
    } else {
      Node *u = unqualified(ps, n);
      n = !u ? NULL : n ? make(ps, N_QUAL_NAME, n, u) : u;
    }
    if (!push(ps, &ps->subs, n))
      return NULL;
    added = true;
  }
  // The complete name is no candidate here (a type adds it itself).
  if (added && ps->subs.n)
    ps->subs.n--;
  return n;
}

// Z <encoding> E <entity> [<discriminator>]
static Node *local_name(Parser *ps, bool tag, int *quals) {
  if (!eat(ps, 'Z'))
    return NULL;
  Node *function = encoding(ps);
  if (!function || !eat(ps, 'E'))
    return NULL;
  // The function's return type is not printed.
  if (function->kind == N_ENCODING)
    function->b = NULL;
  Node *entity;
  if (eat(ps, 's')) {
    discriminator(ps);
    entity = name_of(ps, "string literal");
  } else if (eat(ps, 'd')) {
    long i = index_(ps);
    if (i < 0)
      return NULL;
    entity = wrap(ps, N_DEFAULT_ARG, name(ps, tag, quals));
    if (entity)
      entity->num = (int)i + 1;
  } else {
    entity = name(ps, tag, quals);
    discriminator(ps);
  }
  return pair(ps, N_LOCAL, function, entity);
}

static Node *name(Parser *ps, bool tag, int *quals) {
  if (++ps->depth > MAX_DEPTH)
    return NULL;
  Node *n;
  char c = peek(ps);
  if (c == 'N') {
    ps->p++;
    n = nested_name(ps, tag, quals);
  } else if (c == 'Z') {
    n = local_name(ps, tag, quals);
  } else {
    bool subst = c == 'S' && peek2(ps) != 't';
    if (subst) {
      n = substitution(ps);
    } else if (eat2(ps, "St")) {
      n = pair(ps, N_QUAL_NAME, name_of(ps, "std"), unqualified(ps, NULL));
    } else {
      n = unqualified(ps, NULL);
    }
    if (n && peek(ps) == 'I') {
      if (!subst && !push(ps, &ps->subs, n))
        n = NULL;
      n = pair(ps, N_TEMPLATE, n, template_args(ps, tag));
    } else if (subst) {
      n = NULL;            // a substitution is no name by itself
    }
  }
  ps->depth--;
  return n;
}

static Node *function_type(Parser *ps, int quals, Node *spec) {
  if (!eat(ps, 'F'))
    return NULL;
  eat(ps, 'Y');            // extern "C"
  Node *f = make(ps, N_FUNCTION, spec, type(ps));
  if (!f || !f->b)
    return NULL;
  Node **tail = &f->c;
  for (;;) {
    if (eat(ps, 'E'))
      break;
    if (eat2(ps, "RE")) {
      quals |= Q_LREF;
      break;
    }
    if (eat2(ps, "OE")) {
      quals |= Q_RREF;
      break;
    }
    Node *l = wrap(ps, N_LIST, type(ps));
    if (!l)
      return NULL;
    *tail = l;
    tail = &l->b;
  }
  f->num = quals;
  return f;
}

static const char *builtin(char c) {
  switch (c) {
  case 'v': return "void";
  case 'w': return "wchar_t";
  case 'b': return "bool";
  case 'c': return "char";
  case 'a': return "signed char";
  case 'h': return "unsigned char";
  case 's': return "short";
  case 't': return "unsigned short";
  case 'i': return "int";
  case 'j': return "unsigned int";
  case 'l': return "long";
  case 'm': return "unsigned long";
  case 'x': return "long long";
  case 'y': return "unsigned long long";
  case 'n': return "__int128";
  case 'o': return "unsigned __int128";
  case 'f': return "float";
  case 'd': return "double";
  case 'e': return "long double";
  case 'g': return "__float128";
  case 'z': return "...";
  }
  return NULL;
}

// The types that start with D.
static Node *d_type(Parser *ps, bool *candidate) {
  const char *s = NULL;
  switch (peek2(ps)) {
  case 'a': s = "auto"; break;
  case 'c': s = "decltype(auto)"; break;
  case 'n': s = "decltype(nullptr)"; break;
  case 'i': s = "char32_t"; break;
  case 's': s = "char16_t"; break;
  case 'u': s = "char8_t"; break;
  case 'h': s = "half"; break;
  case 'f': s = "decimal32"; break;
  case 'd': s = "decimal64"; break;
  case 'e': s = "decimal128"; break;
  }
  if (s) {
    ps->p += 2;
    *candidate = false;
    return name_of(ps, s);
  }
  if (eat2(ps, "Dp"))
    return wrap(ps, N_EXPANSION, type(ps));
  if (eat2(ps, "Dt") || eat2(ps, "DT")) {
    Node *n = wrap(ps, N_DECLTYPE, expression(ps));
    return eat(ps, 'E') ? n : NULL;
  }
  if (eat2(ps, "Do"))
    return function_type(ps, 0, name_of(ps, "noexcept"));
  if (eat2(ps, "DO")) {
    Node *spec = wrap(ps, N_NOEXCEPT, expression(ps));
    return spec && eat(ps, 'E') ? function_type(ps, 0, spec) : NULL;
  }
  if (eat2(ps, "Dw")) {
    Node *types;
    if (!list_until(ps, 'E', type, &types) || !types)
      return NULL;
    Node *spec = wrap(ps, N_THROW_SPEC, types);
    return spec ? function_type(ps, 0, spec) : NULL;
  }
  if (eat2(ps, "Dx"))
    return function_type(ps, 0, name_of(ps, "transaction_safe"));
  if (eat2(ps, "Dv")) {
    Node *dim;
    if (eat(ps, '_')) {
      dim = expression(ps);
    } else {
      const char *d = ps->p;
      dim = number(ps) < 0 ? NULL : make_text(ps, N_NAME, d, (size_t)(ps->p - d));
    }
    return dim && eat(ps, '_') ? pair(ps, N_VECTOR, dim, type(ps)) : NULL;
  }
  if (eat2(ps, "DF")) {   // _Float<n>, _Float<n>x and std::bfloat16_t
    const char *d = ps->p;
    if (number(ps) < 0)
      return NULL;
    size_t len = (size_t)(ps->p - d);
    Node *n;
    if (eat(ps, 'b')) {
      n = name_of(ps, "std::bfloat16_t");
    } else {
      char x = eat(ps, 'x') ? 'x' : 0;
      if (!x && !eat(ps, '_'))
        return NULL;
      n = make_text(ps, N_NAME, d, len);
      n = wrap(ps, N_SUFFIX, n);
      if (n) {
        n->num = x ? 2 : 1;
      }
    }
    *candidate = false;
    return n;
  }
  return NULL;
}

static Node *type_inner(Parser *ps) {
  bool candidate = true;
  Node *n = NULL;
  char c = peek(ps);
  const char *s = builtin(c);
  if (s) {
    ps->p++;
    return name_of(ps, s);
  }
  switch (c) {
  case 'r':
  case 'V':
  case 'K': {
    int q = 0;
    if (eat(ps, 'r'))
      q |= Q_RESTRICT;
    if (eat(ps, 'V'))
      q |= Q_VOLATILE;
    if (eat(ps, 'K'))
      q |= Q_CONST;
    if (peek(ps) == 'F') {
      n = function_type(ps, q, NULL);
    } else {
      n = wrap(ps, N_QUAL, type(ps));
      if (n)
        n->num = q;
    }
    break;
  }
  case 'P':
    ps->p++;
    n = wrap(ps, N_POINTER, type(ps));
    break;
  case 'R':
    ps->p++;
    n = wrap(ps, N_LREF, type(ps));
    break;
  case 'O':
    ps->p++;
    n = wrap(ps, N_RREF, type(ps));
    break;
  case 'C':
  case 'G':
    ps->p++;
    n = wrap(ps, N_SUFFIX, type(ps));
    if (n)
      n->num = c == 'C' ? 3 : 4;
    break;
  case 'F':
    n = function_type(ps, 0, NULL);
    break;
  case 'A': {
    ps->p++;
    Node *dim;
    if (digit(peek(ps))) {
      const char *d = ps->p;
      number(ps);
      dim = make_text(ps, N_NAME, d, (size_t)(ps->p - d));
    } else if (peek(ps) == '_') {
      dim = name_of(ps, "");
    } else {
      dim = expression(ps);
    }
    n = dim && eat(ps, '_') ? pair(ps, N_ARRAY, dim, type(ps)) : NULL;
    break;
  }
  case 'M': {
    ps->p++;
    Node *cls = type(ps);
    n = cls ? pair(ps, N_MEMBER_PTR, cls, type(ps)) : NULL;
    break;
  }
  case 'T':
    // Ts, Tu and Te only spell out what kind of type is meant.
    if (peek2(ps) == 's' || peek2(ps) == 'u' || peek2(ps) == 'e') {
      ps->p += 2;
      n = name(ps, false, NULL);
      break;
    }
    n = template_param(ps);
    if (n && peek(ps) == 'I' && !ps->conversion) {
      if (!push(ps, &ps->subs, n))
        return NULL;
      n = pair(ps, N_TEMPLATE, n, template_args(ps, false));
    } else if (n && peek(ps) == 'I') {
      // cv T_ I...E: the arguments belong to the operator unless more follow.
      const char *save = ps->p;
      size_t nsubs = ps->subs.n;
      Node *args = template_args(ps, false);
      if (args && peek(ps) == 'I') {
        if (!push(ps, &ps->subs, n))
          return NULL;
        n = pair(ps, N_TEMPLATE, n, args);
      } else {
        ps->p = save;
        ps->subs.n = nsubs;
      }
    }
    break;
  case 'D':
    n = d_type(ps, &candidate);
    break;
  case 'U':
    if (peek2(ps) == 't' || peek2(ps) == 'l') {
      n = name(ps, false, NULL);
    } else {
      ps->p++;
      Node *q = source_name(ps);
      if (q && peek(ps) == 'I')
        q = pair(ps, N_TEMPLATE, q, template_args(ps, false));
      n = q ? pair(ps, N_VENDOR_QUAL, type(ps), q) : NULL;
    }
    break;
  case 'u':
    ps->p++;
    n = source_name(ps);
    if (n && peek(ps) == 'I')
      n = pair(ps, N_TEMPLATE, n, template_args(ps, false));
    break;
  case 'S':
    if (peek2(ps) != 't') {
      n = substitution(ps);
      if (n && peek(ps) == 'I')
        n = pair(ps, N_TEMPLATE, n, template_args(ps, false));
      else
        candidate = false;
      break;
    }
    n = name(ps, false, NULL);
    break;
  default:
    n = name(ps, false, NULL);
    break;
  }
  if (n && candidate && !push(ps, &ps->subs, n))
    return NULL;
  return n;
}

static Node *type(Parser *ps) {
  if (++ps->depth > MAX_DEPTH)
    return NULL;
  Node *n = type_inner(ps);
  ps->depth--;
  return n;
}

// <simple-id>: a source name with its template arguments, if any.
static Node *simple_id(Parser *ps) {
  Node *n = source_name(ps);
  if (n && peek(ps) == 'I')
    n = pair(ps, N_TEMPLATE, n, template_args(ps, false));
  return n;
}

// The name after sr: a simple-id, an operator or a destructor.
static Node *base_unresolved(Parser *ps) {
  Node *n;
  if (digit(peek(ps))) {
    n = source_name(ps);
  } else if (eat2(ps, "dn")) {
    Node *t = digit(peek(ps)) ? simple_id(ps) : type(ps);
    return wrap(ps, N_DTOR, t);
  } else {
    eat2(ps, "on");
    n = operator_name(ps);
  }
  if (n && peek(ps) == 'I')
    n = pair(ps, N_TEMPLATE, n, template_args(ps, false));
  return n;
}

static Node *unresolved_name(Parser *ps) {
  if (eat2(ps, "gs")) {
    Node *n = expression(ps);
    return n ? pair(ps, N_QUAL_NAME, name_of(ps, ""), n) : NULL;
  }
  if (!eat2(ps, "sr"))
    return base_unresolved(ps);
  Node *scope;
  if (digit(peek(ps))) {
    // Levels of a qualified name, up to E.
    scope = simple_id(ps);
    while (scope && digit(peek(ps)))
      scope = pair(ps, N_QUAL_NAME, scope, simple_id(ps));
    if (scope && !eat(ps, 'E'))
      return NULL;
  } else {
    scope = type(ps);
  }
  Node *n = scope ? base_unresolved(ps) : NULL;
  // The template arguments are those of the whole qualified name.
  if (n && n->kind == N_TEMPLATE) {
    n->a = pair(ps, N_QUAL_NAME, scope, n->a);
    return n->a ? n : NULL;
  }
  return pair(ps, N_QUAL_NAME, scope, n);
}

// L <type> <value> E and L <encoding> E.
static Node *literal(Parser *ps) {
  if (!eat(ps, 'L'))
    return NULL;
  if (eat2(ps, "_Z") || eat(ps, 'Z')) {
    Node *e = encoding(ps);
    return e && eat(ps, 'E') ? e : NULL;
  }
  Node *t = type(ps);
  if (!t)
    return NULL;
  bool negative = eat(ps, 'n');
  const char *v = ps->p;
  while (ps->p < ps->end && *ps->p != 'E')
    ps->p++;
  Node *n = make_text(ps, N_LITERAL, v, (size_t)(ps->p - v));
  if (!n || !eat(ps, 'E'))
    return NULL;
  n->a = t;
  n->num = negative;
  return n;
}

static Node *fold(Parser *ps) {
  int kind = ps->p[1];
  ps->p += 2;
  const struct Op *op = find_op(ps);
  if (!op)
    return NULL;
  ps->p += 2;
  Node *n = make_text(ps, N_FOLD, op->name, strlen(op->name));
  if (!n)
    return NULL;
  n->num = kind;
  n->a = expression(ps);
  if (kind == 'L' || kind == 'R') {
    n->b = expression(ps);
    if (!n->b)
      return NULL;
  }
  return n->a ? n : NULL;
}

static Node *expression_inner(Parser *ps) {
  char c = peek(ps), d = peek2(ps);
  if (c == 'L')
    return literal(ps);
  if (c == 'T')
    return template_param(ps);
  if (c == 'f' && (d == 'p' || (d == 'L' && ps->end - ps->p > 2 && digit(ps->p[2])))) {
    ps->p += 2;
    if (d == 'L') {       // of an outer function: its level is not printed
      number(ps);
      if (!eat(ps, 'p'))
        return NULL;
    }
    long i = 0;
    if (!eat(ps, 'T')) {
      eat(ps, 'r');
      eat(ps, 'V');
      eat(ps, 'K');
      i = index_(ps);
      if (i < 0)
        return NULL;
      i++;
    }
    Node *n = make(ps, N_PARAM, NULL, NULL);
    if (n)
      n->num = (int)i;
    return n;
  }
  if (c == 'f' && (d == 'l' || d == 'r' || d == 'L' || d == 'R'))
    return fold(ps);
  if (digit(c) || (c == 'o' && d == 'n') || (c == 'd' && d == 'n') || (c == 's' && d == 'r') ||
      (c == 'g' && d == 's'))
    return unresolved_name(ps);
  if (eat2(ps, "cl")) {
    Node *f = expression(ps), *args;
    if (!f || !list_until(ps, 'E', expression, &args))
      return NULL;
    return make(ps, N_CALL, f, args);
  }
  if (eat2(ps, "cv")) {
    Node *t = type(ps);
    if (!t)
      return NULL;
    Node *n;
    if (eat(ps, '_')) {
      Node *args;
      if (!list_until(ps, 'E', expression, &args))
        return NULL;
      n = make(ps, N_CAST, t, args);
      if (n)
        n->num = 1;
    } else {
      n = pair(ps, N_CAST, t, expression(ps));
    }
    return n;
  }
  if (eat2(ps, "tl") || eat2(ps, "il")) {
    Node *t = NULL, *items;
    if (c == 't' && !(t = type(ps)))
      return NULL;
    return list_until(ps, 'E', expression, &items) ? make(ps, N_BRACED, t, items) : NULL;
  }
  const char *cast = c == 'd' && d == 'c'   ? "dynamic_cast"
                     : c == 's' && d == 'c' ? "static_cast"
                     : c == 'c' && d == 'c' ? "const_cast"
                     : c == 'r' && d == 'c' ? "reinterpret_cast"
                                            : NULL;
  if (cast) {
    ps->p += 2;
    Node *t = type(ps);
    Node *n = t ? pair(ps, N_NAMED_CAST, t, expression(ps)) : NULL;
    if (n) {
      n->text = cast;
      n->len = strlen(cast);
    }
    return n;
  }
  // Operators on a type, and the other unary forms.
  static const struct {
    char code[3];
    char on_type;
    const char *text;
  } unary[] = {
      {"st", 1, "sizeof "}, {"at", 1, "alignof "}, {"ti", 1, "typeid "},
      {"sz", 0, "sizeof "}, {"az", 0, "alignof "}, {"te", 0, "typeid "},
      {"nx", 0, "noexcept "}, {"tw", 0, "throw "},
  };
  for (size_t i = 0; i < sizeof unary / sizeof *unary; i++)
    if (c == unary[i].code[0] && d == unary[i].code[1]) {
      ps->p += 2;
      Node *n = wrap(ps, N_UNARY, unary[i].on_type ? type(ps) : expression(ps));
      if (n) {
        n->text = unary[i].text;
        n->len = strlen(unary[i].text);
        n->num = unary[i].on_type;
      }
      return n;
    }
  if (eat2(ps, "tr"))
    return name_of(ps, "throw");
  if (eat2(ps, "sp"))
    return wrap(ps, N_EXPANSION, expression(ps));
  if (eat2(ps, "sZ"))
    return wrap(ps, N_SIZEOF_PACK, peek(ps) == 'T' ? template_param(ps) : expression(ps));
  if (eat2(ps, "sP")) {
    Node *items;
    if (!list_until(ps, 'E', template_arg, &items))
      return NULL;
    Node *pack = make(ps, N_PACK, items, NULL);
    return wrap(ps, N_SIZEOF_PACK, pack);
  }
  const struct Op *op = find_op(ps);
  if (!op)
    return NULL;
  ps->p += 2;
  Node *n = NULL;
  if (op->code[0] == 'n' && (op->code[1] == 'w' || op->code[1] == 'a')) {
    Node *placement, *init = NULL;
    if (!list_until(ps, '_', expression, &placement))
      return NULL;
    Node *t = type(ps);
    bool has_init = eat2(ps, "pi");
    if (!t || (has_init ? !list_until(ps, 'E', expression, &init) : !eat(ps, 'E')))
      return NULL;
    n = make(ps, N_NEW, t, placement);
    if (n) {
      n->c = init;
      n->num = has_init;
    }
  } else if (op->args == 1) {
    // pp_ and mm_ are the prefix forms.
    Kind k = (op->code[0] == 'p' && op->code[1] == 'p') || (op->code[0] == 'm' && op->code[1] == 'm')
                 ? (eat(ps, '_') ? N_UNARY : N_POSTFIX)
                 : N_UNARY;
    n = wrap(ps, k, expression(ps));
  } else if (op->args == 2) {
    Node *left = expression(ps);
    Node *right = !left ? NULL
                  : op->code[1] == 't' && (op->code[0] == 'd' || op->code[0] == 'p')
                      ? base_unresolved(ps)
                      : expression(ps);
    n = pair(ps, N_BINARY, left, right);
  } else {
    Node *x = expression(ps);
    Node *y = x ? expression(ps) : NULL;
    n = pair(ps, N_TERNARY, x, y);
    if (n && !(n->c = expression(ps)))
      n = NULL;
  }
  if (n) {
    n->text = op->name;
    n->len = strlen(op->name);
  }
  return n;
}

static Node *expression(Parser *ps) {
  if (++ps->depth > MAX_DEPTH)
    return NULL;
  Node *n = expression_inner(ps);
  ps->depth--;
  return n;
}

// T <call-offset> and the other special names.
static bool call_offset(Parser *ps) {
  if (eat(ps, 'h')) {
    eat(ps, 'n');
    return number(ps) >= 0 && eat(ps, '_');
  }
  if (!eat(ps, 'v'))
    return false;
  eat(ps, 'n');
  if (number(ps) < 0 || !eat(ps, '_'))
    return false;
  eat(ps, 'n');
  return number(ps) >= 0 && eat(ps, '_');
}

static Node *special(Parser *ps, const char *text, Node *of) {
  Node *n = wrap(ps, N_SPECIAL, of);
  if (n) {
    n->text = text;
    n->len = strlen(text);
  }
  return n;
}

static Node *special_name(Parser *ps) {
  if (eat2(ps, "TV"))
    return special(ps, "vtable for ", type(ps));
  if (eat2(ps, "TT"))
    return special(ps, "VTT for ", type(ps));
  if (eat2(ps, "TI"))
    return special(ps, "typeinfo for ", type(ps));
  if (eat2(ps, "TS"))
    return special(ps, "typeinfo name for ", type(ps));
  if (eat2(ps, "TH"))
    return special(ps, "TLS init function for ", name(ps, false, NULL));
  if (eat2(ps, "TW"))
    return special(ps, "TLS wrapper function for ", name(ps, false, NULL));
  if (eat2(ps, "TA"))
    return special(ps, "template parameter object for ", template_arg(ps));
  if (eat2(ps, "GV"))
    return special(ps, "guard variable for ", name(ps, false, NULL));
  if (eat2(ps, "GR")) {
    Node *of = name(ps, false, NULL);
    // [<seq-id>] _ : base 36, and nothing means 0.
    long i = 0;
    if (!eat(ps, '_')) {
      for (char c = peek(ps); digit(c) || (c >= 'A' && c <= 'Z'); c = peek(ps)) {
        i = i * 36 + (digit(c) ? c - '0' : c - 'A' + 10);
        if (i > 1 << 20)
          return NULL;
        ps->p++;
      }
      if (!eat(ps, '_'))
        return NULL;
      i++;
    }
    Node *n = special(ps, "reference temporary #", of);
    if (n)
      n->num = (int)i + 1;
    return n;
  }
  if (eat2(ps, "GT")) {
    bool safe = !eat(ps, 'n');
    if (safe && !eat(ps, 't'))
      return NULL;
    return special(ps, safe ? "transaction clone for " : "non-transaction clone for ",
                   encoding(ps));
  }
  if (eat2(ps, "TC")) {
    Node *derived = type(ps);
    if (!derived || number(ps) < 0 || !eat(ps, '_'))
      return NULL;
    Node *n = special(ps, "construction vtable for ", type(ps));
    if (n)
      n->b = derived;
    return n;
  }
  if (eat2(ps, "Tc")) {
    if (!call_offset(ps) || !call_offset(ps))
      return NULL;
    return special(ps, "covariant return thunk to ", encoding(ps));
  }
  if (eat(ps, 'T')) {
    const char *text = peek(ps) == 'v' ? "virtual thunk to " : "non-virtual thunk to ";
    return call_offset(ps) ? special(ps, text, encoding(ps)) : NULL;
  }
  return NULL;
}

// Whether a function's name is one that is preceded by its return type.
static bool has_return_type(const Node *n) {
  for (int i = 0; n && i < MAX_DEPTH; i++) {
    if (n->kind == N_LOCAL)
      n = n->b;
    else if (n->kind == N_ABI_TAG)
      n = n->a;
    else
      break;
  }
  if (!n || n->kind != N_TEMPLATE)
    return false;
  const Node *t = n->a;
  for (int i = 0; t && i < MAX_DEPTH; i++) {
    if (t->kind == N_QUAL_NAME)
      t = t->b;
    else if (t->kind == N_ABI_TAG)
      t = t->a;
    else
      return t->kind != N_CTOR && t->kind != N_DTOR && t->kind != N_CONVERSION;
  }
  return false;
}

static Node *encoding(Parser *ps) {
  if (++ps->depth > MAX_DEPTH)
    return NULL;
  Node *n;
  if (peek(ps) == 'T' || peek(ps) == 'G') {
    n = special_name(ps);
  } else {
    int quals = 0;
    Node *outer = ps->constraint;
    ps->constraint = NULL;
    n = name(ps, true, &quals);
    Node *constraint = ps->constraint;
    ps->constraint = outer;
    char c = peek(ps);
    if (n && c && c != 'E' && c != '.' && c != '_') {
      Node *f = make(ps, N_ENCODING, n, NULL);
      if (f && has_return_type(n))
        f->b = type(ps);
      if (f && (!has_return_type(n) || f->b)) {
        f->num = quals;
        Node **tail = &f->c;
        do {
          Node *l = wrap(ps, N_LIST, type(ps));
          if (!l) {
            f = NULL;
            break;
          }
          *tail = l;
          tail = &l->b;
          c = peek(ps);
        } while (c && c != 'E' && c != '.' && c != '_' && c != 'Q');
        if (f && eat(ps, 'Q'))
          constraint = expression(ps), f = constraint ? f : NULL;
        if (f && constraint && !(f->a = pair(ps, N_REQUIRES, f->a, constraint)))
          f = NULL;
        n = f;
      } else {
        n = NULL;
      }
    }
  }
  ps->depth--;
  return n;
}

// Printing.

// The template arguments that parameters refer to, innermost first.
typedef struct Scope {
  Node *args;
  const struct Scope *up;
} Scope;

typedef struct {
  char *at;
  size_t n, cap;
  int depth, steps;
  const Scope *scope;
  int lambda;              // printing a closure's signature
  int pack;                // element of the packs to print, or -1: all of them
  bool skipped;            // the last item of a list printed nothing
  bool failed, nomem;
} Out;

static void put(Out *o, const char *s, size_t len) {
  if (o->failed || !len)
    return;
  if (len > MAX_OUTPUT - o->n) {
    o->failed = true;
    return;
  }
  if (o->n + len + 1 > o->cap) {
    size_t cap = o->cap ? o->cap : 64;
    while (cap < o->n + len + 1)
      cap *= 2;
    char *at = realloc(o->at, cap);
    if (!at) {
      o->failed = o->nomem = true;
      return;
    }
    o->at = at;
    o->cap = cap;
  }
  memcpy(o->at + o->n, s, len);
  o->n += len;
  o->skipped = false;
}
static void str(Out *o, const char *s) { put(o, s, strlen(s)); }
static char last(const Out *o) { return o->n ? o->at[o->n - 1] : 0; }
static void num(Out *o, long v) {
  char buf[24];
  int i = sizeof buf;
  do
    buf[--i] = (char)('0' + v % 10);
  while (v /= 10);
  put(o, buf + i, sizeof buf - i);
}

static void left(Out *o, Node *n);
static void right(Out *o, Node *n);
static void print(Out *o, Node *n) {
  left(o, n);
  right(o, n);
}

// Counts a visit of n; false if printing has to stop.
static bool enter(Out *o, Node *n) {
  if (o->failed || !n || o->depth >= MAX_DEPTH || ++o->steps > MAX_STEPS) {
    o->failed = true;
    return false;
  }
  o->depth++;
  return true;
}

static Node *pack_item(Node *pack, int i) {
  Node *l = pack->a;
  while (l && i-- > 0)
    l = l->b;
  return l ? l->a : NULL;
}

// What a type is, looking through parameters and pack elements.
// The template argument that a parameter refers to here, or NULL.
static Node *argument(const Out *o, const Node *param) {
  if (o->lambda || !o->scope)
    return NULL;
  Node *l = o->scope->args;
  for (int i = param->num; l && i > 0; i--)
    l = l->b;
  return l ? l->a : NULL;
}
// What it stands for: of a pack, one element while that is being expanded.
static Node *referred(const Out *o, const Node *param) {
  Node *a = argument(o, param);
  return a && a->kind == N_PACK && o->pack >= 0 ? pack_item(a, o->pack) : a;
}
// What a type is, looking through parameters.
static Node *resolve(Out *o, Node *n) {
  for (int i = 0; n && i < 64 && n->kind == N_PARAM_REF && !o->lambda; i++) {
    Node *a = referred(o, n);
    if (!a)
      break;
    n = a;
  }
  return n;
}
// The array or function type that a declarator has to wrap, if it is one.
static Node *compound(Out *o, Node *n) {
  for (int i = 0; i < 64; i++) {
    n = resolve(o, n);
    if (!n || n->kind != N_QUAL)
      break;
    n = n->a;
  }
  return n && (n->kind == N_ARRAY || n->kind == N_FUNCTION) ? n : NULL;
}

static void quals(Out *o, int q) {
  if (q & Q_CONST)
    str(o, " const");
  if (q & Q_VOLATILE)
    str(o, " volatile");
  if (q & Q_RESTRICT)
    str(o, " restrict");
  if (q & Q_LREF)
    str(o, " &");
  if (q & Q_RREF)
    str(o, " &&");
}

// A list, separated by commas; items that print nothing get none.
static void list(Out *o, Node *l) {
  size_t start = o->n;
  int i = 0;
  for (; l && l->a && !o->failed; l = l->b) {
    if (++i > MAX_DEPTH * 4) {
      o->failed = true;
      break;
    }
    size_t before = o->n;
    if (before != start)
      str(o, ", ");
    size_t at = o->n;
    print(o, l->a);
    if (o->n == at) {
      o->n = before;
      o->skipped = true;
    }
  }
}

static void template_list(Out *o, Node *args) {
  if (last(o) == '<')
    str(o, " ");
  str(o, "<");
  list(o, args);
  // As c++filt has it: no space if an empty pack ends the list.
  if (!o->skipped && last(o) == '>')
    str(o, " ");
  str(o, ">");
}

// The first pack that an expansion's pattern mentions.
static Node *find_pack(Out *o, Node *n, int depth) {
  if (!n || depth > 64 || ++o->steps > MAX_STEPS)
    return NULL;
  if (n->kind == N_PARAM_REF) {
    Node *a = argument(o, n);
    return a && a->kind == N_PACK ? a : NULL;
  }
  if (n->kind == N_EXPANSION || n->kind == N_LAMBDA)
    return NULL;
  Node *r = find_pack(o, n->a, depth + 1);
  if (!r)
    r = find_pack(o, n->b, depth + 1);
  if (!r)
    r = find_pack(o, n->c, depth + 1);
  return r;
}

static void operand(Out *o, Node *n);

static void expansion(Out *o, Node *pattern) {
  Node *pack = find_pack(o, pattern, 0);
  int outer = o->pack;
  if (!pack) {
    o->pack = -1;
    operand(o, pattern);
    str(o, "...");
  } else {
    size_t start = o->n;
    int i = 0;
    for (Node *l = pack->a; l && !o->failed; l = l->b, i++) {
      if (i > MAX_DEPTH * 4)
        o->failed = true;
      if (o->n != start)
        str(o, ", ");
      o->pack = i;
      print(o, pattern);
    }
  }
  o->pack = outer;
}

// An operand, in parentheses unless it is a plain name.
static void operand(Out *o, Node *n) {
  Node *r = resolve(o, n);
  bool plain = r && (r->kind == N_PARAM || (r->kind == N_NAME && !r->num) ||
                     r->kind == N_QUAL_NAME || (r->kind == N_BRACED));
  if (!plain)
    str(o, "(");
  print(o, n);
  if (!plain)
    str(o, ")");
}

static void literal_value(Out *o, Node *n) {
  Node *t = resolve(o, n->a);
  const char *suffix = NULL;
  if (t && t->kind == N_NAME) {
    static const struct {
      const char *type, *suffix;
    } plain[] = {{"int", ""},        {"unsigned int", "u"},       {"long", "l"},
                 {"unsigned long", "ul"}, {"long long", "ll"}, {"unsigned long long", "ull"}};
    for (size_t i = 0; i < sizeof plain / sizeof *plain; i++)
      if (t->len == strlen(plain[i].type) && !strncmp(t->text, plain[i].type, t->len))
        suffix = plain[i].suffix;
    if (t->len == 4 && !strncmp(t->text, "bool", 4) && n->len == 1 && !n->num &&
        (n->text[0] == '0' || n->text[0] == '1')) {
      str(o, n->text[0] == '1' ? "true" : "false");
      return;
    }
  }
  if (!suffix) {
    str(o, "(");
    print(o, n->a);
    str(o, ")");
  }
  bool floating = t && t->kind == N_NAME &&
                  ((t->len == 5 && !strncmp(t->text, "float", 5)) ||
                   (t->len == 6 && !strncmp(t->text, "double", 6)) ||
                   (t->len == 11 && !strncmp(t->text, "long double", 11)));
  if (n->num)
    str(o, "-");
  if (floating)
    str(o, "[");
  put(o, n->text, n->len);
  if (floating)
    str(o, "]");
  if (suffix)
    str(o, suffix);
}

static void function_quals(Out *o, Node *n) {
  quals(o, n->num);
  if (n->a) {
    str(o, " ");
    print(o, n->a);
  }
}

static void params(Out *o, Node *l) {
  str(o, "(");
  // (void) is written ().
  Node *first = l && !l->b ? l->a : NULL;
  if (!(first && first->kind == N_NAME && first->len == 4 && !strncmp(first->text, "void", 4)))
    list(o, l);
  str(o, ")");
}

// Whether printing something after the return type needs a space: not after
// the "(*" of a declarator around the function's name.
static void space_after_return(Out *o, Node *ret) {
  Node *r = resolve(o, ret);
  for (int i = 0; r && i < 64; i++) {
    if (r->kind == N_MEMBER_PTR) {
      if (compound(o, r->b))
        return;
      break;
    } else if (r->kind == N_POINTER || r->kind == N_LREF || r->kind == N_RREF) {
      if (compound(o, r->a))
        return;
      r = resolve(o, r->a);
    } else if (r->kind == N_QUAL) {
      r = resolve(o, r->a);
    } else {
      break;
    }
  }
  str(o, " ");
}

// The template arguments of a function's name, if it is a template.
static Node *template_arguments(Node *n) {
  for (int i = 0; n && i < MAX_DEPTH; i++) {
    if (n->kind == N_LOCAL)
      n = n->b;
    else if (n->kind == N_ABI_TAG || n->kind == N_REQUIRES || n->kind == N_DEFAULT_ARG)
      n = n->a;
    else
      return n->kind == N_TEMPLATE ? n->b : NULL;
  }
  return NULL;
}

static void left_inner(Out *o, Node *n) {
  switch ((Kind)n->kind) {
  case N_NAME:
    if (n->num) {
      str(o, "operator");
      if (n->len && n->text[0] >= 'a' && n->text[0] <= 'z')
        str(o, " ");
      put(o, n->text, n->len && n->text[n->len - 1] == ' ' ? n->len - 1 : n->len);
    } else {
      put(o, n->text, n->len);
    }
    break;
  case N_SPECIAL:
    put(o, n->text, n->len);
    if (n->num) {
      num(o, n->num - 1);
      str(o, " for ");
    }
    print(o, n->a);
    if (n->b) {
      str(o, "-in-");
      print(o, n->b);
    }
    break;
  case N_QUAL_NAME:
  case N_LOCAL:
    print(o, n->a);
    str(o, "::");
    print(o, n->b);
    break;
  case N_TEMPLATE:
    print(o, n->a);
    template_list(o, n->b);
    break;
  case N_LIST:
    list(o, n);
    break;
  case N_REQUIRES:         // printed with its encoding
    print(o, n->a);
    break;
  case N_PACK:
    list(o, n->a);
    break;
  case N_EXPANSION:
    expansion(o, n->a);
    break;
  case N_PARAM_REF:
    if (o->lambda) {
      str(o, "auto:");
      num(o, n->num + 1);
    } else if (!argument(o, n)) {
      o->failed = true;
    } else {
      // The argument's own parameters are those of the template around.
      Node *a = referred(o, n);
      const Scope *scope = o->scope;
      o->scope = scope->up;
      if (a)
        left(o, a);
      o->scope = scope;
    }
    break;
  case N_CTOR:
  case N_DTOR: {
    if (n->kind == N_DTOR)
      str(o, "~");
    Node *b = n->a;
    // An abbreviated std name carries its template's name.
    print(o, b->kind == N_NAME && b->a ? b->a : b);
    break;
  }
  case N_CONVERSION:
    str(o, "operator ");
    print(o, n->a);
    break;
  case N_LITERAL_OP:
    str(o, "operator\"\" ");
    print(o, n->a);
    break;
  case N_ABI_TAG:
    print(o, n->a);
    str(o, "[abi:");
    print(o, n->b);
    str(o, "]");
    break;
  case N_LAMBDA:
    str(o, "{lambda");
    o->lambda++;
    params(o, n->a);
    o->lambda--;
    str(o, "#");
    num(o, n->num);
    str(o, "}");
    break;
  case N_UNNAMED:
    str(o, "{unnamed type#");
    num(o, n->num);
    str(o, "}");
    break;
  case N_BINDING:
    str(o, "[");
    list(o, n->a);
    str(o, "]");
    break;
  case N_DEFAULT_ARG:
    str(o, "{default arg#");
    num(o, n->num);
    str(o, "}::");
    print(o, n->a);
    break;
  case N_ENCODING: {
    const Scope *outer = o->scope;
    Scope scope = {template_arguments(n->a), outer};
    if (scope.args)
      o->scope = &scope;
    if (n->b) {
      left(o, n->b);
      space_after_return(o, n->b);
    }
    Node *f = n->a, *constraint = NULL;
    if (f->kind == N_REQUIRES) {
      constraint = f->b;
      f = f->a;
    }
    print(o, f);
    params(o, n->c);
    quals(o, n->num);
    if (n->b)
      right(o, n->b);
    if (constraint) {
      str(o, " requires ");
      print(o, constraint);
    }
    o->scope = outer;
    break;
  }
  case N_QUAL: {
    left(o, n->a);
    // Qualifiers that the operand already has are not repeated.
    Node *r = resolve(o, n->a);
    int q = n->num;
    if (r && r->kind == N_QUAL)
      q &= ~r->num;
    if (!(r && r->kind == N_FUNCTION))
      quals(o, q);
    break;
  }
  case N_VENDOR_QUAL:
    left(o, n->a);
    str(o, " ");
    print(o, n->b);
    break;
  case N_SUFFIX:
    if (n->num <= 2) {     // _Float<n>
      str(o, "_Float");
      print(o, n->a);
      if (n->num == 2)
        str(o, "x");
    } else {
      print(o, n->a);
      str(o, n->num == 3 ? " _Complex" : " _Imaginary");
    }
    break;
  case N_POINTER:
  case N_LREF:
  case N_RREF: {
    // A reference to a reference collapses, to && only if both are.
    Kind k = (Kind)n->kind;
    Node *to = n->a;
    for (int i = 0; k != N_POINTER && i < 64; i++) {
      Node *r = resolve(o, to);
      if (!r || (r->kind != N_LREF && r->kind != N_RREF))
        break;
      if (r->kind == N_LREF)
        k = N_LREF;
      to = r->a;
    }
    left(o, to);
    Node *inner = compound(o, to);
    if (inner) {
      // A function's "(" needs no space after another declarator's "*".
      if (inner->kind == N_ARRAY)
        str(o, " (");
      else
        str(o, last(o) == ' ' || last(o) == '*' || last(o) == '(' ? "(" : " (");
    }
    str(o, k == N_POINTER ? "*" : k == N_LREF ? "&" : "&&");
    break;
  }
  case N_MEMBER_PTR: {
    left(o, n->b);
    Node *inner = compound(o, n->b);
    if (inner)
      str(o, inner->kind == N_ARRAY ? " (" : "(");
    else if (last(o) != '(' && last(o) != ' ')
      str(o, " ");
    print(o, n->a);
    str(o, "::*");
    break;
  }
  case N_ARRAY:
    left(o, n->b);
    break;
  case N_VECTOR:
    print(o, n->b);
    str(o, " __vector(");
    print(o, n->a);
    str(o, ")");
    break;
  case N_FUNCTION:
    left(o, n->b);
    space_after_return(o, n->b);
    break;
  case N_NOEXCEPT:
    str(o, "noexcept(");
    print(o, n->a);
    str(o, ")");
    break;
  case N_THROW_SPEC:
    str(o, "throw(");
    list(o, n->a);
    str(o, ")");
    break;
  case N_DECLTYPE:
    str(o, "decltype (");
    print(o, n->a);
    str(o, ")");
    break;
  case N_LITERAL:
    literal_value(o, n);
    break;
  case N_PARAM:
    if (n->num) {
      str(o, "{parm#");
      num(o, n->num);
      str(o, "}");
    } else {
      str(o, "this");
    }
    break;
  case N_UNARY: {
    put(o, n->text, n->len);
    if (n->num) {          // a type
      str(o, "(");
      print(o, n->a);
      str(o, ")");
    } else {
      Node *x = resolve(o, n->a);
      // The address of a function is that of its name.
      if (n->len == 1 && n->text[0] == '&' && x && x->kind == N_ENCODING &&
          x->a->kind == N_QUAL_NAME)
        print(o, x->a);
      else
        operand(o, n->a);
    }
    break;
  }
  case N_POSTFIX:
    operand(o, n->a);
    put(o, n->text, n->len);
    break;
  case N_BINARY: {
    bool greater = n->len == 1 && n->text[0] == '>';
    if (greater)
      str(o, "(");
    operand(o, n->a);
    if (n->len == 2 && n->text[0] == '[') {
      str(o, "[");
      print(o, n->b);
      str(o, "]");
    } else {
      put(o, n->text, n->len);
      operand(o, n->b);
    }
    if (greater)
      str(o, ")");
    break;
  }
  case N_TERNARY:
    operand(o, n->a);
    str(o, "?");
    operand(o, n->b);
    str(o, " : ");
    operand(o, n->c);
    break;
  case N_CALL: {
    Node *f = resolve(o, n->a);
    operand(o, f && f->kind == N_ENCODING ? f->a : n->a);
    str(o, "(");
    list(o, n->b);
    str(o, ")");
    break;
  }
  case N_CAST:
    str(o, "(");
    print(o, n->a);
    str(o, ")");
    if (n->num) {
      str(o, "(");
      list(o, n->b);
      str(o, ")");
    } else {
      operand(o, n->b);
    }
    break;
  case N_NAMED_CAST:
    put(o, n->text, n->len);
    str(o, "<");
    print(o, n->a);
    str(o, ">(");
    print(o, n->b);
    str(o, ")");
    break;
  case N_BRACED:
    if (n->a)
      print(o, n->a);
    str(o, "{");
    list(o, n->b);
    str(o, "}");
    break;
  case N_NEW:
    str(o, "new ");
    if (n->b) {
      str(o, "(");
      list(o, n->b);
      str(o, ") ");
    }
    print(o, n->a);
    if (n->num) {
      str(o, "(");
      list(o, n->c);
      str(o, ")");
    }
    break;
  case N_FOLD: {
    // (... op x), (x op ...) and (x op ... op y).
    int outer = o->pack;
    o->pack = -1;
    str(o, "(");
    if (n->num == 'l') {
      str(o, "...");
      put(o, n->text, n->len);
      operand(o, n->a);
    } else {
      operand(o, n->a);
      put(o, n->text, n->len);
      str(o, "...");
      if (n->b) {
        put(o, n->text, n->len);
        operand(o, n->b);
      }
    }
    str(o, ")");
    o->pack = outer;
    break;
  }
  case N_SIZEOF_PACK: {
    Node *pack = n->a->kind == N_PACK ? n->a : find_pack(o, n->a, 0);
    if (pack) {
      long count = 0;
      for (Node *l = pack->a; l && count < MAX_NODES; l = l->b)
        count++;
      num(o, count);
    } else {
      str(o, "sizeof...(");
      print(o, n->a);
      str(o, ")");
    }
    break;
  }
  }
}

static void right_inner(Out *o, Node *n) {
  switch ((Kind)n->kind) {
  case N_PARAM_REF: {
    Node *a = referred(o, n);
    if (a) {
      const Scope *scope = o->scope;
      o->scope = scope->up;
      right(o, a);
      o->scope = scope;
    }
    break;
  }
  case N_QUAL: {
    right(o, n->a);
    Node *r = resolve(o, n->a);
    if (r && r->kind == N_FUNCTION)
      quals(o, n->num);
    break;
  }
  case N_VENDOR_QUAL:
    right(o, n->a);
    break;
  case N_POINTER:
  case N_LREF:
  case N_RREF: {
    Node *to = n->a;
    for (int i = 0; n->kind != N_POINTER && i < 64; i++) {
      Node *r = resolve(o, to);
      if (!r || (r->kind != N_LREF && r->kind != N_RREF))
        break;
      to = r->a;
    }
    if (compound(o, to))
      str(o, ")");
    right(o, to);
    break;
  }
  case N_MEMBER_PTR:
    if (compound(o, n->b))
      str(o, ")");
    right(o, n->b);
    break;
  case N_ARRAY:
    if (last(o) != ']')
      str(o, " ");
    str(o, "[");
    print(o, n->a);
    str(o, "]");
    right(o, n->b);
    break;
  case N_FUNCTION:
    params(o, n->c);
    right(o, n->b);
    function_quals(o, n);
    break;
  default:
    break;
  }
}

static void left(Out *o, Node *n) {
  if (!enter(o, n))
    return;
  left_inner(o, n);
  o->depth--;
}
static void right(Out *o, Node *n) {
  if (!enter(o, n))
    return;
  right_inner(o, n);
  o->depth--;
}

// Parses and prints `mangled`. 0, -1 (no memory) or -2 (not a mangled name).
static int demangle(const char *mangled, Out *o) {
  size_t len = strlen(mangled);
  if (len > MAX_OUTPUT)
    return -2;
  Parser ps = {.p = mangled, .end = mangled + len};
  Node *n;
  Node *clones = NULL;
  if (eat2(&ps, "_Z")) {
    n = encoding(&ps);
    // Suffixes of the compiler's copies: .name and .number.
    while (n && peek(&ps) == '.') {
      const char *s = ps.p++;
      char c = peek(&ps);
      if (!((c >= 'a' && c <= 'z') || c == '_' || digit(c))) {
        ps.p = s;
        break;
      }
      while ((c >= 'a' && c <= 'z') || c == '_' || digit(c)) {
        ps.p++;
        c = peek(&ps);
      }
      while (peek(&ps) == '.' && digit(peek2(&ps))) {
        ps.p += 2;
        while (digit(peek(&ps)))
          ps.p++;
      }
      Node *clone = make_text(&ps, N_NAME, s, (size_t)(ps.p - s));
      n = pair(&ps, N_SUFFIX, n, clone);
      if (n)
        n->num = 5;
      clones = n;
    }
  } else {
    n = type(&ps);
  }
  int status = -2;
  if (n && ps.p == ps.end) {
    // The clone suffixes, outermost last.
    Node *chain[32];
    int count = 0;
    while (clones && n->kind == N_SUFFIX && n->num == 5 && count < 32) {
      chain[count++] = n->b;
      n = n->a;
    }
    o->pack = -1;
    print(o, n);
    while (count) {
      Node *c = chain[--count];
      str(o, " [clone ");
      put(o, c->text, c->len);
      str(o, "]");
    }
    put(o, "", 0);
    if (!o->failed && o->n)
      status = 0;
  }
  if (ps.nomem || o->nomem)
    status = -1;
  while (ps.blocks) {
    Block *k = ps.blocks;
    ps.blocks = k->next;
    free(k);
  }
  free(ps.subs.at);
  return status;
}

char *__cxa_demangle(const char *mangled, char *buf, size_t *size, int *status) {
  int result = -3;
  char *out = NULL;
  if (mangled && (!buf || size)) {
    Out o = {0};
    result = demangle(mangled, &o);
    if (result == 0) {
      o.at[o.n] = 0;
      if (buf && *size > o.n) {
        memcpy(buf, o.at, o.n + 1);
        free(o.at);
        out = buf;
      } else {
        // The caller's buffer is too small: ours takes its place.
        free(buf);
        out = o.at;
        if (size)
          *size = o.cap;
      }
    } else {
      free(o.at);
    }
  }
  if (status)
    *status = result;
  return out;
}
