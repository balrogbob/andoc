#include <cstdio>
int live;
struct It {
  int *n;
  It() : n(nullptr) { live++; }
  explicit It(int k) : n(new int(k)) { live++; }
  It(const It &o) : n(o.n) {
    printf("copy\n");
    live++;
  }
  It(It &&o) : n(o.n) {
    o.n = 0;
    printf("move\n");
    live++;
  }
  ~It() {
    printf("~%d\n", n ? *n : -1);
    live--;
  }
  It &operator++() {
    if (!--*n)
      n = nullptr;
    return *this;
  }
  int operator*() { return *n; }
  friend bool operator!=(const It &a, const It &b) { return a.n != b.n; }
};
It begin(It i) noexcept { return i; }
It end(It) noexcept { return It(); }
int main() {
  for (auto e : It(3))
    printf("%d\n", e);
  printf("live %d\n", live);
}
