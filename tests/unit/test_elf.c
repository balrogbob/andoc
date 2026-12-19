// test_elf.c - unit tests for elf_write.c, elf_read.c (ELF objects, ar
// archives and shared-library symbols).
//
// Build (from the repository root):
//   cc -std=c11 -Wall -Wno-switch -Isrc -o $T/test_elf tests/unit/test_elf.c
//      src/elf_write.c src/elf_read.c src/util.c src/obj.c src/target.c
//      tests/unit/elf_stubs.c
// Run:
//   $T/test_elf x86_64      (or: $T/test_elf aarch64)
// The aarch64 run uses aarch64-linux-gnu-gcc/-ar/-nm, clang and qemu-aarch64.
// Temporary files go under $TMPDIR (default /tmp). Exit status 0 = all pass.
#include "andoc.h"
#include <fcntl.h>
#include <sys/wait.h>

typedef struct {
  char *name;
  int machine;
  char *cc;      // C compiler (cross for aarch64)
  char *ar;
  char *nm;
  char *cxx;     // C++ compiler for the COMDAT test (clang, which can target both)
  char *run;     // prefix for running a built program ("" = native)
  char *triple;  // clang --target for the C++ test
} ArchCfg;

static ArchCfg cfgs[] = {
  {"x86_64", EM_X86_64, "cc", "ar", "nm", "clang++", "", "x86_64-linux-gnu"},
  {"aarch64", EM_AARCH64, "aarch64-linux-gnu-gcc", "aarch64-linux-gnu-ar",
   "aarch64-linux-gnu-nm", "clang++", "qemu-aarch64 -L /usr/aarch64-linux-gnu ",
   "aarch64-linux-gnu"},
};

static ArchCfg *cfg;
static char *workdir;      // scratch directory, unique per run
static char *fixtures = "tests/unit/elf_fixtures";
static int npass, nfail;

static void check(bool ok, char *what) {
  if (ok) {
    npass++;
    printf("  ok    %s\n", what);
  } else {
    nfail++;
    printf("  FAIL  %s\n", what);
  }
}

static char *wpath(char *name) {
  return format("%s/%s", workdir, name);
}

// Runs a shell command with its output going to a log file. Returns true on
// exit status 0. On failure the log is shown.
static bool run(char *cmd) {
  char *log = wpath("last.log");
  char *full = format("(%s) > '%s' 2>&1", cmd, log);
  int st = system(full);
  if (st != -1 && WIFEXITED(st) && WEXITSTATUS(st) == 0)
    return true;
  printf("        command failed: %s\n", cmd);
  size_t len = 0;
  char *text = read_file_contents(log, &len);
  if (text && len)
    printf("%.*s\n", (int)(len > 1500 ? 1500 : len), text);
  return false;
}

// Runs a shell command and returns its standard output (NULL on failure).
static char *capture(char *cmd) {
  char *out = wpath("capture.out");
  char *full = format("(%s) > '%s' 2>/dev/null", cmd, out);
  int st = system(full);
  if (st == -1 || !WIFEXITED(st) || WEXITSTATUS(st) != 0)
    return NULL;
  size_t len = 0;
  char *text = read_file_contents(out, &len);
  return text ? text : "";
}

static uint8_t *read_or_die(char *path, size_t *len) {
  char *text = read_file_contents(path, len);
  if (!text)
    error("cannot read '%s'", path);
  return (uint8_t *)text;
}

static ObjSymbol *find_sym(ObjFile *o, char *name) {
  for (int i = 0; i < o->nsyms; i++)
    if (o->syms[i]->name && !strcmp(o->syms[i]->name, name))
      return o->syms[i];
  return NULL;
}

static bool readelf_ok(char *path) {
  return run(format("readelf -a '%s'", path));
}

// Makes the hand-built object: .text with answer() (magic + 42), a weak
// function, a hidden function, .data with a pointer to answer (a data
// relocation), .bss, .rodata with a string, a common symbol, an absolute
// symbol and a local symbol. `shared` selects the GOT-based code for a .so.
static ObjFile *build_hand(bool shared) {
  bool x86 = cfg->machine == EM_X86_64;
  ObjFile *o = obj_new(cfg->machine, "hand.o");
  ObjSection *text = obj_section(o, ".text", SEC_PROGBITS, SECF_ALLOC | SECF_EXEC, 16);
  ObjSection *data = obj_section(o, ".data", SEC_PROGBITS, SECF_ALLOC | SECF_WRITE, 8);
  ObjSection *bss = obj_section(o, ".bss", SEC_NOBITS, SECF_ALLOC | SECF_WRITE, 4);
  ObjSection *rodata =
      obj_section(o, ".rodata", SEC_PROGBITS, SECF_ALLOC | SECF_MERGE | SECF_STRINGS, 1);
  rodata->entsize = 1;

  ObjSymbol *magic = obj_symbol(o, "magic");
  ObjSymbol *answer = obj_symbol(o, "answer");
  ObjSymbol *fnptr = obj_symbol(o, "fnptr");
  ObjSymbol *bssvar = obj_symbol(o, "bssvar");
  ObjSymbol *msg = obj_symbol(o, "msg");
  ObjSymbol *dval = obj_symbol(o, "dval");
  ObjSymbol *cvar = obj_symbol(o, "cvar");
  ObjSymbol *absym = obj_symbol(o, "abs_sym");
  ObjSymbol *weak = obj_symbol(o, "weak_fn");
  ObjSymbol *hidden = obj_symbol(o, "hidden_fn");
  magic->type = ST_OBJECT;

  // answer(): return magic + 42;
  uint64_t a0 = text->data.len;
  if (x86 && !shared) {
    static const uint8_t mov_magic[] = {0x8b, 0x05, 0, 0, 0, 0};  // mov magic(%rip),%eax
    buf_write(&text->data, mov_magic, sizeof mov_magic);
    obj_reloc(text, a0 + 2, R_X86_64_PC32, magic, -4);
  } else if (x86) {
    static const uint8_t mov_got[] = {0x48, 0x8b, 0x05, 0, 0, 0, 0};  // mov magic@GOTPCREL(%rip),%rax
    buf_write(&text->data, mov_got, sizeof mov_got);
    obj_reloc(text, a0 + 3, R_X86_64_REX_GOTPCRELX, magic, -4);
    static const uint8_t load[] = {0x8b, 0x00};  // mov (%rax),%eax
    buf_write(&text->data, load, sizeof load);
  } else if (!shared) {
    buf_u32(&text->data, 0x90000000);  // adrp x0, magic
    obj_reloc(text, a0, R_AARCH64_ADR_PREL_PG_HI21, magic, 0);
    buf_u32(&text->data, 0xB9400000);  // ldr w0, [x0]
    obj_reloc(text, a0 + 4, R_AARCH64_LDST32_ABS_LO12_NC, magic, 0);
  } else {
    buf_u32(&text->data, 0x90000000);  // adrp x0, :got:magic
    obj_reloc(text, a0, R_AARCH64_ADR_GOT_PAGE, magic, 0);
    buf_u32(&text->data, 0xF9400000);  // ldr x0, [x0, :got_lo12:magic]
    obj_reloc(text, a0 + 4, R_AARCH64_LD64_GOT_LO12_NC, magic, 0);
    buf_u32(&text->data, 0xB9400000);  // ldr w0, [x0]
  }
  if (x86) {
    static const uint8_t tail[] = {0x83, 0xc0, 0x2a, 0xc3};  // add $42,%eax; ret
    buf_write(&text->data, tail, sizeof tail);
  } else {
    buf_u32(&text->data, 0x1100A800);  // add w0, w0, #42
    buf_u32(&text->data, 0xD65F03C0);  // ret
  }
  obj_define(answer, text, a0, text->data.len - a0, ST_FUNC);

  // weak_fn(): return 0;   hidden_fn(): return 0;
  buf_align(&text->data, 8);
  uint64_t w0 = text->data.len;
  if (x86) {
    static const uint8_t zero_ret[] = {0x31, 0xc0, 0xc3};
    buf_write(&text->data, zero_ret, sizeof zero_ret);
  } else {
    buf_u32(&text->data, 0x52800000);  // mov w0, #0
    buf_u32(&text->data, 0xD65F03C0);  // ret
  }
  obj_define(weak, text, w0, text->data.len - w0, ST_FUNC);
  weak->bind = SB_WEAK;

  buf_align(&text->data, 16);
  uint64_t h0 = text->data.len;
  if (x86) {
    static const uint8_t zero_ret[] = {0x31, 0xc0, 0xc3};
    buf_write(&text->data, zero_ret, sizeof zero_ret);
  } else {
    buf_u32(&text->data, 0x52800000);
    buf_u32(&text->data, 0xD65F03C0);
  }
  obj_define(hidden, text, h0, text->data.len - h0, ST_FUNC);
  hidden->vis = SV_HIDDEN;

  // .data: fnptr (pointer to answer), dval = 7, local_val = 9.
  obj_define(fnptr, data, 0, 8, ST_OBJECT);
  buf_zero(&data->data, 8);
  obj_reloc(data, 0, x86 ? R_X86_64_64 : R_AARCH64_ABS64, answer, 0);
  obj_define(dval, data, 8, 4, ST_OBJECT);
  buf_u32(&data->data, 7);
  ObjSymbol *lv = obj_local_symbol(o, "local_val", data, 12);
  lv->size = 4;
  lv->type = ST_OBJECT;
  buf_u32(&data->data, 9);

  // .bss: bssvar, 4 bytes.
  obj_define(bssvar, bss, 0, 4, ST_OBJECT);
  obj_sec_reserve_bss(bss, 4, 4);

  // .rodata: msg = "hello".
  obj_define(msg, rodata, 0, 6, ST_OBJECT);
  buf_write(&rodata->data, "hello", 6);

  // Common and absolute symbols.
  cvar->is_common = true;
  cvar->value = 4;  // alignment
  cvar->size = 4;
  cvar->type = ST_OBJECT;
  absym->is_abs = true;
  absym->value = 0x1234;
  return o;
}

static void test_hand_built(void) {
  printf("hand-built object (%s)\n", cfg->name);
  for (int variant = 0; variant < 2; variant++) {
    bool shared = variant == 1;
    ObjFile *o = build_hand(shared);
    char *obj = wpath(shared ? "hand_shared.o" : "hand_exe.o");
    elf_write_object(o, obj);
    check(readelf_ok(obj), format("readelf -a accepts %s", obj + strlen(workdir) + 1));
    char *syms = capture(format("%s '%s'", cfg->nm, obj));
    check(syms && strstr(syms, " T answer"), format("nm lists answer in %s", obj + strlen(workdir) + 1));
    if (shared) {
      check(run(format("%s -shared -o '%s' '%s'", cfg->cc, wpath("libhand.so"), obj)),
            "link hand_shared.o into libhand.so");
      check(run(format("%s -o '%s' '%s/hand_main.c' -L'%s' -lhand -Wl,-rpath,'%s'",
                       cfg->cc, wpath("prog_hand_so"), fixtures, workdir, workdir)),
            "link hand_main.c against libhand.so");
      char *out = capture(format("%s'%s'", cfg->run, wpath("prog_hand_so")));
      check(out && !strcmp(out, "142 142 5 hello 7 0\n"), "run: shared variant prints expected values");
    } else {
      check(run(format("%s -o '%s' '%s/hand_main.c' '%s'", cfg->cc, wpath("prog_hand_exe"),
                       fixtures, obj)),
            "link hand_main.c with hand_exe.o");
      char *out = capture(format("%s'%s'", cfg->run, wpath("prog_hand_exe")));
      check(out && !strcmp(out, "142 142 5 hello 7 0\n"), "run: exe variant prints expected values");
    }
  }

  // Read the object back and look at what the reader produced.
  size_t len;
  uint8_t *data = read_or_die(wpath("hand_exe.o"), &len);
  ObjFile *r = elf_read_object("hand_exe.o", data, len);
  check(r != NULL, "elf_read_object accepts the object we wrote");
  if (r) {
    ObjSymbol *a = find_sym(r, "answer");
    check(a && a->sec && a->type == ST_FUNC && a->bind == SB_GLOBAL,
          "read back: answer is a global function in a section");
    ObjSymbol *w = find_sym(r, "weak_fn");
    check(w && w->bind == SB_WEAK, "read back: weak_fn is weak");
    ObjSymbol *h = find_sym(r, "hidden_fn");
    check(h && h->vis == SV_HIDDEN, "read back: hidden_fn has hidden visibility");
    ObjSymbol *c = find_sym(r, "cvar");
    check(c && c->is_common && c->value == 4, "read back: cvar is common with alignment 4");
    ObjSymbol *ab = find_sym(r, "abs_sym");
    check(ab && ab->is_abs && ab->value == 0x1234, "read back: abs_sym is absolute");
    int nrel = 0;
    for (int i = 0; i < r->nsecs; i++)
      nrel += r->secs[i]->nrelocs;
    check(nrel >= 2, "read back: relocations are attached to their sections");
  }
}

// The C fixtures that round-trip through elf_read_object / elf_write_object.
static char *rt_expected =
    "hello from rt_a\n"
    "3 3 0\n"
    "12 5\n"
    "8 1 70\n"
    "1 30\n"
    "0\n";

static void test_roundtrip(void) {
  printf("round trip of gcc/clang objects (%s)\n", cfg->name);
  char *a_obj = wpath("rt_a_gcc.o"), *b_obj = wpath("rt_b_gcc.o");
  check(run(format("%s -c -O2 -ffunction-sections -o '%s' '%s/rt_a.c'", cfg->cc, a_obj, fixtures)),
        "compile rt_a.c (-O2 -ffunction-sections)");
  check(run(format("%s -c -O2 -ffunction-sections -fcommon -o '%s' '%s/rt_b.c'", cfg->cc, b_obj,
                   fixtures)),
        "compile rt_b.c (-fcommon)");
  check(run(format("%s -o '%s' '%s' '%s'", cfg->cc, wpath("prog_ref"), a_obj, b_obj)),
        "link the original objects");
  char *ref = capture(format("%s'%s'", cfg->run, wpath("prog_ref")));
  check(ref && !strcmp(ref, rt_expected), "original program prints the expected output");

  char *rw_names[2] = {"rt_a_rw.o", "rt_b_rw.o"};
  char *src_names[2] = {a_obj, b_obj};
  for (int i = 0; i < 2; i++) {
    size_t len;
    uint8_t *data = read_or_die(src_names[i], &len);
    ObjFile *o = elf_read_object(src_names[i], data, len);
    check(o != NULL, format("elf_read_object %s", src_names[i] + strlen(workdir) + 1));
    if (!o)
      continue;
    elf_write_object(o, wpath(rw_names[i]));
    check(readelf_ok(wpath(rw_names[i])), format("readelf -a accepts rewritten %s", rw_names[i]));
  }
  check(run(format("%s -o '%s' '%s' '%s'", cfg->cc, wpath("prog_rw"), wpath("rt_a_rw.o"),
                   wpath("rt_b_rw.o"))),
        "link the rewritten objects");
  char *out = capture(format("%s'%s'", cfg->run, wpath("prog_rw")));
  check(out && ref && !strcmp(out, ref), "rewritten program prints the same output");
}

static void test_comdat(void) {
  printf("COMDAT groups from clang++ (%s)\n", cfg->name);
  char *names[2] = {"cxx_a", "cxx_b"};
  char *srcs[2] = {"cxx_a.cpp", "cxx_b.cpp"};
  bool ok = true;
  for (int i = 0; i < 2; i++) {
    char *obj = wpath(format("%s_gcc.o", names[i]));
    ok &= run(format("%s --target=%s -c -O0 -fno-exceptions -fno-rtti -I'%s' -o '%s' '%s/%s'",
                     cfg->cxx, cfg->triple, fixtures, obj, fixtures, srcs[i]));
  }
  check(ok, "compile cxx_a.cpp and cxx_b.cpp (both include the same inline functions)");
  if (!ok)
    return;
  check(run(format("readelf -g '%s'", wpath("cxx_a_gcc.o"))), "readelf -g: group sections exist");
  for (int i = 0; i < 2; i++) {
    size_t len;
    char *src = wpath(format("%s_gcc.o", names[i]));
    uint8_t *data = read_or_die(src, &len);
    ObjFile *o = elf_read_object(src, data, len);
    check(o != NULL, format("elf_read_object %s_gcc.o", names[i]));
    if (!o)
      return;
    int ncomdat = 0;
    for (int k = 0; k < o->nsecs; k++)
      if (o->secs[k]->comdat_sig)
        ncomdat++;
    check(ncomdat > 0, format("%s_gcc.o: COMDAT member sections carry a signature", names[i]));
    elf_write_object(o, wpath(format("%s_rw.o", names[i])));
    check(readelf_ok(wpath(format("%s_rw.o", names[i]))), format("readelf -a accepts %s_rw.o", names[i]));
  }
  check(run(format("%s -o '%s' '%s/cxx_main.c' '%s' '%s'", cfg->cc, wpath("prog_cxx"), fixtures,
                   wpath("cxx_a_rw.o"), wpath("cxx_b_rw.o"))),
        "link the rewritten C++ objects: duplicate COMDAT copies must be merged");
  char *out = capture(format("%s'%s'", cfg->run, wpath("prog_cxx")));
  check(out && !strcmp(out, "18 20\n"), "C++ program prints expected output");
}

static char *sys_path(void) {
  return cfg->machine == EM_X86_64 ? "/lib/x86_64-linux-gnu/libc.so.6"
                                   : "/usr/aarch64-linux-gnu/lib/libc.so.6";
}

static void test_archives(void) {
  printf("ar archives (%s)\n", cfg->name);
  char *a = wpath("ar_a.o"), *b = wpath("ar_b_with_long_member_name.o");
  check(run(format("%s -c -o '%s' '%s/ar_a.c'", cfg->cc, a, fixtures)), "compile ar_a.c");
  check(run(format("%s -c -o '%s' '%s/ar_b.c'", cfg->cc, b, fixtures)), "compile ar_b.c");

  size_t la, lb;
  uint8_t *da = read_or_die(a, &la), *db = read_or_die(b, &lb);
  ArchiveMember mem[2] = {
      {"ar_a.o", da, la},
      {"ar_b_with_long_member_name.o", db, lb},
  };
  char *lib = wpath("libx.a");
  ar_write(lib, mem, 2);

  char *listing = capture(format("%s t '%s'", cfg->ar, lib));
  check(listing && !strcmp(listing, "ar_a.o\nar_b_with_long_member_name.o\n"),
        "ar t lists both members, long name included");
  char *idx = capture(format("%s -s '%s' 2>&1 || nm -s '%s'", cfg->nm, lib, lib));
  check(idx && strstr(idx, "fa in ar_a.o") && strstr(idx, "fb in ar_b_with_long_member_name.o"),
        "nm -s shows the symbol index");
  check(run(format("%s -c -o '%s' '%s/ar_main.c'", cfg->cc, wpath("ar_main.o"), fixtures)),
        "compile ar_main.c");
  check(run(format("%s -o '%s' '%s' '%s'", cfg->cc, wpath("prog_ar"), wpath("ar_main.o"), lib)),
        "link ar_main.o with libx.a");
  char *out = capture(format("%s'%s'", cfg->run, wpath("prog_ar")));
  check(out && !strcmp(out, "101 6\n"), "archive program prints expected output");

  ArchiveMember *back = NULL;
  size_t ll;
  uint8_t *lbytes = read_or_die(lib, &ll);
  int n = ar_read(lbytes, ll, &back);
  check(n == 2 && !strcmp(back[0].name, "ar_a.o") &&
            !strcmp(back[1].name, "ar_b_with_long_member_name.o"),
        "ar_read returns the two members with their names");
  check(n == 2 && elf_read_object(back[0].name, back[0].data, back[0].len) != NULL,
        "ar_read member data is a readable ELF object");

  // A system archive: compare the member count with `ar t`.
  char *sysar = cfg->machine == EM_X86_64 ? "/usr/lib/x86_64-linux-gnu/libc_nonshared.a"
                                          : "/usr/aarch64-linux-gnu/lib/libc_nonshared.a";
  size_t ls;
  uint8_t *sbytes = (uint8_t *)read_file_contents(sysar, &ls);
  if (!sbytes) {
    printf("  skip  %s not found\n", sysar);
  } else {
    ArchiveMember *sm = NULL;
    int sn = ar_read(sbytes, ls, &sm);
    char *sl = capture(format("%s t '%s'", cfg->ar, sysar));
    int expect = 0;
    for (char *p = sl ? sl : ""; *p; p++)
      expect += *p == '\n';
    check(sn > 0 && sn == expect, "ar_read of a system archive: member count matches ar t");
    int badobj = 0;
    for (int i = 0; i < sn; i++)
      if (sm[i].len && !elf_read_object(sm[i].name, sm[i].data, sm[i].len))
        badobj++;
    check(badobj == 0, "ar_read of a system archive: every member is an ELF object");
  }

  // Thin archives are rejected.
  char *thin = wpath("thin.a");
  FILE *fp = fopen(thin, "wb");
  fputs("!<thin>\n", fp);
  fclose(fp);
  size_t lt;
  uint8_t *tb = read_or_die(thin, &lt);
  check(ar_read(tb, lt, &back) == -1, "ar_read rejects thin archives");

  // BSD-style long names ("#1/N", the name is the first N bytes of the data).
  char *bsd = wpath("bsd.a");
  ByteBuf bb = {0};
  buf_write(&bb, "!<arch>\n", 8);
  char hdr[61];
  const char *nm = "bsd_member_with_long_name.o";  // 27 bytes
  size_t nlen = strlen(nm);
  snprintf(hdr, sizeof hdr, "%-16s%-12s%-6s%-6s%-8s%-10zu`\n", "#1/27", "0", "0", "0", "644",
           nlen + la);
  buf_write(&bb, hdr, 60);
  buf_write(&bb, nm, nlen);
  buf_write(&bb, da, la);
  if ((nlen + la) & 1)
    buf_u8(&bb, '\n');
  FILE *bf = fopen(bsd, "wb");
  fwrite(bb.data, 1, bb.len, bf);
  fclose(bf);
  size_t lbsd;
  uint8_t *bbytes = read_or_die(bsd, &lbsd);
  ArchiveMember *bm = NULL;
  int bn = ar_read(bbytes, lbsd, &bm);
  check(bn == 1 && !strcmp(bm[0].name, nm) && bm[0].len == la,
        "ar_read: BSD #1/N long name is taken from the member data");

  // Not an object: elf_read_object refuses it, and so does a shared object.
  check(elf_read_object("ar_a.o", da, la) != NULL, "elf_read_object accepts the object again");
  size_t lsh;
  uint8_t *shd = read_or_die(sys_path(), &lsh);
  check(elf_read_object("libc.so.6", shd, lsh) == NULL, "elf_read_object rejects ET_DYN input");
  char *txt = "not an object file\n";
  check(elf_read_object("text", (uint8_t *)txt, strlen(txt)) == NULL,
        "elf_read_object rejects text input");
}

static void test_shared(void) {
  printf("shared objects (%s)\n", cfg->name);
  char *sys = cfg->machine == EM_X86_64 ? "/lib/x86_64-linux-gnu/libc.so.6"
                                        : "/usr/aarch64-linux-gnu/lib/libc.so.6";
  size_t len;
  uint8_t *d = (uint8_t *)read_file_contents(sys, &len);
  if (!d) {
    printf("  skip  %s not found\n", sys);
  } else {
    SharedLib *l = elf_read_shared(sys, d, len);
    check(l != NULL, format("elf_read_shared %s", sys));
    if (l) {
      check(!strcmp(l->soname, "libc.so.6"), "libc soname is libc.so.6");
      bool has_printf = false, has_malloc = false;
      for (int i = 0; i < l->defined.len; i++) {
        if (!strcmp(l->defined.data[i], "printf")) has_printf = true;
        if (!strcmp(l->defined.data[i], "malloc")) has_malloc = true;
      }
      check(has_printf && has_malloc, "libc defines printf and malloc");
    }
  }

  // A linker script is not an ELF file: NULL.
  char *script = cfg->machine == EM_X86_64 ? "/usr/lib/x86_64-linux-gnu/libc.so"
                                           : "/usr/aarch64-linux-gnu/lib/libc.so";
  uint8_t *sd = (uint8_t *)read_file_contents(script, &len);
  check(sd && elf_read_shared(script, sd, len) == NULL, "linker script libc.so gives NULL");

  // The libhand.so built by test_hand_built (no DT_SONAME: basename).
  char *hand = wpath("libhand.so");
  uint8_t *hd = (uint8_t *)read_file_contents(hand, &len);
  if (!hd) {
    printf("  skip  %s was not built\n", hand);
    return;
  }
  SharedLib *h = elf_read_shared(hand, hd, len);
  check(h && !strcmp(h->soname, "libhand.so"), "libhand.so has no SONAME: basename is used");
  bool has_answer = false, has_magic = false, has_cvar = false;
  for (int i = 0; h && i < h->defined.len; i++) {
    if (!strcmp(h->defined.data[i], "answer")) has_answer = true;
    if (!strcmp(h->defined.data[i], "magic")) has_magic = true;
    if (!strcmp(h->defined.data[i], "cvar")) has_cvar = true;
  }
  check(has_answer && has_cvar, "libhand.so defines answer and cvar");
  check(!has_magic, "libhand.so does not list the undefined magic");

  // The same libraries without section headers: the dynamic segment is used.
  char *nosh = wpath("libhand_nosh.so");
  char *cpy = wpath("libc_nosh.so.6");
  char *strip = cfg->machine == EM_X86_64 ? "strip" : "aarch64-linux-gnu-strip";
  check(run(format("cp '%s' '%s' && cp '%s' '%s' && %s --strip-section-headers '%s' '%s'",
                   hand, nosh, sys_path(), cpy, strip, nosh, cpy)),
        "strip --strip-section-headers on copies of libhand.so and libc.so.6");
  size_t ln;
  uint8_t *nd = (uint8_t *)read_file_contents(nosh, &ln);
  SharedLib *hn = nd ? elf_read_shared(nosh, nd, ln) : NULL;
  bool hn_answer = false;
  for (int i = 0; hn && i < hn->defined.len; i++)
    if (!strcmp(hn->defined.data[i], "answer"))
      hn_answer = true;
  check(hn && hn_answer && !strcmp(hn->soname, "libhand_nosh.so"),
        "no section headers: libhand defines answer, soname from the basename");
  uint8_t *cd = (uint8_t *)read_file_contents(cpy, &len);
  SharedLib *cl = cd ? elf_read_shared(cpy, cd, len) : NULL;
  bool c_printf = false;
  for (int i = 0; cl && i < cl->defined.len; i++)
    if (!strcmp(cl->defined.data[i], "printf"))
      c_printf = true;
  check(cl && c_printf && !strcmp(cl->soname, "libc.so.6"),
        "no section headers: libc defines printf, DT_SONAME read from the dynamic segment");
}

int main(int argc, char **argv) {
  cfg = &cfgs[0];
  if (argc > 1) {
    cfg = NULL;
    for (int i = 0; i < (int)(sizeof cfgs / sizeof cfgs[0]); i++)
      if (!strcmp(argv[1], cfgs[i].name))
        cfg = &cfgs[i];
    if (!cfg) {
      fprintf(stderr, "usage: %s [x86_64|aarch64]\n", argv[0]);
      return 2;
    }
  }
  char *tmp = getenv("TMPDIR");
  char *tmpl = format("%s/andoc-elf-test-XXXXXX", tmp && *tmp ? tmp : "/tmp");
  workdir = mkdtemp(tmpl);
  if (!workdir)
    error("cannot create a temporary directory");

  printf("test_elf: target %s, files in %s\n", cfg->name, workdir);
  test_hand_built();
  test_roundtrip();
  test_comdat();
  test_archives();
  test_shared();
  printf("%d passed, %d failed\n", npass, nfail);
  return nfail ? 1 : 0;
}
