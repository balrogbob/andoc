// A class hierarchy made by a random generator (virtual bases, vtables, thunks).
#include <stdio.h>

struct Log { const char *n; Log(const char *n) : n(n) { printf("+%s ", n); } Log(const Log &o) : n(o.n) { printf("c%s ", n); } ~Log() { printf("-%s ", n); } };
struct Em {}; struct Em2 {};
struct C0 {
  Log log;
  C0();
};

struct C1 : virtual C0 {
  short m1_0 : 6;
  virtual ~C1();
  virtual int v1(int a);
  virtual int v3(int a);
};

struct C2 : virtual C0 {
  int m2_0[2];
  Em m2_1;
  char m2_2[3];
  Log log;
  C2();
  virtual ~C2();
};

struct C3 : C2, virtual C1 {
  int m3_0;
  C3();
  virtual int v1(int a);
};

struct C4 : C3 {
  int m4_0;
  C4();
  virtual int v1(int a);
  virtual int v2(int a);
};

struct C5 : virtual C4 {
  char m5_0[3];
  bool m5_1;
  Log log;
  C5();
};

struct C6 : C2 {
  char m6_0[3];
  Em m6_1;
  int m6_2[2];
  C6();
};

struct C7 {
  double m7_0;
  C7();
  virtual int v0(int a);
};

int use(int k); extern int half;
#if !defined(PART) || PART == 1
C0::C0() : log("C0") { printf("C0() "); }

void show_C0(C0 &o) {
  puts("");
}
#else
void show_C0(C0 &);
#endif
#if !defined(PART) || PART == 2
C1::~C1() { printf("~C1 "); }
int C1::v1(int a) { return a + 11; }
int C1::v3(int a) { return a + 13; }

void show_C1(C1 &o) {
  printf("C0:%d ", (int)((char *)static_cast<C0 *>(&o) - (char *)&o));
  printf("C1.v1=%d ", static_cast<C1 &>(o).C1::v1(1) + static_cast<C1 &>(o).v1(1));
  printf("C1.v3=%d ", static_cast<C1 &>(o).C1::v3(1) + static_cast<C1 &>(o).v3(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C1 *>(&o)) == &o);
  puts("");
}
#else
void show_C1(C1 &);
#endif
#if !defined(PART) || PART == 1
C2::C2() : log("C2") { printf("C2() "); }
C2::~C2() { printf("~C2 "); }

void show_C2(C2 &o) {
  printf("C0:%d ", (int)((char *)static_cast<C0 *>(&o) - (char *)&o));
  printf("m2_0@%d ", (int)((char *)&o.m2_0 - (char *)&o));
  printf("m2_1@%d ", (int)((char *)&o.m2_1 - (char *)&o));
  printf("m2_2@%d ", (int)((char *)&o.m2_2 - (char *)&o));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C2 *>(&o)) == &o);
  puts("");
}
#else
void show_C2(C2 &);
#endif
#if !defined(PART) || PART == 2
C3::C3() { printf("C3() "); }
int C3::v1(int a) { return a + 31; }

void show_C3(C3 &o) {
  printf("C0:%d ", (int)((char *)static_cast<C0 *>(&o) - (char *)&o));
  printf("C1:%d ", (int)((char *)static_cast<C1 *>(&o) - (char *)&o));
  printf("C2:%d ", (int)((char *)static_cast<C2 *>(&o) - (char *)&o));
  printf("m3_0@%d ", (int)((char *)&o.m3_0 - (char *)&o));
  printf("C1.v1=%d ", static_cast<C1 &>(o).C1::v1(1) + static_cast<C1 &>(o).v1(1));
  printf("C1.v3=%d ", static_cast<C1 &>(o).C1::v3(1) + static_cast<C1 &>(o).v3(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C1 *>(&o)) == &o);
  printf("dc%d ", dynamic_cast<void *>(static_cast<C2 *>(&o)) == &o);
  printf("C3.v1=%d ", static_cast<C3 &>(o).C3::v1(1) + static_cast<C3 &>(o).v1(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C3 *>(&o)) == &o);
  puts("");
}
#else
void show_C3(C3 &);
#endif
#if !defined(PART) || PART == 1
C4::C4() { printf("C4() "); }
int C4::v1(int a) { return a + 41; }
int C4::v2(int a) { return a + 42; }

void show_C4(C4 &o) {
  printf("C0:%d ", (int)((char *)static_cast<C0 *>(&o) - (char *)&o));
  printf("C1:%d ", (int)((char *)static_cast<C1 *>(&o) - (char *)&o));
  printf("C2:%d ", (int)((char *)static_cast<C2 *>(&o) - (char *)&o));
  printf("C3:%d ", (int)((char *)static_cast<C3 *>(&o) - (char *)&o));
  printf("m4_0@%d ", (int)((char *)&o.m4_0 - (char *)&o));
  printf("C1.v1=%d ", static_cast<C1 &>(o).C1::v1(1) + static_cast<C1 &>(o).v1(1));
  printf("C1.v3=%d ", static_cast<C1 &>(o).C1::v3(1) + static_cast<C1 &>(o).v3(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C1 *>(&o)) == &o);
  printf("dc%d ", dynamic_cast<void *>(static_cast<C2 *>(&o)) == &o);
  printf("C3.v1=%d ", static_cast<C3 &>(o).C3::v1(1) + static_cast<C3 &>(o).v1(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C3 *>(&o)) == &o);
  printf("C4.v1=%d ", static_cast<C4 &>(o).C4::v1(1) + static_cast<C4 &>(o).v1(1));
  printf("C4.v2=%d ", static_cast<C4 &>(o).C4::v2(1) + static_cast<C4 &>(o).v2(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C4 *>(&o)) == &o);
  puts("");
}
#else
void show_C4(C4 &);
#endif
#if !defined(PART) || PART == 2
C5::C5() : log("C5") { printf("C5() "); }

void show_C5(C5 &o) {
  printf("C0:%d ", (int)((char *)static_cast<C0 *>(&o) - (char *)&o));
  printf("C1:%d ", (int)((char *)static_cast<C1 *>(&o) - (char *)&o));
  printf("C2:%d ", (int)((char *)static_cast<C2 *>(&o) - (char *)&o));
  printf("C3:%d ", (int)((char *)static_cast<C3 *>(&o) - (char *)&o));
  printf("C4:%d ", (int)((char *)static_cast<C4 *>(&o) - (char *)&o));
  printf("m5_0@%d ", (int)((char *)&o.m5_0 - (char *)&o));
  printf("m5_1@%d ", (int)((char *)&o.m5_1 - (char *)&o));
  printf("C1.v1=%d ", static_cast<C1 &>(o).C1::v1(1) + static_cast<C1 &>(o).v1(1));
  printf("C1.v3=%d ", static_cast<C1 &>(o).C1::v3(1) + static_cast<C1 &>(o).v3(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C1 *>(&o)) == &o);
  printf("dc%d ", dynamic_cast<void *>(static_cast<C2 *>(&o)) == &o);
  printf("C3.v1=%d ", static_cast<C3 &>(o).C3::v1(1) + static_cast<C3 &>(o).v1(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C3 *>(&o)) == &o);
  printf("C4.v1=%d ", static_cast<C4 &>(o).C4::v1(1) + static_cast<C4 &>(o).v1(1));
  printf("C4.v2=%d ", static_cast<C4 &>(o).C4::v2(1) + static_cast<C4 &>(o).v2(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C4 *>(&o)) == &o);
  printf("dc%d ", dynamic_cast<void *>(static_cast<C5 *>(&o)) == &o);
  puts("");
}
#else
void show_C5(C5 &);
#endif
#if !defined(PART) || PART == 1
C6::C6() { printf("C6() "); }

void show_C6(C6 &o) {
  printf("C0:%d ", (int)((char *)static_cast<C0 *>(&o) - (char *)&o));
  printf("C2:%d ", (int)((char *)static_cast<C2 *>(&o) - (char *)&o));
  printf("m6_0@%d ", (int)((char *)&o.m6_0 - (char *)&o));
  printf("m6_1@%d ", (int)((char *)&o.m6_1 - (char *)&o));
  printf("m6_2@%d ", (int)((char *)&o.m6_2 - (char *)&o));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C2 *>(&o)) == &o);
  printf("dc%d ", dynamic_cast<void *>(static_cast<C6 *>(&o)) == &o);
  puts("");
}
#else
void show_C6(C6 &);
#endif
#if !defined(PART) || PART == 2
C7::C7() { printf("C7() "); }
int C7::v0(int a) { return a + 70; }

void show_C7(C7 &o) {
  printf("m7_0@%d ", (int)((char *)&o.m7_0 - (char *)&o));
  printf("C7.v0=%d ", static_cast<C7 &>(o).C7::v0(1) + static_cast<C7 &>(o).v0(1));
  printf("dc%d ", dynamic_cast<void *>(static_cast<C7 *>(&o)) == &o);
  puts("");
}
#else
void show_C7(C7 &);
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
  { C1 *q = new C3; delete q; puts(""); }
  { C2 *q = new C3; delete q; puts(""); }
  { printf("C4 %d %d\n", (int)sizeof(C4), (int)alignof(C4)); C4 o; puts(""); show_C4(o); C4 p(o); puts(""); show_C4(p); p = o; puts("="); }puts("");
  { struct D : C4 { char tail; } d; printf("tail %d %d ", (int)sizeof(D), (int)((char *)&d.tail - (char *)&d)); show_C4(d); }puts("");
  { C1 *q = new C4; delete q; puts(""); }
  { C2 *q = new C4; delete q; puts(""); }
  { printf("C5 %d %d\n", (int)sizeof(C5), (int)alignof(C5)); C5 o; puts(""); show_C5(o); C5 p(o); puts(""); show_C5(p); p = o; puts("="); }puts("");
  { struct D : C5 { char tail; } d; printf("tail %d %d ", (int)sizeof(D), (int)((char *)&d.tail - (char *)&d)); show_C5(d); }puts("");
  { C1 *q = new C5; delete q; puts(""); }
  { C2 *q = new C5; delete q; puts(""); }
  { printf("C6 %d %d\n", (int)sizeof(C6), (int)alignof(C6)); C6 o; puts(""); show_C6(o); C6 p(o); puts(""); show_C6(p); p = o; puts("="); }puts("");
  { struct D : C6 { char tail; } d; printf("tail %d %d ", (int)sizeof(D), (int)((char *)&d.tail - (char *)&d)); show_C6(d); }puts("");
  { C2 *q = new C6; delete q; puts(""); }
  { printf("C7 %d %d\n", (int)sizeof(C7), (int)alignof(C7)); C7 o; puts(""); show_C7(o); C7 p(o); puts(""); show_C7(p); p = o; puts("="); }puts("");
  { struct D : C7 { char tail; } d; printf("tail %d %d ", (int)sizeof(D), (int)((char *)&d.tail - (char *)&d)); show_C7(d); }puts("");
}
#endif
