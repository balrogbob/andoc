#include "cxx_inline.h"
extern "C" int cxx_a_entry(int x) { return cxx_sq(x) + cxx_twice<int>(x) + cxx_local(x); }
