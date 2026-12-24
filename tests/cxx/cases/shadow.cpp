#include <stdio.h>
int x = 1;
struct x {
  int v = 5;
};
namespace N {
struct Y {
  int q = 2;
};
int Y = 7;
int get() { return Y + (new struct Y)->q; }
} // namespace N
struct Name {
  int Name2;
  struct Inner {};
  int Inner_;
  static int count;
};
int Name::count = 3;
struct Outer {
  int val = 1;
  struct Val {
    int val = 2;
    int f(Outer &o) { return val + o.val; }
  };
  int size() { return 4; }
  void g() {
    int size = this->size();
    printf("%d ", size);
    {
      int val = 9;
      printf("%d %d ", val, this->val);
    }
  }
};
int main() {
  struct x sx;
  printf("%d %d %d\n", x, sx.v, N::get());
  Outer o;
  Outer::Val v;
  printf("%d\n", v.f(o));
  o.g();
  int x = 3;
  {
    int x = 4;
    printf("%d %d\n", x, ::x);
  }
  enum class Name { count = 8 };
  printf("%d %d\n", (int)Name::count, ::Name::count);
  for (int i = 0; i < 1; i++) {
    {
      int i = 7;
      printf("%d\n", i);
    }
  }
  int y = 1, z = y + 1, *p = &z;
  printf("%d\n", *p);
  typedef int I;
  {
    I I = 2;
    printf("%d\n", I);
  }
}
