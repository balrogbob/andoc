// windows: skip max_align_t has an alignment of 8
// size_t, ptrdiff_t and max_align_t come with every header of the library, and
// the functions of <locale.h> with <string>.
#include <vector>
#include <string>
ptrdiff_t d = -1;
size_t s = alignof(max_align_t);
int main() { return LC_ALL_MASK == 0 || d + (s == 16) != 0; }
