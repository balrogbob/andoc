// flags: -std=c++20
#include <stdio.h>
#include <wchar.h>
char a[] = "abc";
const wchar_t *w = L"wide";
char16_t u16[] = u"\u00e9x";
char32_t u32[4] = U"ab";
const char *r = R"x(a\n"(b)")x";
auto c8 = u8"é";
int f(char) { return 1; }
int f(wchar_t) { return 2; }
int f(char16_t) { return 3; }
int f(char32_t) { return 4; }
int f(int) { return 5; }
int f(const char *) { return 6; }
int f(const wchar_t *) { return 7; }
int main() {
  printf("%s %zu %d %d %d %s %zu\n", a, wcslen(w), sizeof u16, u16[0], u32[1], r, sizeof(u8"é"));
  printf("%d%d%d%d%d%d%d\n", f('a'), f(L'a'), f(u'a'), f(U'a'), f('a' + 0), f("x"), f(L"x"));
  printf("%d %d\n", 1'000'000, 0b1010'1010);
}
