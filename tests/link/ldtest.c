// ldtest.c - small ld-style driver for testing link_main().
// Usage: ldtest [-shared] [-o out] [-soname s] [-L dir] [-lfoo] [-rpath dir]
//               [-Bsymbolic] [-e sym] [-dynamic-linker path] [-s] [-z defs]
//               [-E] [--version-script f] inputs...
#include "andoc.h"

static void usage(void) {
  fprintf(stderr, "usage: ldtest [options] inputs...\n");
  exit(2);
}

int main(int argc, char **argv) {
  LinkOptions o = {0};
  target_set_host_default(&target);
  for (int i = 1; i < argc; i++) {
    char *a = argv[i];
    if (!strcmp(a, "-shared") || !strcmp(a, "--shared")) o.shared = true;
    else if (!strcmp(a, "-o") && i + 1 < argc) o.output = argv[++i];
    else if (!strcmp(a, "-soname") && i + 1 < argc) o.soname = argv[++i];
    else if (!strcmp(a, "-L") && i + 1 < argc) strarray_push(&o.lib_paths, argv[++i]);
    else if (startswith(a, "-L")) strarray_push(&o.lib_paths, a + 2);
    else if (startswith(a, "-l")) strarray_push(&o.inputs, a);
    else if (!strcmp(a, "-rpath") && i + 1 < argc) strarray_push(&o.rpaths, argv[++i]);
    else if (!strcmp(a, "-Bsymbolic")) o.bsymbolic = true;
    else if (!strcmp(a, "-e") && i + 1 < argc) o.entry = argv[++i];
    else if (!strcmp(a, "-dynamic-linker") && i + 1 < argc) o.dynamic_linker = argv[++i];
    else if (!strcmp(a, "-s")) o.strip_all = true;
    else if (!strcmp(a, "-E")) o.export_dynamic = true;
    else if (!strcmp(a, "-z") && i + 1 < argc) { if (!strcmp(argv[++i], "defs")) o.no_undefined = true; }
    else if (!strcmp(a, "--no-undefined")) o.no_undefined = true;
    else if (!strcmp(a, "--as-needed")) o.as_needed = true;
    else if (!strcmp(a, "--version-script") && i + 1 < argc) o.version_script = argv[++i];
    else if (a[0] == '-' && a[1] != 0) usage();
    else strarray_push(&o.inputs, a);
  }
  if (!o.output) o.output = "a.out";
  return link_main(&o);
}
