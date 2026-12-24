// abi.cpp - the ABI library from C++ code of another compiler. Built by g++ or
// clang++ without library headers; the output must be the same with
// libandocxx.a and with the compiler's own library.
extern "C" int printf(const char *, ...);
extern "C" void abort();
extern "C" int strcmp(const char *, const char *);
typedef decltype(sizeof 0) size_t;
typedef decltype(nullptr) nullptr_t;

namespace std {
class type_info {
public:
  virtual ~type_info();
  const char *name() const { return n[0] == '*' ? n + 1 : n; }
  bool operator==(const type_info &o) const { return n == o.n || (n[0] != '*' && !strcmp(n, o.n)); }
protected:
  const char *n;
};
class exception {
public:
  exception() noexcept {}
  virtual ~exception() noexcept;
  virtual const char *what() const noexcept;
};
class bad_cast : public exception { public: ~bad_cast() noexcept; const char *what() const noexcept; };
class bad_typeid : public exception { public: ~bad_typeid() noexcept; const char *what() const noexcept; };
class bad_alloc : public exception { public: ~bad_alloc() noexcept; const char *what() const noexcept; };
class bad_array_new_length : public bad_alloc {
public: ~bad_array_new_length() noexcept; const char *what() const noexcept;
};
[[noreturn]] void terminate() noexcept;
typedef void (*terminate_handler)();
terminate_handler set_terminate(terminate_handler) noexcept;
int uncaught_exceptions() noexcept;
struct nothrow_t {};
extern const nothrow_t nothrow;
enum class align_val_t : size_t {};
}
void *operator new(size_t, const std::nothrow_t &) noexcept;
void *operator new[](size_t, const std::nothrow_t &) noexcept;
void *operator new(size_t, std::align_val_t);
void operator delete(void *, std::align_val_t) noexcept;

static int live;
struct T {
  int v;
  T(int v) : v(v) { live++; printf("T(%d)\n", v); }
  T(const T &o) : v(o.v) { live++; printf("copy %d\n", v); }
  ~T() { live--; printf("~T(%d) %d\n", v, std::uncaught_exceptions()); }
};

// --- Hierarchies ---
struct A { int a = 1; virtual ~A() {} };
struct B { int b = 2; virtual ~B() {} };
struct AB : A, B { int ab = 3; };
struct V { int v = 4; virtual ~V() {} };
struct V1 : virtual V { int v1 = 5; };
struct V2 : virtual V { int v2 = 6; };
struct D : V1, V2 { int d = 7; };
struct A1 : A { int a1 = 8; };
struct A2 : A { int a2 = 9; };
struct Two : A1, A2 { int two = 10; };       // A is ambiguous
struct Priv : private B, A { int priv = 11; };
struct Big : AB, D { long pad[40]; };
struct Plain { int x = 12; };
struct PlainD : Plain { int y = 13; };
struct Tree : V1, AB, V2 {};
struct Hidden : private D, virtual public V {};   // V is reachable in public

template <class C, class E> static void match(const char *what) {
  try {
    try {
      E e;
      throw e;
    } catch (const C &c) {
      printf("%s: yes, %p\n", what, (void *)0);
    }
  } catch (...) {
    printf("%s: no\n", what);
  }
}
template <class C, class E> static void match_ptr(const char *what) {
  static E e;
  try {
    try {
      throw &e;
    } catch (C *c) {
      printf("%s: yes, at %d\n", what, (int)((const volatile char *)c - (const volatile char *)&e));
    }
  } catch (...) {
    printf("%s: no\n", what);
  }
}
#define CATCH(want, thrown)                                      \
  try {                                                          \
    try { throw thrown; } catch (want) { printf(#want " <- " #thrown "\n"); } \
  } catch (...) { printf(#want " no " #thrown "\n"); }

int an_int = 5;
const int a_const = 6;
int *int_ptr = &an_int;
const int *cint_ptr = &a_const;
int **int_pp = &int_ptr;
int func(int x) { return x; }
int func_ne(int x) noexcept { return x; }
enum E1 { e1 = 3 };

static void matching() {
  match<A, AB>("A <- AB");
  match<B, AB>("B <- AB");
  match<V, D>("V <- D");
  match<A, Two>("A <- Two");
  match<A1, Two>("A1 <- Two");
  match<B, Priv>("B <- Priv");
  match<A, Priv>("A <- Priv");
  match<V, Big>("V <- Big");
  match<B, Big>("B <- Big");
  match<V, Tree>("V <- Tree");
  match<V, Hidden>("V <- Hidden");
  match<V1, Hidden>("V1 <- Hidden");
  match<Plain, PlainD>("Plain <- PlainD");
  match<PlainD, Plain>("PlainD <- Plain");
  match_ptr<A, AB>("A* <- AB*");
  match_ptr<B, AB>("B* <- AB*");
  match_ptr<V, D>("V* <- D*");
  match_ptr<A, Two>("A* <- Two*");
  match_ptr<void, D>("void* <- D*");
  match_ptr<const B, AB>("const B* <- AB*");
  match_ptr<B, Priv>("B* <- Priv*");
  CATCH(int, 1) CATCH(long, 1) CATCH(unsigned, 1) CATCH(int, 1u) CATCH(double, 1.5) CATCH(float, 1.5)
  CATCH(char, 'c') CATCH(E1, e1) CATCH(int, e1) CATCH(const char *, "text") CATCH(char *, "text")
  CATCH(const void *, "text") CATCH(void *, int_ptr) CATCH(const int *, int_ptr) CATCH(int *, cint_ptr)
  CATCH(const int *const *, int_pp) CATCH(const int **, int_pp) CATCH(int *const *, int_pp)
  CATCH(int *volatile *, int_pp) CATCH(void *, int_pp) CATCH(int *, nullptr) CATCH(void *, nullptr)
  CATCH(int A::*, nullptr) CATCH(int (A::*)(), nullptr) CATCH(nullptr_t, nullptr) CATCH(int, nullptr)
  CATCH(int (*)(int), func) CATCH(int (*)(int), func_ne) CATCH(int (*)(int) noexcept, func)
  CATCH(void *, func) CATCH(int A::*, &A::a) CATCH(const int A::*, &A::a) CATCH(int B::*, &A::a)
  CATCH(int A1::*, &A::a) CATCH(A **, (AB **)nullptr) CATCH(A *, (AB *)nullptr) CATCH(V *, (D *)nullptr)
  try { throw AB(); } catch (B &b) { printf("b = %d\n", b.b); }
  try { throw Big(); } catch (V &v) { printf("v = %d\n", v.v); }
  try { static Big x; throw &x; } catch (V *v) { printf("v = %d\n", v->v); }
  try { throw nullptr; } catch (int *p) { printf("null %d\n", p == nullptr); }
  try { throw nullptr; } catch (int A::*p) { printf("null %d\n", p == nullptr); }
  try { throw nullptr; } catch (int (A::*p)()) { printf("null %d\n", p == nullptr); }
  try { throw &an_int; } catch (int *&p) { printf("%d\n", *p); }
}

// --- dynamic_cast ---
template <class To, class From> static void cast(const char *what, From *p) {
  To *q = dynamic_cast<To *>(p);
  printf("%s: %d\n", what, q != nullptr);
  if (q)
    printf("  same object %d\n", dynamic_cast<void *>(q) == dynamic_cast<void *>(p));
}
static void casts() {
  Big big;
  AB ab;
  D d;
  Two two;
  Priv priv;
  Tree tree;
  Hidden hidden;
  cast<AB>("A->AB", (A *)&ab);
  cast<B>("A->B", (A *)&ab);
  cast<A>("B->A", (B *)&ab);
  cast<AB>("B->AB", (B *)&ab);
  cast<D>("A->D", (A *)&ab);
  cast<D>("V->D", (V *)&d);
  cast<V2>("V1->V2", (V1 *)&d);
  cast<V1>("V->V1", (V *)&d);
  cast<Big>("V->Big", (V *)&big);
  cast<B>("V->B in Big", (V *)&big);
  cast<V2>("B->V2 in Big", (B *)&big);
  cast<Two>("A->Two", (A *)(A1 *)&two);
  cast<A2>("A->A2", (A *)(A1 *)&two);
  cast<A1>("A2->A1", (A2 *)&two);
  cast<Priv>("B->Priv", (B *)&priv);
  cast<A>("B->A in Priv", (B *)&priv);
  cast<B>("A->B in Priv", (A *)&priv);
  cast<V2>("A->V2 in Tree", (A *)&tree);
  cast<A>("V->A in Tree", (V *)&tree);
  cast<Hidden>("V->Hidden", (V *)&hidden);
  cast<V1>("V->V1 in Hidden", (V *)&hidden);
  cast<A>("null", (B *)nullptr);
  printf("%d\n", dynamic_cast<B *>((A *)&ab)->b + dynamic_cast<V2 *>((V1 *)&d)->v2);
  try { dynamic_cast<D &>((A &)ab); } catch (std::bad_cast &e) { printf("%s\n", e.what()); }
  try { A *p = nullptr; printf("%s\n", typeid(*p).name()); } catch (std::exception &e) { printf("%s\n", e.what()); }
  V *v = &big;
  printf("%s %s %d %d\n", typeid(*v).name(), typeid(int *).name(), typeid(*v) == typeid(Big), typeid(int) == typeid(long));
  printf("%s %s %s\n", typeid(const char *).name(), typeid(unsigned __int128).name(), typeid(nullptr).name());
}

// --- Flow ---
static void thrower(int n) {
  T t(n);
  if (n == 0)
    throw T(100);
  thrower(n - 1);
}
struct ThrowsInDtor {
  ~ThrowsInDtor() noexcept(false) { throw 7; }
};
struct Member { T a{1}, b{2}; Member() { throw 3; } };
struct FunctionTry { T t; FunctionTry() try : t(5) { throw 1; } catch (int) { printf("function try\n"); } };
static void in_dtor() {
  struct S { ~S() { try { throw 1.5; } catch (double d) { printf("inner %g, %d in flight\n", d, std::uncaught_exceptions()); } } };
  try { S s; throw 1; } catch (int i) { printf("outer %d, %d in flight\n", i, std::uncaught_exceptions()); }
}
static void flow() {
  try { thrower(2); } catch (T &t) { printf("caught %d\n", t.v); }
  try { thrower(1); } catch (T t) { printf("caught %d\n", t.v); }
  printf("live %d\n", live);
  try { ThrowsInDtor x; } catch (int i) { printf("from a destructor: %d\n", i); }
  try { Member m; } catch (int i) { printf("member %d\n", i); }
  try { FunctionTry f; } catch (int i) { printf("again %d\n", i); }
  in_dtor();
  try {
    try { throw T(1); } catch (T &t) { t.v = 2; throw; }
  } catch (T &t) { printf("changed to %d\n", t.v); }
  try {
    try { throw 1; } catch (int) { try { throw; } catch (int i) { printf("rethrown %d\n", i); } throw 2l; }
  } catch (long l) { printf("replaced by %ld\n", l); }
  for (int i = 0; i < 3; i++)
    try { if (i == 1) continue; throw i; } catch (int k) { printf("loop %d\n", k); if (k) break; }
  printf("live %d\n", live);
}

// --- Arrays, operator new, guards ---
static int countdown;
void *volatile sink;     // keeps allocations
struct Elem {
  int id;
  Elem() : id(countdown) { if (countdown-- == 0) throw 1; printf("E%d\n", id); }
  ~Elem() { printf("~E%d\n", id); }
};
struct Row { Elem e[2]; };
static int once() {
  static int n = 0;
  if (n++ < 1)
    throw 9;
  return n;
}
static void library(size_t huge) {
  countdown = 3;
  try { delete[] new Elem[5]; } catch (int) { printf("array 5\n"); }
  countdown = 100;
  delete[] new Elem[2];
  countdown = 3;
  try { Row r[3]; } catch (int) { printf("array 2x3\n"); }
  try { sink = new int[huge]; } catch (std::bad_alloc &e) { printf("bad_alloc\n"); }
  try { sink = new char[huge]; } catch (std::bad_alloc &e) { printf("%s\n", e.what()); }
  sink = new (std::nothrow) char[huge];
  printf("%d\n", sink == nullptr);
  struct alignas(64) Wide { char c[64]; };
  Wide *w = new Wide;
  printf("aligned %d\n", ((size_t)w & 63) == 0);
  delete w;
  for (int i = 0; i < 3; i++)
    try { static int x = once(); printf("static %d\n", x); } catch (int e) { printf("init %d\n", e); }
}

static void no_throw(int n) noexcept {
  T t(n);
  throw n;
}

int main(int argc, char **argv) {
  matching();
  casts();
  flow();
  library((size_t)-1 / 2 / (argc ? 1 : 2));
  std::set_terminate([] {
    printf("terminate\n");
    try { throw; } catch (int i) { printf("with %d\n", i); }
    extern void finish();
    finish();
  });
  no_throw(4);
}

extern "C" [[noreturn]] void exit(int);
void finish() { exit(0); }
