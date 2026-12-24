#include "exceptions.h"

struct G {
  N a, b;
};
void f() {
  N a[3];
  N b[4] = {1, 2, 3};
  N c[] = {4, 5};
  G g = {6, 7};
  G h[2] = {{8, 9}, {10}};
}
int main() { sweep(f, 18); }
