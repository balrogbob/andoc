// The files under basic_filebuf.
#include <cerrno>
#include <cstdlib>
#include <cwchar>
#include <fcntl.h>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>

namespace std { inline namespace __ac {

namespace __detail {

int __file_open(const char* name, unsigned mode) noexcept {
  constexpr unsigned in = ios_base::in, out = ios_base::out, trunc = ios_base::trunc,
                     app = ios_base::app;
  int flags;
  // The combinations the standard allows, as fopen's modes.
  switch (mode & (in | out | trunc | app)) {
  case in: flags = O_RDONLY; break;
  case out: case out | trunc: flags = O_WRONLY | O_CREAT | O_TRUNC; break;
  case app: case out | app: flags = O_WRONLY | O_CREAT | O_APPEND; break;
  case in | out: flags = O_RDWR; break;
  case in | out | trunc: flags = O_RDWR | O_CREAT | O_TRUNC; break;
  case in | app: case in | out | app: flags = O_RDWR | O_CREAT | O_APPEND; break;
  default:
    errno = EINVAL;
    return -1;
  }
  int fd = ::open(name, flags | O_CLOEXEC, 0666);
  if (fd >= 0 && (mode & ios_base::ate) && lseek(fd, 0, SEEK_END) < 0) {
    ::close(fd);
    return -1;
  }
  return fd;
}

int __file_close(int fd) noexcept { return ::close(fd); }

long long __file_seek(int fd, long long off, int way) noexcept {
  int whence = way == ios_base::beg ? SEEK_SET : way == ios_base::cur ? SEEK_CUR : SEEK_END;
  return lseek(fd, off, whence);
}

long long __file_left(int fd) noexcept {
  struct stat st;
  off_t at = lseek(fd, 0, SEEK_CUR);
  if (at < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode))
    return 0;
  return st.st_size > at ? st.st_size - at : -1;
}

ptrdiff_t __file_read(int fd, char* s, size_t n) noexcept {
  ssize_t r;
  do
    r = ::read(fd, s, n);
  while (r < 0 && errno == EINTR);
  return r;
}

bool __file_write(int fd, const char* s, size_t n) noexcept {
  while (n) {
    ssize_t w = ::write(fd, s, n);
    if (w < 0) {
      if (errno == EINTR)
        continue;
      return false;
    }
    s += w;
    n -= w;
  }
  return true;
}

size_t __file_bytes(const char*, size_t n) noexcept { return n; }

// One byte at a time, so that the file is never ahead by part of a character.
ptrdiff_t __file_read(int fd, wchar_t* s, size_t n) noexcept {
  size_t got = 0;
  mbstate_t state = mbstate_t();
  while (got < n) {
    char byte;
    ptrdiff_t r = __file_read(fd, &byte, 1);
    if (r <= 0)
      break;
    size_t k = mbrtowc(s + got, &byte, 1, &state);
    if (k == static_cast<size_t>(-1))
      break;
    if (k != static_cast<size_t>(-2))
      got++;
  }
  return got;
}

bool __file_write(int fd, const wchar_t* s, size_t n) noexcept {
  char buf[512];
  size_t used = 0;
  mbstate_t state = mbstate_t();
  for (size_t i = 0; i < n; i++) {
    size_t k = wcrtomb(buf + used, s[i], &state);
    if (k == static_cast<size_t>(-1))
      return false;
    used += k;
    if (used > sizeof buf - 16) {
      if (!__file_write(fd, buf, used))
        return false;
      used = 0;
    }
  }
  return __file_write(fd, buf, used);
}

size_t __file_bytes(const wchar_t* s, size_t n) noexcept {
  char buf[16];
  size_t total = 0;
  mbstate_t state = mbstate_t();
  for (size_t i = 0; i < n; i++) {
    size_t k = wcrtomb(buf, s[i], &state);
    total += k == static_cast<size_t>(-1) ? 1 : k;
  }
  return total;
}

}

template class basic_filebuf<char>;
template class basic_filebuf<wchar_t>;
template class basic_ifstream<char>;
template class basic_ofstream<char>;
template class basic_fstream<char>;

}}
