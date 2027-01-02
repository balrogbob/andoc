// What programs take from other headers, as with libstdc++.
// flags: -std=c++20
#include <algorithm>
#include <iostream>
#include <vector>
int main() {
  std::vector<int> v;
  *std::back_inserter(v) = 1;
  free(malloc(1));
  return v[0] - 1;
}
