// <regex>.
#include <iostream>
#include <iterator>
#include <list>
#include <regex>
#include <string>
#include <test.h>

using std::cout;
using std::regex;
namespace rc = std::regex_constants;

static void show(const std::smatch& m) {
  for (std::size_t i = 0; i < m.size(); i++)
    if (m[i].matched)
      cout << '<' << m[i].str() << '@' << m.position(i) << '>';
    else
      cout << "<->";
}

static void run(const char* pattern, const std::string& text,
                regex::flag_type flags = regex::ECMAScript) {
  cout << pattern << " / " << text << " : ";
  try {
    regex re(pattern, flags);
    std::smatch m;
    cout << std::regex_match(text, re) << ' ';
    if (std::regex_search(text, m, re)) {
      show(m);
      cout << " [" << m.prefix().str() << "][" << m.suffix().str() << ']';
    }
    cout << ' ' << re.mark_count() << '\n';
  } catch (const std::regex_error& e) {
    cout << "error " << int(e.code()) << '\n';
  }
}

static void ecmascript() {
  run("abc", "xxabcxx");
  run("a.c", "a\nc abc");
  run("a*b+c?d", "aaabbd");
  run("(a|ab)(c|bcd)(d*)", "abcd");
  run("a{2,3}", "aaaaa");
  run("a{2,3}?", "aaaaa");
  run("a{3}", "aa");
  run("a{2,}b", "aaaab");
  run("(a+)+b", "aaab");
  run("(a|b)*?c", "ababc");
  run("^(\\d+)-(\\w+)$", "12-ab_3");
  run("[a-c]+[^a-c\\d]+", "xxbcaZ_ 1");
  run("[[:alpha:]_][[:alnum:]_]*", "  _foo42 bar");
  run("\\bfoo\\b", "afoo foo food");
  run("\\Boo\\B", "afood");
  run("(\\w+)\\s\\1", "say hello hello now");
  run("(?:ab)+(c)?", "ababab");
  run("foo(?=bar)", "foobaz foobar");
  run("foo(?!bar)", "foobar foobaz");
  run("(?=(\\d+))\\d", "a123");
  run("\\x41\\u0042\\.\\$\\/", "AB.$/");
  run("[\\]\\[.^$-]+", "][.^$-x");
  run("[^]", "\n");
  run("", "abc");
  run("x|", "abc");
  run("colou?r", "colour color");
  run("(\\d{4})-(\\d\\d)-(\\d\\d)", "date: 2024-03-09.");
  run("HeLLo", "say hello", regex::icase);
  run("[a-z]+", "ABC", regex::icase);
  run("(a)(b)", "ab", regex::nosubs);
  for (const char* bad : {"(", ")", "[a", "a{", "a{2,1}", "[z-a]", "\\", "(?<x)", "a{1}{"})
    run(bad, "a");
}

static void posix() {
  run("a|ab|abc", "abcd", regex::extended);
  run("(a|ab)(c|bcd)", "abcd", regex::extended);
  run("a+b?c{2}", "aabccc", regex::extended);
  run("[[:digit:]]+\\.[[:digit:]]+", "pi 3.14", regex::extended);
  run("\\(ab*\\)c\\1", "abbcabb", regex::basic);
  run("a+b?|{}", "a+b?|{}", regex::basic);
  run("a\\{2,\\}", "caaab", regex::basic);
  run("^ab$", "ab", regex::basic);
  run("[\\n]+", "a\\n\\", regex::extended);
  run("[]a]+", "x]a]", regex::extended);
  run("a\\tb\\101\\/", "a\tbA/", regex::awk);
  run("foo\nbar", "a bar b", regex::grep);
  run("fo+\nba?r", "a br b", regex::egrep);
}

// Where libstdc++ departs from the grammars, the results are checked here only.
static void strict() {
#ifdef _AC_REGEX
  std::smatch m;
  std::string t = "aaax";
  CHECK(std::regex_match(t, m, regex("(a*)*x")) && m[1] == "aaa");
  t = "ab";
  CHECK(std::regex_match(t, m, regex("((a)|b)+")) && m[1] == "b" && !m[2].matched);
  auto code = [](const char* p) {
    try {
      regex r(p);
    } catch (const std::regex_error& e) {
      return int(e.code());
    }
    return -1;
  };
  CHECK(code("*a") == rc::error_badrepeat && code("a**") == rc::error_badrepeat);
  CHECK(code("[[:foo:]]") == rc::error_ctype);
  CHECK(std::regex_match("*a", regex("*a", regex::basic)));
  CHECK(std::regex_match("a^b$c", regex("a^b$c", regex::basic)));
  CHECK(std::regex_search("a\nb", regex("^b$", regex::ECMAScript | regex::multiline)));
  CHECK(!std::regex_search("a\nb", regex("^b$")));
  std::string text(3000000, 'x');
  CHECK(!std::regex_search(text + "y", regex("z|q")));
  try {
    std::regex_match(std::string(40, 'a') + "b", regex("(a|a)*c"));
    CHECK(false);
  } catch (const std::regex_error& e) {
    CHECK(e.code() == rc::error_complexity);
  }
#endif
}

static void algorithms() {
  std::string text = "one=1, two=22, three=333;";
  regex pair("(\\w+)=(\\d+)");
  for (std::sregex_iterator i(text.begin(), text.end(), pair), end; i != end; ++i)
    cout << (*i)[1] << ':' << (*i)[2] << '@' << i->position() << '[' << i->prefix() << ']';
  cout << '\n';
  cout << std::regex_replace(text, pair, "$2=$1 ($&) $$ $0 $3|") << '\n';
  cout << std::regex_replace(text, pair, "\\2=\\1 & \\0", rc::format_sed) << '\n';
  cout << std::regex_replace(text, pair, "X", rc::format_first_only) << ' '
       << std::regex_replace(text, pair, "$1;", rc::format_no_copy) << ' '
       << std::regex_replace(std::string("abc"), regex("x*"), "-") << ' '
       << std::regex_replace("aaa bbb", regex("\\b"), "|") << ' '
       << std::regex_replace(std::string("abc"), regex("b"), std::string("[$`|$']")) << '\n';
  std::smatch m;
  CHECK(std::regex_search(text, m, pair) && m.ready() && m.size() == 3);
  CHECK(m.str(2) == "1" && m[1] == "one" && "one=1" == m[0] && m[2] < std::string("2"));
  CHECK(m.length(0) == 5 && !m[7].matched);
  cout << m.format("$1+$2") << ' ' << m.format(std::string("$'")) << '\n';
  regex comma("\\s*[,;]\\s*");
  for (std::sregex_token_iterator i(text.begin(), text.end(), comma, -1), end; i != end; ++i)
    cout << '{' << *i << '}';
  for (std::sregex_token_iterator i(text.begin(), text.end(), pair, {2, 1}), end; i != end;
       ++i)
    cout << '{' << i->str() << '}';
  std::string none = "nothing";
  std::sregex_token_iterator rest(none.begin(), none.end(), comma, -1), last;
  CHECK(rest != last && rest->str() == "nothing" && ++rest == last);
  cout << '\n';
  std::list<char> chars(text.begin(), text.end());
  std::match_results<std::list<char>::iterator> lm;
  CHECK(std::regex_search(chars.begin(), chars.end(), lm, pair));
  cout << lm.str(1) << lm.position(2) << ' ';
  std::cmatch cm;
  CHECK(std::regex_match("k=5", cm, pair));
  cout << cm[1] << cm[2] << ' ';
  std::wregex w(L"(\\w+) (\\w+)");
  cout << (std::regex_replace(std::wstring(L"hello world"), w, L"$2 $1") == L"world hello")
       << '\n';
  CHECK(!std::regex_search("abc", regex("^b"), rc::match_default));
  CHECK(!std::regex_search("abc", regex("^a"), rc::match_not_bol));
  CHECK(!std::regex_search("abc", regex("c$"), rc::match_not_eol));
  CHECK(!std::regex_search("abc", regex("\\ba"), rc::match_not_bow));
  CHECK(!std::regex_search("abc", regex("b"), rc::match_continuous));
  CHECK(!std::regex_search("abc", regex("x*"), rc::match_not_null));
  // Long inputs must not exhaust the call stack. libstdc++ recurses and crashes.
#ifdef _AC_REGEX
  std::string big(200000, 'a');
#else
  std::string big(2000, 'a');
#endif
  CHECK(std::regex_match(big, regex("(a|b)*")));
  CHECK(std::regex_match(big, regex("a*")));
  regex copy = pair;
  regex moved = std::move(copy);
  CHECK(moved.mark_count() == 2 && regex().mark_count() == 0);
  CHECK(!std::regex_search("a", regex()));
}

int main() {
  ecmascript();
  posix();
  strict();
  algorithms();
}
