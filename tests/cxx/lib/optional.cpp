// <optional>, <variant> and <any>.
#include <tuple>
#include <any>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>
#include <test.h>

struct NotCopyable { NotCopyable() = default; NotCopyable(const NotCopyable&) = delete; };
struct Throws {
  Throws(int) { throw 1; }
  Throws() = default;
  Throws(const Throws&) {}
};
struct Lit { int v; constexpr Lit(int v) : v(v) {} };

constexpr std::optional<Lit> cl{Lit(4)};
static_assert(cl && cl->v == 4 && (*cl).v == 4);
constexpr std::variant<int, char, Lit> cv{'a'};
static_assert(cv.index() == 1 && std::get<char>(cv) == 'a');
static_assert(*std::get_if<1>(&cv) == 'a');
static_assert(std::is_trivially_copyable_v<std::optional<int>>);
static_assert(std::is_trivially_destructible_v<std::variant<int, double>>);
static_assert(!std::is_copy_constructible_v<std::optional<NotCopyable>>);
static_assert(!std::is_copy_constructible_v<std::variant<int, NotCopyable>>);
static_assert(std::is_move_constructible_v<std::optional<MoveOnly>>);
static_assert(!std::is_copy_assignable_v<std::optional<MoveOnly>>);
static_assert(!std::is_default_constructible_v<std::variant<MoveOnly, int>> ||
              std::is_default_constructible_v<MoveOnly>);
static_assert(std::is_same_v<std::variant_alternative_t<1, std::variant<int, long>>, long>);
static_assert(std::variant_size_v<std::variant<int, long>> == 2);

static void optional() {
  std::optional<std::string> a, b = "bee", c = a;
  CHECK(!a && b && !c && b.value() == "bee" && a.value_or("x") == "x");
  CHECK_THROWS(a.value(), std::bad_optional_access);
  a = b;
  CHECK(a == b && a == "bee" && a != "x" && std::nullopt < a && a > "b" && "c" > a);
  a.emplace(3, 'z');
  CHECK(*a == "zzz" && a->size() == 3 && a > b);
  a = std::nullopt;
  CHECK(!a && a < b && a == std::nullopt && a <= b && !(a >= b));
  a.swap(b);
  CHECK(a == "bee" && !b);
  swap(a, b);
  std::optional<long> from = std::optional<int>(3);
  CHECK(from == 3);
  auto m = std::make_optional<std::vector<int>>({1, 2});
  CHECK(m->size() == 2);
  std::optional<MoveOnly> mo(std::in_place, 5);
  auto mo2 = std::move(mo);
  CHECK(mo2->v == 5 && mo && mo->v == -1);
  CHECK((std::optional<std::unique_ptr<int>>(std::make_unique<int>(1)).value() != nullptr));
  {
    std::optional<Counted> x(Counted(1)), y;
    y = x;
    x.reset();
    x = std::move(y);
    x = Counted(2);
    CHECK(x->v == 2);
    Counted::fuse = 0;
    std::optional<Counted> z;
    CHECK_THROWS(z = x, int);
    CHECK(!z);
    Counted::fuse = -1;
  }
  CHECK(Counted::live == 0);
  std::optional<Throws> t{std::in_place};
  CHECK_THROWS(t.emplace(1), int);
  CHECK(!t);
  CHECK(std::hash<std::optional<int>>()(5) == std::hash<int>()(5));
  std::optional deduced = 3;
  CHECK(*deduced == 3);
}

struct Visitor {
  const char* operator()(int) const { return "int"; }
  const char* operator()(const std::string&) const { return "string"; }
  const char* operator()(double) const { return "double"; }
  const char* operator()(bool) const { return "bool"; }
};

static void variant() {
  using V = std::variant<int, std::string, double, bool>;
  V v;
  CHECK(v.index() == 0 && std::get<int>(v) == 0);
  v = "text";
  CHECK(v.index() == 1 && std::holds_alternative<std::string>(v));
  std::printf("%s", std::visit(Visitor(), v));
  v = 2.5;
  std::printf(" %s", std::visit(Visitor(), v));
  v = true;
  std::printf(" %s", std::visit(Visitor(), v));
  v = 7;
  std::printf(" %s\n", std::visit(Visitor(), v));
  CHECK(std::get_if<std::string>(&v) == nullptr && *std::get_if<0>(&v) == 7);
  CHECK_THROWS(std::get<std::string>(v), std::bad_variant_access);
  V w = std::string(40, 'w');
  V copy = w;
  V moved = std::move(w);
  CHECK(copy == moved && std::get<1>(copy).size() == 40 && w.index() == 1);
  swap(v, copy);
  CHECK(v.index() == 1 && std::get<0>(copy) == 7 && copy < v && v > copy && v != copy);
  copy = v;
  CHECK(copy == v && copy <= v && copy >= v);
  v.emplace<0>(3);
  v.emplace<std::string>({'a', 'b'});
  CHECK(std::get<1>(v) == "ab");
  v.emplace<0>(4);
  CHECK(std::get<0>(v) == 4);

  std::variant<std::string, const char*> chars = "literal";
  CHECK(chars.index() == 1);
  std::variant<float, long> num = 1;
  CHECK(num.index() == 1);
  std::variant<bool, std::string> bs = "abc";
  CHECK(bs.index() == 1);
  std::variant<std::monostate, Throws> t;
  CHECK_THROWS(t.emplace<Throws>(1), int);
  CHECK(t.valueless_by_exception() && t.index() == std::variant_npos);
  CHECK_THROWS(std::visit([](auto&&) {}, t), std::bad_variant_access);
  t = std::monostate();
  CHECK(!t.valueless_by_exception());

  int sum = std::visit([](auto a, auto b, auto c) { return int(a) + int(b) + int(c); },
                       std::variant<int, long>(1L), std::variant<char, short>(short(2)),
                       std::variant<int>(3));
  CHECK(sum == 6);
  std::visit([](auto& x) { x += 1; }, static_cast<std::variant<int, long>&>(
                                           *std::make_unique<std::variant<int, long>>(1)));
  std::variant<MoveOnly, int> mo(std::in_place_index<0>, 3);
  auto mo2 = std::move(mo);
  CHECK(std::get<0>(mo2).v == 3);
  {
    std::variant<int, Counted> a(Counted(1)), b(5);
    b = a;
    a = 2;
    a = std::move(b);
    a.swap(b);
    Counted::fuse = 0;
    std::variant<int, Counted> c(9);
    CHECK_THROWS(c = b, int);
    CHECK(c.index() == 0);
    Counted::fuse = -1;
  }
  CHECK(Counted::live == 0);
  CHECK((std::hash<std::variant<int, long>>()(1) != std::hash<std::variant<int, long>>()(1L)));
  CHECK(std::monostate() == std::monostate());
}

static void any() {
  std::any a;
  CHECK(!a.has_value() && a.type() == typeid(void));
  a = 1;
  CHECK(a.type() == typeid(int) && std::any_cast<int>(a) == 1);
  std::any_cast<int&>(a) = 2;
  CHECK(*std::any_cast<int>(&a) == 2 && std::any_cast<long>(&a) == nullptr);
  CHECK_THROWS(std::any_cast<long>(a), std::bad_any_cast);
  a = std::string(50, 's');
  std::any b = a;
  std::any c = std::move(a);
  CHECK(std::any_cast<std::string>(b) == std::any_cast<std::string&>(c));
  b = 3.5;
  swap(b, c);
  CHECK(std::any_cast<double>(c) == 3.5 && std::any_cast<std::string>(b).size() == 50);
  c.emplace<std::vector<int>>({1, 2, 3});
  CHECK(std::any_cast<std::vector<int>&>(c).size() == 3);
  auto d = std::make_any<std::string>(3, 'd');
  CHECK(std::any_cast<std::string>(std::move(d)) == "ddd");
  {
    std::any x = Counted(1), y = x;
    x.reset();
    CHECK(std::any_cast<const Counted&>(y).v == 1);
  }
  CHECK(Counted::live == 0);
  CHECK(std::any_cast<int>((const std::any*)nullptr) == nullptr);
}

int main() {
  optional();
  variant();
  any();
  std::printf("optional ok\n");
}

// Copying an optional of a tuple must not ask whether the tuple converts from it.
void optional_of_tuple() {
  struct M { M(int) {} };
  struct C { C() = default; C(const C&) = default; };
  std::optional<std::tuple<M, C>> a;
  std::optional<std::tuple<M, C>> b = a;
  auto c = std::move(b);
  a = c;
  a = std::move(c);
}
