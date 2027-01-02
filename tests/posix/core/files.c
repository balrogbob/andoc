/* Files and directories: create/write/read/seek/append/truncate/rename/
 * unlink, a directory walk with readdir and stat, symlink/readlink (skipped
 * where Wine/Windows refuse), UTF-8 file names, the path forms /tmp,
 * /dev/null, /c/..., relative paths, openat/fstatat/unlinkat, realpath,
 * utimes, chmod, access, statvfs, pread/pwrite, flock. */
#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>
#include "px_check.h"

static int write_file(const char *p, const char *s) {
  int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0)
    return -1;
  ssize_t n = write(fd, s, strlen(s));
  close(fd);
  return n == (ssize_t)strlen(s) ? 0 : -1;
}

static int read_file(const char *p, char *buf, size_t cap) {
  int fd = open(p, O_RDONLY);
  if (fd < 0)
    return -1;
  ssize_t n = read(fd, buf, cap - 1);
  close(fd);
  if (n < 0)
    return -1;
  buf[n] = 0;
  return (int)n;
}

int main(void) {
  char buf[512];
  struct stat st;
  /* a scratch directory under /tmp */
  char dir[256];
  snprintf(dir, sizeof dir, "/tmp/pxfiles-%d", (int)getpid());
  CHECK(mkdir(dir, 0755) == 0, "mkdir in /tmp");
  CHECK(mkdir(dir, 0755) < 0 && errno == EEXIST, "mkdir again: EEXIST");
  CHECK(chdir(dir) == 0, "chdir into it");
  char cwd[512];
  CHECK(getcwd(cwd, sizeof cwd) && strstr(cwd, "pxfiles-"), "getcwd after chdir");

  /* create, write, read, seek, append, truncate */
  CHECK(write_file("a.txt", "0123456789") == 0, "create and write");
  int fd = open("a.txt", O_RDWR);
  CHECK(fd >= 0, "open O_RDWR");
  CHECK(lseek(fd, -3, SEEK_END) == 7, "lseek SEEK_END");
  CHECK(read(fd, buf, 10) == 3 && !memcmp(buf, "789", 3), "read the tail");
  CHECK(pwrite(fd, "AB", 2, 2) == 2 && lseek(fd, 0, SEEK_CUR) == 10, "pwrite keeps the offset");
  CHECK(pread(fd, buf, 4, 1) == 4 && !memcmp(buf, "1AB4", 4), "pread");
  CHECK(ftruncate(fd, 4) == 0 && fstat(fd, &st) == 0 && st.st_size == 4, "ftruncate shrinks");
  CHECK(ftruncate(fd, 6) == 0 && pread(fd, buf, 6, 0) == 6 && buf[4] == 0 && buf[5] == 0,
        "ftruncate grows with zeros");
  CHECK(flock(fd, LOCK_EX) == 0 && flock(fd, LOCK_UN) == 0, "flock");
  close(fd);
  fd = open("a.txt", O_WRONLY | O_APPEND);
  CHECK(fd >= 0 && write(fd, "xy", 2) == 2, "append");
  close(fd);
  CHECK(read_file("a.txt", buf, sizeof buf) == 8 && !memcmp(buf + 6, "xy", 2), "appended at the end");
  CHECK(truncate("a.txt", 1) == 0 && stat("a.txt", &st) == 0 && st.st_size == 1, "truncate by name");
  fd = open("a.txt", O_WRONLY | O_TRUNC);
  CHECK(fd >= 0 && fstat(fd, &st) == 0 && st.st_size == 0, "O_TRUNC");
  close(fd);

  /* rename (also over an existing file) and unlink */
  CHECK(write_file("b.txt", "bee") == 0, "create b");
  CHECK(rename("b.txt", "a.txt") == 0, "rename over an existing file");
  CHECK(stat("b.txt", &st) < 0 && errno == ENOENT, "old name gone");
  CHECK(read_file("a.txt", buf, sizeof buf) == 3 && !strcmp(buf, "bee"), "new name has the content");
  CHECK(chmod("a.txt", 0444) == 0 && stat("a.txt", &st) == 0 && !(st.st_mode & 0200), "chmod read-only");
  CHECK(access("a.txt", W_OK) < 0 && errno == EACCES, "access W_OK on read-only");
  CHECK(access("a.txt", R_OK) == 0, "access R_OK");
  CHECK(unlink("a.txt") == 0, "unlink a read-only file");
  CHECK(open("a.txt", O_RDONLY) < 0 && errno == ENOENT, "open after unlink: ENOENT");

  /* an open file can be unlinked */
  fd = open("c.txt", O_RDWR | O_CREAT, 0644);
  CHECK(fd >= 0 && write(fd, "c", 1) == 1, "create c");
  CHECK(unlink("c.txt") == 0, "unlink an open file");
  close(fd);

  /* directory walk */
  CHECK(mkdir("sub", 0755) == 0, "mkdir sub");
  CHECK(write_file("sub/one", "1") == 0 && write_file("sub/two", "22") == 0, "files in sub");
  CHECK(mkdir("sub/inner", 0755) == 0, "mkdir sub/inner");
  DIR *d = opendir("sub");
  CHECK(d != NULL, "opendir");
  int seen = 0, dots = 0;
  struct dirent *e;
  while (d && (e = readdir(d))) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) {
      dots++;
      continue;
    }
    char p[300];
    snprintf(p, sizeof p, "sub/%s", e->d_name);
    CHECK(stat(p, &st) == 0, "stat of a listed entry");
    if (!strcmp(e->d_name, "one")) {
      seen |= 1;
      CHECK(S_ISREG(st.st_mode) && st.st_size == 1 && e->d_type == DT_REG, "one");
    } else if (!strcmp(e->d_name, "two")) {
      seen |= 2;
      CHECK(st.st_size == 2, "two");
    } else if (!strcmp(e->d_name, "inner")) {
      seen |= 4;
      CHECK(S_ISDIR(st.st_mode) && e->d_type == DT_DIR, "inner is a directory");
    } else {
      CHECK(0, "unexpected entry");
    }
  }
  CHECK(seen == 7 && dots == 2, "readdir saw every entry and . ..");
  if (d) {
    rewinddir(d);
    int n = 0;
    while (readdir(d))
      n++;
    CHECK(n == 5, "rewinddir");
    closedir(d);
  }
  struct dirent **list;
  int n = scandir("sub", &list, NULL, alphasort);
  CHECK(n == 5 && !strcmp(list[2]->d_name, "inner") && !strcmp(list[4]->d_name, "two"), "scandir+alphasort");
  for (int i = 0; i < n; i++)
    free(list[i]);
  if (n > 0)
    free(list);
  CHECK(rmdir("sub") < 0 && errno == ENOTEMPTY, "rmdir of a non-empty directory");

  /* *at calls */
  int dfd = open("sub", O_RDONLY | O_DIRECTORY);
  CHECK(dfd >= 0, "open a directory");
  CHECK(fstatat(dfd, "two", &st, 0) == 0 && st.st_size == 2, "fstatat");
  int f2 = openat(dfd, "three", O_WRONLY | O_CREAT, 0644);
  CHECK(f2 >= 0, "openat O_CREAT");
  close(f2);
  CHECK(stat("sub/three", &st) == 0, "openat created it in the directory");
  CHECK(unlinkat(dfd, "three", 0) == 0 && unlinkat(dfd, "inner", AT_REMOVEDIR) == 0, "unlinkat");
  CHECK(fchdir(dfd) == 0 && stat("one", &st) == 0 && chdir("..") == 0, "fchdir");
  close(dfd);
  CHECK(open("sub", O_WRONLY) < 0 && errno == EISDIR, "open a directory for writing: EISDIR");
  CHECK(open("sub/one", O_RDONLY | O_DIRECTORY) < 0 && errno == ENOTDIR, "O_DIRECTORY on a file");

  /* UTF-8 names */
  const char *uname8 = "h\xc3\xa9llo-\xe4\xb8\x96\xe7\x95\x8c.txt";   /* héllo-世界.txt */
  CHECK(write_file(uname8, "utf8") == 0, "create a UTF-8 named file");
  int found = 0;
  d = opendir(".");
  while (d && (e = readdir(d)))
    if (!strcmp(e->d_name, uname8))
      found = 1;
  if (d)
    closedir(d);
  CHECK(found, "the UTF-8 name reads back from readdir");
  CHECK(read_file(uname8, buf, sizeof buf) == 4 && !strcmp(buf, "utf8"), "read it by name");
  CHECK(unlink(uname8) == 0, "unlink it");

  /* symlinks: Wine and unprivileged Windows may refuse */
  CHECK(write_file("target.txt", "T") == 0, "symlink target");
  if (symlink("target.txt", "link.txt") == 0) {
    char lb[256];
    ssize_t k = readlink("link.txt", lb, sizeof lb);
    CHECK(k == 10 && !memcmp(lb, "target.txt", 10), "readlink");
    CHECK(lstat("link.txt", &st) == 0 && S_ISLNK(st.st_mode), "lstat sees a link");
    CHECK(stat("link.txt", &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 1, "stat follows it");
    CHECK(read_file("link.txt", buf, sizeof buf) == 1 && buf[0] == 'T', "read through it");
    CHECK(unlink("link.txt") == 0 && stat("target.txt", &st) == 0, "unlink removes the link only");
  } else {
    printf("note: symlink not available (errno %d), skipped\n", errno);
  }
  CHECK(readlink("target.txt", buf, sizeof buf) < 0 && errno == EINVAL, "readlink of a file: EINVAL");
  char exe[1024];
  ssize_t k = readlink("/proc/self/exe", exe, sizeof exe - 1);
  CHECK(k > 4 && exe[1] == ':' && !memcmp(exe + k - 9, "files.exe", 9), "readlink /proc/self/exe");

  /* utimes / stat times */
  struct timeval tv[2] = {{1000000000, 0}, {1234567890, 500000}};
  CHECK(utimes("target.txt", tv) == 0 && stat("target.txt", &st) == 0 && st.st_mtime == 1234567890 &&
            st.st_mtim.tv_nsec == 500000000,
        "utimes sets the modification time");
  char *rp = realpath("target.txt", NULL);
  CHECK(rp && rp[1] == ':' && strstr(rp, "pxfiles-") && strstr(rp, "/target.txt"), "realpath");
  free(rp);
  CHECK(realpath("no-such", buf) == NULL && errno == ENOENT, "realpath of a missing file");

  /* path forms */
  int nf = open("/dev/null", O_RDWR);
  CHECK(nf >= 0 && write(nf, "x", 1) == 1 && read(nf, buf, 1) == 0, "/dev/null");
  int rf = open("/dev/urandom", O_RDONLY);
  static unsigned char rnd[2][1000];
  CHECK(rf >= 0 && read(rf, rnd[0], 1000) == 1000 && read(rf, rnd[1], 1000) == 1000, "/dev/urandom");
  CHECK(memcmp(rnd[0], rnd[1], 1000) != 0 && memcmp(rnd[0], rnd[0] + 500, 500) != 0, "/dev/urandom: random");
  struct stat rs;
  CHECK(stat("/dev/urandom", &rs) == 0 && S_ISCHR(rs.st_mode), "/dev/urandom: a character device");
  close(rf);
  close(nf);
  char drive = cwd[0] + ('a' - 'A');
  char cp[600];
  snprintf(cp, sizeof cp, "/%c%s/target.txt", drive, cwd + 2);
  CHECK(stat(cp, &st) == 0 && st.st_size == 1, "/c/... form of an absolute path");
  snprintf(cp, sizeof cp, "%s/target.txt", cwd);
  CHECK(stat(cp, &st) == 0, "C:/... form");
  CHECK(stat("./sub/../target.txt", &st) == 0, "relative path with ..");
  struct statvfs sv;
  CHECK(statvfs(".", &sv) == 0 && sv.f_bsize > 0 && sv.f_blocks > 0, "statvfs");
  CHECK(stat("/tmp", &st) == 0 && S_ISDIR(st.st_mode), "/tmp is a directory");

  /* clean up */
  unlink("target.txt");
  unlink("sub/one");
  unlink("sub/two");
  CHECK(rmdir("sub") == 0, "rmdir");
  CHECK(chdir("/tmp") == 0 && rmdir(dir) == 0, "remove the scratch directory");
  DONE();
}
