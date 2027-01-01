// <filesystem> and <fstream> without symbolic links, which take a privilege.
// flags: -std=c++17
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace std::chrono_literals;

static std::string str(const fs::path& p) { return p.generic_string(); }

static void list(const fs::path& root) {
  std::vector<std::string> names;
  for (const auto& e : fs::recursive_directory_iterator(root))
    names.push_back(str(e.path().lexically_relative(root)) + (e.is_directory() ? "/" : " " + std::to_string(e.file_size())));
  std::sort(names.begin(), names.end());
  for (const auto& n : names)
    printf("%s; ", n.c_str());
  printf("\n");
}

static void write(const fs::path& p, const char* s) {
  std::ofstream f(p, std::ios::binary);
  f << s;
}
static std::string read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
static const char* name(const std::error_code& ec) {
  return !ec ? "ok" : ec == std::errc::no_such_file_or_directory ? "absent" : ec == std::errc::file_exists ? "exists"
         : ec == std::errc::directory_not_empty ? "not empty" : ec == std::errc::not_a_directory ? "not a directory" : "another error";
}

int main() {
  std::error_code ec;
  fs::path root = fs::current_path() / "fs_test";
  fs::remove_all(root);
  printf("%d %d\n", root.is_absolute(), fs::exists(root));
  for (const char* d : {"a/b/c", "a/b"})
    printf("%d ", fs::create_directories(root / d));
  for (const char* d : {"d", "d"})
    printf("%d ", fs::create_directory(root / d));
  printf("\n");
  write(root / "a/one", "first");
  write(root / "a/b/two", "second file");
  write(root / fs::u8path("\xc3\xa9t\xc3\xa9.txt"), "x");
  printf("%d\n", fs::exists(root / fs::u8path("\xc3\xa9t\xc3\xa9.txt")));
  fs::remove(root / fs::u8path("\xc3\xa9t\xc3\xa9.txt"));
  list(root);

  printf("%d %d %d\n", fs::is_regular_file(root / "a/one"), fs::is_directory(root / "a"), (int)fs::status(root / "none").type());
  printf("%d %d %d\n", fs::is_empty(root / "d"), fs::is_empty(root / "a"), fs::equivalent(root / "a/one", root / "d/../a/one"));
  printf("%d\n", fs::canonical(root / "a/b/../one") == fs::canonical(root) / "a" / "one");
  (void)fs::canonical(root / "none", ec);
  printf("%s\n", name(ec));
  printf("%d\n", fs::weakly_canonical(root / "a/none/../x") == fs::canonical(root) / "a" / "x");

  printf("%d ", fs::copy_file(root / "a/one", root / "d/copy"));
  fs::copy_file(root / "a/b/two", root / "d/copy", ec);
  printf("%s ", name(ec));
  printf("%d ", fs::copy_file(root / "a/b/two", root / "d/copy", fs::copy_options::skip_existing));
  printf("%s ", read(root / "d/copy").c_str());
  printf("%d ", fs::copy_file(root / "a/b/two", root / "d/copy", fs::copy_options::overwrite_existing));
  printf("%s\n", read(root / "d/copy").c_str());
  fs::copy(root / "a", root / "e", fs::copy_options::recursive);
  list(root);

  fs::rename(root / "e/one", root / "e/moved");
  fs::rename(root / "e/moved", root / "d/copy");
  printf("%s %ju\n", read(root / "d/copy").c_str(), (std::uintmax_t)fs::file_size(root / "d/copy"));
  fs::resize_file(root / "d/copy", 3);
  printf("%s\n", read(root / "d/copy").c_str());
  fs::create_hard_link(root / "d/copy", root / "d/link");
  printf("%d %d\n", (int)fs::hard_link_count(root / "d/copy"), fs::equivalent(root / "d/copy", root / "d/link"));

  auto t = fs::last_write_time(root / "a/one");
  auto back = t - 48h;
  fs::last_write_time(root / "a/one", back);
  printf("%d %d\n", fs::last_write_time(root / "a/one") == back, fs::last_write_time(root / "a/b/two") > back);
  printf("%d\n", fs::copy_file(root / "a/one", root / "a/b/two", fs::copy_options::update_existing));

  fs::permissions(root / "a/one", fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
  printf("%d ", (fs::status(root / "a/one").permissions() & fs::perms::owner_write) != fs::perms::none);
  fs::permissions(root / "a/one", fs::perms::owner_write, fs::perm_options::add);
  printf("%d\n", (fs::status(root / "a/one").permissions() & fs::perms::owner_write) != fs::perms::none);

  printf("%d ", fs::remove(root / "none"));
  fs::remove(root / "a", ec);
  printf("%s ", name(ec));
  fs::directory_iterator bad(root / "none", ec);
  printf("%s ", name(ec));
  (void)fs::file_size(root / "none", ec);
  printf("%s\n", name(ec));
  try {
    fs::rename(root / "none", root / "other");
  } catch (const fs::filesystem_error& e) {
    printf("%s %d %d\n", name(e.code()), e.path1() == root / "none", e.path2() == root / "other");
  }
  int depth = 0;
  for (auto it = fs::recursive_directory_iterator(root); it != fs::recursive_directory_iterator(); ++it) {
    depth = std::max(depth, it.depth());
    if (it->path().filename() == "b")
      it.disable_recursion_pending();
  }
  printf("%d\n", depth);

  auto old = fs::current_path();
  fs::current_path(root / "d");
  printf("%d %s\n", fs::exists("copy"), str(fs::relative(root / "a/b")).c_str());
  printf("%d\n", fs::absolute("copy") == fs::current_path() / "copy");
  fs::current_path(old);
  auto sp = fs::space(root);
  printf("%d %d\n", sp.capacity >= sp.free && sp.capacity > 0, fs::is_directory(fs::temp_directory_path()));
  printf("%d ", (int)fs::remove_all(root));
  printf("%d ", fs::exists(root));
  printf("%d\n", (int)fs::remove_all(root));
}
