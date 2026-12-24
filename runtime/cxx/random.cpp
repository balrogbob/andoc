// random_device, on /dev/urandom.
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <random>
#include <system_error>
#include <unistd.h>

namespace std { inline namespace __ac {

random_device::random_device() : random_device("/dev/urandom") {}
random_device::random_device(const char* token) {
  if (!strcmp(token, "default"))
    token = "/dev/urandom";
  __fd = open(token, O_RDONLY | O_CLOEXEC);
  if (__fd < 0)
    __throw_system_error(errno, "random_device");
}
random_device::~random_device() { close(__fd); }
unsigned random_device::operator()() {
  unsigned v;
  char* p = reinterpret_cast<char*>(&v);
  for (size_t have = 0; have < sizeof v;) {
    ssize_t n = read(__fd, p + have, sizeof v - have);
    if (n > 0)
      have += n;
    else if (n == 0 || errno != EINTR)
      __throw_system_error(n ? errno : EIO, "random_device");
  }
  return v;
}

}}
