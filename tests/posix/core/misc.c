/* isatty, uname, passwd/group, sysconf, rlimits, hostname, ioctl. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <unistd.h>
#include "px_check.h"

int main(void) {
  int fd = open("misc.txt", O_RDWR | O_CREAT | O_TRUNC, 0644);
  CHECK(fd >= 0, "create file");
  CHECK(!isatty(fd) && errno == ENOTTY, "isatty on a file: 0, ENOTTY");
  int p[2];
  CHECK(pipe(p) == 0, "pipe");
  CHECK(!isatty(p[0]) && !isatty(p[1]), "isatty on a pipe: 0");
  CHECK(!isatty(99) && errno == EBADF, "isatty on a bad fd: EBADF");
  int nul = open("/dev/null", O_RDWR);
  CHECK(nul >= 0 && !isatty(nul), "/dev/null is not a tty");
  CHECK(write(p[1], "abc", 3) == 3, "write the pipe");
  int avail = -1;
  CHECK(ioctl(p[0], FIONREAD, &avail) == 0 && avail == 3, "FIONREAD on a pipe");
  close(p[0]);
  close(p[1]);
  close(nul);
  close(fd);
  unlink("misc.txt");

  struct utsname u;
  CHECK(uname(&u) == 0, "uname");
  CHECK(u.sysname[0] && u.nodename[0] && u.release[0] && !strcmp(u.machine, "x86_64"), "uname fields");
  char host[256];
  CHECK(gethostname(host, sizeof host) == 0 && host[0] && !strcmp(host, u.nodename), "gethostname");

  uid_t uid = getuid();
  struct passwd *pw = getpwuid(uid);
  CHECK(pw && pw->pw_name && pw->pw_name[0] && pw->pw_uid == uid, "getpwuid");
  CHECK(pw && pw->pw_dir && pw->pw_dir[0] && pw->pw_shell, "pw_dir and pw_shell");
  if (pw) {
    char name[256];
    strncpy(name, pw->pw_name, sizeof name - 1);
    name[sizeof name - 1] = 0;
    struct passwd *pn = getpwnam(name);
    CHECK(pn && pn->pw_uid == uid, "getpwnam of the same name");
  }
  struct passwd pwb, *res = NULL;
  char buf[1024];
  CHECK(getpwuid_r(uid, &pwb, buf, sizeof buf, &res) == 0 && res == &pwb, "getpwuid_r");
  CHECK(getpwuid_r(54321, &pwb, buf, sizeof buf, &res) == 0 && res == NULL, "unknown uid");
  struct group *gr = getgrgid(getgid());
  CHECK(gr && gr->gr_name && gr->gr_gid == getgid(), "getgrgid");
  CHECK(geteuid() == uid && getegid() == getgid(), "effective ids");
  CHECK(getpid() > 0 && getppid() > 0 && getpgrp() > 0, "pids");
  CHECK(!strcmp(program_invocation_short_name, "misc.exe"), "program_invocation_short_name");

  CHECK(sysconf(_SC_PAGESIZE) == getpagesize() && getpagesize() >= 4096, "_SC_PAGESIZE");
  CHECK(sysconf(_SC_NPROCESSORS_ONLN) >= 1, "_SC_NPROCESSORS_ONLN");
  CHECK(sysconf(_SC_OPEN_MAX) >= 256, "_SC_OPEN_MAX");
  CHECK(sysconf(_SC_ARG_MAX) >= 4096, "_SC_ARG_MAX");
  CHECK(sysconf(_SC_PHYS_PAGES) > 0, "_SC_PHYS_PAGES");
  CHECK(sysconf(-12345) == -1 && errno == EINVAL, "bad sysconf name");
  struct rlimit rl;
  CHECK(getrlimit(RLIMIT_NOFILE, &rl) == 0 && rl.rlim_cur > 0 && rl.rlim_cur <= rl.rlim_max, "RLIMIT_NOFILE");
  CHECK(getrlimit(RLIMIT_STACK, &rl) == 0 && rl.rlim_cur >= 1024 * 1024, "RLIMIT_STACK");
  struct rusage ru;
  CHECK(getrusage(RUSAGE_SELF, &ru) == 0, "getrusage");
  unsigned char rnd[32] = {0};
  CHECK(getentropy(rnd, sizeof rnd) == 0, "getentropy");
  unsigned char many[1000] = {0};
  int zeros = 0, ok = 1;
  arc4random_buf(many, sizeof many);
  for (size_t i = 0; i < sizeof many; i++)
    zeros += !many[i];
  for (int i = 0; i < 1000; i++)
    ok &= arc4random_uniform(7) < 7;
  CHECK(zeros < 50 && ok && arc4random_uniform(1) == 0 && (arc4random() | arc4random()), "arc4random");
  int nz = 0;
  for (int i = 0; i < 32; i++)
    nz |= rnd[i];
  CHECK(nz, "entropy is not all zero");
  DONE();
}
