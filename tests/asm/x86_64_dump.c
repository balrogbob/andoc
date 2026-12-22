// Prints an ELF64 object file as text: sections with their bytes, relocations
// and symbols, without what differs from assembler to assembler (the order of
// tables, string offsets). With -r N it prints only .text, N bytes in a line
// without the zeros at the end.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char *d;
static uint64_t get(uint64_t at, int n) {
  uint64_t v = 0;
  while (n--)
    v = v << 8 | d[at + n];
  return v;
}

static uint64_t shoff, shstr;
static uint64_t sh(int i, int off, int n) { return get(shoff + 64 * i + off, n); }
static char *secname(int i) { return (char *)d + shstr + sh(i, 0, 4); }

static char lines[4096][300];
static int nlines;
static int cmp(const void *a, const void *b) { return strcmp(a, b); }
static void sorted(void) {
  qsort(lines, nlines, sizeof(*lines), cmp);
  for (int i = 0; i < nlines; i++)
    puts(lines[i]);
  nlines = 0;
}

int main(int argc, char **argv) {
  int row = argc > 3 && !strcmp(argv[1], "-r") ? atoi(argv[2]) : 0;
  FILE *f = argc > 1 ? fopen(argv[argc - 1], "rb") : NULL;
  if (!f || fseek(f, 0, SEEK_END))
    return 1;
  long size = ftell(f);
  rewind(f);
  d = malloc(size + 1);
  if (fread(d, 1, size, f) != (size_t)size)
    return 1;
  shoff = get(40, 8);
  int n = get(60, 2);
  shstr = sh(get(62, 2), 24, 8);
  int symtab = 0;
  for (int i = 1; i < n; i++)
    if (sh(i, 4, 4) == 2)
      symtab = i;
  uint64_t sym = symtab ? sh(symtab, 24, 8) : 0, str = symtab ? sh(sh(symtab, 40, 4), 24, 8) : 0;
  // In the order of their names, each with its relocations
  int order[4096], count = 0;
  for (int i = 1; i < n && count < 4095; i++) {
    if (sh(i, 4, 4) == 4)
      continue;
    int k = count++;
    for (; k && strcmp(secname(order[k - 1]), secname(i)) > 0; k--)
      order[k] = order[k - 1];
    order[k] = i;
  }
  for (int i = 1; i < n && count < 4095; i++)
    if (sh(i, 4, 4) == 4) {
      int k = count++;
      for (; order[k - 1] != (int)sh(i, 44, 4); k--)
        order[k] = order[k - 1];
      order[k] = i;
    }
  for (int o = 0; o < count; o++) {
    int i = order[o];
    uint64_t type = sh(i, 4, 4), off = sh(i, 24, 8), len = sh(i, 32, 8);
    if (row) {
      if (strcmp(secname(i), ".text"))
        continue;
      for (uint64_t a = 0; a < len; a += row) {
        int k = row;
        while (k > 1 && !d[off + a + k - 1])
          k--;
        for (int j = 0; j < k; j++)
          printf("%02x", d[off + a + j]);
        putchar('\n');
      }
      continue;
    }
    // Symbol and string tables, and .note.GNU-stack; empty default sections
    if (type == 2 || type == 3 || !strncmp(secname(i), ".note.", 6) ||
        (!len && (!strcmp(secname(i), ".text") || !strcmp(secname(i), ".data") || !strcmp(secname(i), ".bss"))))
      continue;
    if (type == 4) {
      printf("relocations of %s\n", secname(sh(i, 44, 4)));
      for (uint64_t a = off; a < off + len; a += 24) {
        uint64_t s = sym + 24 * (get(a + 8, 8) >> 32), shndx = get(s + 6, 2);
        snprintf(lines[nlines++], sizeof(*lines), "  %06llx %llu %s%+lld", (unsigned long long)get(a, 8),
                 (unsigned long long)get(a + 8, 4),
                 (get(s + 4, 1) & 15) == 3 ? secname(shndx) : (char *)d + str + get(s, 4), (long long)get(a + 16, 8));
      }
      sorted();
      continue;
    }
    printf("%s type %llu flags %llx align %llu entsize %llu size %llu\n", secname(i), (unsigned long long)type,
           (unsigned long long)sh(i, 8, 8), (unsigned long long)sh(i, 48, 8), (unsigned long long)sh(i, 56, 8),
           (unsigned long long)len);
    if (type == 17) {   // a group
      uint64_t s = sym + 24 * sh(i, 44, 4);
      printf("  %s flags %llu:", (char *)d + str + get(s, 4), (unsigned long long)get(off, 4));
      for (uint64_t a = off + 4; a < off + len; a += 4)
        if (strncmp(secname(get(a, 4)), ".rela", 5))
          printf(" %s", secname(get(a, 4)));
      putchar('\n');
    } else if (type != 8) {
      for (uint64_t a = 0; a < len; a++)
        printf("%s%02x%s", a % 32 ? "" : "  ", d[off + a], a % 32 == 31 || a + 1 == len ? "\n" : a % 4 == 3 ? " " : "");
    }
  }
  if (row)
    return 0;
  puts("symbols");
  for (uint64_t s = sym + 24; symtab && s < sym + sh(symtab, 32, 8); s += 24) {
    int info = get(s + 4, 1), shndx = get(s + 6, 2);
    if ((info & 15) == 3 || (info & 15) == 4)
      continue;
    if (!strcmp((char *)d + str + get(s, 4), "_GLOBAL_OFFSET_TABLE_"))   // gas adds it by itself
      continue;
    snprintf(lines[nlines++], sizeof(*lines), "  %s bind %d type %d vis %d %s value %llx size %llu", (char *)d + str + get(s, 4),
             info >> 4, info & 15, (int)get(s + 5, 1), !shndx ? "undefined" : shndx == 0xfff1 ? "absolute" : shndx == 0xfff2 ? "common" : secname(shndx),
             (unsigned long long)get(s + 8, 8), (unsigned long long)get(s + 16, 8));
  }
  sorted();
  return 0;
}
