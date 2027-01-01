// windows: skip symbolic links need a privilege; see tests/win/cxx/filesystem.cpp
// <filesystem>.
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include <test.h>

namespace fs = std::filesystem;
using std::cout;

static void paths() {
  const char* all[] = {"", "/", "a", "/a", "a/", "a/b", "/a/b/", "a//b", "a/./b", "a/..",
                       "../a", "..", ".", "./", "/..", "/../a", "a/b/..", "a/b/../..",
                       "a/b/../../..", ".hidden", "f.txt", "a.b/c", "x.tar.gz", "a/.b.c",
                       "a/b.", "/a/b/c/../d/./e//", "../../x/", "a/../b/"};
  for (const char* s : all) {
    fs::path p(s);
    cout << '{' << s << "} " << p.parent_path().native() << '|' << p.filename().native() << '|'
         << p.stem().native() << '|' << p.extension().native() << '|'
         << p.relative_path().native() << '|' << p.root_path().native() << '|'
         << p.is_absolute() << '|' << p.lexically_normal().native() << "| [";
    for (const fs::path& e : p)
      cout << e.native() << ',';
    cout << "] [";
    for (auto i = p.end(); i != p.begin();)
      cout << (--i)->native() << ',';
    cout << "]\n";
  }
  const char* some[] = {"", "/a/b", "a", "a/b/c", "a/b/", "x/y", "/", "..", "a/.."};
  for (const char* a : some)
    for (const char* b : some)
      cout << fs::path(a).lexically_relative(b).native() << ';'
           << fs::path(a).lexically_proximate(b).native() << ';' << (fs::path(a) < fs::path(b))
           << (fs::path(a) == fs::path(b)) << ';' << (fs::path(a) / b).native() << ';';
  cout << '\n';
  fs::path p = "/dir/name.ext";
  cout << p << ' ' << p.string() << ' ' << fs::path(p).replace_extension("md").native() << ' '
       << fs::path(p).replace_extension().native() << ' '
       << fs::path(p).replace_filename("other").native() << ' '
       << fs::path(p).remove_filename().native() << ' ';
  p += ".bak";
  p /= "sub";
  cout << p.native() << ' ' << (fs::path("a//b") == fs::path("a/b")) << '\n';
  CHECK(std::hash<fs::path>()(fs::path("a//b")) == std::hash<fs::path>()(fs::path("a/b")));
  CHECK(fs::hash_value(p) == fs::hash_value(fs::path(p.native())));
}

static std::vector<std::string> list(const fs::path& root) {
  std::vector<std::string> names;
  for (const auto& e : fs::recursive_directory_iterator(root))
    names.push_back(e.path().lexically_relative(root).native() +
                    (e.is_directory() ? "/" : ""));
  std::sort(names.begin(), names.end());
  return names;
}
static void show(const fs::path& root) {
  for (const std::string& n : list(root))
    cout << n << ' ';
  cout << '\n';
}

static void operations() {
  fs::path root = fs::temp_directory_path() / "andoc_fs_test";
  fs::remove_all(root);
  CHECK(fs::create_directory(root));
  CHECK(!fs::create_directory(root));
  CHECK(fs::create_directories(root / "a/b/c"));
  CHECK(!fs::create_directories(root / "a/b/c"));
  std::ofstream(root / "a/one") << "12345";
  std::ofstream((root / "a/b/two").string()) << "xy";
  show(root);
  CHECK(fs::exists(root / "a/one") && fs::is_regular_file(root / "a/one"));
  CHECK(fs::is_directory(root / "a") && !fs::is_symlink(root / "a"));
  cout << fs::file_size(root / "a/one") << ' ' << fs::is_empty(root / "a/b/c")
       << fs::is_empty(root / "a/one") << fs::is_empty(root / "a") << ' '
       << fs::hard_link_count(root / "a/one") << '\n';
  std::error_code link;
  fs::create_hard_link(root / "a/one", root / "hard", link);
  CHECK(!link || link == std::errc::permission_denied);   // Android forbids it
  if (link)
    fs::copy_file(root / "a/one", root / "hard");
  fs::create_symlink("a/one", root / "soft");
  fs::create_directory_symlink("a", root / "dirlink");
  CHECK(link || fs::equivalent(root / "a/one", root / "hard"));
  CHECK(fs::equivalent(root / "a/one", root / "soft"));
  CHECK(fs::is_symlink(root / "soft") && fs::read_symlink(root / "soft") == "a/one");
  CHECK(fs::symlink_status(root / "soft").type() == fs::file_type::symlink);
  CHECK(fs::status(root / "soft").type() == fs::file_type::regular);
  CHECK(fs::status(root / "none").type() == fs::file_type::not_found);
  cout << fs::canonical(root / "dirlink/b").lexically_relative(fs::canonical(root)) << ' '
       << fs::weakly_canonical(root / "dirlink/no/such/..").lexically_relative(
              fs::canonical(root))
       << ' ' << fs::relative(root / "dirlink/b/two", root / "a") << '\n';
  fs::copy_file(root / "a/one", root / "copy");
  CHECK(!fs::copy_file(root / "a/b/two", root / "copy", fs::copy_options::skip_existing));
  CHECK(fs::file_size(root / "copy") == 5);
  CHECK(fs::copy_file(root / "a/b/two", root / "copy", fs::copy_options::overwrite_existing));
  CHECK(fs::file_size(root / "copy") == 2);
  CHECK_THROWS(fs::copy_file(root / "a/one", root / "copy"), fs::filesystem_error);
  fs::copy(root / "a", root / "shallow");
  fs::copy(root / "a", root / "deep", fs::copy_options::recursive);
  show(root / "shallow");
  show(root / "deep");
  fs::permissions(root / "copy", fs::perms::owner_read);
  cout << std::oct << unsigned(fs::status(root / "copy").permissions()) << ' ';
  fs::permissions(root / "copy", fs::perms::owner_write, fs::perm_options::add);
  cout << unsigned(fs::status(root / "copy").permissions()) << std::dec << '\n';
  fs::resize_file(root / "copy", 100);
  CHECK(fs::file_size(root / "copy") == 100);
  auto t = fs::last_write_time(root / "copy");
  fs::last_write_time(root / "copy", t - std::chrono::hours(1));
  CHECK(fs::last_write_time(root / "copy") == t - std::chrono::hours(1));
  fs::rename(root / "copy", root / "renamed");
  CHECK(fs::exists(root / "renamed") && !fs::exists(root / "copy"));
  fs::space_info s = fs::space(root);
  CHECK(s.capacity >= s.free && s.free >= s.available);
  fs::path was = fs::current_path();
  fs::current_path(root);
  CHECK(fs::absolute("a") == fs::current_path() / "a" && fs::exists("a/one"));
  fs::current_path(was);

  std::error_code ec;
  CHECK(fs::file_size(root / "none", ec) == static_cast<std::uintmax_t>(-1) && ec);
  CHECK(!fs::remove(root / "none", ec) && !ec);
  CHECK(!fs::exists(root / "none", ec) && !ec);
  fs::directory_iterator bad(root / "none", ec);
  CHECK(ec == std::errc::no_such_file_or_directory && bad == fs::directory_iterator());
  try {
    fs::rename(root / "none", root / "other");
    CHECK(false);
  } catch (const fs::filesystem_error& e) {
    CHECK(e.path1() == root / "none" && e.path2() == root / "other" &&
          e.code() == std::errc::no_such_file_or_directory &&
          std::string(e.what()).find("none") != std::string::npos);
  }

  int shown = 0;
  for (auto i = fs::recursive_directory_iterator(root / "deep"); i != fs::end(i); ++i) {
    if (i->is_directory())
      i.disable_recursion_pending();
    shown += 1 + i.depth() * 100;
  }
  cout << shown << ' ' << fs::remove(root / "renamed") << ' ' << fs::remove_all(root) << ' '
       << fs::exists(root) << ' ' << fs::remove_all(root) << '\n';
}

static void sources() {
  char buf[] = "a/b", *c = buf;
  fs::path f;
  f = c;
  cout << f << ' ';
  f = std::string_view("c/d");
  cout << f << ' ';
  std::string s = "e/f";
  f = s;
  cout << f << ' ';
  f = "g";
  f.assign(s.begin(), s.begin() + 2);
  cout << f << ' ';
  std::vector<char> v = {'x', '/', 'y', 0};
  f = v.begin();
  cout << f << ' ' << fs::path(v.cbegin()) << '\n';
  static_assert(!std::is_assignable_v<fs::path&, int>);
}

int main() {
  sources();
  paths();
  try {
    operations();
  } catch (const std::exception& e) {
    cout << e.what() << std::endl;
    return 1;
  }
}
