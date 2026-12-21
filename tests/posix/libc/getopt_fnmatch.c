/* posix-test: compare-host */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <getopt.h>
#include <fnmatch.h>
#include <unistd.h>
static void run(const char *sopts, struct option *lo, int only, int argc, char **argv_in) {
  char *argv[16]; for (int i = 0; i < argc; i++) argv[i] = argv_in[i]; argv[argc] = 0;
  optind = 0; opterr = 1; int c, idx = -1;
  while ((c = lo ? (only ? getopt_long_only(argc, argv, sopts, lo, &idx) : getopt_long(argc, argv, sopts, lo, &idx)) : getopt(argc, argv, sopts)) != -1)
    printf("c=%d(%c) arg=%s idx=%d optind=%d\n", c, c > 32 && c < 127 ? c : 63, optarg ? optarg : "-", idx, optind);
  printf("end optind=%d:", optind); for (int i = optind; i < argc; i++) printf(" %s", argv[i]); printf("\n");
}
int main(void) {
  setvbuf(stderr, 0, _IOFBF, 0);
  { char *a[] = {"p", "-a", "-b", "val", "-cX", "rest", "--", "-z"}; run("ab:c:", 0, 0, 8, a); }
  { char *a[] = {"p", "x", "-a", "y", "-b1", "z"}; run("ab:", 0, 0, 6, a); }
  { char *a[] = {"p", "x", "-a", "y"}; run("+a", 0, 0, 4, a); }
  { char *a[] = {"p", "-q", "-b"}; run(":ab:", 0, 0, 3, a); }
  { char *a[] = {"p", "-abc"}; run("abc", 0, 0, 2, a); }
  static int flag; struct option lo[] = {{"verbose", no_argument, &flag, 7}, {"file", required_argument, 0, 'f'}, {"opt", optional_argument, 0, 'o'}, {"all", no_argument, 0, 'a'}, {"alpha", no_argument, 0, 'A'}, {0, 0, 0, 0}};
  { char *a[] = {"p", "--verbose", "--file=x", "--file", "y", "--opt", "--opt=z", "-a", "arg", "--al"}; run("af:", lo, 0, 10, a); printf("flag=%d\n", flag); }
  { char *a[] = {"p", "--all", "--alp", "--fil=3", "--nope", "--file"}; run("a", lo, 0, 6, a); }
  { char *a[] = {"p", "-verbose", "-file", "q", "-a"}; run("a", lo, 1, 5, a); }
  struct { const char *p, *s; int f; } t[] = {
    {"*.c", "foo.c", 0}, {"*.c", "foo.h", 0}, {"*", ".hidden", 0}, {"*", ".hidden", FNM_PERIOD}, {"?", "a", 0}, {"?", "/", FNM_PATHNAME},
    {"*", "a/b", FNM_PATHNAME}, {"*", "a/b", 0}, {"a/*", "a/b", FNM_PATHNAME}, {"[abc]x", "bx", 0}, {"[!abc]x", "dx", 0}, {"[^abc]x", "ax", 0},
    {"[a-c]", "b", 0}, {"[a-c]", "d", 0}, {"[[:digit:]]*", "9z", 0}, {"[[:alpha:]]", "1", 0}, {"\\*", "*", 0}, {"\\*", "*", FNM_NOESCAPE}, {"a\\", "a\\", 0},
    {"ABC", "abc", FNM_CASEFOLD}, {"*/b", "a/b", FNM_PATHNAME}, {"dir", "dir/file", FNM_LEADING_DIR}, {"*.c", "x/y.c", FNM_PATHNAME}, {"a*b*c", "aXXbYYc", 0},
    {"a*b*c", "aXXbYY", 0}, {"[]]", "]", 0}, {"[a", "a", 0}, {"", "", 0}, {"*", "", 0}, {"?*", "", 0}, {"/*", "/.x", FNM_PATHNAME | FNM_PERIOD}, {"a/.b", "a/.b", FNM_PATHNAME | FNM_PERIOD},
    {"*", "a/.b", FNM_PERIOD}, {"a/*", "a/.b", FNM_PATHNAME | FNM_PERIOD}, {"\xc3\xa9?", "\xc3\xa9x", 0}, {"[[:upper:]]", "a", FNM_CASEFOLD},
  };
  for (unsigned i = 0; i < sizeof t / sizeof *t; i++) printf("%u:%d ", i, fnmatch(t[i].p, t[i].s, t[i].f)); printf("\n");
  printf("OK\n");
  return 0;
}
