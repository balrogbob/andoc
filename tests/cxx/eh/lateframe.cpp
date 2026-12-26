// Throws from functions that have their prologue after a few branches: the
// unwinder needs to know exactly where it is.
#include <cstdio>
#include <stdexcept>
#include <string>
#define NI __attribute__((noinline))
struct Note {
  const char *s;
  Note(const char *s) : s(s) {}
  ~Note() { std::printf("~%s ", s); }
};
int state[8];
NI int use(int a, int b) { state[b & 7] += a; return state[a & 7]; }
template <int N> NI int many(int op, int x, int *p) {
  switch (op) {
  case 0: return x;
  case 1: p[0]++; return p[1];
  case 2: p[1] = p[0] + 1; p[2] = x; return 2;
  case 3: state[1]++; state[2]--; return state[1] + N;
  case 4: p[3] ^= x; break;
  }
  if (x < 0) {
    p[0] = N;
    if (x == -1)
      return -1;
  }
  if (x > 1000)
    p[2] = x;
  else if (x != 7)
    return x + 1;
  Note n("many");
  int a = use(x, 1), b = use(x + N, 2);
  if (b + a != 123456789)
    throw x + N;
  return a * b;
}
NI int middle(int op, int x, int *p) {
  if (!p)
    return 0;
  Note n("middle");
  int k = many<1>(op, x, p) + many<2>(op, x + 1, p);
  return use(k, x) + k;
}
NI void thrower(int x) {
  if (x > 5)
    throw x;
  state[4]++;
}
// The call comes at once after the prologue, which has many short jumps before it.
NI int soon(int x, int *p) {
  if (x == 0) return 1;
  if (x == 1) { p[1]++; return 4; }
  if (x == 2) { p[2]++; return 3; }
  if (x == 3) { p[3]++; return 2; }
  if (p[0] == 99) return p[1];
  if (p[1] == 99) return p[2];
  if (p[2] == 99) return p[3];
  thrower(x);
  return 8;
}
NI const char *text(const std::string &s, int c) {
  if (c == 0) return "";
  if (c == 1) return s.c_str();
  if (c == 2) return state[3] > 100000 ? "big" : "small";
  std::string t = s + "!";
  if (t.size() == (size_t)c)
    throw std::runtime_error(t);
  return "long";
}
int main() {
  int p[4] = {1, 2, 3, 4}, live1 = 11, live2 = 22, live3 = 33;
  for (int op = 0; op < 7; op++)
    for (int x : {-2, -1, 5, 6, 7, 1001}) {
      try {
        std::printf("%d ", middle(op, x, op == 6 ? nullptr : p) != 0);
      } catch (int e) {
        std::printf("caught %d ", e);
      }
      live1 += live2, live2 += live3, live3++;
    }
  std::puts("");
  for (int x = 0; x < 9; x++)
    try {
      std::printf("%d ", soon(x, p));
    } catch (int e) {
      std::printf("caught %d ", e);
    }
  std::puts("");
  for (int c = 0; c < 7; c++)
    try {
      std::printf("%s ", text("four", c));
    } catch (const std::exception &e) {
      std::printf("caught %s ", e.what());
    }
  std::printf("%d %d %d\n", live1, live2, live3);
}
