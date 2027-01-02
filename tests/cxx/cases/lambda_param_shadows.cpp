// A parameter of a generic lambda with the name of a variable around it.
// flags: -std=c++20
int main() {
  auto r = [&](int n, auto &&r) -> int { return n ? n + r(n - 1, r) : 0; };
  auto recurse = [&](int n, auto &&recurse) -> int {
    if (n)
      return n + recurse(n - 1, recurse);
    return 0;
  };
  return r(3, r) + recurse(3, recurse) - 12;
}
