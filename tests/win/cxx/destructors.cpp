// The order of destructors of static and thread_local objects, in the program
// and in a DLL, and an exception that the DLL throws.
// flags: -std=c++17
// dll: destructors_dll.cc
// posix: skip BP programs have no DLLs of their own
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <thread>

struct Say {
  const char* name;
  Say(const char* n) : name(n) { printf("+%s\n", name); fflush(stdout); }
  ~Say() { printf("-%s\n", name); fflush(stdout); }
};
Say first("first"), second("second");
thread_local Say local("local");

int dll_add(int a, int b);
void dll_throw(const std::string& what);
void dll_local();

int main() {
  printf("main %d\n", dll_add(2, 3));
  std::thread([] {
    printf("%s in a thread\n", local.name);
    dll_local();
  }).join();
  try {
    Say inner("inner");
    dll_throw("from the DLL");
  } catch (const std::runtime_error& e) {
    printf("caught %s\n", e.what());
  }
  printf("%s in main\n", local.name);
  static Say last("last");
  atexit([] { printf("atexit\n"); fflush(stdout); });
}
