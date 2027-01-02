// const_cast to a reference to a similar pointer.
// flags: -std=c++20
int f(const char **&a) { return a[0][0]; }
int main(int c, char **v) {
  char s[] = "x";
  char *p[] = {s};
  char **q = p;
  return f(const_cast<const char **&>(q)) - 'x';
}
