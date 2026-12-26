// #pragma GCC target counts where a function or template is defined, not where it
// is used, instantiated or generated.
#include <cstdio>
#ifdef __x86_64__
#include <immintrin.h>
#ifdef __AVX2__               // some builds of g++ have it by default
#define ALWAYS
#endif
int before(int *p);          // declared without, defined with
template <class T> struct Forward;
#pragma GCC push_options
#pragma GCC target("avx2")
struct Base {
  __m256i v;
  Base() : v{__m256i()} {}
  Base(__m256i x) : v(x) {}
};
template <class C> struct Vec : Base {
  Vec() : Base() {}
  Vec(__m256i x) : Base(x) {}
  int get() const { return _mm256_extract_epi32(v, 3); }
  friend Vec operator+(Vec a, Vec b) { return Vec(_mm256_add_epi32(a.v, b.v)); }
  template <int N> Vec shifted() const { return Vec(_mm256_slli_epi32(this->v, N)); }
  int outside() const;
};
template <class C> int Vec<C>::outside() const { return _mm256_extract_epi32(v, 7); }
template <class T> struct Forward { T v; int get() { return _mm256_extract_epi32(v, 1); } };
template <class T> int sum(T *p) {
  Vec<char> x(_mm256_loadu_si256((const __m256i *)p));
  auto twice = [](Vec<char> z) { return (z + z).get(); };
  Vec<char> copy = x, zero;
  copy = copy + zero;
  Forward<__m256i> f = {copy.v};
  return twice(x + x) + x.template shifted<2>().get() + copy.outside() + f.get();
}
#pragma GCC pop_options
#if defined __AVX2__ && !defined ALWAYS
#error "still"
#endif
static int plain(int *p) { return sum(p) + before(p); }
#pragma GCC push_options
#pragma GCC target("avx2")
int before(int *p) { return Vec<long>(_mm256_loadu_si256((const __m256i *)p)).get(); }
__attribute__((target("no-avx"))) static int without(int x) { return x + 1; }
#pragma GCC pop_options
int main() {
  int a[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  if (!__builtin_cpu_supports("avx2"))
    puts("46");
  else
    printf("%d\n", plain(a));
  return without(1) - 2;
}
#else
int main() { puts("46"); }
#endif
