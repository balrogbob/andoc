// Members of a class that are defined outside of it use its names, private
// ones too: base classes, templates, specializations.
#include <cstdio>
struct Out {
  static int use();
private:
  template<bool o> struct Impl {
    template<bool p> Impl &operator=(const Impl<p> &);
    Impl &same();
    int n = o;
  };
  static const int count = 3;
  struct Base { int k; };
  template<class T> struct Box : Base {};
  template<class T> struct Later;
  struct Plain;
  struct R { int v; };
  R get();
  template<class T> R tget(T);
};
template<bool o> Out::Impl<o> &Out::Impl<o>::same() { return *this; }
template<bool o> template<bool p> Out::Impl<o> &Out::Impl<o>::operator=(const Impl<p> &x) { n = x.n + 5; return *this; }
template<> struct Out::Box<int> : public Out::Base { int u[count]; };
template<class T> struct Out::Box<T *> : public Base { int u[count + 1]; };
template<class T> struct Out::Later : Base { int u[count + 2]; Base f() { return *this; } };
struct Out::Plain : Base { int u; };
Out::R Out::get() { return {3}; }
template<class T> Out::R Out::tget(T) { return {4}; }
int Out::use() {
  Impl<true> a;
  Impl<false> c;
  a = c;
  Later<int> l;
  l.k = 8;
  printf("%d %d %d %d\n", a.same().n, Out().get().v, Out().tget(1).v, l.f().k);
  return sizeof(Box<int>) + 100 * sizeof(Box<int *>) + 10000 * sizeof(Later<int>) + sizeof(Plain);
}
class Nest { class In; class In2; public: int get(); };
class Nest::In { public: class Deep; int x = 4; };
class Nest::In::Deep : public Nest::In { public: int y = 5; };
class Nest::In2 : public Nest::In {};
int Nest::get() { return In2().x + In::Deep().y; }
void *arr[4];
struct Ar { void *m[2]; int n[2]; } am = {{}, {5, 6}};
int main() {
  void **p = +arr, **q = +am.m;
  printf("%d %d %d %d\n", Out::use(), p == arr, q == am.m, *+am.n);
  return Nest().get() != 9;
}
