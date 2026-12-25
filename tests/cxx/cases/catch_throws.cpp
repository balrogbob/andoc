// The exception object's destructor throws when the handler ends.
extern "C" int printf(const char *, ...);
struct Ex { int v; Ex(int v) : v(v) {} Ex(const Ex &o) : v(o.v) {} ~Ex() noexcept(false) { printf("~Ex%d ", v); if (v == 3) throw 77; } }; struct G { int k; ~G() { printf("~G%d ", k); } };
int main() {
  try { G g{1}; try { G h{2}; throw Ex(3); } catch (Ex &e) { G i{3}; printf("in %d ", e.v); } printf("not here "); } catch (int i) { printf("got %d\n", i); }
  try { G g{1}; try { throw Ex(3); } catch (...) { printf("dots "); } printf("not here "); } catch (int i) { printf("got %d\n", i); }
  try { G g{1}; try { throw Ex(3); } catch (Ex e) { printf("by value %d ", e.v); e.v = 4; } printf("not here "); } catch (int i) { printf("got %d\n", i); }
  try { G g{1}; for (int i = 0; i < 2; i++) { try { throw Ex(3 - i); } catch (Ex &) { G j{9}; if (i == 0) goto out; } } out: printf("not here "); } catch (int i) { printf("got %d\n", i); }
  auto f = []() -> int { G g{5}; try { throw Ex(3); } catch (Ex &) { return 1; } }; try { printf("%d\n", f()); } catch (int i) { printf("got %d\n", i); }
}
