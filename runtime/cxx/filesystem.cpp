// The operations of <filesystem>. Those that the system has are in
// filesystem_posix.h and filesystem_win.h.
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace std { inline namespace __ac { namespace filesystem {

void filesystem_error::__init(const path* p1, const path* p2) {
  __d = make_shared<__data>();
  __d->what = "filesystem error: ";
  __d->what += system_error::what();
  if (p1) {
    __d->p1 = *p1;
    __d->what += " [" + p1->string() + "]";
  }
  if (p2) {
    __d->p2 = *p2;
    __d->what += " [" + p2->string() + "]";
  }
}
filesystem_error::~filesystem_error() {}

namespace {

error_code make(errc e) { return error_code(static_cast<int>(e), generic_category()); }
[[noreturn]] void fail(const char* what, const error_code& ec, const path* p1 = nullptr,
                       const path* p2 = nullptr) {
#if defined(__cpp_exceptions)
  if (p2)
    throw filesystem_error(what, *p1, *p2, ec);
  if (p1)
    throw filesystem_error(what, *p1, ec);
  throw filesystem_error(what, ec);
#else
  (void)what, (void)ec, (void)p1, (void)p2;
  abort();
#endif
}

bool has(copy_options o, copy_options bit) { return (o & bit) != copy_options::none; }

}

#ifdef _WIN32
#include "filesystem_win.h"
#else
#include "filesystem_posix.h"
#endif

file_status status(const path& p, error_code& ec) { return get_status(p, true, ec); }
file_status symlink_status(const path& p, error_code& ec) { return get_status(p, false, ec); }
file_status status(const path& p) {
  error_code ec;
  file_status s = status(p, ec);
  if (!status_known(s))
    fail("status", ec, &p);
  return s;
}
file_status symlink_status(const path& p) {
  error_code ec;
  file_status s = symlink_status(p, ec);
  if (!status_known(s))
    fail("symlink_status", ec, &p);
  return s;
}

// The longest existing prefix made canonical, the rest appended.
path weakly_canonical(const path& p, error_code& ec) {
  path head = p, tail;
  while (!head.empty()) {
    if (exists(status(head, ec))) {
      head = canonical(head, ec);
      if (ec)
        return path();
      break;
    }
    path name = head.filename();
    tail = tail.empty() ? name : name / tail;
    path up = head.parent_path();
    if (up == head)
      break;
    head = up;
  }
  ec.clear();
  if (!tail.empty())
    head /= tail;
  return head.lexically_normal();
}

path relative(const path& p, const path& base, error_code& ec) {
  path a = weakly_canonical(p, ec);
  if (ec)
    return path();
  path b = weakly_canonical(base, ec);
  return ec ? path() : a.lexically_relative(b);
}
path proximate(const path& p, const path& base, error_code& ec) {
  path a = weakly_canonical(p, ec);
  if (ec)
    return path();
  path b = weakly_canonical(base, ec);
  return ec ? path() : a.lexically_proximate(b);
}

void permissions(const path& p, perms prms, error_code& ec) noexcept {
  permissions(p, prms, perm_options::replace, ec);
}
void permissions(const path& p, perms prms, perm_options opts) {
  error_code ec;
  permissions(p, prms, opts, ec);
  if (ec)
    fail("permissions", ec, &p);
}

bool create_directories(const path& p, error_code& ec) {
  if (p.empty()) {
    ec = make(errc::no_such_file_or_directory);
    return false;
  }
  file_status s = status(p, ec);
  if (is_directory(s)) {
    ec.clear();
    return false;
  }
  if (exists(s)) {
    ec = make(errc::not_a_directory);
    return false;
  }
  path up = p.parent_path();
  if (!up.empty() && up != p) {
    create_directories(up, ec);
    if (ec)
      return false;
  }
  if (p.filename().empty()) {
    ec.clear();
    return true;
  }
  return create_directory(p, ec);
}

void copy_symlink(const path& from, const path& to, error_code& ec) {
  path target = read_symlink(from, ec);
  if (ec)
    return;
  error_code ignore;
  if (is_directory(status(from, ignore)))
    create_directory_symlink(target, to, ec);
  else
    create_symlink(target, to, ec);
}

uintmax_t remove_all(const path& p, error_code& ec) {
  file_status s = symlink_status(p, ec);
  if (s.type() == file_type::not_found) {
    ec.clear();
    return 0;
  }
  if (ec)
    return static_cast<uintmax_t>(-1);
  uintmax_t n = 0;
  if (is_directory(s)) {
    directory_iterator it(p, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
      uintmax_t k = remove_all(it->path(), ec);
      if (ec)
        break;
      n += k;
    }
    if (ec)
      return static_cast<uintmax_t>(-1);
  }
  bool removed = remove(p, ec);
  return ec ? static_cast<uintmax_t>(-1) : n + removed;
}
bool copy_file(const path& from, const path& to, error_code& ec) {
  return copy_file(from, to, copy_options::none, ec);
}

void copy(const path& from, const path& to, copy_options options, error_code& ec) {
  bool links = has(options, copy_options::copy_symlinks) ||
               has(options, copy_options::skip_symlinks) ||
               has(options, copy_options::create_symlinks);
  file_status f = get_status(from, !links, ec);
  if (ec)
    return;
  error_code absent;
  file_status t = get_status(to, !links, absent);
  if (exists(t) && equivalent(from, to, absent)) {
    ec = make(errc::file_exists);
    return;
  }
  if (is_other(f) || is_other(t) || (is_directory(f) && is_regular_file(t))) {
    ec = make(errc::not_supported);
    return;
  }
  if (is_symlink(f)) {
    if (has(options, copy_options::skip_symlinks))
      return;
    if (!exists(t) && has(options, copy_options::copy_symlinks))
      copy_symlink(from, to, ec);
    else
      ec = make(errc::file_exists);
  } else if (is_regular_file(f)) {
    if (has(options, copy_options::directories_only))
      return;
    if (has(options, copy_options::create_symlinks))
      create_symlink(from, to, ec);
    else if (has(options, copy_options::create_hard_links))
      create_hard_link(from, to, ec);
    else if (is_directory(t))
      copy_file(from, to / from.filename(), options, ec);
    else
      copy_file(from, to, options, ec);
  } else if (is_directory(f)) {
    if (has(options, copy_options::create_symlinks)) {
      ec = make(errc::is_a_directory);
      return;
    }
    if (!has(options, copy_options::recursive) && options != copy_options::none)
      return;
    if (!exists(t)) {
      create_directory(to, ec);
      if (ec)
        return;
    }
    // Below the first level a plain copy does not descend further.
    constexpr copy_options nested = static_cast<copy_options>(0x10000);
    if (!has(options, copy_options::recursive) && has(options, nested))
      return;
    directory_iterator it(from, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
      copy(it->path(), to / it->path().filename(), options | nested, ec);
      if (ec)
        return;
    }
  }
}
void copy(const path& from, const path& to, error_code& ec) {
  copy(from, to, copy_options::none, ec);
}

// The throwing forms.
#define QUERY(R, name)                                  \
  R name(const path& p) {                               \
    error_code ec;                                      \
    R r = name(p, ec);                                  \
    if (ec)                                             \
      fail(#name, ec, &p);                              \
    return r;                                           \
  }
#define ACTION2(name)                                   \
  void name(const path& a, const path& b) {             \
    error_code ec;                                      \
    name(a, b, ec);                                     \
    if (ec)                                             \
      fail(#name, ec, &a, &b);                          \
  }
QUERY(path, absolute) QUERY(path, canonical) QUERY(path, weakly_canonical)
QUERY(bool, create_directories) QUERY(bool, create_directory) QUERY(uintmax_t, file_size)
QUERY(uintmax_t, hard_link_count) QUERY(bool, is_empty) QUERY(file_time_type, last_write_time)
QUERY(path, read_symlink) QUERY(bool, remove) QUERY(uintmax_t, remove_all)
QUERY(space_info, space)
ACTION2(copy) ACTION2(copy_symlink) ACTION2(create_hard_link) ACTION2(create_symlink)
ACTION2(create_directory_symlink) ACTION2(rename)
#undef QUERY
#undef ACTION2

void copy(const path& from, const path& to, copy_options options) {
  error_code ec;
  copy(from, to, options, ec);
  if (ec)
    fail("copy", ec, &from, &to);
}
bool copy_file(const path& from, const path& to, copy_options options) {
  error_code ec;
  bool r = copy_file(from, to, options, ec);
  if (ec)
    fail("copy_file", ec, &from, &to);
  return r;
}
bool copy_file(const path& from, const path& to) {
  return copy_file(from, to, copy_options::none);
}
bool equivalent(const path& a, const path& b) {
  error_code ec;
  bool r = equivalent(a, b, ec);
  if (ec)
    fail("equivalent", ec, &a, &b);
  return r;
}
void current_path(const path& p) {
  error_code ec;
  current_path(p, ec);
  if (ec)
    fail("current_path", ec, &p);
}
void last_write_time(const path& p, file_time_type t) {
  error_code ec;
  last_write_time(p, t, ec);
  if (ec)
    fail("last_write_time", ec, &p);
}
void resize_file(const path& p, uintmax_t size) {
  error_code ec;
  resize_file(p, size, ec);
  if (ec)
    fail("resize_file", ec, &p);
}
path current_path() {
  error_code ec;
  path r = current_path(ec);
  if (ec)
    fail("current_path", ec);
  return r;
}
path temp_directory_path() {
  error_code ec;
  path r = temp_directory_path(ec);
  if (ec)
    fail("temp_directory_path", ec);
  return r;
}

// Directory iteration.
namespace __detail_fs {
struct __walk {
  struct level {
    dir_stream dir;
    path base;
  };
  vector<level> levels;
  directory_entry entry;
  directory_options options = directory_options::none;
  bool recursive = false, pending = true;

  bool push(const path& p, error_code& ec) {
    dir_stream d;
    error_code found;
    if (!d.open(p, found)) {
      bool skip = (options & directory_options::skip_permission_denied) != directory_options::none;
      if (!(d.denied && skip))
        ec = found;
      return false;
    }
    levels.push_back({d, p});
    return true;
  }
  void pop() {
    levels.back().dir.close();
    levels.pop_back();
  }
  // Moves to the next entry, leaving finished directories.
  bool read(error_code& ec) {
    while (!levels.empty()) {
      const auto* name = levels.back().dir.next(ec);
      if (ec)
        return false;
      if (name) {
        entry.assign(levels.back().base / name);
        pending = true;
        return true;
      }
      pop();
    }
    return false;
  }
  ~__walk() {
    while (!levels.empty())
      pop();
  }
};
}

namespace {
void report(const char* what, const error_code& found, error_code* ec, const path* p) {
  if (ec)
    *ec = found;
  else if (found)
    fail(what, found, p);
}
}

void __dir_base::__open(const path& p, directory_options options, bool recursive,
                        error_code* ec) {
  auto w = make_shared<__detail_fs::__walk>();
  w->options = options;
  w->recursive = recursive;
  error_code found;
  if (w->push(p, found) && w->read(found))
    __w = __ac::move(w);
  report("directory_iterator", found, ec, &p);
}

void __dir_base::__next(error_code* ec) {
  error_code found;
  __detail_fs::__walk& w = *__w;
  if (w.recursive && w.pending) {
    path p = w.entry.path();
    error_code ignore;
    bool follow = (w.options & directory_options::follow_directory_symlink) !=
                  directory_options::none;
    if (is_directory(follow ? status(p, ignore) : symlink_status(p, ignore)))
      w.push(p, found);
  }
  if (found || !w.read(found))
    __w.reset();
  report("directory_iterator", found, ec, nullptr);
}

void __dir_base::__up(error_code* ec) {
  error_code found;
  __w->pop();
  if (!__w->read(found))
    __w.reset();
  report("recursive_directory_iterator::pop", found, ec, nullptr);
}

const directory_entry& __dir_base::__entry() const noexcept { return __w->entry; }
int __dir_base::__depth() const noexcept { return static_cast<int>(__w->levels.size()) - 1; }
directory_options __dir_base::__options() const noexcept { return __w->options; }
bool __dir_base::__pending() const noexcept { return __w->pending; }
void __dir_base::__no_recurse() noexcept { __w->pending = false; }

}}}
