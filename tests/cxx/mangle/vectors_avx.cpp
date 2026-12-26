// flags: -mavx
typedef float V __attribute__((vector_size(32)));
typedef long long L __attribute__((vector_size(32)));
typedef double D __attribute__((vector_size(32)));
typedef unsigned char B __attribute__((vector_size(32)));
V f(V a, L *b, const V &c) { return a; }
template <class T, class... U> int g(T, U...) { return sizeof(T); }
struct S { void m(D, B (*)(B)); };
void S::m(D, B (*)(B)) {}
int h(V v, D d, B b) { return g(v) + g(d, b, v); }
