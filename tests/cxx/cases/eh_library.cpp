#include "exceptions.h"
struct My : std::exception {
  const char *what() const noexcept override { return "my"; }
};
struct A {
  virtual ~A() {}
};
struct B : A {};
void f(int i) {
  A a;
  A *p = nullptr;
  switch (i) {
  case 0:
    throw My();
  case 1:
    throw std::bad_alloc();
  case 2:
    dynamic_cast<B &>(a);
    break;
  case 3:
    typeid(*p);
    break;
  case 4: {
    int n = -1;
    if (i)
      n = -1;
    new int[n];
  }
  }
}
int main() {
  for (int i = 0; i < 5; i++)
    try {
      f(i);
      puts("none");
    } catch (std::exception &e) {
      puts(e.what());
    }
  char *p = new (std::nothrow) char[~0ul >> 2];
  printf("%d\n", p == nullptr);
}
