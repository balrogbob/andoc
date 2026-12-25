extern "C" int printf(const char *, ...);
struct N { int v; N(int v) : v(v) { printf("+%d ", v); } ~N() { printf("-%d ", v); } operator bool() const { return v; } };
N mk(int v) { return N(v); }
int main() { bool c = N(0) && N(1); printf("%d\n", c); c = mk(1) || mk(2); printf("%d\n", c); c = mk(0) || mk(3) && mk(4); printf("%d\n", c); 
  if (mk(0) && mk(5)) printf("x"); printf("\n"); while (mk(1) && mk(0)) ; printf("\n"); }
