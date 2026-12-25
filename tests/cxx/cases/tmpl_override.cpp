#include <cstdio>
template <class T> struct I {
  virtual ~I() = default;
  virtual T f(T) const noexcept = 0;
  virtual void g() {}
};
template <class T> struct D : I<T> {
  T f(T x) const noexcept override { return x + 1; }
  void g() override { puts("D::g"); }
};
template <class T> struct E final : D<T> {
  using D<T>::D;
  void g() final {
    D<T>::g();
    puts("E::g");
  }
};
int main() {
  I<int> *p = new E<int>;
  p->g();
  printf("%d\n", p->f(1));
  delete p;
}
