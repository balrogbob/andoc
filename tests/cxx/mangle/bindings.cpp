// The names of structured bindings at namespace scope.
struct P { int a; double b; };
P f(); int arr[2] = {1, 2};
auto [x, y] = f();
auto &[ar, as] = arr;
static auto [sx, sy] = f();
namespace N { auto [nx, ny] = f(); auto [mx, my] = P{1, 2}; auto &&[rx, ry] = f(); }
int g() { return x + y + ar + as + sx + sy + N::nx + N::mx + N::rx; }
