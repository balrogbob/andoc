// The rand() behind random_shuffle.
#include <cstdlib>
#include <algorithm>

namespace std { inline namespace __ac { namespace __detail {

size_t __rand_below(size_t n) { return static_cast<size_t>(::rand()) % n; }

}}}
