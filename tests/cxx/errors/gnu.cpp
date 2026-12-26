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
//# not a multiple
float x __attribute__((vector_size(6)));
//# invalid element type
struct A {}; struct S { A x __attribute__((vector_size(16))); };
//# power of two
typedef float A __attribute__((vector_size(12))), B;
//# invalid operands
typedef float V __attribute__((vector_size(16))); typedef double W __attribute__((vector_size(16))); V a; W b; void f() { a + b; }
//# need the target option -mavx
typedef float V __attribute__((vector_size(32))); V a; void f() { a = a + a; }
//# have 8 or 16 bytes
typedef float V __attribute__((vector_size(64))); V a; void f() { a = a + a; }
