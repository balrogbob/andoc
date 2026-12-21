/* posix-test: compare-host */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
int main(void) {
  setenv("TZ", "UTC", 1); tzset();
  struct { const char *s, *f; } t[] = {
    {"2024-03-15 13:45:09", "%Y-%m-%d %H:%M:%S"}, {"15/Mar/2024:01:02:03", "%d/%b/%Y:%H:%M:%S"},
    {"Friday, March 15, 2024", "%A, %B %d, %Y"}, {"03/15/24", "%D"}, {"13:45", "%R"}, {"01:45:10 PM", "%r"},
    {"2024-075", "%Y-%j"}, {"  7", "%e"}, {"12 AM", "%I %p"}, {"12 PM", "%I %p"}, {"Mon Jan  1 00:00:00 2024", "%c"},
    {"1700000000", "%s"}, {"2024-03-15T10:00:00Z", "%FT%TZ"}, {"99", "%y"}, {"68", "%y"}, {"69", "%y"},
    {"abc", "%Y"}, {"2024-13-01", "%Y-%m-%d"}, {"10%", "%H%%"}, {"tuesday", "%a"}, {"SEPTEMBER", "%b"},
    {"2024-03-15 +0530", "%Y-%m-%d %z"}, {"2024-03-15 extra", "%Y-%m-%d"}, {"1 2", "%d %n%m"},
  };
  for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
    struct tm tm; memset(&tm, 0, sizeof tm); char *e = strptime(t[i].s, t[i].f, &tm);
    printf("%u: %s", i, e ? "ok" : "NULL");
    if (e) printf(" rest=[%s] %d-%d-%d %d:%d:%d wd=%d yd=%d", e, tm.tm_year, tm.tm_mon, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, tm.tm_wday, tm.tm_yday);
    printf("\n");
  }
  printf("OK\n");
  return 0;
}
