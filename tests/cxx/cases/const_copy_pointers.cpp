// Constants copied with pointers in them and an int at their end.
struct A { const char *p; int n; };
struct B : A { const char *q; int k; constexpr B(A a, const char *q, int k) : A(a), q(q), k(k) {} };
struct L { B b; int z; constexpr L(B b) : b(b), z(b.n) {} };
constexpr B mk() { return B(A{"abc", 3}, "de", 2); }
constexpr L l = mk();
static const L arr[2] = {mk(), B(A{l.b.p + 1, 2}, l.b.q, 9)};
extern "C" int printf(const char *, ...);
int main() { printf("%s %d %s %d %d %s %d %d\n", l.b.p, l.b.n, l.b.q, l.b.k, l.z, arr[1].b.p, arr[1].z, arr[1].b.k); }
