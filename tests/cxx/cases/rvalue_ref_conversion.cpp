// A conversion to Q& does not make the argument of a Q&&.
// flags: -std=c++20
struct Q {
  Q() = default;
  Q(Q &&) = default;
  Q(const Q &) = delete;
  int v = 0;
};
struct SQ {
  Q q;
  operator Q &() { return q; }
  operator Q const &() const { return q; }
};
struct R {
  int v;
  R(Q const &q) : v(q.v) {}
  R(Q &&q) : v(q.v + 100) {}
  R(const R &) = default;
  R(R &&) = default;
  explicit R(int i) : v(i) {}
};
int main() {
  SQ s;
  s.q.v = 7;
  R r = R(s);
  return r.v != 7;
}
