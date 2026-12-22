// arm64_test.c - checks of the A64 encoder without another assembler.
//   arm64_test insns FILE    lines "<8 hex digits> <instruction>"
//   arm64_test errors FILE   lines "<instruction> | <part of the message>"
//   arm64_test dump OBJECT   sections and relocations as text
#include "asm.h"
#include <sys/wait.h>

static int nbad;

static Asm *start(ObjFile **obj) {
  *obj = obj_new(EM_AARCH64, "test");
  return asm_new(*obj);
}

static char *next_line(char **p) {
  char *s = *p, *e = strchr(s, '\n');
  if (!*s)
    return NULL;
  if (e)
    *e++ = '\0';
  *p = e ? e : s + strlen(s);
  return s;
}

static void insns(char *text) {
  StringArray lines = {0};
  ByteBuf src = {0};
  for (char *l; (l = next_line(&text));)
    strarray_push(&lines, l);
  for (int i = 0; i < lines.len; i++) {
    buf_write(&src, lines.data[i] + 9, strlen(lines.data[i] + 9));
    buf_u8(&src, '\n');
  }
  buf_u8(&src, 0);
  ObjFile *obj;
  Asm *as = start(&obj);
  asm_text(as, (char *)src.data, (AsmWhere){"instructions", 1, NULL});
  asm_finish(as);
  ByteBuf *b = &obj_section(obj, ".text", SEC_PROGBITS, 0, 4)->data;
  if (b->len != 4 * (size_t)lines.len) {
    printf("%zu bytes for %d instructions\n", b->len, lines.len);
    nbad++;
  }
  for (int i = 0; i < lines.len && 4 * (size_t)i < b->len; i++) {
    uint32_t want = strtoul(lines.data[i], NULL, 16), got = buf_read_u32(b, 4 * i);
    if (want != got) {
      printf("%s: %08x, expected %08x\n", lines.data[i] + 9, got, want);
      nbad++;
    }
  }
  printf("%d instructions\n", lines.len);
}

static void errors(char *text) {
  int n = 0;
  for (char *l; (l = next_line(&text)); n++) {
    char *bar = strstr(l, " | ");
    *bar = '\0';
    int fd[2], status;
    fflush(stdout);
    if (pipe(fd))
      exit(2);
    pid_t pid = fork();
    if (!pid) {
      dup2(fd[1], 2);
      ObjFile *obj;
      Asm *as = start(&obj);
      asm_text(as, format("%s\n", l), (AsmWhere){"x", 1, NULL});
      asm_finish(as);
      _exit(0);
    }
    close(fd[1]);
    ByteBuf out = {0};
    char buf[512];
    for (ssize_t k; (k = read(fd[0], buf, sizeof buf)) > 0;)
      buf_write(&out, buf, k);
    buf_u8(&out, 0);
    close(fd[0]);
    waitpid(pid, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 1 || !strstr((char *)out.data, bar + 3)) {
      printf("%s: expected the error '%s', got: %s\n", l, bar + 3, status ? (char *)out.data : "no error");
      nbad++;
    }
  }
  printf("%d errors\n", n);
}

static int by_name(const void *a, const void *b) {
  return strcmp((*(ObjSection **)a)->name, (*(ObjSection **)b)->name);
}

static int by_offset(const void *a, const void *b) {
  const ObjReloc *x = a, *y = b;
  return x->offset != y->offset ? (x->offset > y->offset) - (x->offset < y->offset) : x->type - y->type;
}

static void dump(char *path) {
  size_t len;
  char *data = read_file_contents(path, &len);
  ObjFile *o = elf_read_object(path, (uint8_t *)data, len);
  qsort(o->secs, o->nsecs, sizeof *o->secs, by_name);
  for (int i = 0; i < o->nsecs; i++) {
    ObjSection *s = o->secs[i];
    if (!obj_sec_size(s) || !(s->flags & SECF_ALLOC))
      continue;
    printf("%s align %d", s->name, (int)s->align);
    for (size_t k = 0; k < s->data.len; k++)
      printf("%s%02x", k % 32 ? k % 4 ? "" : " " : "\n  ", s->data.data[k]);
    printf("\n");
    qsort(s->relocs, s->nrelocs, sizeof *s->relocs, by_offset);
    for (int k = 0; k < s->nrelocs; k++) {
      ObjReloc *r = &s->relocs[k];
      bool local = r->sym && r->sym->sec && r->sym->bind == SB_LOCAL;
      printf("  %llx type %d %s%+lld\n", (unsigned long long)r->offset, r->type,
             !r->sym ? "" : local ? r->sym->sec->name : r->sym->name,
             (long long)(r->addend + (local ? r->sym->value : 0)));
    }
  }
}

int main(int argc, char **argv) {
  size_t len;
  target_parse("aarch64-linux-gnu", &target);
  if (argc != 3)
    return 2;
  if (!strcmp(argv[1], "dump")) {
    dump(argv[2]);
    return 0;
  }
  char *text = read_file_contents(argv[2], &len);
  if (!text)
    return 2;
  (!strcmp(argv[1], "insns") ? insns : errors)(text);
  return nbad != 0;
}
