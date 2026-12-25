// Explicit instantiations after `extern template` and uses, and functions with
// C linkage that are declared in blocks.
extern "C" int printf(const char *, ...);
template<int N> int f(int a) { return a + N; }
extern template int f<3>(int);
template<class T> struct Q { Q(); int f() { return 1; } int g(); static T s; T k = 9; };
template<class T> Q<T>::Q() = default;
template<class T> int Q<T>::g() { return 2; }
template<class T> T Q<T>::s = 5;
extern template struct Q<int>;
struct L { enum class E { a, b }; template<E e> int c(int); int g(); };
extern template int L::c<L::E::a>(int);
inline int user() { Q<int> q; return q.f() + q.g() * 10 + Q<int>::s * 100 + q.k * 1000 + f<3>(1) * 10000; }
#if PART == 1
int part1() { return user(); }
int L::g() { return c<E::a>(1); }
template<L::E e> int L::c(int x) { return x + (int)e + 5; }
template int L::c<L::E::a>(int);
template int f<3>(int);
template struct Q<int>;
extern "C" int slow(int a) { return a * 2; }
extern "C" { int value = 6; }
int plain(int a) { return a * 3; }
#else
extern "C" {
static int in(int a) { int slow(int); extern int value; return slow(a) + value; }
int out(int a) { int slow(int); return in(a) + slow(1); }
}
int part1();
int main() {
  int plain(int);
  L l;
  printf("%d %d %d %d %d %d\n", user(), part1(), l.g(), l.c<L::E::a>(2), out(3), plain(4));
}
#endif
