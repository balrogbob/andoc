/* posix-test: compare-host */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
int main(void) {
  char path[] = "/tmp/pxlibcXXXXXX"; 
  FILE *f = tmpfile(); if (!f) { printf("tmpfile fail\n"); return 1; }
  fputs("line one\nline two\n", f); fprintf(f, "%05d|%s\n", 42, "x"); fputc('Z', f); putc('\n', f);
  printf("tell %ld\n", ftell(f)); rewind(f);
  char b[64]; while (fgets(b, sizeof b, f)) printf("[%s]", b); printf("\n"); printf("eof %d err %d\n", feof(f) != 0, ferror(f) != 0);
  clearerr(f); fseek(f, 5, SEEK_SET); { int a = fgetc(f); int b2 = fgetc(f); printf("%c%c\n", a, b2); } ungetc('Q', f); printf("%c\n", getc(f));
  fseek(f, -3, SEEK_END); printf("%ld\n", ftell(f)); fseek(f, 0, SEEK_END); printf("%ld\n", ftell(f));
  { fpos_t pos; fseek(f, 3, SEEK_SET); fgetpos(f, &pos); fgetc(f); fsetpos(f, &pos); printf("%c\n", fgetc(f)); }
  { char blk[8]; fseek(f, 0, SEEK_SET); size_t r = fread(blk, 3, 2, f); printf("fread %zu %.6s\n", r, blk); r = fwrite("ABC", 1, 3, f); printf("fwrite %zu\n", r); }
  { fseek(f, 0, SEEK_SET); char *line = NULL; size_t cap = 0; ssize_t n; while ((n = getline(&line, &cap, f)) >= 0) printf("%zd:%s", n, line); free(line); }
  fclose(f);
  /* memstream */
  { char *buf; size_t sz; FILE *m = open_memstream(&buf, &sz); fprintf(m, "hello %d", 5); fflush(m); printf("%zu %s\n", sz, buf); fputs(" more", m); fclose(m); printf("%zu %s\n", sz, buf); free(buf); }
  { char data[] = "alpha beta"; FILE *m = fmemopen(data, sizeof data - 1, "r"); char w[16]; fscanf(m, "%15s", w); printf("%s %ld\n", w, ftell(m)); fclose(m); }
  { char wb[16]; memset(wb, 'x', 16); FILE *m = fmemopen(wb, 16, "w"); fputs("hi", m); fclose(m); printf("%d %d %d\n", wb[0], wb[1], wb[2]); }
  /* snprintf behaviours */
  { char s[8]; int r = snprintf(s, sizeof s, "%s", "0123456789"); printf("%d [%s]\n", r, s); r = snprintf(NULL, 0, "%d", 12345); printf("%d\n", r); r = snprintf(s, 0, "abc"); printf("%d\n", r); }
  { char *s; int r = asprintf(&s, "%s-%d", "as", 7); printf("%d %s\n", r, s); free(s); }
  { char s[32]; sprintf(s, "%s", ""); printf("[%s]\n", s); }
  /* files by name */
  { int fd = mkstemp(path); printf("mkstemp %d\n", fd >= 0); close(fd); FILE *w = fopen(path, "w"); fputs("data\n", w); fclose(w);
    FILE *a = fopen(path, "a"); fputs("more\n", a); fclose(a); FILE *r = fopen(path, "r"); char t[32]; fgets(t, 32, r); fgets(t, 32, r); printf("%s", t); fclose(r);
    FILE *rp = fopen(path, "r+"); fseek(rp, 2, SEEK_SET); fputc('X', rp); fflush(rp); rewind(rp); fgets(t, 32, rp); printf("%s", t); fclose(rp);
    FILE *ne = fopen("/nonexistent/dir/file", "r"); printf("%d %d\n", ne == NULL, errno == ENOENT);
    FILE *fo = fopen(path, "r"); FILE *fr = freopen(path, "r", fo); fgets(t, 32, fr); printf("%s", t); printf("%d\n", fileno(fr) >= 0); fclose(fr);
    printf("%d\n", remove(path)); printf("%d\n", access(path, F_OK)); }
  /* setvbuf and misc */
  { FILE *t = tmpfile(); static char vb[256]; printf("%d\n", setvbuf(t, vb, _IOFBF, sizeof vb)); fputs("buffered", t); fclose(t); }
  { int c = EOF; printf("%d\n", c); printf("%d\n", puts("puts")); printf("%d\n", fputs("fputs\n", stdout)); putchar('c'); putchar('\n'); }
  { FILE *t = tmpfile(); fputs("abc", t); rewind(t); int c1 = getc(t); ungetc(c1, t); ungetc('Z', t); char o[8] = {0}; fread(o, 1, 4, t); printf("%s\n", o); fclose(t); }
  { FILE *t = tmpfile(); fputs("x", t); rewind(t); fgetc(t); { int g = fgetc(t); printf("%d %d\n", g, feof(t) != 0); } fclose(t); }
  { FILE *t = fopen("/", "w"); printf("%d\n", t == NULL); }
  perror(NULL);
  printf("OK\n");
  return 0;
}
