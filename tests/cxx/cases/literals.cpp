// Literals, tokens and character types.
#include <stdio.h>
#include <stddef.h>
void t(char) { puts("char"); } void t(wchar_t) { puts("wchar_t"); } void t(char16_t) { puts("char16_t"); } void t(char32_t) { puts("char32_t"); }
void t(int) { puts("int"); } void t(unsigned) { puts("unsigned"); } void t(long) { puts("long"); } void t(unsigned long) { puts("ulong"); } void t(long long) { puts("llong"); } void t(unsigned long long) { puts("ullong"); }
void t(float) { puts("float"); } void t(double) { puts("double"); } void t(long double) { puts("ldouble"); } void t(bool) { puts("bool"); } void t(signed char) { puts("schar"); } void t(unsigned char) { puts("uchar"); } void t(short) { puts("short"); }
void s(const char *) { puts("char*"); } void s(const wchar_t *) { puts("wchar_t*"); } void s(const char16_t *) { puts("char16_t*"); } void s(const char32_t *) { puts("char32_t*"); }
struct Km { long double v; };
constexpr Km operator""_km(long double v) { return Km{v}; }
constexpr unsigned long long operator"" _sq(unsigned long long v) { return v * v; }
size_t operator""_len(const char *p, size_t n) { return n; }
int operator""_ch(char c) { return c + 1; }
int operator""_raw(const char *p) { int n = 0; while (*p++) n++; return n; }
int main() {
  t('a'); t(L'a'); t(u'a'); t(U'a'); t('ab'); t(1); t(1u); t(1l); t(1ul); t(1ll); t(1ull); t(1.f); t(1.); t(1.l); t(true);
  t(0x7fffffff); t(0x80000000); t(2147483648); t(0xffffffffffffffff);
  s("a"); s(L"a"); s(u"a"); s(U"a"); s(R"(raw)");
  printf("%s|%s|\n", R"(a\nb"c)", R"xx(one)"
two)xx");
  printf("%d %d %d %g\n", 1'000'000, 0b1010'1010, 0xff'ff, 1'0.5);
  printf("%d %d %d\n", true and false, true or false, not true);
  int a = 6; a and_eq 3; a or_eq 8; a xor_eq 1; printf("%d %d %d %d\n", a, a bitand 3, a bitor 4, compl a);
  printf("%g %llu %zu %d %d\n", (double)(1.5_km).v, 12_sq, "hello"_len, 'a'_ch, 12345_raw);
  printf("%zu %zu %zu %zu %zu\n", sizeof('a'), sizeof(L'a'), sizeof(u"ab"), sizeof(U"ab"), sizeof(wchar_t));
  printf("%s\n", "con" "cat" R"(en)" "ated");
  int arr<:2:> = <%1, 2%>; printf("%d\n", arr<:1:>);
  char16_t c16 = 0x1234; auto p = c16 + 1; t(p); t(+c16); t(U'\U0001F600');
  wchar_t w = L'\x20ac'; printf("%d\n", (int)w);
  printf("%d %d\n", __cplusplus >= 201703L, (int)sizeof(char32_t));
  t(static_cast<short>(1)); short sh = 1; t(sh + sh); t(1 ? 1 : 'a'); t(1 ? 1.0f : 1);
  printf("%s\n", __func__);
}
