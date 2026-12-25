// A class's name before '(' in its own body: a constructor or a declarator.
#include <cstdio>
template<class T> struct Box {
  T v;
  Box(T t) : v(t) {}
  Box (*next)(Box) = nullptr;
  Box<T> (*prev)(Box<T>) = nullptr;
  Box (Box::*twice)() const = &Box::doubled;
  Box (&self()) { return *this; }
  Box doubled() const { return Box(v + v); }
};
struct S {
  int n = 1;
  S (*make)(S, int);
  S (S::*m)(int);
  S(int (*f)(int)) : n(f(4)), make(nullptr), m(nullptr) {}
  S (id)(int) { return *this; }
};
int half(int x) { return x / 2; }
int main() {
  Box<int> b(4);
  b.next = [](Box<int> x) { return Box<int>(x.v + 1); };
  b.prev = [](Box<int> x) { return Box<int>(x.v - 1); };
  printf("%d %d %d %d\n", b.next(b).v, b.prev(b).v, (b.*b.twice)().v, b.self().v);
  S s(half);
  s.make = [](S a, int k) { a.n += k; return a; };
  printf("%d %d\n", s.n, s.make(s, 5).n);
}
