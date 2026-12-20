/* posix-test: compare-host */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdlib.h>
#include <errno.h>
#include <libgen.h>
static int sgn(int x) { return (x > 0) - (x < 0); }
int main(void) {
  char b[64];
  printf("%d %d %d\n", sgn(strcmp("abc", "abd")), sgn(strcmp("b", "a")), sgn(strcmp("", "")));
  printf("%d %d\n", sgn(strncmp("abcx", "abcy", 3)), sgn(strncmp("a", "b", 0)));
  printf("%d %d\n", sgn(strcasecmp("HeLLo", "hello")), sgn(strncasecmp("abcD", "ABCe", 4)));
  printf("%d\n", sgn(strcmp("\xff", "a")));
  printf("%d\n", sgn(memcmp("ab\0c", "ab\0d", 4)));
  memset(b, 'x', 10); b[10] = 0; printf("%s\n", b);
  strcpy(b, "hello"); strcat(b, " world"); printf("%s %zu\n", b, strlen(b));
  strncpy(b, "ab", 5); printf("%d %d %d\n", b[0], b[2], b[4]);
  printf("%zu\n", strnlen("abcdef", 3));
  printf("%s|%s|%s\n", strchr("hello", 'l'), strrchr("hello", 'l'), strchr("hello", 0));
  printf("%d\n", strchr("hello", 'z') == NULL);
  printf("%s %s\n", strstr("haystack needle hay", "needle"), strstr("abc", "") );
  printf("%d\n", strstr("abc", "abcd") == NULL);
  printf("%s\n", strcasestr("Hello World", "WORLD"));
  printf("%zu %zu\n", strspn("aabbcc", "ab"), strcspn("hello world", " o"));
  printf("%s\n", strpbrk("hello", "lo"));
  { char s[] = "a,b,,c;d"; char *sv, *t; for (t = strtok_r(s, ",;", &sv); t; t = strtok_r(0, ",;", &sv)) printf("[%s]", t); printf("\n"); }
  { char s[] = ",,x,,y,"; char *p = s, *t; while ((t = strsep(&p, ","))) printf("[%s]", t); printf("\n"); }
  { char s[] = "abcdef"; memmove(s + 2, s, 4); printf("%s\n", s); }
  { char s[] = "abcdef"; memmove(s, s + 2, 4); printf("%s\n", s); }
  { char s[100]; for (int i = 0; i < 100; i++) s[i] = i; for (int n = 0; n < 40; n++) { char d[100]; memset(d, 0, 100); memcpy(d + 3, s + 1, n); unsigned h = 0; for (int i = 0; i < 100; i++) h = h * 31 + (unsigned char)d[i]; printf("%u ", h); } printf("\n"); }
  printf("%s\n", (char *)memchr("abcdef", 'd', 6));
  printf("%d\n", memchr("abc", 'z', 3) == NULL);
  printf("%s\n", (char *)memrchr("abcabc", 'b', 6));
  { char *d = strdup("dup"); printf("%s\n", d); free(d); d = strndup("duplicate", 3); printf("%s\n", d); free(d); }
  printf("%zu\n", strlcpy(b, "hello", 3) == 5 ? 5u : 0u);
  printf("%s\n", strerror(ENOENT)); printf("%s\n", strerror(EINVAL)); printf("%s\n", strerror(0)); printf("%s\n", strerror(9999));
  printf("%s\n", strerror(ERANGE)); printf("%s\n", strerror(EACCES)); printf("%s\n", strerror(EEXIST));
  printf("%d %d %d\n", ffs(0), ffs(8), ffs(-1));
  printf("%d %d %d %d\n", !!isalpha('a'), !!isdigit('5'), !!isspace('\t'), !!ispunct('!'));
  printf("%d %d %d %d\n", !!isupper('A'), !!islower('A'), !!isxdigit('f'), !!isprint(' '));
  printf("%d %d\n", toupper('q'), tolower('Q'));
  printf("%d %d\n", isalnum(200) != 0, iscntrl(127) != 0);
  printf("%d %d %d\n", strverscmp("a1", "a2") < 0, strverscmp("a10", "a9") > 0, strverscmp("a01", "a1") != 0);
  printf("%d\n", strverscmp("1.0", "1.0") == 0);
  { char p[] = "/usr/lib/x.c"; printf("%s %s\n", dirname(p), "ok"); char q[] = "/usr/lib/x.c"; printf("%s\n", basename(q)); }
  { char *tests[] = {"/", "//", "a", "a/", "/a", "a/b/", "", "a//b", NULL};
    for (int i = 0; tests[i]; i++) { char x[32], y[32]; strcpy(x, tests[i]); strcpy(y, tests[i]); printf("[%s] [%s]\n", dirname(x), basename(y)); } }
  { char x[16]; memset(x, 'a', 15); x[15] = 0; printf("%zu\n", strlen(x)); printf("%zu\n", strlen(x + 7)); }
  { char *s = strsignal(2); printf("%s\n", s); }
  printf("OK\n");
  return 0;
}
