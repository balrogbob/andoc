// std::filesystem::path with the names of Windows.
// flags: -std=c++17
// posix: skip its paths are those of POSIX
#include <cstdio>
#include <filesystem>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

static std::string str(const fs::path& p) { return "[" + p.string() + "]"; }
#define S(p) str(p).c_str()

int main() {
  const wchar_t* all[] = {L"", L"a", L"a\\b/c.txt", L"C:", L"C:\\", L"C:/x//y.z", L"C:foo\\bar", L"\\root\\x",
                          L"\\\\server\\share\\f.tar.gz", L"//server/share", L"\\\\server", L"\\\\?\\C:\\deep\\x",
                          L"\\\\.\\pipe\\p", L"c:\\a\\..\\b\\.\\", L"C:..\\x", L"C:\\..\\x", L"a\\", L"\\\\\\three", L"1:\\x"};
  for (const wchar_t* s : all) {
    fs::path p(s);
    printf("%s name %s dir %s rel %s parent %s file %s stem %s ext %s %s\n", S(p), S(p.root_name()),
           S(p.root_directory()), S(p.relative_path()), S(p.parent_path()), S(p.filename()), S(p.stem()),
           S(p.extension()), p.is_absolute() ? "absolute" : "relative");
    printf("  generic %s normal %s:", p.generic_string().c_str(), S(p.lexically_normal()));
    for (const fs::path& e : p)
      printf(" %s", S(e));
    printf(" back");
    for (auto it = p.end(); it != p.begin();)
      printf(" %s", S(*--it));
    printf("\n");
  }
  const char* left[] = {"C:\\a", "C:a", "C:", "\\\\srv\\s", "a\\", "", "D:\\"};
  const char* right[] = {"b", "\\b", "C:b", "C:\\b", "D:b", "", "\\\\srv\\t"};
  for (const char* a : left) {
    for (const char* b : right)
      printf("%s ", S(fs::path(a) / b));
    printf("\n");
  }
  const char* ends[] = {"C:\\a\\b", "C:\\a", "C:a", "D:\\a", "\\a", "a", "C:\\a\\c\\d"};
  for (const char* a : ends) {
    for (const char* b : ends)
      printf("%s ", S(fs::path(a).lexically_relative(b)));
    printf("\n");
  }
  fs::path a = "a/b\\c", b = L"a\\b//c";
  printf("%d %d %d %d\n", a == b, hash_value(a) == hash_value(b), a < fs::path("a\\b.c"), a.compare("a/b"));
  printf("%s %s\n", S(a.make_preferred()), S(fs::path("x").concat("y").concat(L"z").replace_extension("e")));
  fs::path u = fs::u8path("\xc3\xa9\xe2\x82\xac");
  printf("%zu %x %x %zu\n", u.native().size(), u.native()[0], u.native()[1], u.u8string().size());
  std::stringstream io;
  io << fs::path("C:\\a b\\c");
  printf("%s ", io.str().c_str());
  fs::path back;
  io >> back;
  printf("%s %d\n", S(back), back == fs::path(L"C:/a b/c"));
  std::wstring w = back;
  std::string chars = "x\\y";
  printf("%zu %s %s\n", w.size(), S(fs::path(chars.begin(), chars.end())), S(fs::path(w.begin() + 3, w.end())));
}
