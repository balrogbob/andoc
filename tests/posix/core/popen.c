/* popen in "r" and "w" modes and pclose exit statuses. */
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#include "px_check.h"

int main(void) {
  char line[256];
  FILE *p = popen("pxchild.exe both 4", "r");
  CHECK(p != NULL, "popen r");
  if (p) {
    CHECK(fgets(line, sizeof line, p) && !strcmp(line, "out-line\n"), "read the child's stdout");
    CHECK(!fgets(line, sizeof line, p), "then EOF (stderr is not captured)");
    int st = pclose(p);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 4, "pclose returns exit status 4");
  }

  p = popen("pxchild.exe upperto popen_out.txt", "w");
  CHECK(p != NULL, "popen w");
  if (p) {
    CHECK(fputs("quiet words\n", p) >= 0, "write to the child");
    int st = pclose(p);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "pclose of the writer");
    FILE *f = fopen("popen_out.txt", "r");
    CHECK(f && fgets(line, sizeof line, f) && !strcmp(line, "QUIET WORDS\n"), "the child saw stdin");
    if (f)
      fclose(f);
    unlink("popen_out.txt");
  }

  /* many lines through a pipe larger than one buffer */
  p = popen("pxchild.exe upperto popen_big.txt", "w");
  if (p) {
    for (int i = 0; i < 5000; i++)
      fprintf(p, "line %d\n", i);
    CHECK(pclose(p) == 0, "large write");
    FILE *f = fopen("popen_big.txt", "r");
    int n = 0;
    while (f && fgets(line, sizeof line, f))
      n++;
    CHECK(n == 5000, "all lines arrived");
    if (f)
      fclose(f);
    unlink("popen_big.txt");
  }

  /* the popen'd fd does not leak into a second child */
  FILE *a = popen("pxchild.exe sleep 10", "r");
  FILE *b = popen("pxchild.exe fds", "r");
  CHECK(a && b, "two popens");
  if (b) {
    CHECK(!fgets(line, sizeof line, b), "the second child has no extra fds");
    pclose(b);
  }
  if (a)
    pclose(a);
  CHECK(popen("pxchild.exe exit 0", "x") == NULL && errno == EINVAL, "bad mode: EINVAL");
  DONE();
}
