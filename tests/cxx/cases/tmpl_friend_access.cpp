namespace D {
template <class T, bool B> struct mb {};
template <class T> struct mb<T, true> {
  int f();
};
template <class T> struct hc {
protected:
  int code() const { return sizeof(T); }
};
template <class T, bool B> struct tr {
  static const bool v = B;
};
template <class T, class U, bool B = U::v> struct mb2 {};
template <class T, class U> struct mb2<T, U, true> {
  int f();
};
} // namespace D
template <class T, bool B> class ht : public D::mb<T, B>, public D::mb2<T, D::tr<T, B>>, private D::hc<T> {
  template <class Ta, bool Bb> friend struct D::mb;
  template <class Ta, class U, bool Bb> friend struct D::mb2;
  using hb = D::hc<T>;
};
template <class T> int D::mb<T, true>::f() { return static_cast<ht<T, true> *>(this)->code(); }
template <class T, class U> int D::mb2<T, U, true>::f() { return static_cast<ht<T, true> *>(this)->code(); }
int main() {
  ht<int, true> h;
  return h.D::mb<int, true>::f() + h.D::mb2<int, D::tr<int, true>>::f() - 8;
}
