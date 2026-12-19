// cxl_main.cc - calls into the C++ COMDAT pair (cx_a.cc, cx_b.cc) without
// throwing, so no unwinding is needed.
#include <cstdio>
int call_a(int); int call_b(int);
int main() { printf("%d %d\n", call_a(0), call_b(0)); return 0; }
