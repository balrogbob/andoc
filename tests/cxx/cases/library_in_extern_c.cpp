// The C++ library's headers inside extern "C".
// flags: -std=c++20
extern "C" {
#include <cmath>
#include <cstdlib>
}
int main() { return std::abs(-3) - 3; }
