//# deduced
auto a = 1, b = 2.0;
//# deduced
void f() { auto a = 1, b = 2.0; }
//# deduced
void f() { int i = 0; const auto *a = &i, b = 2.0; }
//# deduced
void f() { for (auto a = 1, b = 2u; ;) {} }
//# deduced
void f() { auto a = 1; auto c = a, &d = c, e = 'c'; }
//# deduced
int g(); auto x = g(), *y = "s";
//# redefinition of 'i'
void f() { for (int i = 0; i < 3; i++) { int i = 2; } }
//# redefinition of 'i'
void f() { if (int i = 0) { int i = 2; } }
//# redefinition of 'i'
void f() { if (int i = 0) ; else { int i = 2; } }
//# redefinition of 'i'
void f() { while (int i = 0) { int i = 2; } }
//# redefinition of 'i'
void f() { switch (int i = 0) { default: int i = 2; } }
//# redefinition of 'i'
void f() { int a[3]; for (int i : a) { int i = 2; } }
//# redefinition of 'i'
void f() { try { } catch (int i) { int i = 2; } }
//# redefinition of 'i'
void f(int i) { int i = 2; }
//# redefinition of 'i'
void f(int i) try { } catch (int i) { }
//# redefinition of 'i'
void f() { for (int i = 0; int i = 2; ) {} }
//# redefinition of 'i'
void f() { [](int i) { int i = 2; }; }
//# redefinition of 'i'
void f() { for (int i = 0; i < 3; i++) int i = 2; }
