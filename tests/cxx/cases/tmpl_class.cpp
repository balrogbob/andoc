#include <stdio.h>
template <class T> struct Box {
  T v;
  Box(T x) : v(x) {}
  T get() const { return v; }
  void set(T x);
  static int count;
  typedef T type;
  Box &operator+=(const Box &o) {
    v += o.v;
    return *this;
  }
};
template <class T> void Box<T>::set(T x) {
  v = x;
  count++;
}
template <class T> int Box<T>::count = 5;
int main() {
  Box<int> b(3);
  b.set(4);
  b += b;
  printf("%d %d\n", b.get(), Box<int>::count);
  Box<double> d(1.5);
  Box<int>::type q = 7;
  printf("%g %d %d\n", d.get(), q, Box<double>::count);
  Box<Box<int>> n(b);
  printf("%d\n", n.get().get());
}
