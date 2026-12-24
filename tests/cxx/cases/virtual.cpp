// Virtual functions, multiple and virtual inheritance, thunks.
#include <stdio.h>

struct Shape {
  virtual ~Shape() { printf("~Shape\n"); }
  virtual double area() const = 0;
  virtual const char *name() const { return "shape"; }
  void show() const { printf("%s %.2f\n", name(), area()); }
};
struct Square : Shape {
  double s;
  Square(double s) : s(s) {}
  ~Square() override { printf("~Square\n"); }
  double area() const override { return s * s; }
  const char *name() const override { return "square"; }
};
struct Circle final : Shape {
  double r;
  explicit Circle(double r) : r(r) {}
  double area() const final { return 3 * r * r; }
};

struct A { int a = 1; virtual int f() { return a; } virtual ~A() { printf("~A\n"); } };
struct B { int b = 2; virtual int g() { return b; } virtual int f() { return -b; } virtual ~B() { printf("~B\n"); } };
struct C : A, B {
  int c = 3;
  int f() override { return a + b + c; }
  int g() override { return 100 + f(); }
  ~C() { printf("~C\n"); }
};

struct V { int v; V(int x = 7) : v(x) { printf("V %d\n", x); who(); } virtual void who() { printf("I am V\n"); } virtual ~V() { printf("~V\n"); } };
struct L : virtual V { int l = 10; L() : V(8) { printf("L\n"); who(); } void who() override { printf("I am L %d\n", v); } };
struct R : virtual V { int r = 20; R() : V(9) { printf("R\n"); } virtual int rr() { return r + v; } };
struct D : L, R { int d = 30; D() : V(42) { printf("D\n"); who(); } void who() override { printf("I am D %d %d %d %d\n", v, l, r, d); } ~D() { printf("~D\n"); } };

struct Base { virtual Base *clone() { return new Base(*this); } virtual ~Base() {} int tag = 5; };
struct Other { virtual int o() { return 6; } int x = 11; };
struct Derived : Other, Base { Derived *clone() override { return new Derived(*this); } int extra = 77; };

struct Pure { virtual void go() = 0; virtual ~Pure() = default; };
void Pure::go() { printf("Pure::go\n"); }
struct Impl : Pure { void go() override { Pure::go(); printf("Impl::go\n"); } };

static void visit(V &v) { v.who(); }

int main() {
  Shape *s[2] = {new Square(3), new Circle(2)};
  for (Shape *p : s) {
    p->show();
    delete p;
  }
  C c;
  A *a = &c;
  B *b = &c;
  printf("%d %d %d %d\n", a->f(), b->f(), b->g(), c.A::f());
  B *heap = new C;
  delete heap;
  {
    D d;
    visit(d);
    R *r = &d;
    V *v = r;
    printf("%d %d\n", r->rr(), v->v);
    r->who();
    L l;
    visit(l);
    D e = d;
    e.v = 43;
    e = d;
    printf("%d\n", e.v);
  }
  V *v = new D;
  delete v;
  Derived d;
  Base *bp = &d;
  Base *q = bp->clone();
  printf("%d %d\n", q->tag, static_cast<Derived *>(q)->extra);
  delete q;
  Impl i;
  Pure &p = i;
  p.go();
}
