// flags: -std=c++20
#include <stdio.h>
struct M {
  int id;
  bool moved = false;
  static int n;
  M() : id(++n) { printf("M%d ", id); }
  M(const M &o) : id(++n) { printf("copy%d<-%d ", id, o.id); }
  M(M &&o) : id(++n) {
    o.moved = true;
    printf("move%d<-%d ", id, o.id);
  }
  M &operator=(const M &o) {
    printf("c= ");
    return *this;
  }
  M &operator=(M &&o) {
    printf("m= ");
    return *this;
  }
  ~M() { printf("~%d ", id); }
};
int M::n;
M make() {
  M m;
  return m;
}
M make2(bool b) {
  M m, k;
  if (b)
    return m;
  return k;
}
M pass(M m) { return m; }
M &&mv(M &m) { return static_cast<M &&>(m); }
struct H {
  M a, b;
};
H mk() { return {M(), M()}; }
M tern(bool b) { return b ? M() : make(); }
int main() {
  M a = make();
  puts("");
  {
    M b = make2(true);
    puts("");
  }
  M c = pass(a);
  puts("");
  M d = pass(M());
  puts("");
  a = c;
  a = M();
  a = mv(c);
  puts("");
  H h = mk();
  H h2 = h;
  H h3 = static_cast<H &&>(h2);
  puts("");
  const M &r = make();
  M &&s = mv(a);
  puts("");
  M t = tern(true);
  M arr[2] = {a, make()};
  puts("");
  pass(make()).id;
  puts("");
  (void)M();
  M(), M();
  puts("end");
}
