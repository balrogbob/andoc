#include <cstdio>
#include <stdexcept>
#include <string>
#ifdef __ANDOC_WINDOWS__
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif
struct Say {
  const char* name;
  Say(const char* n) : name(n) { printf("  dll +%s\n", name); fflush(stdout); }
  ~Say() { printf("  dll -%s\n", name); fflush(stdout); }
};
static Say s("static");
static thread_local Say t("thread");
EXPORT int dll_add(int a, int b) { return a + b; }
EXPORT void dll_local() { printf("  dll %s\n", t.name); }
EXPORT void dll_throw(const std::string& what) {
  Say inner("frame");
  throw std::runtime_error(what);
}
