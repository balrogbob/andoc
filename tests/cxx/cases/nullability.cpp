// Android's headers use Clang's nullability words in C++ too.
#ifndef __andoc__
#define _Nonnull
#define _Nullable
#define _Null_unspecified
#endif
extern "C" int printf(const char *_Nonnull, ...);
typedef char *str;
static int len(const char *_Nonnull s, char *_Nullable *_Nullable out, int (*_Nonnull f)(int)) { int n = 0; while (s[n]) n++; if (out) *out = nullptr; return f(n); }
static str _Nullable none(str _Null_unspecified) { return nullptr; }
int main() { char *p = (char *)"x"; int n = len("abc", &p, [](int i) { return i * 2; }); printf("%d %d %d\n", n, p == nullptr, none(p) == nullptr); }
