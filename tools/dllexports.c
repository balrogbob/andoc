// dllexports.c - print the export table of a PE DLL as a .def file.
//
//   dllexports foo.dll [foo.def]      (stdout when no output file is given)
//
// Output: "LIBRARY foo.dll", "EXPORTS", then one export name per line, with
// " DATA" for exports that point into a section that is not executable.
// Ordinal-only exports are skipped (nothing can import them by name).
// Forwarded exports are listed like any other export: importing one by name
// is valid, the loader follows the forwarder.
//
// A host tool (built by `make tools`); it does not depend on the compiler.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  uint32_t rva, vsize, rawoff, rawsize, chars;
} Sect;

static uint16_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static uint8_t *file;
static size_t flen;
static Sect secs[96];
static int nsecs;

static int rva_to_off(uint32_t rva, uint32_t *off) {
  for (int i = 0; i < nsecs; i++) {
    uint32_t span = secs[i].vsize > secs[i].rawsize ? secs[i].vsize : secs[i].rawsize;
    if (rva >= secs[i].rva && rva < secs[i].rva + span) {
      *off = secs[i].rawoff + (rva - secs[i].rva);
      return *off < flen;
    }
  }
  return 0;
}

static const Sect *sect_of(uint32_t rva) {
  for (int i = 0; i < nsecs; i++) {
    uint32_t span = secs[i].vsize > secs[i].rawsize ? secs[i].vsize : secs[i].rawsize;
    if (rva >= secs[i].rva && rva < secs[i].rva + span)
      return &secs[i];
  }
  return NULL;
}

static void die(const char *m) {
  fprintf(stderr, "dllexports: %s\n", m);
  exit(1);
}

int main(int argc, char **argv) {
  if (argc < 2 || argc > 3) {
    fprintf(stderr, "usage: dllexports foo.dll [foo.def]\n");
    return 2;
  }
  FILE *fp = fopen(argv[1], "rb");
  if (!fp)
    die("cannot open input");
  fseek(fp, 0, SEEK_END);
  flen = ftell(fp);
  fseek(fp, 0, SEEK_SET);
  file = malloc(flen + 1);
  if (!file || fread(file, 1, flen, fp) != flen)
    die("cannot read input");
  fclose(fp);

  if (flen < 0x40 || file[0] != 'M' || file[1] != 'Z')
    die("not a PE file");
  uint32_t pe = rd32(file + 0x3c);
  if (pe + 24 > flen || memcmp(file + pe, "PE\0\0", 4))
    die("not a PE file");
  uint8_t *coff = file + pe + 4;
  nsecs = rd16(coff + 2);
  uint32_t optsz = rd16(coff + 16);
  uint8_t *opt = coff + 20;
  int magic = rd16(opt);
  uint32_t dd_off = magic == 0x20b ? 112 : 96;
  if (magic != 0x20b && magic != 0x10b)
    die("unknown optional header");
  if (nsecs > 96 || (size_t)(opt - file) + optsz + 40 * nsecs > flen)
    die("bad section table");
  uint8_t *sh = opt + optsz;
  for (int i = 0; i < nsecs; i++, sh += 40) {
    secs[i].vsize = rd32(sh + 8);
    secs[i].rva = rd32(sh + 12);
    secs[i].rawsize = rd32(sh + 16);
    secs[i].rawoff = rd32(sh + 20);
    secs[i].chars = rd32(sh + 36);
  }
  uint32_t exp_rva = rd32(opt + dd_off), exp_size = rd32(opt + dd_off + 4);
  uint32_t eo;
  if (!exp_rva || !rva_to_off(exp_rva, &eo) || eo + 40 > flen)
    die("no export table");
  uint32_t nfunc = rd32(file + eo + 20), nnames = rd32(file + eo + 24);
  uint32_t eat, npt, ot;
  if (!rva_to_off(rd32(file + eo + 28), &eat) || !rva_to_off(rd32(file + eo + 32), &npt) ||
      !rva_to_off(rd32(file + eo + 36), &ot))
    die("bad export table");
  if ((uint64_t)eat + 4ull * nfunc > flen || (uint64_t)npt + 4ull * nnames > flen ||
      (uint64_t)ot + 2ull * nnames > flen)
    die("export table is truncated");

  const char *base = strrchr(argv[1], '/');
  base = base ? base + 1 : argv[1];
  FILE *out = argc == 3 ? fopen(argv[2], "w") : stdout;
  if (!out)
    die("cannot open output");
  fprintf(out, "LIBRARY %s\nEXPORTS\n", base);
  for (uint32_t i = 0; i < nnames; i++) {
    uint32_t no, fi = rd16(file + ot + 2 * i);
    if (!rva_to_off(rd32(file + npt + 4 * i), &no) || fi >= nfunc)
      continue;
    const char *name = (const char *)file + no;
    uint32_t frva = rd32(file + eat + 4 * fi);
    int data = 0;
    if (!(frva >= exp_rva && frva < exp_rva + exp_size)) {   // not a forwarder
      const Sect *s = sect_of(frva);
      data = s && !(s->chars & 0x20000000);
    }
    fprintf(out, "%s%s\n", name, data ? " DATA" : "");
  }
  if (out != stdout)
    fclose(out);
  return 0;
}
