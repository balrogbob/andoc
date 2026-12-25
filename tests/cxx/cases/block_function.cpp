namespace s {
extern "C++" inline int t() noexcept {
  int term() noexcept;
  return term();
}
int term() noexcept { return 3; }
inline int u() {
  extern int term();
  extern int vv;
  return term() + vv;
}
int vv = 2;
} // namespace s
int main() { return s::t() + s::u() - 8; }
