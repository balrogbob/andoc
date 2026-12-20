// Host smoke test, second unit: some work for the optimizer (loops, a switch,
// a struct, recursion), with a checksum that main compares.
struct acc {
  long sum;
  unsigned mix;
};

static long fib(int n) {
  return n < 2 ? n : fib(n - 1) + fib(n - 2);
}

static void step(struct acc *a, int i) {
  switch (i % 4) {
  case 0: a->sum += i; break;
  case 1: a->sum -= i / 2; break;
  case 2: a->mix = a->mix * 31u + (unsigned)i; break;
  default: a->sum ^= i; break;
  }
}

long calc(int n) {
  struct acc a = {0, 7};
  int v[64];
  for (int i = 0; i < 64; i++)
    v[i] = i * i - 3 * i;
  for (int i = 0; i < n; i++)
    step(&a, v[i & 63] + i);
  return a.sum + (long)(a.mix & 0xffff) + fib(20);
}
