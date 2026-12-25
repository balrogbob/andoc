// The first use of a specialization is as the result of a virtual function.
extern "C" int printf(const char *, ...);
template<class T, class = T> struct Vec {
  T a[4]; int n = 0;
  Vec() {}
  Vec(T x, T y) : a{x, y}, n(2) {}
  Vec(const Vec &o) : n(o.n) {}
  ~Vec() { n = -1; }
  int size() const { return n; }
  T operator[](int i) const { return a[i]; }
};
template<class T> struct Three { T a[3]; };
struct G {
  virtual ~G() {}
  virtual Three<long> plain() const;
  virtual Three<char> small() const;
  int first() const;
  int second() const;
  int k = 5;
};
#if PART == 1
int G::first() const { return plain().a[2] + k; }
int G::second() const { return small().a[2] + k; }
Three<long> G::plain() const { return {{1, 2, 3}}; }
Three<char> G::small() const { return {{4, 5, 6}}; }
#else
struct V { virtual Vec<int> get() const { return {k, k}; } int size() const; int k = 7; };
int V::size() const { return get().size() * 10 + get()[1]; }
struct W : V { Vec<int> get() const override { return {}; } int all() const { return V::get().size(); } };
struct D : G { Three<long> plain() const override { return {{7, 8, 9}}; } };
int main() {
  G g; D d; V v; W w; G *p = &d;
  printf("%d %d %d %d\n", g.first(), g.second(), p->first(), p->second());
  printf("%d %d\n", v.size(), w.all());
}
#endif
