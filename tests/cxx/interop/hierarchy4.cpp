// A class hierarchy made by a random generator (virtual bases, vtables, thunks).
#include <stdio.h>

struct Log { const char *n; Log(const char *n) : n(n) { printf("+%s ", n); } Log(const Log &o) : n(o.n) { printf("c%s ", n); } ~Log() { printf("-%s ", n); } };
struct Em {}; struct Em2 {};
struct C0 {
  C0();
  virtual int v2(int a);
  virtual int v4(int a);
};

struct C1 : C0 {
  C1();
};

struct C2 : virtual C1 {
  Em2 m2_0;
  C2();
};

struct C3 {
  bool m3_0;
  Em m3_1;
  int m3_2;
  Log log;
  C3();
};

struct C4 : virtual C2 {
};

struct C5 {
  short m5_0;
  Em m5_1;
  char m5_2[3];
  Log log;
  C5();
  virtual ~C5();
};

int use(int k); extern int half;
#if !defined(PART) || PART == 1
C0::C0() { printf("C0() "); }
int C0::v2(int a) { return a + 2; }
int C0::v4(int a) { return a + 4; }

void show_C0(C0 &o) {
  printf("C0.v2=%d ", static_cast<C0 &>(o).C0::v2(1) + static_cast<C0 &>(o).v2(1));
  printf("C0.v4=%d ", static_cast<C0 &>(o).C0::v4(1) + static_cast<C0 &>(o).v4(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C0 *>(&o)) == &o);
  puts("");
}
#else
void show_C0(C0 &);
#endif
#if !defined(PART) || PART == 2
C1::C1() { printf("C1() "); }

void show_C1(C1 &o) {
  printf("C0:%d ", (int)((char *)static_cast<C0 *>(&o) - (char *)&o));
  printf("C0.v2=%d ", static_cast<C0 &>(o).C0::v2(1) + static_cast<C0 &>(o).v2(1));
  printf("C0.v4=%d ", static_cast<C0 &>(o).C0::v4(1) + static_cast<C0 &>(o).v4(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C0 *>(&o)) == &o);
  printf("dc%d ", dynamic_cast<void *>(static_cast<C1 *>(&o)) == &o);
  puts("");
}
#else
void show_C1(C1 &);
#endif
#if !defined(PART) || PART == 1
C2::C2() { printf("C2() "); }

void show_C2(C2 &o) {
  printf("C0:%d ", (int)((char *)static_cast<C0 *>(&o) - (char *)&o));
  printf("C1:%d ", (int)((char *)static_cast<C1 *>(&o) - (char *)&o));
  printf("m2_0@%d ", (int)((char *)&o.m2_0 - (char *)&o));
  printf("C0.v2=%d ", static_cast<C0 &>(o).C0::v2(1) + static_cast<C0 &>(o).v2(1));
  printf("C0.v4=%d ", static_cast<C0 &>(o).C0::v4(1) + static_cast<C0 &>(o).v4(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C0 *>(&o)) == &o);
  printf("dc%d ", dynamic_cast<void *>(static_cast<C1 *>(&o)) == &o);
  printf("dc%d ", dynamic_cast<void *>(static_cast<C2 *>(&o)) == &o);
  puts("");
}
#else
void show_C2(C2 &);
#endif
#if !defined(PART) || PART == 2
C3::C3() : log("C3") { printf("C3() "); }

void show_C3(C3 &o) {
  printf("m3_0@%d ", (int)((char *)&o.m3_0 - (char *)&o));
  printf("m3_1@%d ", (int)((char *)&o.m3_1 - (char *)&o));
  printf("m3_2@%d ", (int)((char *)&o.m3_2 - (char *)&o));
  puts("");
}
#else
void show_C3(C3 &);
#endif
#if !defined(PART) || PART == 1

void show_C4(C4 &o) {
  printf("C0:%d ", (int)((char *)static_cast<C0 *>(&o) - (char *)&o));
  printf("C1:%d ", (int)((char *)static_cast<C1 *>(&o) - (char *)&o));
  printf("C2:%d ", (int)((char *)static_cast<C2 *>(&o) - (char *)&o));
  printf("C0.v2=%d ", static_cast<C0 &>(o).C0::v2(1) + static_cast<C0 &>(o).v2(1));
  printf("C0.v4=%d ", static_cast<C0 &>(o).C0::v4(1) + static_cast<C0 &>(o).v4(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C0 *>(&o)) == &o);
  printf("dc%d ", dynamic_cast<void *>(static_cast<C1 *>(&o)) == &o);
  printf("dc%d ", dynamic_cast<void *>(static_cast<C2 *>(&o)) == &o);
  printf("dc%d ", dynamic_cast<void *>(static_cast<C4 *>(&o)) == &o);
  puts("");
}
#else
void show_C4(C4 &);
#endif
#if !defined(PART) || PART == 2
C5::C5() : log("C5") { printf("C5() "); }
C5::~C5() { printf("~C5 "); }

void show_C5(C5 &o) {
  printf("m5_0@%d ", (int)((char *)&o.m5_0 - (char *)&o));
  printf("m5_1@%d ", (int)((char *)&o.m5_1 - (char *)&o));
  printf("m5_2@%d ", (int)((char *)&o.m5_2 - (char *)&o));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C5 *>(&o)) == &o);
  puts("");
}
#else
void show_C5(C5 &);
#endif
#if !defined(PART) || PART == 1
int main() {
  { printf("C0 %d %d\n", (int)sizeof(C0), (int)alignof(C0)); C0 o; puts(""); show_C0(o); C0 p(o); puts(""); show_C0(p); p = o; puts("="); }puts("");
  { struct D : C0 { char tail; } d; printf("tail %d %d ", (int)sizeof(D), (int)((char *)&d.tail - (char *)&d)); show_C0(d); }puts("");
  { printf("C1 %d %d\n", (int)sizeof(C1), (int)alignof(C1)); C1 o; puts(""); show_C1(o); C1 p(o); puts(""); show_C1(p); p = o; puts("="); }puts("");
  { struct D : C1 { char tail; } d; printf("tail %d %d ", (int)sizeof(D), (int)((char *)&d.tail - (char *)&d)); show_C1(d); }puts("");
  { printf("C2 %d %d\n", (int)sizeof(C2), (int)alignof(C2)); C2 o; puts(""); show_C2(o); C2 p(o); puts(""); show_C2(p); p = o; puts("="); }puts("");
  { struct D : C2 { char tail; } d; printf("tail %d %d ", (int)sizeof(D), (int)((char *)&d.tail - (char *)&d)); show_C2(d); }puts("");
  { printf("C3 %d %d\n", (int)sizeof(C3), (int)alignof(C3)); C3 o; puts(""); show_C3(o); C3 p(o); puts(""); show_C3(p); p = o; puts("="); }puts("");
  { struct D : C3 { char tail; } d; printf("tail %d %d ", (int)sizeof(D), (int)((char *)&d.tail - (char *)&d)); show_C3(d); }puts("");
  { printf("C4 %d %d\n", (int)sizeof(C4), (int)alignof(C4)); C4 o; puts(""); show_C4(o); C4 p(o); puts(""); show_C4(p); p = o; puts("="); }puts("");
  { struct D : C4 { char tail; } d; printf("tail %d %d ", (int)sizeof(D), (int)((char *)&d.tail - (char *)&d)); show_C4(d); }puts("");
  { printf("C5 %d %d\n", (int)sizeof(C5), (int)alignof(C5)); C5 o; puts(""); show_C5(o); C5 p(o); puts(""); show_C5(p); p = o; puts("="); }puts("");
  { struct D : C5 { char tail; } d; printf("tail %d %d ", (int)sizeof(D), (int)((char *)&d.tail - (char *)&d)); show_C5(d); }puts("");
}
#endif
