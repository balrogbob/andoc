/* t_stdio.c - formatted output and input, and file I/O. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

static int fails;
#define CHECK(c, label) do { if (!(c)) { fails++; printf("FAIL %s\n", label); } else printf("ok %s\n", label); } while (0)

int main(void) {
  char buf[128];
  int n;

  printf("%d %u %ld %lld %zu %jd %hhd\n", -7, 7u, -123456789L, 9000000000LL,
         (size_t)42, (intmax_t)-5, (signed char)-3);
  printf("%x %X %o %#x %p\n", 255u, 255u, 8u, 255u, (void *)0);
  printf("[%5d] [%-5d] [%05d] [%*d] [%.*f]\n", 42, 42, 42, 6, 42, 2, 3.14159);
  printf("%s %c %% %.3s\n", "str", 'q', "truncated");
  printf("%f %e %g %E %G\n", 1.5, 12345.678, 0.0001, 1e-10, 1e20);
  printf("%a\n", 1.0);
  printf("%" PRId64 " %" PRIu64 " %" PRIx64 "\n", (int64_t)-1, (uint64_t)1 << 40, (uint64_t)0xabc);

  n = snprintf(buf, sizeof buf, "%d-%s", 12, "abc");
  CHECK(n == 6 && strcmp(buf, "12-abc") == 0, "snprintf fits");

  n = snprintf(buf, 4, "%s", "truncate-me");
  CHECK(n == 11 && strcmp(buf, "tru") == 0, "snprintf truncation returns would-be length");

  n = snprintf(NULL, 0, "%d", 123456);
  CHECK(n == 6, "snprintf size query");

  n = sprintf(buf, "%03d|%+d", 7, 5);
  CHECK(n == 6 && strcmp(buf, "007|+5") == 0, "sprintf");

  {
    int a = 0, b = 0;
    char word[16];
    double d = 0;
    n = sscanf("12 34 hello 2.5", "%d %d %15s %lf", &a, &b, word, &d);
    CHECK(n == 4 && a == 12 && b == 34 && strcmp(word, "hello") == 0 && d == 2.5, "sscanf");
  }

  {
    unsigned long long v = 0;
    int consumed = -1;
    sscanf("ff%n", "%llx%n", &v, &consumed);
    CHECK(v == 255 && consumed == 2, "sscanf %llx and %n");
  }

  /* file I/O */
  {
    const char *name = "crt_stdio_test.tmp";
    /* binary mode: text mode would write each newline as CR LF, which changes
     * the byte counts checked below */
    FILE *f = fopen(name, "wb");
    CHECK(f != NULL, "fopen for write");
    if (f) {
      fprintf(f, "line one\nline two\n");
      fwrite("bin", 1, 3, f);
      CHECK(fclose(f) == 0, "fclose");
    }

    f = fopen(name, "rb");
    CHECK(f != NULL, "fopen for read");
    if (f) {
      char line[64];
      CHECK(fgets(line, sizeof line, f) && strcmp(line, "line one\n") == 0, "fgets");
      CHECK(fseek(f, 0, SEEK_END) == 0, "fseek end");
      CHECK(ftell(f) == 9 + 9 + 3, "ftell");
      CHECK(fseek(f, 5, SEEK_SET) == 0 && fgetc(f) == 'o', "fseek set and fgetc");
      fclose(f);
    }

    f = fopen(name, "rb");
    if (f) {
      char tmp[8] = {0};
      size_t got = fread(tmp, 1, 8, f);
      CHECK(got == 8 && tmp[0] == 'l', "fread");
      fclose(f);
    }

    {
      char renamed[] = "crt_stdio_test2.tmp";
      CHECK(rename(name, renamed) == 0, "rename");
      CHECK(remove(renamed) == 0, "remove");
    }

    CHECK(fopen("crt_no_such_file.tmp", "r") == NULL && errno == ENOENT, "errno ENOENT");
  }

  {
    FILE *t = tmpfile();
    CHECK(t != NULL, "tmpfile");
    if (t) {
      fputs("tmp", t);
      rewind(t);
      char b[4] = {0};
      CHECK(fgets(b, sizeof b, t) && strcmp(b, "tmp") == 0, "tmpfile round trip");
      fclose(t);
    }
  }

  fprintf(stderr, "stderr line %d\n", 1);
  printf("failures %d\n", fails);
  return fails ? 1 : 0;
}
