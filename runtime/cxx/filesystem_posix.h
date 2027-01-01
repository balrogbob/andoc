// filesystem_posix.h - what <filesystem> needs of a POSIX system. Part of
// filesystem.cpp.

namespace {

error_code last_error() { return error_code(errno, generic_category()); }
// True on success.
bool check(int result, error_code& ec) {
  if (result == 0) {
    ec.clear();
    return true;
  }
  ec = last_error();
  return false;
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

// An open directory.
struct dir_stream {
  DIR* dir = nullptr;
  bool denied = false;              // why it is not open

  bool open(const path& p, error_code& ec) {
    dir = opendir(p.c_str());
    if (!dir) {
      denied = errno == EACCES;
      ec = last_error();
    }
    return dir;
  }
  // The next name but "." and "..", or null at the end.
  const char* next(error_code& ec) {
    for (;;) {
      errno = 0;
      dirent* e = readdir(dir);
      if (!e) {
        if (errno)
          ec = last_error();
        return nullptr;
      }
      const char* n = e->d_name;
      if (!(n[0] == '.' && (!n[1] || (n[1] == '.' && !n[2]))))
        return n;
    }
  }
  void close() { closedir(dir); }
};
