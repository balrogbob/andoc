// The result's class becomes complete between a first mention of the function
// and its call: the caller and the function agree on where the result goes.
extern "C" int printf(const char *, ...);
template<class T> struct Box;
struct Maker {
  Box<int> make(int, int) const;
  template<class T> Box<T> gen(T) const;
};
template<class D> struct Api {
  Box<long> make(D k) const;
  void set(D k) const { make(k) = 6; }
};
struct H : Api<H> { int v = 8; };
struct Later;
Later get(int);
static Later (*pf)(int) = get;
template<class T> struct Box {
  int a, b; mutable int *cache = nullptr;
  Box(int a, int b) : a(a), b(b) {}
  Box(const Box &o) : a(o.a), b(o.b + 1) {}
  ~Box() { delete cache; }
  Box &operator=(int x) { printf("set %d %d %d\n", a, b, x); return *this; }
};
struct Later { int a[3]; Later(int x) : a{x, x + 1, x + 2} {} ~Later() {} };
static void use(const Maker &m) {
  m.make(1, 2) = 3;
  m.gen(5) = 4;
  printf("%d %d\n", get(1).a[2], pf(5).a[1]);
}
#if PART == 1
int main() { H h; h.make(h) = 7; h.set(h);  use(Maker()); }
#else
Box<int> Maker::make(int x, int y) const { return Box<int>(x, y); }
template<class T> Box<T> Maker::gen(T t) const { return Box<T>(t, t); }
Later get(int x) { return Later(x); }
template<class D> Box<long> Api<D>::make(D k) const { return Box<long>(k.v, 1); }
template struct Api<H>;
template Box<int> Maker::gen(int) const;
#endif
