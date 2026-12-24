// mix.cpp - the C++ side of mix.c, built by g++ or clang++ without library
// headers.
extern "C" int printf(const char *, ...);
extern "C" void c_throw(int kind, int v);
extern "C" void c_calls(void (*f)(int), int v);
extern "C" int c_catches(void (*f)(int), int v);

struct Trace {
  int id;
  ~Trace() { printf("~Trace %d\n", id); }
};
struct Base { int b; virtual ~Base() {} };
struct Derived : Base { int d; };

static __attribute__((noinline)) void thrower(int v) {
  Trace t{v};
  switch (v % 4) {
  case 0: throw v;
  case 1: throw (long)v;
  case 2: { Derived d; d.b = v; d.d = v + 1; throw d; }
  case 3: throw "text";
  }
}

extern "C" void cpp_frame(void (*f)(int, int), int kind, int v) {
  Trace t{1000 + v};
  try {
    f(kind, v);
  } catch (char c) {
    printf("wrong %c\n", c);
  }
}

extern "C" void cpp_main() {
  for (int kind = 0; kind < 3; kind++)
    try {
      Trace t{kind};
      c_throw(kind, 40 + kind);
    } catch (int i) {
      printf("C++ caught int %d\n", i);
    } catch (long l) {
      printf("C++ caught long %ld\n", l);
    } catch (...) {
      printf("C++ caught something\n");
    }
  for (int v = 0; v < 4; v++)
    try {
      c_calls(thrower, v);      // through andoc's frames
    } catch (int i) {
      printf("back: int %d\n", i);
    } catch (long l) {
      printf("back: long %ld\n", l);
    } catch (Base &b) {
      printf("back: Base %d\n", b.b);
    } catch (const char *s) {
      printf("back: %s\n", s);
    }
  for (int v = 0; v < 4; v++)
    try {
      printf("C returned %d\n", c_catches(thrower, v));
    } catch (Derived &d) {
      printf("not C's: Derived %d\n", d.d);
    } catch (...) {
      printf("not C's\n");
    }
}
