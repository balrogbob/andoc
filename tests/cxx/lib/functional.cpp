// <functional>.
#include <algorithm>
#include <functional>
#include <memory>
#include <utility>
#include <test.h>

static int add(int a, int b) { return a + b; }
struct Obj {
  int v;
  int plus(int x) const { return v + x; }
};
struct Big {
  long pad[8];
  int operator()() const { return int(pad[7]); }
};

int main() {
  std::function<int(int, int)> f = add;
  CHECK(f && f(1, 2) == 3 && f.target<int (*)(int, int)>() && f.target_type() == typeid(&add));
  std::function<int(int, int)> g = f;
  f = nullptr;
  CHECK(!f && f == nullptr && g != nullptr && g(2, 3) == 5);
  CHECK_THROWS(f(1, 1), std::bad_function_call);
  std::function<void()> empty_fp = static_cast<void (*)()>(nullptr);
  CHECK(!empty_fp);

  int calls = 0;
  std::function<void()> count = [&calls] { ++calls; };
  count();
  auto count2 = std::move(count);
  count2();
  CHECK(calls == 2);

  Big big{};
  big.pad[7] = 9;
  std::function<int()> heap = big;
  std::function<int()> heap2 = heap;
  std::function<int()> small = [] { return 1; };
  heap.swap(small);
  CHECK(heap() == 1 && small() == 9 && heap2() == 9);
  auto& self = heap2;
  heap2 = self;
  heap2 = std::move(heap);
  CHECK(heap2() == 1);

  {
    Counted c(5);
    std::function<int()> fc = [c] { return c.v; };
    std::function<int()> fc2 = fc;
    CHECK(fc2() == 5);
    Counted::fuse = 0;
    CHECK_THROWS(fc2 = fc, int);
    CHECK(fc2() == 5);
    Counted::fuse = -1;
  }
  CHECK(Counted::live == 0);

  std::function<int(const Obj&, int)> mf = &Obj::plus;
  std::function<int(Obj&)> md = &Obj::v;
  Obj o{10};
  CHECK(mf(o, 1) == 11 && md(o) == 10);
  std::function<long(int, int)> widened = add;
  std::function<void(int, int)> discard = add;
  CHECK(widened(1, 1) == 2);
  discard(1, 1);
  std::function deduced = add;
  std::function deduced2 = [](double d) { return d; };
  CHECK(deduced(1, 1) == 2 && deduced2(1.5) == 1.5);

  using namespace std::placeholders;
  auto sub = std::bind(std::minus<>(), _2, _1);
  CHECK(sub(1, 10) == 9);
  auto plus_o = std::bind(&Obj::plus, o, _1);
  auto plus_ref = std::bind(&Obj::plus, std::ref(o), 1);
  o.v = 20;
  CHECK(plus_o(1) == 11 && plus_ref() == 21);
  auto nested = std::bind(add, std::bind(add, _1, _1), 1);
  CHECK(nested(4) == 9);
  auto typed = std::bind<long>(add, _1, _2);
  CHECK(typed(1, 2) == 3);
  static_assert(std::is_bind_expression_v<decltype(sub)>);
  static_assert(std::is_placeholder_v<std::decay_t<decltype(_3)>> == 3);

  auto m = std::mem_fn(&Obj::plus);
  CHECK(m(o, 2) == 22 && m(&o, 3) == 23);
  auto odd = [](int x) { return x % 2 != 0; };
  CHECK(std::not_fn(odd)(2) && !std::not_fn(odd)(3));

  CHECK(std::invoke(add, 1, 2) == 3 && std::invoke(&Obj::v, o) == 20);
  CHECK(std::invoke(&Obj::plus, std::make_unique<Obj>(o), 1) == 21);
  int x = 1;
  std::reference_wrapper<int> r = std::ref(x);
  r.get() = 2;
  int& back = r;
  CHECK(x == 2 && back == 2 && std::cref(x) == 2);
  auto rf = std::ref(add);
  CHECK(rf(2, 2) == 4);

  CHECK(std::plus<int>()(1, 2) == 3 && std::minus<>()(5, 2.5) == 2.5);
  CHECK(std::less<>()(1, 2L) && std::greater<int>()(2, 1) && std::equal_to<>()(1, 1));
  CHECK(std::logical_and<>()(true, 1) && std::negate<>()(3) == -3 && std::bit_xor<>()(6, 3) == 5);
  CHECK(std::multiplies<>()(3, 4) == 12 && std::modulus<int>()(7, 3) == 1);
  CHECK(std::hash<int>()(5) == std::hash<int>()(5) && std::hash<bool>()(true) != 0 + 2);
  CHECK(std::hash<double>()(0.0) == std::hash<double>()(-0.0));
  CHECK(std::hash<long double>()(1.5L) == std::hash<long double>()(1.5L));
  static_assert(!std::is_default_constructible_v<std::hash<Obj>>);

  const char* text = "needle in haystack";
  const char* pat = "hay";
  auto at = std::search(text, text + 18, std::default_searcher(pat, pat + 3));
  CHECK(at - text == 10);
  std::printf("functional ok\n");
}
