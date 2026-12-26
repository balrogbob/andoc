// Vector types in C++: operators, ?:, overloads, templates, members, constants.
#include <cstdio>
#include <type_traits>
#include <vector>
typedef int v4si __attribute__((vector_size(16)));
typedef unsigned v4su __attribute__((vector_size(16)));
typedef float v4sf __attribute__((vector_size(16)));
typedef double v2df __attribute__((vector_size(16)));
typedef float v2sf __attribute__((vector_size(8)));
typedef long long v2di __attribute__((vector_size(16)));

static void f(v4si) { puts("v4si"); }
static void f(v4su) { puts("v4su"); }
static void f(v4sf) { puts("v4sf"); }
static void f(v2df) { puts("v2df"); }
static void f(float) { puts("float"); }

template <class T> struct Lanes { static const int n = 1; };
template <> struct Lanes<v4sf> { static const int n = 4; };
template <class V> void show(const char *what, V v) {
  printf("%s:", what);
  for (unsigned i = 0; i < sizeof(V) / sizeof(v[0]); i++)
    printf(" %g", (double)v[i]);
  puts("");
}
template <class V> V twice(const V &v) { return v + v; }

class Vec {
  v4sf d;
public:
  Vec(v4sf v) : d(v) {}
  explicit Vec(float x) : d{x, x, x, x} {}
  Vec operator+(const Vec &o) const { return d + o.d; }
  Vec &operator*=(float x) { d *= x; return *this; }
  operator v4sf() const { return d; }
  float operator[](int i) const { return d[i]; }
};

struct Pair { v4si a; v2sf b; int c; };
constexpr v4si k = {1, 2, 3, 4};
static const v4sf table[2] = {{1, 2}, {3, 4, 5, 6}};
v4si glob = {4, 3, 2, 1};
static_assert(std::is_same<decltype(glob < glob), v4si>::value, "");
static_assert(!std::is_same<v4si, v4su>::value && Lanes<v4sf>::n == 4 && std::is_trivially_copyable<Vec>::value, "");

int main() {
  volatile int one = 1;
  v4si a = {1, 2, 3, one}, b{};
  v4sf x = {1.5f, -2, 0, 4};
  f(a); f((v4su)a); f(x); f(x[1]); f(v2df{1, 2}); f(x < x);
  show("a+k", a + k); show("twice", twice(x)); show("b", b); show("table", table[1]);
  show("sel", a > 1 ? a : -a); show("sel2", a ? k : glob); show("sel3", a > k ? 1 : 0); show("not", !b); show("and", a && b);
  show("or", (a > 1) || (b == 0));
  a[2] += 5; a[one]++; --a[0]; a <<= 1; a++; show("a", a);
  int &r = reinterpret_cast<int *>(&a)[3]; r = 9; show("a", a);
  v4si c = one ? a : k; show("c", c);
  Vec v(2); v *= 3; show("Vec", static_cast<v4sf>(v + x)); printf("%g\n", v[2]);
  Pair p = {{1, 2}, {3}, 4}, q = p; q.a += p.a; show("q", q.a); show("q", q.b);
  std::vector<v4si> w(3, a); w.push_back(k); show("w", w[3] * w[0]);
  auto l = [=](v4si y) { return y * a; }; show("lambda", l(k));
  show("cast", reinterpret_cast<v4sf>(v4si{0x3f800000, 0x40000000})); show("cast", (v2di)a);
  v4si z = v4si(); show("z", z); show("sizeof", (v2sf){sizeof(v4si), alignof(v4si)});
  show("shuf", __builtin_shuffle(a, v4si{3, 2, 1, 0})); show("conv", __builtin_convertvector(a, v4sf));
  try { throw a; } catch (v4si e) { show("caught", e); }
}
