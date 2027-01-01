// <iostream>, <sstream>, <fstream>, <iomanip> and <locale>.
#include <bitset>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <locale>
#include <memory>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>
#include <test.h>

using std::cout;

// Writes before main must work.
struct Early {
  Early() { std::cout << "early\n"; }
} early;

static void numbers() {
  for (long long v : {0ll, 1ll, -1ll, 42ll, -1234567ll, 9223372036854775807ll}) {
    cout << v << ' ' << std::hex << v << ' ' << std::oct << v << ' ' << std::dec;
    cout << std::showbase << std::hex << v << ' ' << std::oct << v << std::dec << ' '
         << std::showpos << v << std::noshowpos << std::noshowbase << '\n';
  }
  cout << short(-1) << std::hex << ' ' << short(-1) << ' ' << -1 << ' ' << -1L << std::dec
       << ' ' << 18446744073709551615ull << ' ' << 4294967295u << ' ' << 'c' << ' '
       << static_cast<unsigned char>('d') << '\n';
  for (double v : {0.0, -0.0, 1.0, 3.14159265358979, -2.5e-7, 1e22, 123456789.0, 1e-300}) {
    cout << v << ' ' << std::fixed << v << ' ' << std::scientific << v << ' '
         << std::hexfloat << v << std::defaultfloat << ' ' << std::setprecision(12) << v << ' '
         << std::showpoint << std::setprecision(3) << v << std::noshowpoint << ' '
         << std::showpos << std::uppercase << v * 1e10 << std::noshowpos << std::nouppercase
         << std::setprecision(6) << '\n';
  }
  cout << 1.5f << ' ' << 2.25L << ' ' << std::fixed << std::setprecision(80) << 0.1
       << std::defaultfloat << std::setprecision(6) << ' ' << INFINITY << ' ' << -NAN << '\n';
  cout << std::fixed << 1e300 << std::defaultfloat << '\n';
  cout << true << false << std::boolalpha << ' ' << true << ' ' << false << std::noboolalpha
       << '\n';
  cout << std::setfill('.') << '[' << std::setw(8) << -42 << "][" << std::left << std::setw(8)
       << -42 << "][" << std::internal << std::setw(8) << -42 << "][" << std::setw(8)
       << std::showbase << std::hex << 255 << std::dec << std::noshowbase << "]["
       << std::right << std::setw(6) << "ab" << "][" << std::setw(2) << "abc" << "]["
       << std::setw(4) << 'x' << "][" << std::setw(5) << std::string("s") << "]["
       << std::setw(7) << 1.5 << "]" << std::setfill(' ') << '\n';
  int x = 0;
  cout << (static_cast<const void*>(&x) != nullptr) << ' ' << static_cast<void*>(nullptr)
       << '\n';
}

template<class T> static void read(const char* text) {
  std::istringstream in(text);
  T v{};
  in >> v;
  cout << '[' << +v << ' ' << in.fail() << in.eof() << ']';
}

static void parsing() {
  for (const char* s : {"123", "  -45x", "+7", "", "x", "99999999999", "-99999999999", "0x1f",
                        "010", "-1", "1.5", "- 1"}) {
    read<int>(s);
    read<unsigned>(s);
    read<long long>(s);
    read<short>(s);
  }
  cout << '\n';
  for (const char* s : {"1.5", "-2e3", ".5", "5.", "1e999", "-1e999", "abc", "1e", "3x"}) {
    read<double>(s);
    read<float>(s);
  }
  cout << '\n';
  std::istringstream in("ff 077 0x10 12 true false 1 0 2");
  int a, b, c, d;
  bool t, f, one, zero, two = true;
  in >> std::hex >> a >> std::oct >> b >> std::setbase(0) >> c >> std::dec >> d;
  in >> std::boolalpha >> t >> f >> std::noboolalpha >> one >> zero >> two;
  cout << a << ' ' << b << ' ' << c << ' ' << d << ' ' << t << f << one << zero << two
       << in.fail() << '\n';

  std::istringstream words("  alpha beta\tgamma\n line one\nlast");
  std::string w;
  char buf[8], ch;
  words >> w >> std::setw(3) >> buf >> ch;
  cout << w << '|' << buf << '|' << ch << '|';
  words >> buf;
  std::getline(words, w);
  cout << buf << '|' << w << '|';
  std::getline(words, w);
  cout << w << '|' << words.peek() << ' ';
  words.get(ch);
  words.unget();
  words.get(ch);
  words.putback(ch);
  words.getline(buf, sizeof buf);
  cout << buf << ' ' << words.gcount() << ' ' << words.eof() << words.fail() << '\n';

  std::istringstream bytes("0123456789abc\nrest of it");
  char block[5] = {};
  bytes.read(block, 4);
  cout << block << bytes.gcount() << ' ' << bytes.tellg() << ' ';
  bytes.ignore(3);
  cout << char(bytes.get()) << ' ';
  bytes.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
  cout << bytes.gcount() << ' ';
  bytes.get(block, 5, ' ');
  cout << block << ' ';
  bytes.seekg(2);
  cout << char(bytes.get()) << ' ';
  bytes.seekg(-2, std::ios::end);
  cout << char(bytes.get()) << ' ';
  bytes.getline(block, 2);
  cout << block << bytes.eof() << bytes.fail() << ' ' << bytes.readsome(block, 4) << '\n';

  std::stringstream quoted;
  quoted << std::quoted(std::string("say \"hi\" \\ there"));
  cout << quoted.str() << ' ';
  std::string back;
  quoted >> std::quoted(back);
  cout << back << '\n';
}

static void strings() {
  std::stringstream s("overwrite me");
  s << "OVER";
  cout << s.str() << '|';
  std::ostringstream o("start-", std::ios::ate);
  o << "more" << std::ends;
  cout << o.str().size() << ' ';
  o.str("");
  for (int i = 0; i < 200; i++)
    o << i << ',';
  std::string long_text = o.str();
  cout << long_text.size() << ' ' << o.tellp() << ' ';
  o.seekp(2);
  o << "##";
  cout << o.str().substr(0, 12) << ' ' << o.str().size() << '|';
  std::stringstream both;
  int n;
  both << 12;
  both >> n;
  both.clear();
  both << " 34";
  int m;
  both >> m;
  cout << n << ' ' << m << '|';
  std::stringstream moved(std::move(both));
  moved.clear();
  moved << "!";
  cout << moved.str() << '|';
  std::ostringstream a, b;
  a << "a" << std::hex;
  b << "b";
  a.swap(b);
  a << 255;
  b << 255;
  cout << a.str() << ' ' << b.str() << '|';
  std::istringstream copyfrom("line1\nline2\n");
  std::ostringstream all;
  all << copyfrom.rdbuf();
  std::istreambuf_iterator<char> first(copyfrom.rdbuf()), last;
  cout << all.str() << (first == last) << '|';
  std::istringstream items("3 1 2");
  std::vector<int> v{std::istream_iterator<int>(items), std::istream_iterator<int>()};
  std::copy(v.begin(), v.end(), std::ostream_iterator<int>(cout, ";"));
  std::copy(long_text.begin(), long_text.begin() + 5, std::ostreambuf_iterator<char>(cout));
  cout << '\n';
  std::string t = (std::ostringstream() << "temporary " << 1).str();
  cout << t << ' ' << std::complex<double>(1, -2) << ' ' << std::bitset<5>(9) << ' '
       << std::make_error_code(std::errc::io_error) << '\n';
  std::complex<double> z;
  std::istringstream("(3,4)") >> z;
  cout << z << '\n';
}

struct Grouped : std::numpunct<char> {
  char do_decimal_point() const override { return ','; }
  char do_thousands_sep() const override { return '.'; }
  std::string do_grouping() const override { return "\3"; }
  std::string do_truename() const override { return "yes"; }
  std::string do_falsename() const override { return "no"; }
};

static void locales() {
  std::ostringstream o;
  o.imbue(std::locale(o.getloc(), new Grouped));
  o << 1234567 << ' ' << -1000 << ' ' << 100 << ' ' << 1234567.25 << ' ' << std::fixed
    << -9876543.5 << ' ' << std::boolalpha << true << false;
  cout << o.str() << '\n';
  std::istringstream i("1.234.567 3,5 yes");
  i.imbue(o.getloc());
  int n;
  double d;
  bool b;
  i >> n >> d >> std::boolalpha >> b;
  cout << n << ' ' << d << ' ' << b << '\n';
  std::locale c = std::locale::classic();
  CHECK(c.name() == "C" && std::locale() == c && o.getloc() != c);
  CHECK(std::use_facet<std::numpunct<char>>(o.getloc()).thousands_sep() == '.');
  CHECK(std::use_facet<std::numpunct<char>>(c).decimal_point() == '.');
  CHECK(std::isspace(' ', c) && std::toupper('a', c) == 'A' && !std::isdigit('x', c));
  const auto& ct = std::use_facet<std::ctype<char>>(c);
  CHECK(ct.is(std::ctype_base::alpha, 'q') && ct.widen('a') == 'a' && ct.tolower('Q') == 'q');
}

static void files() {
  // Android has no /tmp for tmpnam.
  const char* dir = std::getenv("TMPDIR");
  const std::string path = std::string(dir ? dir : "/tmp") + "/andoc_streams_test";
  const char* name = path.c_str();
  {
    std::ofstream out(name);
    CHECK(out.is_open() && out);
    out << "first " << 1 << '\n' << 2.5 << std::endl;
    for (int i = 0; i < 5000; i++)
      out << i << ' ';
    out << '\n' << std::string(20000, 'x') << '\n';
  }
  {
    std::ifstream in(name);
    std::string word;
    int n;
    double d;
    in >> word >> n >> d;
    long sum = 0;
    for (int i = 0, k; i < 5000; i++)
      in >> k, sum += k;
    std::string xs;
    in >> xs;
    cout << word << n << d << ' ' << sum << ' ' << xs.size() << ' ';
    in >> word;
    cout << in.eof() << in.fail() << ' ';
    in.clear();
    in.seekg(6);
    in >> n;
    cout << n << ' ' << in.tellg() << ' ';
    in.seekg(0, std::ios::end);
    cout << in.tellg() << '\n';
  }
  {
    std::fstream f(name, std::ios::in | std::ios::out);
    std::string line;
    std::getline(f, line);
    f << "3.5";
    f.seekg(0);
    std::getline(f, line);
    cout << line << '|';
    std::getline(f, line);
    cout << line << '|';
    f.seekp(0);
    f << "F";
    f.seekg(0);
    f >> line;
    char ch;
    f.get(ch);
    f.unget();
    f.get(ch);
    cout << line << '|' << int(ch) << '\n';
  }
  {
    std::ofstream app(name, std::ios::app);
    app << "appended\n";
  }
  {
    std::ifstream in(name, std::ios::binary);
    std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    cout << all.size() << ' ' << all.substr(all.size() - 9) << std::flush;
    in.close();
    CHECK(!in.is_open());
    in.open(name);
    CHECK(in && in.good());
    std::ifstream moved(std::move(in));
    std::string w;
    moved >> w;
    CHECK(w == "First");
  }
  std::ifstream missing("/nonexistent/file");
  CHECK(!missing && missing.fail());
  {
    std::wofstream w(name);
    w << L"wide " << 42 << L'!' << std::endl;
  }
  std::wifstream r(name);
  std::wstring ws;
  int k = 0;
  r >> ws >> k;
  CHECK(ws == L"wide" && k == 42);
  std::remove(name);
}

static void errors() {
  std::istringstream in("x");
  in.exceptions(std::ios::failbit);
  int n;
  try {
    in >> n;
    CHECK(false);
  } catch (const std::ios_base::failure& e) {
    CHECK(in.fail() && e.code() == std::io_errc::stream);
  }
  std::ostream nowhere(nullptr);
  nowhere << 1;
  CHECK(nowhere.bad() && !nowhere);
  cout << std::ios::failbit << std::ios::eofbit << '\n';
}

int main() {
  numbers();
  parsing();
  strings();
  locales();
  files();
  errors();
  std::cerr << "to stderr " << 1 << std::endl;
  std::clog << "to clog\n" << std::flush;
  std::printf("printf ");
  cout << "cout ";
  std::printf("printf\n");
  std::wcout << L"wide " << 1 << L'\n';
  std::thread([] { cout << "thread\n"; }).join();
  int n = 0;
  std::string word;
  std::cin >> n >> word;
  cout << "cin " << n << ' ' << word << ' ' << std::cin.eof() << '\n';
}
