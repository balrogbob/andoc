// Host smoke test: exit 0 when calc gives the expected value (computed by gcc
// on Linux), 1 otherwise.
long calc(int n);

int main(void) {
  return calc(1000) == 805556L ? 0 : 1;
}
