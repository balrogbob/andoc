// Access control that must be accepted, friends, nested classes.
#include <stdio.h>
class A;
struct G { int look(const A &a); };
class A {
  int x = 1;
  static int sx;
  class Priv { public: int y = 5; int outer(const A &a) { return a.x + sx; } };
  friend class F;
  friend int peek(const A &);
  friend int G::look(const A &);
public:
  Priv make() { return Priv(); }
  int cmp(const A &o) const { return x - o.x; }
  enum { K = 3 };
protected:
  int p = 7;
  A(int, int) : x(9) {}
  static int sp() { return 70; }
public:
  A() = default;
};
int A::sx = 2;
class F { public: int get(A &a) { A::Priv q; return a.x + q.y + A::sx; } };
int peek(const A &a) { return a.x * 100; }
int G::look(const A &a) { return a.x * 1000; }
class B : protected A {
public:
  B() : A(1, 2) {}
  int f() { return p + sp(); }
  int g(B &o) { return o.p; }
  using A::cmp;
  using A::K;
};
class C : public B { public: int h() { return p + sp(); } A *up() { return this; } };
struct S { private: int hidden = 4; struct In { int look(S &s) { return s.hidden; } }; public: int run() { return In().look(*this); } };
class Counter { static int n; int id; Counter() : id(++n) {} public: static Counter create() { return Counter(); } int get() const { return id; } static int total() { return n; } };
int Counter::n;
class List {
  struct Node { int v; Node *next; };
  Node *head = nullptr;
public:
  class iterator { Node *n; friend class List; explicit iterator(Node *n) : n(n) {} public: int &operator*() const { return n->v; } iterator &operator++() { n = n->next; return *this; } iterator operator++(int) { iterator t(*this); ++*this; return t; } bool operator!=(iterator o) const { return n != o.n; } };
  void push(int v) { head = new Node{v, head}; }
  iterator begin() { return iterator(head); }
  iterator end() { return iterator(nullptr); }
  ~List() { while (head) { Node *n = head; head = n->next; delete n; } }
};
int main() {
  A a; F f; G g;
  printf("%d %d %d %d\n", f.get(a), peek(a), g.look(a), a.make().outer(a));
  B b, b2; printf("%d %d %d\n", b.f(), b.g(b2), B::K);
  C c; printf("%d %d\n", c.h(), c.up() != nullptr);
  printf("%d\n", S().run());
  Counter k1 = Counter::create(), k2 = Counter::create(); printf("%d %d %d\n", k1.get(), k2.get(), Counter::total());
  List l; for (int i = 0; i < 5; i++) l.push(i * i);
  int sum = 0; for (int &v : l) { v++; sum += v; } printf("%d\n", sum);
  for (List::iterator i = l.begin(); i != l.end(); i++) printf("%d ", *i); puts("");
}
