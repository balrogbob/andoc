// size_t, ptrdiff_t and max_align_t come with every header of the library.
#include <vector>
ptrdiff_t d = -1;
size_t s = alignof(max_align_t);
int main() { return d + (s == 16); }
