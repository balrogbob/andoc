// Constructors, destructors, member initializers and copies.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

class String {
  char *data;
  size_t len;
public:
  String() : data(nullptr), len(0) {}
  String(const char *s) : data((char *)malloc(strlen(s) + 1)), len(strlen(s)) { strcpy(data, s); }
  String(const String &o) : String(o.c_str()) { printf("copy %s\n", c_str()); }
  String(String &&o) noexcept : data(o.data), len(o.len) { o.data = nullptr; o.len = 0; printf("move %s\n", c_str()); }
  ~String() { printf("free %s\n", c_str()); free(data); }
  String &operator=(const String &o) {
    if (this != &o) {
      String t(o);
      swap(t);
    }
    return *this;
  }
  String &operator=(String &&o) noexcept { swap(o); return *this; }
  void swap(String &o) { char *d = data; data = o.data; o.data = d; size_t l = len; len = o.len; o.len = l; }
  const char *c_str() const { return data ? data : ""; }
  size_t size() const { return len; }
  char &operator[](size_t i) { return data[i]; }
  char operator[](size_t i) const { return data[i]; }
  friend String operator+(const String &a, const String &b);
  bool operator==(const String &o) const { return len == o.len && !strcmp(c_str(), o.c_str()); }
  explicit operator bool() const { return len != 0; }
};

String operator+(const String &a, const String &b) {
  char buf[100];
  snprintf(buf, sizeof buf, "%s%s", a.c_str(), b.c_str());
  return String(buf);
}

struct Person {
  String name = "nobody";
  int age = 30;
  String title;
  Person() {}
  Person(const char *n, int a) : name(n), age(a) {}
  Person(const char *n) : Person(n, 18) { title = "Mx"; }
};

String make(int k) {
  if (k == 0)
    return "zero";
  if (k == 1) {
    String s("one");
    return s;
  }
  String t = "many";
  return t + "!";
}

static void take(String s) { printf("take %s\n", s.c_str()); }

struct Agg { int a; String s; double d; };

int main() {
  String a = "abc", b(a), c;
  c = a + "def";
  printf("%s %s %s %zu\n", a.c_str(), b.c_str(), c.c_str(), c.size());
  c[0] = 'X';
  const String &r = c;
  printf("%c%c %d %d\n", r[0], r[1], a == b, a == c);
  if (c)
    printf("c is not empty\n");
  Person p, q("Ann", 40), z("Bob");
  printf("%s %d, %s %d, %s %d %s\n", p.name.c_str(), p.age, q.name.c_str(), q.age, z.name.c_str(), z.age, z.title.c_str());
  p = q;
  printf("%s %d\n", p.name.c_str(), p.age);
  Person w = z;
  w = Person("Tmp");
  for (int i = 0; i < 3; i++)
    printf("make %s\n", make(i).c_str());
  take(a);
  take("lit");
  take(static_cast<String &&>(b));
  printf("b='%s'\n", b.c_str());
  Agg g = {1, "agg", 2.5}, h = {2}, k{};
  printf("%d %s %g %d '%s' %g %d\n", g.a, g.s.c_str(), g.d, h.a, h.s.c_str(), h.d, k.a);
  Agg copy = g;
  copy.s = h.s;
  String arr[3] = {"x", "y"};
  printf("%s%s%s\n", arr[0].c_str(), arr[1].c_str(), arr[2].c_str());
  return 0;
}
