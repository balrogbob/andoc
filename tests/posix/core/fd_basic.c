/* fd basics: open/write/read/lseek/fstat/close, O_APPEND, O_EXCL, dup/dup2,
 * isatty on a file, the environment and getcwd. */
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
static void say(const char *s) { write(1, s, strlen(s)); }
static void check(int ok, const char *what) {
  if (!ok) {
    say("FAIL: ");
    say(what);
    say("\n");
    fails++;
  }
}

int main(void) {
  const char *p = "px_fd_basic.tmp";
  unlink(p);
  int fd = open(p, O_CREAT | O_EXCL | O_RDWR, 0644);
  check(fd >= 3, "open O_CREAT|O_EXCL");
  check(open(p, O_CREAT | O_EXCL | O_RDWR, 0644) < 0 && errno == EEXIST, "O_EXCL on an existing file: EEXIST");
  check(write(fd, "hello world", 11) == 11, "write");
  check(lseek(fd, 0, SEEK_CUR) == 11, "lseek SEEK_CUR after write");
  check(lseek(fd, 6, SEEK_SET) == 6, "lseek SEEK_SET");
  char b[32] = {0};
  check(read(fd, b, sizeof b) == 5 && !memcmp(b, "world", 5), "read after seek");
  check(read(fd, b, sizeof b) == 0, "read at end of file returns 0");
  struct stat st;
  check(fstat(fd, &st) == 0 && st.st_size == 11 && S_ISREG(st.st_mode), "fstat size/mode");
  check(!isatty(fd), "isatty on a file is 0");
  int d = dup(fd);
  check(d > fd, "dup");
  check(lseek(d, 0, SEEK_SET) == 0 && lseek(fd, 0, SEEK_CUR) == 0, "dup shares the offset");
  check(dup2(fd, 20) == 20 && fcntl(20, F_GETFD) == 0, "dup2 to 20");
  check(close(20) == 0 && close(20) < 0 && errno == EBADF, "close twice: EBADF");
  close(d);
  close(fd);
  fd = open(p, O_WRONLY | O_APPEND);
  check(fd >= 0 && write(fd, "!", 1) == 1, "O_APPEND write");
  close(fd);
  check(stat(p, &st) == 0 && st.st_size == 12, "append grew the file");
  check(read(99, b, 1) < 0 && errno == EBADF, "read on a bad fd: EBADF");
  check(unlink(p) == 0 && stat(p, &st) < 0 && errno == ENOENT, "unlink");
  check(setenv("PX_TEST_VAR", "v1", 1) == 0 && !strcmp(getenv("PX_TEST_VAR"), "v1"), "setenv/getenv");
  check(setenv("PX_TEST_VAR", "v2", 0) == 0 && !strcmp(getenv("PX_TEST_VAR"), "v1"), "setenv without overwrite");
  check(unsetenv("PX_TEST_VAR") == 0 && !getenv("PX_TEST_VAR"), "unsetenv");
  char cwd[1024];
  check(getcwd(cwd, sizeof cwd) && cwd[1] == ':' && cwd[2] == '/' && !strchr(cwd, '\\'), "getcwd is C:/...");
  check(getenv("PATH") && !strchr(getenv("PATH"), ';'), "PATH is a POSIX list");
  check(getenv("HOME") != NULL, "HOME is set");
  if (!fails)
    say("OK\n");
  return fails != 0;
}
