//# is not captured
int f(int x) { return [] { return x; }(); }
//# is not captured
struct S { int a; int f() { return [] { return a; }(); } };
//# is not captured
struct S { int a; int f(int k) { return [k] { return this->a; }(); } };
//# not mutable
int f(int x) { return [x] { x++; return x; }(); }
//# captured twice
int f(int x) { return [x, x] { return x; }(); }
//# 'this' is not available here
int f(int x) { return [this] { return 1; }(); }
//# captured twice
struct S { int a; int f() { return [this, *this] { return a; }(); } };
//# outside of a function cannot have a capture-default
int g = [=] { return 1; }();
//# deleted
int f(int x) { auto l = [x] { return x; }; auto m = l; m = l; return m(); }
//# deleted function '<lambda>
int f() { auto l = [] { return 1; }; decltype(l) m; return m(); }
//# cannot convert
int f(int x) { int (*p)() = [x] { return x; }; return p(); }
//# cannot convert
int f(int x) { int (*p)() = [](int) { return 1; }; return p(); }
//# is no variable
int g(); int f() { return [g] { return g(); }(); }
//# was not declared
int f() { return [zz] { return 1; }(); }
//# captured too
int f(int x) { return [x](int x) { return x; }(1); }
//# deduced as
auto g = [](bool b) { if (b) return 1; return 2.0; };
//# expected '{'
auto g = [](bool b) int { return 1; };
//# cannot be called with
int f() { return [](int a) { return a; }("x"); }
//# cannot use the local variable
int f(int x) { return [](int k = x) { return k; }(); }
//# is not captured
void f(int x) { [&] { [] { return x; }(); }(); }
//# const type
void f(int x) { [=] { return [&] { return ++x; }(); }(); }
//# expected a capture
void f(int x) { [=, ] { }; }
//# deleted
struct N { N(); N(const N &) = delete; }; void f() { N n; [n] { (void)n; }(); }
//# not a constant expression
int g(); constexpr int k = [] { return g(); }();
//# incomplete
struct I; void f() { [](I i) { }; }
