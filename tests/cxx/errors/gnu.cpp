//# cannot convert 'double _Complex' to 'double'
_Complex double c; double d = c;
//# _Complex cannot be applied to 'bool'
_Complex bool c;
//# '<'
_Complex double c; bool b = c < c;
//# init_priority
struct A { A(); }; __attribute__((init_priority(3))) A a;
//# init_priority
struct A { A(); }; void f() { __attribute__((init_priority(300))) A a; }
//# init_priority
__attribute__((init_priority(300))) int a;
//# outside of a function
int x = ({ 1; });
//# needs a number
struct A {} a; int x = __real__ a;
//# vector types are not supported
float x __attribute__((vector_size(16)));
//# vector types are not supported
struct S { float x __attribute__((vector_size(16))); };
//# vector types are not supported
typedef float A __attribute__((vector_size(16))), B;
//# values of vector types
typedef float V __attribute__((vector_size(16))); V a; void f() { a + a; }
//# values of vector types
typedef float V __attribute__((vector_size(16))); float f(V *a) { return a[0][1]; }
