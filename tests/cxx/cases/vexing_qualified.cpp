// T x(U(a), U(n::b)) declares a variable: no parameter has a qualified name.
namespace n {
struct End {};
inline constexpr End end{};
struct K {
  static constexpr int k = 4;
  int m;
};
}
struct It {
  int v;
  It(int v) : v(v) {}
  It(n::End) : v(9) {}
};
struct Sum {
  int s;
  Sum(It a, It b) : s(a.v + b.v) {}
};
int main() {
  int a = 1;
  Sum x(It(a), It(n::end));
  Sum y(It(n::K::k), It(::n::K::k));
  extern int *p(int(n::K::*)); // it takes a pointer to a member
  return x.s != 10 || y.s != 8 || sizeof(*p(&n::K::m)) != sizeof(int);
}
