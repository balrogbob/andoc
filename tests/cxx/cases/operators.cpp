#include <stdio.h>
#include <stddef.h>
struct V {
  int v[3] = {1, 2, 3};
  int &operator[](int i) { return v[i]; }
  int operator[](int i) const { return v[i] * 10; }
  int operator()(int a, int b = 4) const { return a * b; }
  int operator()() { return 0; }
  V &operator++() {
    v[0]++;
    return *this;
  }
  V operator++(int) {
    V t = *this;
    v[0]++;
    return t;
  }
  V *operator->() { return this; }
  V &operator,(int k) {
    v[0] += k;
    return *this;
  }
  bool operator!() const { return false; }
  V operator-() const {
    V r;
    r.v[0] = -v[0];
    return r;
  }
  int operator*() const { return v[0]; }
  bool operator&&(const V &) const {
    puts("&&");
    return true;
  }
  V *operator&() {
    puts("&");
    return this;
  }
  int operator->*(int k) { return k + v[0]; }
};
struct It {
  int i;
  int operator*() const { return i; }
  It &operator++() {
    i++;
    return *this;
  }
  friend bool operator!=(It a, It b) { return a.i != b.i; }
};
struct Rg {
  int n;
};
It begin(Rg) { return {0}; }
It end(Rg r) { return {r.n}; }
struct Chain {
  V v;
  struct In {
    V *p;
    V *operator->() { return p; }
  };
  In operator->() { return In{&v}; }
};
int operator+(const V &a, int k) { return a[0] + k; }
int operator+(int k, const V &a) { return 1000 + k; }
bool operator<(const V &a, const V &b) { return *a < *b; }
int main() {
  V v;
  const V c;
  v[1] = 9;
  printf("%d %d %d %d\n", v[1], c[1], c(3), v());
  V w = v++;
  ++v;
  printf("%d %d %d\n", w[0], v->v[0], *-v);
  (v, 5);
  printf("%d %d %d\n", *v, !v, v && c);
  V *p = &v;
  printf("%d\n", v->*3);
  for (int i : Rg{4})
    printf("%d ", i);
  Chain ch;
  printf("%d %d %d %d\n", ch->v[2], v + 1, 1 + v, w < v);
  printf("%d\n", v.operator[](2) + v.operator()(2, 3) + operator+(v, 1));
}
