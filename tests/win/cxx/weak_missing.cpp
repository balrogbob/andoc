// The address of a weak function or variable that no one defines is null.
extern "C" int printf(const char*, ...);
extern "C" void missing_function() __attribute__((weak));
extern "C" int missing_variable __attribute__((weak));
extern "C" int present() __attribute__((weak));
int present() { return 7; }
int main() {
  void (*volatile f)() = missing_function;
  int* volatile v = &missing_variable;
  printf("%d %d %d\n", f == nullptr, v == nullptr, present ? present() : 0);
  if (missing_function)
    missing_function();
}
