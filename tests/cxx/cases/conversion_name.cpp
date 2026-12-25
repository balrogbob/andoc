// Calls of conversion functions by their names.
#include <cstdio>
struct B { int z; };
struct A { operator int() const { return 1; } operator long() const { return operator int() + 1; } operator B() const { return {3}; } B b() { return this->operator B(); } 
  template <class T> operator T *() const { return 0; } };
int main() { A a; printf("%d %ld %d %d %d\n", a.operator int(), a.operator long(), a.b().z, a.operator B().z, a.operator char *() == 0); }
