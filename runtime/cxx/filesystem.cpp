// The operations of <filesystem> on POSIX.
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>
#include <vector>

namespace std { inline namespace __ac { namespace filesystem {

void filesystem_error::__init(const path* p1, const path* p2) {
  __d = make_shared<__data>();
  __d->what = "filesystem error: ";
  __d->what += system_error::what();
  if (p1) {
    __d->p1 = *p1;
    __d->what += " [" + p1->native() + "]";
  }
  if (p2) {
    __d->p2 = *p2;
    __d->what += " [" + p2->native() + "]";
  }
}
filesystem_error::~filesystem_error() {}

namespace {

error_code last_error() { return error_code(errno, generic_category()); }
error_code make(errc e) { return error_code(static_cast<int>(e), generic_category()); }
// True on success.
bool check(int result, error_code& ec) {
  if (result == 0) {
    ec.clear();
    return true;
  }
  ec = last_error();
  return false;
}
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

file_status make_status(const struct stat& st) {
  file_type t = S_ISREG(st.st_mode)    ? file_type::regular
                : S_ISDIR(st.st_mode)  ? file_type::directory
                : S_ISLNK(st.st_mode)  ? file_type::symlink
                : S_ISBLK(st.st_mode)  ? file_type::block
                : S_ISCHR(st.st_mode)  ? file_type::character
                : S_ISFIFO(st.st_mode) ? file_type::fifo
                : S_ISSOCK(st.st_mode) ? file_type::socket
                                       : file_type::unknown;
  return file_status(t, static_cast<perms>(st.st_mode & 07777));
}
file_status get_status(const path& p, bool follow, error_code& ec) {
  struct stat st;
  if ((follow ? stat(p.c_str(), &st) : lstat(p.c_str(), &st)) == 0) {
    ec.clear();
    return make_status(st);
  }
  ec = last_error();
  if (errno == ENOENT || errno == ENOTDIR)
    return file_status(file_type::not_found);
  return file_status(file_type::none);
}
file_time_type time_of(const struct stat& st) {
  return file_time_type(chrono::seconds(st.st_mtim.tv_sec) +
                        chrono::nanoseconds(st.st_mtim.tv_nsec));
}
bool has(copy_options o, copy_options bit) { return (o & bit) != copy_options::none; }

}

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

path current_path(error_code& ec) {
  for (size_t size = 256;; size *= 2) {
    string buf(size, '\0');
    if (getcwd(&buf[0], size)) {
      ec.clear();
      buf.resize(strlen(buf.c_str()));
      return path(__ac::move(buf));
    }
    if (errno != ERANGE) {
      ec = last_error();
      return path();
    }
  }
}
void current_path(const path& p, error_code& ec) { check(chdir(p.c_str()), ec); }

path absolute(const path& p, error_code& ec) {
  ec.clear();
  if (p.is_absolute())
    return p;
  if (p.empty()) {
    ec = make(errc::invalid_argument);
    return path();
  }
  path cwd = current_path(ec);
  return ec ? path() : cwd / p;
}

path canonical(const path& p, error_code& ec) {
  char* r = realpath(p.c_str(), nullptr);
  if (!r) {
    ec = last_error();
    return path();
  }
  path out(r);
  free(r);
  ec.clear();
  return out;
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

bool equivalent(const path& a, const path& b, error_code& ec) {
  struct stat x, y;
  if (!check(stat(a.c_str(), &x), ec) || !check(stat(b.c_str(), &y), ec))
    return false;
  return x.st_dev == y.st_dev && x.st_ino == y.st_ino;
}
uintmax_t file_size(const path& p, error_code& ec) {
  struct stat st;
  if (!check(stat(p.c_str(), &st), ec))
    return static_cast<uintmax_t>(-1);
  if (!S_ISREG(st.st_mode)) {
    ec = make(S_ISDIR(st.st_mode) ? errc::is_a_directory : errc::not_supported);
    return static_cast<uintmax_t>(-1);
  }
  return st.st_size;
}
uintmax_t hard_link_count(const path& p, error_code& ec) {
  struct stat st;
  return check(stat(p.c_str(), &st), ec) ? st.st_nlink : static_cast<uintmax_t>(-1);
}
bool is_empty(const path& p, error_code& ec) {
  struct stat st;
  if (!check(stat(p.c_str(), &st), ec))
    return false;
  if (!S_ISDIR(st.st_mode))
    return st.st_size == 0;
  directory_iterator it(p, ec);
  return !ec && it == directory_iterator();
}

file_time_type last_write_time(const path& p, error_code& ec) {
  struct stat st;
  return check(stat(p.c_str(), &st), ec) ? time_of(st) : file_time_type::min();
}
void last_write_time(const path& p, file_time_type t, error_code& ec) {
  long long ns = t.time_since_epoch().count();
  struct timespec times[2];
  times[0].tv_sec = 0;
  times[0].tv_nsec = UTIME_OMIT;
  times[1].tv_sec = ns / 1000000000;
  times[1].tv_nsec = ns % 1000000000;
  if (times[1].tv_nsec < 0) {
    times[1].tv_sec--;
    times[1].tv_nsec += 1000000000;
  }
  check(utimensat(AT_FDCWD, p.c_str(), times, 0), ec);
}

void permissions(const path& p, perms prms, perm_options opts, error_code& ec) {
  perm_options action = opts & (perm_options::replace | perm_options::add | perm_options::remove);
  bool nofollow = (opts & perm_options::nofollow) != perm_options(0);
  prms &= perms::mask;
  if (action != perm_options::replace) {
    file_status s = get_status(p, !nofollow, ec);
    if (ec)
      return;
    prms = action == perm_options::add ? s.permissions() | prms : s.permissions() & ~prms;
  }
  int flags = nofollow && is_symlink(symlink_status(p, ec)) ? AT_SYMLINK_NOFOLLOW : 0;
  check(fchmodat(AT_FDCWD, p.c_str(), static_cast<mode_t>(prms), flags), ec);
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

bool create_directory(const path& p, error_code& ec) {
  if (mkdir(p.c_str(), 0777) == 0) {
    ec.clear();
    return true;
  }
  ec = last_error();
  error_code other;
  if (ec.value() == EEXIST && is_directory(status(p, other)))
    ec.clear();
  return false;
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

void create_hard_link(const path& target, const path& to, error_code& ec) {
  check(link(target.c_str(), to.c_str()), ec);
}
void create_symlink(const path& target, const path& to, error_code& ec) {
  check(symlink(target.c_str(), to.c_str()), ec);
}
void create_directory_symlink(const path& target, const path& to, error_code& ec) {
  create_symlink(target, to, ec);
}
path read_symlink(const path& p, error_code& ec) {
  for (size_t size = 256;; size *= 2) {
    string buf(size, '\0');
    ssize_t n = readlink(p.c_str(), &buf[0], size);
    if (n < 0) {
      ec = last_error();
      return path();
    }
    if (static_cast<size_t>(n) < size) {
      ec.clear();
      buf.resize(n);
      return path(__ac::move(buf));
    }
  }
}
void copy_symlink(const path& from, const path& to, error_code& ec) {
  path target = read_symlink(from, ec);
  if (!ec)
    create_symlink(target, to, ec);
}

bool remove(const path& p, error_code& ec) {
  if (::remove(p.c_str()) == 0) {
    ec.clear();
    return true;
  }
  if (errno == ENOENT)
    ec.clear();
  else
    ec = last_error();
  return false;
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
void rename(const path& from, const path& to, error_code& ec) {
  check(::rename(from.c_str(), to.c_str()), ec);
}
void resize_file(const path& p, uintmax_t size, error_code& ec) {
  check(truncate(p.c_str(), size), ec);
}
space_info space(const path& p, error_code& ec) {
  struct statvfs v;
  uintmax_t none = static_cast<uintmax_t>(-1);
  if (!check(statvfs(p.c_str(), &v), ec))
    return {none, none, none};
  uintmax_t unit = v.f_frsize;
  return {v.f_blocks * unit, v.f_bfree * unit, v.f_bavail * unit};
}
path temp_directory_path(error_code& ec) {
  const char* dir = nullptr;
  for (const char* name : {"TMPDIR", "TMP", "TEMP", "TEMPDIR"})
    if ((dir = getenv(name)) && *dir)
      break;
    else
      dir = nullptr;
#ifdef __ANDROID__
  path p(dir ? dir : "/data/local/tmp");
#else
  path p(dir ? dir : "/tmp");
#endif
  if (!is_directory(status(p, ec))) {
    if (!ec)
      ec = make(errc::not_a_directory);
    return path();
  }
  return p;
}

bool copy_file(const path& from, const path& to, copy_options options, error_code& ec) {
  struct stat in_st, out_st;
  if (!check(stat(from.c_str(), &in_st), ec))
    return false;
  if (!S_ISREG(in_st.st_mode)) {
    ec = make(errc::not_supported);
    return false;
  }
  if (stat(to.c_str(), &out_st) == 0) {
    if (!S_ISREG(out_st.st_mode) ||
        (in_st.st_dev == out_st.st_dev && in_st.st_ino == out_st.st_ino)) {
      ec = make(errc::file_exists);
      return false;
    }
    if (has(options, copy_options::skip_existing))
      return false;
    if (has(options, copy_options::update_existing)) {
      if (!(time_of(in_st) > time_of(out_st)))
        return false;
    } else if (!has(options, copy_options::overwrite_existing)) {
      ec = make(errc::file_exists);
      return false;
    }
  }
  int in = open(from.c_str(), O_RDONLY | O_CLOEXEC);
  if (in < 0) {
    ec = last_error();
    return false;
  }
  int out = open(to.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, in_st.st_mode & 0777);
  bool ok = out >= 0 && fchmod(out, in_st.st_mode & 07777) == 0;
  char buf[16384];
  while (ok) {
    ssize_t n = read(in, buf, sizeof buf);
    if (n == 0)
      break;
    if (n < 0) {
      ok = errno == EINTR;
      continue;
    }
    for (ssize_t done = 0; ok && done < n;) {
      ssize_t w = write(out, buf + done, n - done);
      if (w >= 0)
        done += w;
      else
        ok = errno == EINTR;
    }
  }
  if (ok)
    ec.clear();
  else
    ec = last_error();
  close(in);
  if (out >= 0 && close(out) && ok) {
    ec = last_error();
    ok = false;
  }
  return ok;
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
    DIR* dir;
    path base;
  };
  vector<level> levels;
  directory_entry entry;
  directory_options options = directory_options::none;
  bool recursive = false, pending = true;

  bool skip_denied() const {
    return (options & directory_options::skip_permission_denied) != directory_options::none;
  }
  bool push(const path& p, error_code& ec) {
    DIR* d = opendir(p.c_str());
    if (!d) {
      if (!(errno == EACCES && skip_denied()))
        ec = last_error();
      return false;
    }
    levels.push_back({d, p});
    return true;
  }
  void pop() {
    closedir(levels.back().dir);
    levels.pop_back();
  }
  // Moves to the next entry, leaving finished directories.
  bool read(error_code& ec) {
    while (!levels.empty()) {
      errno = 0;
      dirent* e = readdir(levels.back().dir);
      if (!e) {
        if (errno) {
          ec = last_error();
          return false;
        }
        pop();
        continue;
      }
      const char* n = e->d_name;
      if (n[0] == '.' && (!n[1] || (n[1] == '.' && !n[2])))
        continue;
      entry.assign(levels.back().base / n);
      pending = true;
      return true;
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
