/* mmap: anonymous, MAP_SHARED visible through read, MAP_PRIVATE not written
 * back, mprotect and munmap. */
#include <fcntl.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
#include "px_check.h"

int main(void) {
  long pg = sysconf(_SC_PAGESIZE);
  CHECK(pg >= 4096, "page size");

  char *a = mmap(NULL, 1 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  CHECK(a != MAP_FAILED, "anonymous mmap");
  if (a != MAP_FAILED) {
    int zero = 1;
    for (int i = 0; i < (1 << 20); i += 4096)
      if (a[i])
        zero = 0;
    CHECK(zero, "anonymous memory is zeroed");
    memset(a, 0x5a, 1 << 20);
    CHECK(a[(1 << 20) - 1] == 0x5a, "writable");
    CHECK(mprotect(a, (size_t)pg, PROT_READ) == 0, "mprotect read-only");
    CHECK(mprotect(a, (size_t)pg, PROT_READ | PROT_WRITE) == 0, "mprotect back");
    CHECK(munmap(a, 1 << 20) == 0, "munmap");
  }

  /* a file of two pages */
  int fd = open("mm.bin", O_RDWR | O_CREAT | O_TRUNC, 0644);
  CHECK(fd >= 0, "create file");
  char page[8192];
  memset(page, 'a', sizeof page);
  CHECK(write(fd, page, sizeof page) == (ssize_t)sizeof page, "fill file");

  char *s = mmap(NULL, sizeof page, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  CHECK(s != MAP_FAILED, "MAP_SHARED");
  if (s != MAP_FAILED) {
    CHECK(s[0] == 'a' && s[8191] == 'a', "mapping shows the file");
    memcpy(s + 100, "shared!", 7);
    CHECK(msync(s, sizeof page, MS_SYNC) == 0, "msync");
    char b[8];
    CHECK(pread(fd, b, 7, 100) == 7 && !memcmp(b, "shared!", 7), "MAP_SHARED write seen by read");
    CHECK(pwrite(fd, "W", 1, 200) == 1 && s[200] == 'W', "write seen through MAP_SHARED");
    CHECK(munmap(s, sizeof page) == 0, "munmap shared");
  }

  char *p = mmap(NULL, sizeof page, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
  CHECK(p != MAP_FAILED, "MAP_PRIVATE");
  if (p != MAP_FAILED) {
    CHECK(!memcmp(p + 100, "shared!", 7), "private mapping shows the file");
    memcpy(p + 300, "private", 7);
    char b[8];
    CHECK(pread(fd, b, 7, 300) == 7 && !memcmp(b, "aaaaaaa", 7), "MAP_PRIVATE not written back");
    munmap(p, sizeof page);
  }

  /* read-only mapping at a page-aligned offset */
  char *r = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 4096);
  CHECK(r != MAP_FAILED && r[0] == 'a', "mapping at offset 4096");
  if (r != MAP_FAILED)
    munmap(r, 4096);
  CHECK(mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 100) == MAP_FAILED && errno == EINVAL,
        "unaligned offset: EINVAL");
  CHECK(mmap(NULL, 4096, PROT_READ, MAP_SHARED, 999, 0) == MAP_FAILED && errno == EBADF,
        "bad fd: EBADF");
  close(fd);

  /* the mapping outlives the fd */
  fd = open("mm.bin", O_RDONLY);
  char *q = mmap(NULL, 8192, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  CHECK(q != MAP_FAILED && q[200] == 'W', "mapping after close");
  if (q != MAP_FAILED)
    munmap(q, 8192);
  CHECK(unlink("mm.bin") == 0, "unlink after unmapping");
  DONE();
}
