struct ti {
  bool operator==(const ti &) const { return false; }
};
struct tag {
  static const ti &s() {
    static ti t;
    return t;
  }
};
template <class T> struct M {
  virtual void *g(const ti &t) noexcept {
    if (&t == &tag::s() || t == tag::s())
      return this;
    return nullptr;
  }
};
int main() {
  M<int> m;
  ti o;
  return !(m.g(tag::s()) == &m && !m.g(o));
}
