// flags: -std=c++20
//# designated and other initializers cannot be mixed
struct A { int a, b; }; A a{.a = 1, 2};
//# designated and other initializers cannot be mixed
struct A { int a, b; }; A a{1, .b = 2};
//# names no member of 'A' after the one before it
struct A { int a, b; }; A a{.b = 1, .a = 2};
//# names no member of 'A' after the one before it
struct A { int a, b; }; A a{.a = 1, .a = 2};
//# is no aggregate
struct A { A(int); int a; }; A a{.a = 1};
//# only a class can have
int a[2] = {.x = 1};
//# only an array can have
struct A { int a, b; }; A a{[0] = 1};
//# increasing order
int a[3] = {[1] = 1, [0] = 2};
//# too many initializers for 'int[2]'
int a[2] = {[2] = 1};
//# too many initializers for 'A'
struct A { int a, b; }; A a(1, 2, 3);
//# too many initializers for 'int[2]'
int a[2](1, 2, 3);
//# needs a braced list
struct A { int a[2]; }; A a(1);
//# narrowing
struct A { int a; }; A a{.a = 1.5};
//# not a constant expression
int f(); constinit int x = f();
//# an enumeration's name
struct A {}; using enum A;
//# cannot convert 'const char8_t[2]'
const char *p = u8"x";
