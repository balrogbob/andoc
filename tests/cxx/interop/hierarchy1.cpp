// A class hierarchy made by a random generator (virtual bases, vtables, thunks).
#include <stdio.h>

struct Log { const char *n; Log(const char *n) : n(n) { printf("+%s ", n); } Log(const Log &o) : n(o.n) { printf("c%s ", n); } ~Log() { printf("-%s ", n); } };
struct Em {}; struct Em2 {};
struct C0 {
  double m0_0;
  Log log;
  C0();
};

struct C1 : virtual C0 {
  Em2 m1_0;
  char m1_1;
  Log log;
  C1();
  virtual ~C1();
  virtual int v1(int a);
  virtual int v3(int a);
};

struct C2 : C1 {
  short m2_0;
  char m2_1[3];
  C2();
};

struct C3 {
  long m3_0;
  virtual ~C3();
};

struct C4 : virtual C2 {
  C4();
};

struct C5 {
  Log log;
  C5();
};

int use(int k); extern int half;
#if !defined(PART) || PART == 1
C0::C0() : log("C0") { printf("C0() "); }

void show_C0(C0 &o) {
  printf("m0_0@%d ", (int)((char *)&o.m0_0 - (char *)&o));
  puts("");
}
#else
void show_C0(C0 &);
#endif
#if !defined(PART) || PART == 2
C1::C1() : log("C1") { printf("C1() "); }
C1::~C1() { printf("~C1 "); }
int C1::v1(int a) { return a + 11; }
int C1::v3(int a) { return a + 13; }

void show_C1(C1 &o) {
  printf("C0:%d ", (int)((char *)static_cast<C0 *>(&o) - (char *)&o));
  printf("m1_0@%d ", (int)((char *)&o.m1_0 - (char *)&o));
  printf("m1_1@%d ", (int)((char *)&o.m1_1 - (char *)&o));
  printf("C1.v1=%d ", static_cast<C1 &>(o).C1::v1(1) + static_cast<C1 &>(o).v1(1));
  printf("C1.v3=%d ", static_cast<C1 &>(o).C1::v3(1) + static_cast<C1 &>(o).v3(1));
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
  printf("m2_1@%d ", (int)((char *)&o.m2_1 - (char *)&o));
  printf("C1.v1=%d ", static_cast<C1 &>(o).C1::v1(1) + static_cast<C1 &>(o).v1(1));
  printf("C1.v3=%d ", static_cast<C1 &>(o).C1::v3(1) + static_cast<C1 &>(o).v3(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C1 *>(&o)) == &o);
  printf("dc%d ", dynamic_cast<void *>(static_cast<C2 *>(&o)) == &o);
  puts("");
}
#else
void show_C2(C2 &);
#endif
#if !defined(PART) || PART == 2
C3::~C3() { printf("~C3 "); }

void show_C3(C3 &o) {
  printf("m3_0@%d ", (int)((char *)&o.m3_0 - (char *)&o));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C3 *>(&o)) == &o);
  puts("");
}
#else
void show_C3(C3 &);
#endif
#if !defined(PART) || PART == 1
C4::C4() { printf("C4() "); }

void show_C4(C4 &o) {
  printf("C0:%d ", (int)((char *)static_cast<C0 *>(&o) - (char *)&o));
  printf("C1:%d ", (int)((char *)static_cast<C1 *>(&o) - (char *)&o));
  printf("C2:%d ", (int)((char *)static_cast<C2 *>(&o) - (char *)&o));
  printf("C1.v1=%d ", static_cast<C1 &>(o).C1::v1(1) + static_cast<C1 &>(o).v1(1));
  printf("C1.v3=%d ", static_cast<C1 &>(o).C1::v3(1) + static_cast<C1 &>(o).v3(1));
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

void show_C5(C5 &o) {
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
  { C1 *q = new C2; delete q; puts(""); }
  { printf("C3 %d %d\n", (int)sizeof(C3), (int)alignof(C3)); C3 o; puts(""); show_C3(o); C3 p(o); puts(""); show_C3(p); p = o; puts("="); }puts("");
  { struct D : C3 { char tail; } d; printf("tail %d %d ", (int)sizeof(D), (int)((char *)&d.tail - (char *)&d)); show_C3(d); }puts("");
  { printf("C4 %d %d\n", (int)sizeof(C4), (int)alignof(C4)); C4 o; puts(""); show_C4(o); C4 p(o); puts(""); show_C4(p); p = o; puts("="); }puts("");
  { struct D : C4 { char tail; } d; printf("tail %d %d ", (int)sizeof(D), (int)((char *)&d.tail - (char *)&d)); show_C4(d); }puts("");
  { C1 *q = new C4; delete q; puts(""); }
  { printf("C5 %d %d\n", (int)sizeof(C5), (int)alignof(C5)); C5 o; puts(""); show_C5(o); C5 p(o); puts(""); show_C5(p); p = o; puts("="); }puts("");
  { struct D : C5 { char tail; } d; printf("tail %d %d ", (int)sizeof(D), (int)((char *)&d.tail - (char *)&d)); show_C5(d); }puts("");
}
#endif
