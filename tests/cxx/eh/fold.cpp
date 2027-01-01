// The linker keeps one of functions with the same code (src/link_icf.c). The
// program must not notice.
extern "C" int printf(const char *, ...);
extern "C" int strcmp(const char *, const char *);

static int cleaned;
struct Clean { ~Clean() { cleaned++; } };

struct A { int v; };
struct B { int v; };
struct C { long v; };

// The same code for all types, with a table of handlers that is the same too.
template <class T> __attribute__((noinline)) int guarded(T *p, int (*fn)(int)) {
  Clean c;
  try {
    return fn(p->v) + 1;
  } catch (int e) {
    return e * 100;
  }
}

// The same code, but each catches its own type.
template <class T> __attribute__((noinline)) int catches(void (*fn)()) {
  try {
    fn();
  } catch (T &t) {
    return (int)t.v;
  } catch (...) {
    return -1;
  }
  return 0;
}
template <class T> void throws() { throw T{7}; }

// Equal only because what they call is equal.
template <class T> __attribute__((noinline)) int deep3(T *p, int n) { return n ? p->v + n * 3 - (n ^ 5) : p->v; }
template <class T> __attribute__((noinline)) int deep2(T *p, int n) { return deep3(p, n) + deep3(p, n + 1); }
template <class T> __attribute__((noinline)) int deep1(T *p, int n) { return deep2(p, n) * deep2(p, n - 1); }

// These call themselves, or each other.
template <class T> __attribute__((noinline)) int rec(T *p, int n) { return n < 2 ? p->v : rec(p, n - 1) + rec(p, n - 2) * 2; }
template <class T> int odd(T *p, int n);
template <class T> __attribute__((noinline)) int even(T *p, int n) { return n ? odd(p, n - 1) + 1 : p->v; }
template <class T> __attribute__((noinline)) int odd(T *p, int n) { return n ? even(p, n - 1) + 2 : -p->v; }

// Statics belong to one function each.
template <class T> __attribute__((noinline)) int counter() { static int n; return ++n; }

template <class T> struct Base { virtual ~Base() {} virtual int get(int x) { return x * 3 + 1; } virtual const char *name() = 0; };
struct DA : Base<A> { const char *name() override { return "DA"; } };
struct DB : Base<B> { const char *name() override { return "DB"; } };

static int may_throw(int x) {
  if (x > 10)
    throw x;
  return x;
}

template <class T> __attribute__((noinline)) int big(T *p) {
  int s = 0;
  for (int i = 0; i < p->v; i++)
    s += i * i ^ s >> 3;
  return s + p->v * 17;
}

int main() {
  A a{5}, a2{50};
  B b{5}, b2{50};
  C c{5};
  int ga = guarded(&a, may_throw), gb = guarded(&b, may_throw);
  int ga2 = guarded(&a2, may_throw), gb2 = guarded(&b2, may_throw);
  printf("%d %d %d %d %d\n", ga, gb, ga2, gb2, cleaned);
  printf("%d %d %d %d\n", catches<A>(throws<A>), catches<B>(throws<A>), catches<A>(throws<B>), catches<B>(throws<B>));
  printf("%d %d %d\n", deep1(&a, 4), deep1(&b, 4), deep1(&c, 4));
  printf("%d %d %d %d\n", rec(&a, 9), rec(&b, 9), even(&a, 7), even(&b, 7));
  counter<A>();
  counter<A>();
  printf("%d %d\n", counter<A>(), counter<B>());
  DA da;
  DB db;
  Base<A> *pa = &da;
  Base<B> *pb = &db;
  printf("%d %d %d %d\n", pa->get(1), pb->get(2), strcmp(pa->name(), "DA"), strcmp(pb->name(), "DB"));
  // Functions keep their identity.
  int (*volatile fa)(A *) = big<A>;
  int (*volatile fb)(B *) = big<B>;
  printf("%d %d %d\n", (void *)fa != (void *)fb, fa(&a) == big(&a), fb(&b) == big(&a));
  int (*volatile da3)(A *, int) = deep3<A>;
  int (*volatile db3)(B *, int) = deep3<B>;
  printf("%d %d\n", (void *)da3 != (void *)db3, da3(&a, 2) == db3(&b, 2));
}
