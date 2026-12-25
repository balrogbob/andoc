// <string> and <string_view>.
// std: c++20
#include <cstdio>
#include <string>
#include <string_view>
#include <test.h>

using namespace std::literals;

static_assert("hello"sv.substr(1, 3) == "ell"sv);
static_assert(std::string_view("abc").find('c') == 2 && "abc"sv < "abd"sv);
static_assert("abcabc"sv.rfind("bc") == 4 && "abc"sv.find_first_not_of("ab") == 2);
static_assert("abc"sv.starts_with("ab") && "abc"sv.ends_with('c'));
#ifdef __cpp_lib_string_contains
static_assert("abc"sv.contains("b"));
#endif

static unsigned rnd() {
  static unsigned s = 7;
  s = s * 1103515245 + 12345;
  return s >> 8;
}
static void show(const std::string& s) {
  std::printf("%zu:'%s'\n", s.size(), s.c_str());
}

// Random edits, printed so that both libraries must agree.
static void fuzz() {
  std::string s;
  unsigned long long h = 0;
  for (int step = 0; step < 4000; step++) {
    std::size_t n = s.size(), pos = n ? rnd() % (n + 1) : 0, len = rnd() % 30;
    std::string piece(rnd() % 40, char('a' + rnd() % 26));
    switch (rnd() % 14) {
    case 0: s.insert(pos, piece); break;
    case 1: s.erase(pos, len); break;
    case 2: s.replace(pos, len, piece); break;
    case 3: s.append(s, pos, len); break;                    // itself
    case 4: s.insert(pos, s); break;                         // itself
    case 5: s.replace(pos, len, s.data() + n / 3, n - n / 3); break;  // itself
    case 6: s.assign(s.data() + pos, n - pos); break;
    case 7: s += piece; break;
    case 8: s.push_back('x'); break;
    case 9: s.resize(len * 2, '-'); break;
    case 10: s.shrink_to_fit(); break;
    case 11: s.replace(pos, len, 3, '#'); break;
    case 12: s.reserve(len * 5); break;
    case 13: s = s.substr(pos, len + 10); break;
    }
    if (s.size() > 2000)
      s.erase(0, s.size() - 20);
    CHECK(s.c_str()[s.size()] == 0 && s.capacity() >= s.size());
    for (char c : s)
      h = h * 31 + static_cast<unsigned char>(c);
    h = h * 31 + s.size();
  }
  std::printf("fuzz %llu\n", h);
}

int main() {
  std::string e;
  CHECK(e.empty() && e.size() == 0 && *e.c_str() == 0 && e.capacity() >= 15);
  for (int n = 0; n < 60; n++) {
    std::string s(n, 'q');
    std::string copy = s;
    std::string moved = std::move(copy);
    CHECK(moved == s && moved.size() == size_t(n));
    moved += 'z';
    s.swap(moved);
    CHECK(s.size() == size_t(n) + 1 && moved.size() == size_t(n));
  }
  std::string a("hello"), b = "world", c{'a', 'b'}, d(a, 1, 3), f("abc", 2), g(3, 'x');
  show(a + ' ' + b);
  show(c + d + f + g);
  show("pre-" + a + "-post");
  show('<' + std::string("mid") + '>');
  std::string it(a.begin() + 1, a.end());
  show(it);
  int codes[3] = {65, 66, 67};
  std::string from_input(InputIt{codes}, InputIt{codes + 3});
  show(from_input);
  show(std::string(std::string_view("viewed")));
  a.insert(a.begin(), 'H');
  a.insert(a.end(), {'!', '!'});
  a.erase(a.begin() + 1);
  show(a);
  CHECK(a.front() == 'H' && a.back() == '!' && a.at(1) == 'e');
  CHECK_THROWS(a.at(100), std::out_of_range);
  CHECK_THROWS(a.substr(100), std::out_of_range);
  CHECK_THROWS(a.insert(100, "x"), std::out_of_range);
  std::printf("%zu %zu %zu %zu\n", a.find('l'), a.rfind('l'), a.find("llo"), a.find("zz"));
  std::printf("%zu %zu %zu %zu\n", a.find_first_of("lo"), a.find_last_of("lo"),
              a.find_first_not_of("He"), a.find_last_not_of("!"));
  std::printf("%zu %zu %zu %zu\n", a.find(""), a.find("", 100), a.rfind(""), e.rfind('a'));
  std::printf("%d %d %d\n", a.compare("Hello!!") == 0, a.compare("A") > 0,
              a.compare(0, 2, "He", 2) == 0);
  CHECK(a == "Hello!!" && "a"s < "b"s && std::string("\x80") > std::string("a"));
  CHECK(a == "Hello!!"sv && std::string_view(a) == a);
  CHECK(a.starts_with("He") && a.ends_with('!') && a.find("ll") == 2);
  std::string z = "abc";
  z.replace(z.begin(), z.begin() + 1, "XYZ");
  z.replace(z.begin() + 1, z.end() - 1, 4, '.');
  show(z);
  char buf[4] = {0};
  CHECK(z.copy(buf, 3, 1) == 3 && buf[0] == '.');
  std::erase(z, '.');
  show(z);
  std::erase_if(z, [](char ch) { return ch == 'X'; });
  show(z);

  CHECK(std::stoi("  -42xyz") == -42 && std::stoul("ff", nullptr, 16) == 255);
  std::size_t used;
  CHECK(std::stod("2.5e1z", &used) == 25.0 && used == 5);
  CHECK(std::stoll("-9000000000") == -9000000000LL && std::stof("1.5") == 1.5f);
  CHECK(std::stoi(std::wstring(L"12")) == 12);
  CHECK_THROWS(std::stoi("x"), std::invalid_argument);
  CHECK_THROWS(std::stoi("99999999999"), std::out_of_range);
  CHECK_THROWS(std::stod("1e999999"), std::out_of_range);
  show(std::to_string(0) + " " + std::to_string(-123) + " " + std::to_string(4294967295u));
  show(std::to_string(-9223372036854775807LL - 1));
  show(std::to_string(3.5) + " " + std::to_string(-0.25f) + " " + std::to_string(1.0L));
  CHECK(std::to_string(1e300).size() > 300 && std::to_wstring(7) == L"7");

  std::wstring w = L"wide";
  w += L" string that is long enough to leave the object";
  CHECK(w.size() > 40 && w.find(L"long") == 20 && w < L"z");
  std::u16string u16 = u"sixteen bit characters";
  std::u32string u32 = U"thirty-two bit characters";
  CHECK(u16.size() == 22 && u32.size() == 25 && u16.find(u'b') == 8);
  std::u16string u16b = u16 + u"!";
  CHECK(u16b.size() == 23 && u16b > u16);

  CHECK(std::hash<std::string>()("abc") == std::hash<std::string_view>()("abc"));
  CHECK(std::hash<std::string>()("abc") != std::hash<std::string>()("abd"));

  {
    using S = std::basic_string<char, std::char_traits<char>, CountingAlloc<char>>;
    S s(100, 'a', CountingAlloc<char>(1));
    S t(s, CountingAlloc<char>(2));
    CHECK(t.get_allocator().id == 2 && AllocStats::blocks == 2);
    t = std::move(s);
    CHECK(t.size() == 100 && t.get_allocator().id == 2);
    S u(std::move(t));
    u.resize(3);
    u.shrink_to_fit();
  }
  CHECK(AllocStats::blocks == 0 && AllocStats::bytes == 0);
  fuzz();
}
