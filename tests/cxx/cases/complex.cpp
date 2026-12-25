// flags: -std=gnu++17
extern "C" int printf(const char *, ...);
typedef _Complex double cd; typedef float __complex__ cf;
cd mul(cd a, cd b) { return a * b; } cf cfs(cf a) { return ~a; } _Complex int ci = 3; _Complex double g1 = 1.0 + 2.0i; 
void pr(cd x) { printf("%g %g\n", __real__ x, __imag__ x); }
int main() { cd a = 1.0 + 2.0i, b = {3.0, -1.0}; pr(a); pr(mul(a, b)); pr(a / b); pr(a + 1.0); pr(-a); __real__ a = 7; pr(a); cf f = 1.0f; f += 2.0fi; pr(cfs(f)); printf("%d %d\n", a == b, a != b); printf("%zu %d\n", sizeof(cd), __real__ ci); pr(g1); a = 5; pr(a); double d = __real__ a; printf("%g\n", d); cd arr[2] = {1.0, 2.0i}; pr(arr[1]); cd &r = arr[0]; r *= 2.0i; pr(r); auto z = a * 2.0; pr(z); a *= b; pr(a); bool t = (bool)a; printf("%d\n", t); if (a) printf("nz\n"); struct S { cd m; } s{{1, 2}}; pr(s.m); pr((cd)3); }
