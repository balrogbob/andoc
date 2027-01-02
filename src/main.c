// main.c - the gcc-compatible driver. One binary, four personalities:
//   cc, <triple>-cc, andoc          compile and link (gcc-compatible flags)
//   ld, ld.lld, andoc ld            ELF linker front end (ld-style flags)
//   ar, andoc ar                    archiver
//   ranlib, andoc ranlib            archive indexer
// See docs/components/driver.md.

#include "asm.h"
#include <fcntl.h>
#include <limits.h>
#ifdef _WIN32
#include <process.h>
// From kernel32 (declared here rather than through <windows.h>, whose macros
// would collide with the compiler's own names).
__declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(void *module, char *buf,
                                                                 unsigned long size);
#else
#include <sys/wait.h>
#endif
// Where fork() is missing, or shares the parent's memory (andoc built for
// x86_64-windows-posix), each source file gets a new andoc process.
#if defined(_WIN32) || defined(__ANDOC_POSIX__)
#define JOB_RERUNS_ANDOC 1
#endif
#ifdef __ANDOC_POSIX__
#include <spawn.h>
extern char **environ;
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

char *base_file;

typedef enum { MODE_CC, MODE_LD, MODE_AR, MODE_RANLIB } Mode;
typedef enum { STAGE_OBJ, STAGE_PP, STAGE_SYNTAX } Stage;
typedef enum { MO_DEFINE, MO_UNDEF, MO_RAW, MO_IMACROS } MacroOpKind;

// -D / -U / -imacros, applied in command-line order inside each compile.
typedef struct {
  MacroOpKind kind;
  char *name;   // macro name, -U name, or the file for MO_IMACROS
  char *value;  // replacement text (MO_DEFINE, MO_RAW)
} MacroOp;

typedef enum { LANG_C, LANG_ASM, LANG_ASM_CPP, LANG_CXX } Lang;   // .c, .s, .S, .cc

// One translation unit to compile (run in a forked child).
typedef struct {
  char *src;        // source path, or "-" for stdin
  Lang lang;
  Stage stage;
  char *out;        // object file, preprocessed output, or NULL (stdout / none)
  bool dep;         // write a make-style dependency file
  char *dep_path;   // NULL = stdout
  char *dep_target; // default make target name
} Job;

static Mode mode = MODE_CC;
static char *prog_path = "andoc";
static pid_t owner_pid;

static char *name_triple;   // triple taken from the program name
static char *target_opt;    // --target= / -target
static char *sysroot_opt;   // --sysroot= / -isysroot
static char *sysroot;       // resolved sysroot, NULL if none
static bool sysroot_cross;  // Debian cross layout: <sysroot>/include, <sysroot>/lib

static bool opt_c, opt_E, opt_syntax, opt_dry_run, opt_verbose;
static bool opt_dM, opt_P;  // -dM (macro definitions), -P (no line markers)
static bool link_static;    // -static seen (only an error for executables)
static bool warned_linker;  // the "ignoring unsupported linker option" warning is out
static bool opt_nostdinc, opt_nostdincxx, opt_nostdlib, opt_nostartfiles, opt_nodefaultlibs;
static bool opt_pthread;
static bool opt_dep_only, opt_dep_md, opt_dep_nosys, opt_dep_phony;
static char *opt_output;
static char *opt_dep_file;
static char *opt_std;       // -std= (or c90 for -ansi)
static char *fp_contract;   // -ffp-contract=; without it "fast", but "off" for -std=c11 etc., as gcc
static bool cxx_driver;     // andoc++: .c files are C++ too, and the C++ library is linked
static int opt_lang = -1;   // -x language (Lang) for following inputs, -1 = by extension

// The version of Clang whose options andoc is closest to, for build systems.
#define CLANG_COMPAT_VERSION "12.0.0"

static bool show_help, show_version, dump_version, dump_machine;
static bool print_search_dirs, print_libgcc;
static char *print_file_name, *print_prog_name;

static StringArray sources;         // C and assembly inputs, "-" = stdin
static StringArray headers;         // those of the sources that are .h files: only for -E and the like
static Lang *source_langs;
static StringArray asm_defsyms;     // -Wa,--defsym
static StringArray link_args;       // linker options and inputs in order; "\001N" = object of sources[N]
static StringArray forced_includes; // -include
static StringArray opt_isystem, opt_idirafter;
static StringArray dep_targets;     // -MT / -MQ (already quoted for make)
static StringArray temp_files;
static char *temp_dir;
static bool temp_cleanup_registered;

static MacroOp *macro_ops;
static int nmacro_ops, cap_macro_ops;

// Print "andoc: error: ..." and exit. Used for every user-facing driver error.
static noreturn void drv_error(char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "andoc: error: ");
  vfprintf(stderr, fmt, ap);
  fputc('\n', stderr);
  va_end(ap);
  exit(1);
}

//
// Small path and string helpers
//

static char *basename_of(char *p) {
  char *s = last_path_sep(p);
  return s ? s + 1 : p;
}

static char *dirname_of(char *p) {
  char *s = last_path_sep(p);
  if (!s)
    return ".";
  if (s == p)
    return "/";
  return xstrndup(p, s - p);
}

// The path without its last extension ("dir/foo.c" -> "dir/foo").
static char *strip_ext(char *p) {
  char *b = basename_of(p);
  char *dot = strrchr(b, '.');
  if (!dot || dot == b)
    return xstrndup(p, strlen(p));
  return xstrndup(p, (dot - p));
}

static char *path_join(char *dir, char *name) {
  size_t n = strlen(dir);
  if (n == 0)
    return name;
  if (is_path_sep(dir[n - 1]))
    return format("%s%s", dir, name);
  return format("%s/%s", dir, name);
}

static char *arch_name(void) {
  return target.arch == ARCH_ARM64 ? "aarch64" : "x86_64";
}

// Directory below lib/ that holds the runtime for the target.
static char *rt_subdir(void) {
  if (target.os == OS_WINDOWS)
    return target.posix ? "x86_64-windows-posix" : "x86_64-windows";
  return arch_name();
}

// "aarch64-linux-android" / "x86_64-linux-gnu" (no API level).
static char *arch_triple(void) {
  if (target.os == OS_WINDOWS)
    return target.triple;
  return format("%s-linux-%s", arch_name(), target.os == OS_ANDROID ? "android" : "gnu");
}

static char *find_in_dirs(StringArray *dirs, char *name) {
  for (int i = 0; i < dirs->len; i++) {
    char *p = path_join(dirs->data[i], name);
    if (file_exists(p))
      return p;
  }
  return NULL;
}

static bool named(char **names, int n, char *name) {
  for (int i = 0; i < n; i++)
    if (!strcmp(names[i], name))
      return true;
  return false;
}

static void add_macro_op(MacroOpKind kind, char *name, char *value) {
  if (nmacro_ops == cap_macro_ops) {
    cap_macro_ops = cap_macro_ops ? cap_macro_ops * 2 : 16;
    macro_ops = realloc(macro_ops, sizeof(MacroOp) * cap_macro_ops);
    if (!macro_ops)
      drv_error("out of memory");
  }
  macro_ops[nmacro_ops].kind = kind;
  macro_ops[nmacro_ops].name = name;
  macro_ops[nmacro_ops].value = value;
  nmacro_ops++;
}

//
// Target, resource directory and sysroot
//

// The running executable's path (resolved), or false if the host cannot say.
static bool self_exe_path(char *exe, size_t size) {
#if defined(_WIN32)
  unsigned long n = GetModuleFileNameA(NULL, exe, (unsigned long)size);
  return n > 0 && n < size;
#elif defined(__APPLE__)
  char raw[PATH_MAX];
  uint32_t n = sizeof(raw);
  if (_NSGetExecutablePath(raw, &n) != 0)
    return false;
  char *r = realpath(raw, NULL);
  snprintf(exe, size, "%s", r ? r : raw);
  free(r);
  return true;
#else
  ssize_t n = readlink("/proc/self/exe", exe, size - 1);
  if (n <= 0)
    return false;
  exe[n] = '\0';
  return true;
#endif
}

static char *find_resource_dir(void) {
  char *env = getenv("ANDOC_RESOURCE_DIR");
  if (env && *env)
    return env;

  char exe[PATH_MAX];
  if (!self_exe_path(exe, sizeof(exe)))
    snprintf(exe, sizeof(exe), "%s", prog_path);

  char *dir = dirname_of(exe);
  if (file_exists(format("%s/include/stddef.h", dir)))
    return dir;
  char *lib = format("%s/../lib/andoc", dir);
  if (file_exists(format("%s/include/stddef.h", lib)))
    return lib;
  char *parent = format("%s/..", dir);
  if (file_exists(format("%s/include/stddef.h", parent)))
    return parent;
  return dir;
}

static void setup_target(void) {
  if (target_opt) {
    if (!target_parse(target_opt, &target))
      drv_error("unknown target '%s'", target_opt);
  } else if (name_triple) {
    if (!target_parse(name_triple, &target))
      drv_error("unknown target '%s'", name_triple);
  } else {
    target_set_host_default(&target);
  }
  andoc_resource_dir = find_resource_dir();
}

static void resolve_sysroot(void) {
  Target host;
  target_set_host_default(&host);
  char *env = getenv("ANDOC_SYSROOT");
  if (target.os == OS_WINDOWS)
    sysroot = NULL;
  else if (sysroot_opt)
    sysroot = sysroot_opt;
  else if (env && *env)
    sysroot = env;
  else if (target.os == OS_ANDROID)
    sysroot = format("%s/sysroot/%s-linux-android", andoc_resource_dir, arch_name());
  else if (host.os == OS_LINUX && host.arch == ARCH_X86_64 && target.arch == ARCH_ARM64) {
    sysroot = "/usr/aarch64-linux-gnu";
    sysroot_cross = true;
  } else {
    sysroot = "/";
  }
}

// Headers below the sysroot (only when there is one).
static void sysroot_include_dirs(StringArray *out) {
  if (!sysroot)
    return;
  if (sysroot_cross) {
    strarray_push(out, path_join(sysroot, "include"));
    return;
  }
  strarray_push(out, path_join(sysroot, format("usr/include/%s", arch_triple())));
  strarray_push(out, path_join(sysroot, "usr/include"));
}

// Libraries and start files below the sysroot (only when there is one).
static void sysroot_lib_dirs(StringArray *out) {
  if (!sysroot)
    return;
  if (target.os == OS_ANDROID) {
    strarray_push(out, path_join(sysroot, format("usr/lib/%s/%d", arch_triple(), target.api_level)));
    strarray_push(out, path_join(sysroot, format("usr/lib/%s", arch_triple())));
#ifdef __ANDROID__
    strarray_push(out, "/system/lib64");
#endif
    return;
  }
  if (sysroot_cross) {
    strarray_push(out, path_join(sysroot, "lib"));
    return;
  }
  strarray_push(out, path_join(sysroot, format("usr/lib/%s", arch_triple())));
  strarray_push(out, path_join(sysroot, format("lib/%s", arch_triple())));
  strarray_push(out, path_join(sysroot, "usr/lib"));
  strarray_push(out, path_join(sysroot, "lib"));
}

// The directory of the newest installed gcc, or NULL. It is searched last: the
// linker names libgomp.so, libquadmath.so and such are only there.
static char *gcc_lib_dir(void) {
  if (!sysroot || target.os != OS_LINUX)
    return NULL;
  char *base = sysroot_cross ? format("/usr/lib/gcc-cross/%s", arch_triple())
                             : path_join(sysroot, format("usr/lib/gcc/%s", arch_triple()));
  for (int v = 40; v >= 5; v--) {
    char *dir = format("%s/%d", base, v);
    if (file_exists(path_join(dir, "libgcc.a")))
      return dir;
  }
  return NULL;
}

static char *default_dynamic_linker(void) {
  if (target.os == OS_ANDROID)
    return "/system/bin/linker64";
  if (target.arch == ARCH_ARM64)
    return "/lib/ld-linux-aarch64.so.1";
  return "/lib64/ld-linux-x86-64.so.2";
}

// Header search lists: -I/-iquote are set during parsing; this adds the
// -isystem, resource, sysroot and -idirafter directories in order.
static void setup_include_paths(void) {
  for (int i = 0; i < opt_isystem.len; i++)
    strarray_push(&system_include_paths, opt_isystem.data[i]);
  if (!opt_nostdinc) {
    strarray_push(&system_include_paths, path_join(andoc_resource_dir, "include"));
    if (target.os == OS_WINDOWS)
      strarray_push(&system_include_paths,
                    path_join(andoc_resource_dir, target.posix ? "include/posix" : "include/windows"));
    if (target.os == OS_ANDROID)
      strarray_push(&system_include_paths, path_join(andoc_resource_dir, "include/android"));
    sysroot_include_dirs(&system_include_paths);
  }
  for (int i = 0; i < opt_idirafter.len; i++)
    strarray_push(&system_include_paths, opt_idirafter.data[i]);
}

static bool is_system_header(char *path) {
  for (int i = 0; i < system_include_paths.len; i++) {
    char *d = system_include_paths.data[i];
    size_t n = strlen(d);
    if (n && !strncmp(path, d, n) && is_path_sep(path[n]))
      return true;
  }
  return false;
}

//
// Response files (@file)
//

static void read_response(char *path, StringArray *out, int depth) {
  size_t len = 0;
  char *s = read_file_contents(path, &len);
  if (!s)
    drv_error("cannot open response file '%s'", path);

  char *p = s;
  while (*p) {
    while (isspace((unsigned char)*p))
      p++;
    if (!*p)
      break;
    char *w = xcalloc(strlen(p) + 1, 1);
    size_t n = 0;
    char q = 0;
    while (*p && (q || !isspace((unsigned char)*p))) {
      if (q) {
        if (*p == q)
          q = 0;
        else if (*p == '\\' && q == '"' && p[1])
          w[n++] = *++p;
        else
          w[n++] = *p;
      } else if (*p == '\'' || *p == '"') {
        q = *p;
      } else if (*p == '\\' && p[1]) {
        w[n++] = *++p;
      } else {
        w[n++] = *p;
      }
      p++;
    }
    w[n] = '\0';
    if (w[0] == '@' && w[1] && depth < 16)
      read_response(w + 1, out, depth + 1);
    else
      strarray_push(out, w);
  }
}

static void expand_responses(StringArray *in, StringArray *out) {
  for (int i = 0; i < in->len; i++) {
    char *a = in->data[i];
    if (a[0] == '@' && a[1])
      read_response(a + 1, out, 1);
    else
      strarray_push(out, a);
  }
}

// Next argument as the value of an option that takes a separate argument.
static char *next_value(StringArray *args, int *i) {
  if (*i + 1 >= args->len)
    drv_error("missing argument to '%s'", args->data[*i]);
  (*i)++;
  return args->data[*i];
}

//
// Linker option parsing, shared by the cc driver (-Wl, -Xlinker and link
// flags) and the ld personality.
//

static char *ld_value(StringArray *args, int *i) {
  return next_value(args, i);
}

// --subsystem windows|console[:MAJOR.MINOR]
static void ld_subsystem(LinkOptions *lo, char *v) {
  size_t n = strcspn(v, ":");
  if (n == 7 && !strncmp(v, "windows", 7))
    lo->subsystem = 2;
  else if (n == 7 && !strncmp(v, "console", 7))
    lo->subsystem = 3;
  else
    drv_error("unsupported subsystem '%s' (use windows or console)", v);
}

// Parse linker options into `lo`. `lenient` (the cc driver's -Wl, and
// -Xlinker) warns once and ignores options andoc does not know; the ld
// personality rejects them.
static void ld_parse(LinkOptions *lo, StringArray *args, bool lenient) {
  for (int i = 0; i < args->len; i++)
    if (!strcmp(args->data[i], "--fatal-warnings"))
      lenient = false;   // meson asks with it whether an option exists
  for (int i = 0; i < args->len; i++) {
    char *a = args->data[i];

    if (a[0] != '-' || !a[1]) {
      if (!strcmp(a, "-"))
        drv_error("reading linker input from standard input is not supported");
      strarray_push(&lo->inputs, a);
      continue;
    }

    if (!strcmp(a, "-o")) {
      lo->output = ld_value(args, &i);
    } else if (!strcmp(a, "-shared") || !strcmp(a, "--shared")) {
      lo->shared = true;
    } else if (!strcmp(a, "-pie") || !strcmp(a, "--pie") || !strcmp(a, "-no-pie") ||
               !strcmp(a, "--no-pie")) {
      // Executables are always PIE.
    } else if (!strcmp(a, "-static") || !strcmp(a, "--static")) {
      // Only prefers static libraries; an executable that is not -shared is
      // refused after parsing (see check_static).
      link_static = true;
    } else if (!strcmp(a, "-L") || !strcmp(a, "--library-path")) {
      strarray_push(&lo->lib_paths, ld_value(args, &i));
    } else if (startswith(a, "-L")) {
      strarray_push(&lo->lib_paths, a + 2);
    } else if (startswith(a, "--library-path=")) {
      strarray_push(&lo->lib_paths, a + 15);
    } else if (!strcmp(a, "-l")) {
      strarray_push(&lo->inputs, format("-l%s", ld_value(args, &i)));
    } else if (startswith(a, "-l")) {
      strarray_push(&lo->inputs, a);
    } else if (!strcmp(a, "-soname") || !strcmp(a, "--soname") || !strcmp(a, "-h")) {
      lo->soname = ld_value(args, &i);
    } else if (startswith(a, "--soname=")) {
      lo->soname = a + 9;
    } else if (startswith(a, "-soname=")) {
      lo->soname = a + 8;
    } else if (!strcmp(a, "-rpath") || !strcmp(a, "--rpath")) {
      strarray_push(&lo->rpaths, ld_value(args, &i));
    } else if (startswith(a, "-rpath=")) {
      strarray_push(&lo->rpaths, a + 7);
    } else if (startswith(a, "--rpath=")) {
      strarray_push(&lo->rpaths, a + 8);
    } else if (!strcmp(a, "-e") || !strcmp(a, "--entry")) {
      lo->entry = ld_value(args, &i);
    } else if (startswith(a, "--entry=")) {
      lo->entry = a + 8;
    } else if (!strcmp(a, "-z")) {
      char *z = ld_value(args, &i);
      if (!strcmp(z, "defs"))
        lo->no_undefined = true;
      else if (!strcmp(z, "nodefs"))
        lo->no_undefined = false;
      // now, relro, noexecstack, ... are accepted and ignored
    } else if (!strcmp(a, "--no-undefined")) {
      lo->no_undefined = true;
    } else if (!strcmp(a, "--allow-shlib-undefined") || !strcmp(a, "--no-allow-shlib-undefined")) {
      // ignored
    } else if (!strcmp(a, "-Bsymbolic") || !strcmp(a, "--Bsymbolic")) {
      lo->bsymbolic = true;
    } else if (!strcmp(a, "--as-needed")) {
      lo->as_needed = true;
    } else if (!strcmp(a, "--no-as-needed")) {
      lo->as_needed = false;
    } else if (!strcmp(a, "-E") || !strcmp(a, "--export-dynamic")) {
      lo->export_dynamic = true;
    } else if (!strcmp(a, "-s") || !strcmp(a, "--strip-all")) {
      lo->strip_all = true;
    } else if (!strcmp(a, "-S") || !strcmp(a, "--strip-debug")) {
      // ignored: debug sections are not emitted anyway
    } else if (!strcmp(a, "--version-script")) {
      lo->version_script = ld_value(args, &i);
    } else if (startswith(a, "--version-script=")) {
      lo->version_script = a + 17;
    } else if (!strcmp(a, "-dynamic-linker") || !strcmp(a, "--dynamic-linker")) {
      lo->dynamic_linker = ld_value(args, &i);
    } else if (!strcmp(a, "-u") || !strcmp(a, "--undefined") || !strcmp(a, "-y")) {
      ld_value(args, &i);  // ignored
    } else if (startswith(a, "-u") || startswith(a, "--undefined=")) {
      // ignored
    } else if (!strcmp(a, "-plugin") || !strcmp(a, "--plugin") || !strcmp(a, "-plugin-opt")) {
      ld_value(args, &i);  // plugins are not used
    } else if (!strcmp(a, "-m")) {
      ld_value(args, &i);  // emulation name, e.g. elf_x86_64: ignored
    } else if (startswith(a, "-m") || startswith(a, "--build-id") || startswith(a, "--hash-style=") ||
               startswith(a, "--sysroot=") || startswith(a, "-O") || startswith(a, "-plugin") ||
               startswith(a, "--plugin-") || startswith(a, "--sysroot")) {
      // ignored (-O1, --build-id=sha1, --sysroot=..., ...)
    } else if (!strcmp(a, "--sysroot")) {
      ld_value(args, &i);
    } else if (!strcmp(a, "--eh-frame-hdr") || !strcmp(a, "--no-eh-frame-hdr") ||
               !strcmp(a, "--gc-sections") || !strcmp(a, "--no-gc-sections") ||
               !strcmp(a, "--start-group") || !strcmp(a, "--end-group") ||
               !strcmp(a, "-Bdynamic") || !strcmp(a, "--no-whole-archive") ||
               !strcmp(a, "--strip-discarded")) {
      // ignored
    } else if (!strcmp(a, "--whole-archive")) {
      drv_error("--whole-archive is not supported yet");
    } else if (!strcmp(a, "-r") || !strcmp(a, "--relocatable")) {
      drv_error("relocatable output (-r) is not supported");
    } else if (!strcmp(a, "--subsystem")) {
      ld_subsystem(lo, ld_value(args, &i));
    } else if (startswith(a, "--subsystem=")) {
      ld_subsystem(lo, a + 12);
    } else if (!strcmp(a, "--export-all-symbols") || !strcmp(a, "--export-all")) {
      lo->export_all = true;
    } else if (!strcmp(a, "--no-export-all-symbols")) {
      lo->export_all = false;
    } else if (!strcmp(a, "--out-implib") || !strcmp(a, "--output-def")) {
      lo->out_def = ld_value(args, &i);
    } else if (startswith(a, "--out-implib=") || startswith(a, "--output-def=")) {
      lo->out_def = strchr(a, '=') + 1;
    } else if (!strcmp(a, "--image-base")) {
      lo->image_base = strtoull(ld_value(args, &i), NULL, 0);
    } else if (startswith(a, "--image-base=")) {
      lo->image_base = strtoull(a + 13, NULL, 0);
    } else if (!strcmp(a, "--stack") || !strcmp(a, "--heap") || startswith(a, "--stack=") ||
               startswith(a, "--heap=")) {
      bool stack = a[2] == 's';
      char *v = strchr(a, '=') ? strchr(a, '=') + 1 : ld_value(args, &i);
      uint64_t reserve = strtoull(v, NULL, 0), commit = 0;
      char *comma = strchr(v, ',');
      if (comma)
        commit = strtoull(comma + 1, NULL, 0);
      else if (i + 1 < args->len && isdigit((unsigned char)args->data[i + 1][0]) &&
               !file_exists(args->data[i + 1]))
        commit = strtoull(args->data[++i], NULL, 0);  // from -Wl,--stack,RESERVE,COMMIT
      if (stack) {
        lo->stack_reserve = reserve;
        lo->stack_commit = commit;
      } else {
        lo->heap_reserve = reserve;
        lo->heap_commit = commit;
      }
    } else if (!strcmp(a, "--disable-dynamicbase")) {
      lo->no_dynamic_base = true;
    } else if (!strcmp(a, "--dynamicbase") || !strcmp(a, "--enable-auto-import") ||
               !strcmp(a, "--disable-auto-import") || !strcmp(a, "--large-address-aware") ||
               !strcmp(a, "--high-entropy-va") || !strcmp(a, "--nxcompat") ||
               !strcmp(a, "--enable-auto-image-base") || !strcmp(a, "--no-seh") ||
               !strcmp(a, "--tsaware") || !strcmp(a, "--enable-stdcall-fixup") ||
               !strcmp(a, "--disable-stdcall-fixup") || !strcmp(a, "--kill-at") ||
               !strcmp(a, "--enable-runtime-pseudo-reloc") ||
               !strcmp(a, "--disable-runtime-pseudo-reloc") ||
               !strcmp(a, "--disable-high-entropy-va") || !strcmp(a, "--disable-nxcompat") ||
               !strcmp(a, "--disable-no-seh") || startswith(a, "--major-") ||
               startswith(a, "--minor-") || startswith(a, "--file-alignment") ||
               startswith(a, "--section-alignment")) {
      // Windows linker options with no effect here
      if ((startswith(a, "--major-") || startswith(a, "--minor-") ||
           startswith(a, "--file-alignment") || startswith(a, "--section-alignment")) &&
          !strchr(a, '='))
        ld_value(args, &i);
    } else if (!strcmp(a, "-v") || !strcmp(a, "--version")) {
      // "GNU" is what meson, libtool and others look for, as in LLD's line.
      printf("andoc ld (AndoC) %s (compatible with GNU linkers)\n", ANDOC_VERSION);
      exit(0);
    }
    else if (!strcmp(a, "--exclude-libs") || startswith(a, "--exclude-libs=")) {
      char *list = a[14] ? a + 15 : ld_value(args, &i);
      for (char *p = strtok(xstrndup(list, strlen(list)), ",:"); p; p = strtok(NULL, ",:"))
        strarray_push(&lo->hidden_libs, p);
    }
    // Accepted GNU ld options with no effect here. The ones that take a
    // separate value consume it, so "-Wl,-Map,x.map" does not make
    // "x.map" an input file.
    else if (!strcmp(a, "-Map") || !strcmp(a, "--Map") ||
             !strcmp(a, "-rpath-link") || !strcmp(a, "--rpath-link") ||
             !strcmp(a, "-export-dynamic-symbol") || !strcmp(a, "--export-dynamic-symbol")) {
      ld_value(args, &i);  // map file, excluded libraries, link-time search rpath, ...
    } else if (startswith(a, "-Map=") || startswith(a, "--Map=") ||
               startswith(a, "-rpath-link=") || startswith(a, "--rpath-link=") ||
               startswith(a, "-export-dynamic-symbol=") || startswith(a, "--export-dynamic-symbol=") ||
               startswith(a, "--warn-") || startswith(a, "--no-warn-") || 
               startswith(a, "--sort-section=")) {
      // ignored
    } else if (startswith(a, "--icf=")) {
      lo->no_icf = !strcmp(a + 6, "none");
    } else if (!strcmp(a, "-Bsymbolic-functions") || !strcmp(a, "--Bsymbolic-functions") ||
               !strcmp(a, "--enable-new-dtags") || !strcmp(a, "--disable-new-dtags") ||
               !strcmp(a, "--no-undefined-version") || !strcmp(a, "--undefined-version") ||
               !strcmp(a, "--copy-dt-needed-entries") || !strcmp(a, "--no-copy-dt-needed-entries") ||
               !strcmp(a, "--fatal-warnings") || !strcmp(a, "--sort-common") ||
               !strcmp(a, "--print-gc-sections") || !strcmp(a, "--no-print-gc-sections") ||
               !strcmp(a, "--no-keep-memory") || !strcmp(a, "-EL") || !strcmp(a, "-EB")) {
      // ignored
    } else if (a[0] == '-' && a[1] && a[1] != '-' && a[1] != 'o' && a[2]) {
      args->data[i--] = format("-%s", a);  // long options may have one dash
    } else if (lenient) {
      if (!warned_linker) {
        warned_linker = true;
        fprintf(stderr, "andoc: warning: ignoring unsupported linker option '%s'\n", a);
      }
    } else {
      drv_error("unrecognized linker option '%s'", a);
    }
  }
}

// -static is accepted with -shared; an executable would need static linking,
// which andoc does not do.
static void check_static(LinkOptions *lo) {
  if (link_static && !lo->shared)
    drv_error("static linking is not supported");
}

// "foo" becomes "foo.exe" / "foo.dll" when it has no extension, as with
// mingw gcc; "foo.bar" is kept.
static char *windows_output_name(char *out, bool dll) {
  char *slash = last_path_sep(out);
  if (strchr(slash ? slash + 1 : out, '.'))
    return out;
  return format("%s%s", out, dll ? ".dll" : ".exe");
}

// The cc driver's link for the Windows targets: no sysroot; the runtime
// archive and the import lists of the system DLLs come from lib/x86_64-windows/.
static bool own_library(char *input);
static int link_cc_windows(LinkOptions *lo, StringArray *resolved) {
  (void)resolved;
  bool std_start = !opt_nostdlib && !opt_nostartfiles;
  bool std_libs = !opt_nostdlib;
  lo->output = windows_output_name(opt_output ? opt_output : (lo->shared ? "a.dll" : "a.exe"),
                                   lo->shared);
  char *rt_dir = path_join(andoc_resource_dir, format("lib/%s", rt_subdir()));
  // The import lists (.def) live in lib/x86_64-windows for both flavours.
  char *def_dir = path_join(andoc_resource_dir, "lib/x86_64-windows");
  if (std_libs) {
    strarray_push(&lo->lib_paths, rt_dir);
    if (target.posix)
      strarray_push(&lo->lib_paths, def_dir);
  }
  StringArray inputs = {0};
  lo->no_startfiles = !std_start;
  for (int i = 0; i < lo->inputs.len; i++) {
    char *in = lo->inputs.data[i];
    // The POSIX layer is one library: libpthread, libm, libdl, librt and
    // libc are all in libandoc_posix.a.
    if (target.posix && (!strcmp(in, "-lpthread") || !strcmp(in, "-lm") || !strcmp(in, "-ldl") ||
                         !strcmp(in, "-lrt") || !strcmp(in, "-lc")))
      continue;
    if (std_libs && own_library(in))
      continue;
    strarray_push(&inputs, in);
  }
  // The C++ library and runtime, as on the other targets (see link_cc).
  char *cxxlibs[] = {path_join(rt_dir, "libandocstd.a"), path_join(rt_dir, "libandocxx.a")};
  for (int i = 0; std_libs && i < 2; i++)
    if (file_exists(cxxlibs[i]))
      strarray_push(&inputs, cxxlibs[i]);
  if (std_libs && target.posix) {
    // libandoc_posix.a holds the C library, the POSIX calls and the startup
    // (mainCRTStartup); its own _setjmp/longjmp members come from
    // runtime/windows/setjmp.c. Then the system DLLs it imports from.
    char *rt = path_join(rt_dir, "libandoc_posix.a");
    if (!file_exists(rt))
      drv_error("the POSIX runtime is missing (%s); run 'make rt'", rt);
    strarray_push(&inputs, rt);
    if (!opt_nodefaultlibs) {
      strarray_push(&inputs, "-lucrtbase");
      strarray_push(&inputs, "-lkernel32");
      strarray_push(&inputs, "-ladvapi32");
      if (file_exists(path_join(def_dir, "user32.def")))
        strarray_push(&inputs, "-luser32");
      // gdi32 for BX, the built-in X server (bx_host.c, linked into
      // programs that use sockets); only the names referenced are imported
      if (file_exists(path_join(def_dir, "gdi32.def")))
        strarray_push(&inputs, "-lgdi32");
      // sockets and name resolution of the POSIX layer (net_*.c); only the
      // names it references are imported
      if (file_exists(path_join(def_dir, "ws2_32.def")))
        strarray_push(&inputs, "-lws2_32");
      if (file_exists(path_join(def_dir, "iphlpapi.def")))
        strarray_push(&inputs, "-liphlpapi");
    }
  } else if (std_libs) {
    // The runtime archive holds the startup functions as separate members;
    // the linker pulls the one the entry point needs. andoc_setjmp.def comes
    // before ucrtbase.def so _setjmp/longjmp bind to msvcrt.dll.
    char *rt = path_join(rt_dir, "libandoc_rt.a");
    if (file_exists(rt))
      strarray_push(&inputs, rt);
    if (!opt_nodefaultlibs) {
      strarray_push(&inputs, "-landoc_setjmp");
      strarray_push(&inputs, "-lucrtbase");
      strarray_push(&inputs, "-lkernel32");
      // user32 and gdi32 as mingw does; only referenced names are imported
      if (file_exists(path_join(rt_dir, "user32.def")))
        strarray_push(&inputs, "-luser32");
      if (file_exists(path_join(rt_dir, "gdi32.def")))
        strarray_push(&inputs, "-lgdi32");
    }
  }
  lo->inputs = inputs;
  return link_main(lo);
}

// The libraries of gcc's and clang's C++ and support functions. andoc's own
// take their place, and are linked in any case.
static bool own_library(char *input) {
  static char *names[] = {"-lstdc++", "-lstdc++fs", "-lsupc++", "-lc++", "-lc++abi", "-lc++_shared", "-lc++_static",
                          "-lgcc", "-lgcc_s", "-lgcc_eh", "-lunwind"};
  for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++)
    if (!strcmp(input, names[i]))
      return true;
  return false;
}

// Link with the cc driver's defaults (crt files, default libraries).
static int link_cc(StringArray *resolved) {
  LinkOptions lo;
  memset(&lo, 0, sizeof(lo));
  lo.output = opt_output ? opt_output : "a.out";
  lo.page_size = 0x10000;
  ld_parse(&lo, resolved, true);
  if (target.os == OS_WINDOWS)
    return link_cc_windows(&lo, resolved);   // -static/-pie are no-ops there
  check_static(&lo);
  lo.allow_undefined = lo.shared;

  bool android = target.os == OS_ANDROID;
  bool exec = !lo.shared;
  bool std_start = exec && !opt_nostdlib && !opt_nostartfiles;
  bool std_libs = !opt_nostdlib;

  StringArray sysdirs = {0};
  sysroot_lib_dirs(&sysdirs);
  if (std_libs)
    for (int i = 0; i < sysdirs.len; i++)
      strarray_push(&lo.lib_paths, sysdirs.data[i]);
  if (std_libs && gcc_lib_dir())
    strarray_push(&lo.lib_paths, gcc_lib_dir());

  char *rt_dir = path_join(andoc_resource_dir, format("lib/%s", rt_subdir()));
  StringArray inputs = {0};

  if (std_start) {
    if (android) {
      char *crt = path_join(rt_dir, "crtbegin_dynamic.o");
      if (!file_exists(crt))
        drv_error("cannot link executables for Android without crt objects");
      strarray_push(&inputs, crt);
    } else {
      char *crt1 = find_in_dirs(&sysdirs, "Scrt1.o");
      char *crti = find_in_dirs(&sysdirs, "crti.o");
      if (!crt1)
        drv_error("cannot find Scrt1.o");
      if (!crti)
        drv_error("cannot find crti.o");
      strarray_push(&inputs, crt1);
      strarray_push(&inputs, crti);
    }
  }

  for (int i = 0; i < lo.inputs.len; i++)
    if (!std_libs || !own_library(lo.inputs.data[i]))
      strarray_push(&inputs, lo.inputs.data[i]);

  if (std_libs) {
    // The C++ library, compiled for this C library, then the C++ runtime,
    // which C code may use too (_Unwind_Backtrace). Neither has names of the
    // C library. They are not exported: other libraries in the process have
    // their own, or those of another compiler.
    char *cxxlibs[] = {path_join(rt_dir, android ? "libandocstd.a" : "libandocstd_gnu.a"),
                       path_join(rt_dir, "libandocxx.a")};
    for (int i = 0; i < 2; i++)
      if (file_exists(cxxlibs[i])) {
        strarray_push(&inputs, cxxlibs[i]);
        strarray_push(&lo.hidden_libs, cxxlibs[i]);
      }
    char *rt = path_join(rt_dir, "libandoc_rt.a");
    if (file_exists(rt)) {
      strarray_push(&inputs, rt);
      strarray_push(&lo.hidden_libs, rt);
    }
    // C23 functions: a member is used only when the C library lacks its names
    char *c23 = path_join(rt_dir, android ? "libandoc_c23.a" : "libandoc_c23_gnu.a");
    if (file_exists(c23)) {
      strarray_push(&inputs, c23);
      strarray_push(&lo.hidden_libs, c23);
    }
  }

  if (std_libs && !opt_nodefaultlibs) {
    if (opt_pthread && !android)
      strarray_push(&inputs, "-lpthread");
    strarray_push(&inputs, "-lc");
    strarray_push(&inputs, "-lm");
    if (android)
      strarray_push(&inputs, "-ldl");
  }

  if (std_start) {
    if (android) {
      char *crtend = path_join(rt_dir, "crtend_android.o");
      if (file_exists(crtend))
        strarray_push(&inputs, crtend);
    } else {
      char *crtn = find_in_dirs(&sysdirs, "crtn.o");
      if (!crtn)
        drv_error("cannot find crtn.o");
      strarray_push(&inputs, crtn);
    }
  }

  lo.inputs = inputs;
  if (exec) {
    if (!lo.entry)
      lo.entry = "_start";
    if (!lo.dynamic_linker)
      lo.dynamic_linker = default_dynamic_linker();
  }
  return link_main(&lo);
}

//
// Temporary objects for compile-and-link
//

static void cleanup_temps(void) {
  if (getpid() != owner_pid)
    return;  // only the driver process owns the temporary files
  for (int i = 0; i < temp_files.len; i++)
    unlink(temp_files.data[i]);
  if (temp_dir)
    rmdir(temp_dir);
}

static char *make_temp_dir(char *output) {
#ifdef _WIN32
  char *base = getenv("TEMP");
  if (!base || !*base)
    base = getenv("TMP");
  if (!base || !*base || access(base, 2) != 0)
    base = dirname_of(output ? output : "a.out");
  char *dir = NULL;
  for (int tries = 0; tries < 100 && !dir; tries++) {
    char *t = format("%s/andoc-%d-%d-XXXXXX", base, (int)getpid(), tries);
    if (_mktemp(t) && _mkdir(t) == 0)
      dir = t;
  }
#else
  char *base = getenv("TMPDIR");
  if (!base || !*base)
    base = "/tmp";
  if (access(base, W_OK | X_OK) != 0)
    base = dirname_of(output ? output : "a.out");
  char *dir = mkdtemp(format("%s/andoc-XXXXXX", base));
#endif
  if (!dir)
    drv_error("cannot create a temporary directory in '%s'", base);
  temp_dir = dir;
  if (!temp_cleanup_registered) {
    temp_cleanup_registered = true;
    atexit(cleanup_temps);
  }
  return dir;
}

//
// Dependency files (-M, -MD)
//

// Escape a path for a make rule: spaces and '#' get a backslash, '$' is doubled.
static char *dep_escape(char *s) {
  ByteBuf b = {0};
  for (char *p = s; *p; p++) {
    if (*p == '$') {
      buf_write(&b, "$$", 2);
    } else {
      if (*p == ' ' || *p == '#' || *p == '\t')
        buf_u8(&b, '\\');
      buf_u8(&b, (uint8_t)*p);
    }
  }
  buf_u8(&b, 0);
  return (char *)b.data;
}

static void write_deps(char *src, char *dep_path, char *default_target) {
  FILE *fp = stdout;
  if (dep_path) {
    fp = fopen(dep_path, "w");
    if (!fp)
      drv_error("cannot open dependency file '%s'", dep_path);
  }

  if (dep_targets.len == 0) {
    fprintf(fp, "%s:", dep_escape(default_target));
  } else {
    for (int i = 0; i < dep_targets.len; i++)
      fprintf(fp, "%s%s", i ? " " : "", dep_targets.data[i]);
    fputc(':', fp);
  }
  fprintf(fp, " %s", dep_escape(src));

  for (int i = 0; i < included_files.len; i++) {
    char *f = included_files.data[i];
    if (!strcmp(f, src))
      continue;
    if (opt_dep_nosys && is_system_header(f))
      continue;
    fprintf(fp, " \\\n  %s", dep_escape(f));
  }
  fputc('\n', fp);

  if (opt_dep_phony) {
    for (int i = 0; i < included_files.len; i++) {
      char *f = included_files.data[i];
      if (!strcmp(f, src) || (opt_dep_nosys && is_system_header(f)))
        continue;
      fprintf(fp, "\n%s:\n", dep_escape(f));
    }
  }

  if (dep_path)
    fclose(fp);
}

//
// Compilation (runs in a forked child, so global state starts fresh)
//

// Put the -include files in front of the main token list. Each one becomes
// `#include "FILE"` tokens; the EOF of the snippet is dropped.
static Token *join_tokens(Token *first, Token *rest) {
  if (first->kind == TK_EOF)
    return rest;
  Token *t = first;
  while (t->next->kind != TK_EOF)
    t = t->next;
  t->next = rest;
  return first;
}

static void apply_std(void) {
  opt_c_version = 201112;
  if (!opt_std || strstr(opt_std, "++"))
    return;
  static struct {
    char *name;
    char *version;  // NULL: __STDC_VERSION__ undefined
    bool strict;
  } table[] = {
    {"c89", NULL, true},          {"c90", NULL, true},          {"iso9899:1990", NULL, true},
    {"iso9899:199409", NULL, true}, {"gnu89", NULL, false},     {"gnu90", NULL, false},
    {"c99", "199901L", true},     {"c9x", "199901L", true},     {"iso9899:1999", "199901L", true},
    {"iso9899:199x", "199901L", true}, {"gnu99", "199901L", false}, {"gnu9x", "199901L", false},
    {"c11", "201112L", true},     {"c1x", "201112L", true},     {"iso9899:2011", "201112L", true},
    {"gnu11", "201112L", false},  {"gnu1x", "201112L", false},
    {"c17", "201710L", true},     {"c18", "201710L", true},     {"iso9899:2017", "201710L", true},
    {"iso9899:2018", "201710L", true}, {"gnu17", "201710L", false}, {"gnu18", "201710L", false},
    {"c2x", "202311L", true},     {"c23", "202311L", true},     {"gnu2x", "202311L", false},
    {"gnu23", "202311L", false},
  };
  for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
    if (!strcmp(table[i].name, opt_std)) {
      opt_c_version = table[i].version ? atoi(table[i].version) : 199000;
      if (opt_c_version >= 202311) {
        // Annex F conformance is not claimed (docs/C23.md); 0 keeps glibc's
        // stdc-predef.h from claiming it.
        undef_macro("__STDC_IEC_559__");
        define_macro("__GCC_IEC_559", "0");
      }
      if (table[i].version)
        define_macro("__STDC_VERSION__", table[i].version);
      else
        undef_macro("__STDC_VERSION__");
      if (table[i].strict && !fp_contract)
        opt_fp_contract = false;
      if (table[i].strict)
        define_macro("__STRICT_ANSI__", "1");
      else
        undef_macro("__STRICT_ANSI__");
      return;
    }
  }
  drv_error("unknown C standard '%s'", opt_std);
}

// opt_cxx_version for -std=, C++17 by default. A C standard is ignored: build
// systems pass one set of flags for both languages.
static int cxx_std(void) {
  static struct {
    char *name;
    int version;
  } table[] = {
    {"c++98", 201103}, {"c++03", 201103}, {"c++11", 201103}, {"c++0x", 201103}, {"c++14", 201402},
    {"c++1y", 201402}, {"c++17", 201703}, {"c++1z", 201703}, {"c++20", 202002}, {"c++2a", 202002},
    {"c++23", 202002}, {"c++2b", 202002},   // as far as andoc++ goes
  };
  if (!opt_std || !strstr(opt_std, "++"))
    return 201703;
  char *name = startswith(opt_std, "gnu") ? format("c%s", opt_std + 3) : opt_std;
  for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++)
    if (!strcmp(table[i].name, name))
      return table[i].version;
  drv_error("unknown C++ standard '%s'", opt_std);
}

static void cxx_macros(void) {
  static struct {
    char *name;
    char *value;
    int since;
  } table[] = {
    {"__ANDOC__", "1", 0}, {"__GNUG__", "11", 0}, {"_GNU_SOURCE", "1", 0}, {"__GXX_WEAK__", "1", 0}, {"__GXX_RTTI", "1", 0},
    {"__GXX_EXPERIMENTAL_CXX0X__", "1", 0}, {"__GXX_ABI_VERSION", "1018", 0},
    {"__STDCPP_DEFAULT_NEW_ALIGNMENT__", "16", 0}, {"__STDCPP_THREADS__", "1", 0},
    {"__cpp_rtti", "199711L", 0}, {"__cpp_unicode_characters", "200704L", 0},
    {"__cpp_raw_strings", "200710L", 0}, {"__cpp_unicode_literals", "200710L", 0},
    {"__cpp_user_defined_literals", "200809L", 0}, {"__cpp_threadsafe_static_init", "200806L", 0},
    {"__cpp_range_based_for", "200907L", 0}, {"__cpp_static_assert", "200410L", 0}, {"__cpp_decltype", "200707L", 0},
    {"__cpp_attributes", "200809L", 0}, {"__cpp_rvalue_references", "200610L", 0},
    {"__cpp_initializer_lists", "200806L", 0}, {"__cpp_delegating_constructors", "200604L", 0},
    {"__cpp_nsdmi", "200809L", 0}, {"__cpp_inheriting_constructors", "200802L", 0},
    {"__cpp_ref_qualifiers", "200710L", 0}, {"__cpp_alias_templates", "200704L", 0},
    {"__cpp_variadic_templates", "200704L", 0}, {"__cpp_lambdas", "200907L", 0}, {"__cpp_constexpr", "200704L", 0},
    {"__cpp_binary_literals", "201304L", 201402}, {"__cpp_digit_separators", "201309L", 201402},
    {"__cpp_decltype_auto", "201304L", 201402}, {"__cpp_return_type_deduction", "201304L", 201402},
    {"__cpp_aggregate_nsdmi", "201304L", 201402}, {"__cpp_variable_templates", "201304L", 201402},
    {"__cpp_init_captures", "201304L", 201402}, {"__cpp_generic_lambdas", "201304L", 201402},
    {"__cpp_sized_deallocation", "201309L", 201402}, {"__cpp_inline_variables", "201606L", 201703},
    {"__cpp_nested_namespace_definitions", "201411L", 201703}, {"__cpp_if_constexpr", "201606L", 201703},
    {"__cpp_fold_expressions", "201603L", 201703}, {"__cpp_structured_bindings", "201606L", 201703},
    {"__cpp_guaranteed_copy_elision", "201606L", 201703}, {"__cpp_noexcept_function_type", "201510L", 201703},
    {"__cpp_aggregate_bases", "201603L", 201703}, {"__cpp_deduction_guides", "201703L", 201703},
    {"__cpp_constexpr", "201304L", 201402}, {"__cpp_constexpr", "201603L", 201703},
    {"__cpp_hex_float", "201603L", 201402}, {"__cpp_inheriting_constructors", "201511L", 201402},
    {"__cpp_aligned_new", "201606L", 201703}, {"__cpp_capture_star_this", "201603L", 201703},
    {"__cpp_enumerator_attributes", "201411L", 201703}, {"__cpp_namespace_attributes", "201411L", 201703},
    {"__cpp_nontype_template_args", "201411L", 201703}, {"__cpp_nontype_template_parameter_auto", "201606L", 201703},
    {"__cpp_template_auto", "201606L", 201703}, {"__cpp_template_template_args", "201611L", 201703},
    {"__cpp_range_based_for", "201603L", 201703}, {"__cpp_static_assert", "201411L", 201703},
    {"__cpp_unicode_characters", "201411L", 201703}, {"__cpp_variadic_using", "201611L", 201703},
    {"__cpp_char8_t", "201811L", 202002}, {"__GCC_ATOMIC_CHAR8_T_LOCK_FREE", "2", 202002},
    {"__cpp_concepts", "202002L", 202002}, {"__cpp_impl_three_way_comparison", "201907L", 202002},
    {"__cpp_conditional_explicit", "201806L", 202002}, {"__cpp_designated_initializers", "201707L", 202002},
    {"__cpp_constinit", "201907L", 202002}, {"__cpp_generic_lambdas", "201707L", 202002},
    // pybind11 and nanobind ask which standard library an extension is built
    // with, to share types only with others of the same. nanobind knows no name
    // but libc++'s; its tag becomes "_libcpp_abi_andocxx".
    {"PYBIND11_BUILD_ABI", "\"_andocxx\"", 0},
    {"_LIBCPP_ABI_VERSION", "_andocxx", 0},
  };
  undef_macro("__STDC_VERSION__");
  undef_macro("__GNUC_STDC_INLINE__");
  define_macro("__cplusplus", format("%dL", opt_cxx_version));
  // C++ projects refuse older compilers, or work around their bugs.
  undef_macro("__GNUC__");
  undef_macro("__GNUC_MINOR__");
  undef_macro("__GNUC_PATCHLEVEL__");
  define_macro("__GNUC__", "11");
  define_macro("__GNUC_MINOR__", "4");
  define_macro("__GNUC_PATCHLEVEL__", "0");
  if (opt_exceptions) {
    define_macro("__EXCEPTIONS", "1");
    define_macro("__cpp_exceptions", "199711L");
  }
  if (opt_std && startswith(opt_std, "c++"))
    define_macro("__STRICT_ANSI__", "1");
  for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++)
    if (opt_cxx_version >= table[i].since)
      define_macro(table[i].name, table[i].value);
}

// The C++ library's headers come before the C library's, after -isystem.
static void add_cxx_include_dir(void) {
  strarray_push(&system_include_paths, NULL);
  char **d = system_include_paths.data;
  int at = opt_isystem.len;
  memmove(d + at + 1, d + at, sizeof(char *) * (system_include_paths.len - 1 - at));
  d[at] = path_join(andoc_resource_dir, "include/c++");
  system_header_dirs = system_include_paths;
}

// Global state, set up in this order inside each compile.
static void setup_compiler(Lang lang) {
  if (lang == LANG_CXX) {
    opt_cxx_version = cxx_std();
    opt_unwind_tables = true;
  }
  opt_fp_contract = !fp_contract || !strcmp(fp_contract, "fast");
  init_types();
  init_macros();
  if (lang == LANG_CXX) {
    cxx_macros();
    if (!opt_nostdinc && !opt_nostdincxx)
      add_cxx_include_dir();
  }
  else
    apply_std();
  for (int i = 0; i < nmacro_ops; i++) {
    MacroOp *m = &macro_ops[i];
    switch (m->kind) {
    case MO_DEFINE:
      define_macro(m->name, m->value);
      break;
    case MO_UNDEF:
      undef_macro(m->name);
      break;
    case MO_RAW:  // function-like -D: run it as a #define line
      preprocess(tokenize_buffer("<command-line>", format("#define %s %s\n", m->name, m->value)));
      break;
    case MO_IMACROS: {
      Token *t = tokenize_file(m->name);
      if (!t)
        drv_error("%s: No such file or directory", m->name);
      preprocess(t);  // only its macro definitions are kept
      break;
    }
    }
  }
}

static ObjFile *new_object(Job *j) {
  return obj_new(target.arch == ARCH_ARM64 ? EM_AARCH64 : EM_X86_64, j->src);
}

// Assembles text, which is what the file name holds after preprocessing.
static void assemble_now(Job *j, char *text, char *name) {
  if (j->stage != STAGE_OBJ && j->stage != STAGE_SYNTAX)
    return;
  ObjFile *o = new_object(j);
  Asm *as = asm_of(o);
  for (int i = 0; i < asm_defsyms.len; i++)
    asm_text(as, asm_defsyms.data[i], (AsmWhere){.file = "<command-line>", .line = 1});
  asm_text(as, text, (AsmWhere){.file = name, .line = 1});
  asm_finish(as);
  if (j->stage == STAGE_OBJ)
    elf_write_object(o, j->out);
}

static void compile_now(Job *j) {
  setup_compiler(j->lang);

  if (j->lang == LANG_ASM) {
    char *text = asm_read_file(j->src);
    if (!text)
      drv_error("%s: cannot read file", j->src);
    assemble_now(j, text, strcmp(j->src, "-") ? j->src : "<stdin>");
    return;
  }
  if (j->lang == LANG_ASM_CPP) {
    opt_pp_asm = true;
    define_macro("__ASSEMBLER__", "1");
  }

  Token *tok;
  if (!strcmp(j->src, "-")) {
    size_t len = 0;
    char *c = read_file_contents("-", &len);
    if (!c)
      drv_error("cannot read standard input");
    base_file = "<stdin>";
    tok = tokenize_buffer("<stdin>", c);
  } else {
    base_file = j->src;
    tok = tokenize_file(j->src);
    if (!tok)
      drv_error("%s: cannot read file", j->src);
  }

  for (int i = forced_includes.len - 1; i >= 0; i--) {
    Token *inc = tokenize_buffer("<command-line>", format("#include \"%s\"\n", forced_includes.data[i]));
    tok = join_tokens(inc, tok);
  }

  opt_preprocess_only = j->stage == STAGE_PP;
  tok = preprocess(tok);
  if (j->dep)
    write_deps(j->src, j->dep_path, j->dep_target);
  if (opt_dep_only)
    return;

  if (j->stage == STAGE_PP) {
    FILE *fp = stdout;
    if (j->out) {
      fp = fopen(j->out, "w");
      if (!fp)
        drv_error("%s: cannot open output file", j->out);
    }
    if (opt_dM)
      dump_macros(fp);
    else
      print_tokens_ex(fp, tok, !opt_P);
    fflush(fp);
    if (fp != stdout)
      fclose(fp);
    return;
  }

  if (j->lang == LANG_ASM_CPP) {
    ByteBuf b = {0};
    tokens_text(&b, tok, true);
    buf_u8(&b, 0);
    assemble_now(j, (char *)b.data, base_file);
    return;
  }

  Obj *prog = j->lang == LANG_CXX ? cxx_parse(tok) : parse(tok);
  if (j->stage == STAGE_SYNTAX)
    return;

  ObjFile *o = new_object(j);
  for (TopAsm *a = top_asms; a; a = a->next)
    asm_text(asm_of(o), a->tok->str, (AsmWhere){.tok = a->tok});
  codegen(prog, o);
  if (asm_used(o))
    asm_finish(asm_of(o));
  elf_write_object(o, j->out);
}

#ifdef JOB_RERUNS_ANDOC
// The driver runs itself again with the same arguments, and ANDOC_JOB /
// ANDOC_JOB_OUT tell that child which job to compile and where its output
// goes (see job_child in the compile loop).
static int orig_argc;
static char **orig_argv;

static void set_job_env(char *job, char *out) {
#ifdef _WIN32
  _putenv(format("ANDOC_JOB=%s", job));
  _putenv(format("ANDOC_JOB_OUT=%s", out));
#else
  setenv("ANDOC_JOB", job, 1);
  setenv("ANDOC_JOB_OUT", out, 1);
#endif
}
#endif

#ifdef _WIN32
// One argument quoted for the Windows command line (the C runtime's rules:
// backslashes are literal except before a quote).
static char *win_quote(char *s) {
  if (*s && !strpbrk(s, " \t\n\v\""))
    return s;
  ByteBuf b = {0};
  buf_u8(&b, '"');
  for (char *p = s;; p++) {
    int nbs = 0;
    while (*p == '\\') {
      p++;
      nbs++;
    }
    if (!*p) {
      for (int i = 0; i < 2 * nbs; i++)
        buf_u8(&b, '\\');
      break;
    }
    if (*p == '"') {
      for (int i = 0; i < 2 * nbs + 1; i++)
        buf_u8(&b, '\\');
    } else {
      for (int i = 0; i < nbs; i++)
        buf_u8(&b, '\\');
    }
    buf_u8(&b, (uint8_t)*p);
  }
  buf_u8(&b, '"');
  buf_u8(&b, 0);
  return (char *)b.data;
}
#endif

#ifdef JOB_RERUNS_ANDOC
// Compile one job in a child process; exit(1) if it fails.
static void compile_job(Job *j, int index) {
  fflush(NULL);
  char exe[PATH_MAX];
  if (!self_exe_path(exe, sizeof(exe)))
    snprintf(exe, sizeof(exe), "%s", prog_path);
  set_job_env(format("%d", index), j->out ? j->out : "");
#ifdef _WIN32
  char **av = xcalloc(orig_argc + 1, sizeof(char *));
  for (int i = 0; i < orig_argc; i++)
    av[i] = win_quote(orig_argv[i]);
  intptr_t status = _spawnv(_P_WAIT, exe, (const char *const *)av);
  int err = status == -1 ? errno : 0;
#else
  pid_t pid;
  int status = 0;
  int err = posix_spawn(&pid, exe, NULL, NULL, orig_argv, environ);
  while (!err && waitpid(pid, &status, 0) < 0)
    if (errno != EINTR)
      drv_error("waitpid failed");
  if (!err && WIFSIGNALED(status))
    drv_error("internal error: compilation of '%s' was killed by signal %d", j->src, WTERMSIG(status));
#endif
  set_job_env("", "");
  if (err)
    drv_error("cannot run '%s' to compile '%s': %s", exe, j->src, strerror(err));
  if (status != 0)
    exit(1);
}
#else
// Compile one job in a child process; exit(1) if it fails.
static void compile_job(Job *j, int index) {
  (void)index;
  fflush(NULL);
  pid_t pid = fork();
  if (pid < 0)
    drv_error("fork failed");
  if (pid == 0) {
    compile_now(j);
    fflush(NULL);
    _exit(0);
  }
  int status = 0;
  while (waitpid(pid, &status, 0) < 0)
    if (errno != EINTR)
      drv_error("waitpid failed");
  if (WIFSIGNALED(status))
    drv_error("internal error: compilation of '%s' was killed by signal %d", j->src, WTERMSIG(status));
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
    exit(1);
}
#endif

//
// The language standard for -x and input files
//

static void set_lang(char *lang) {
  if (!strcmp(lang, "none")) {
    opt_lang = -1;
  } else if (!strcmp(lang, "c")) {
    opt_lang = LANG_C;
  } else if (!strcmp(lang, "assembler")) {
    opt_lang = LANG_ASM;
  } else if (!strcmp(lang, "assembler-with-cpp")) {
    opt_lang = LANG_ASM_CPP;
  } else if (!strcmp(lang, "c++") || !strcmp(lang, "c++-cpp-output")) {
    opt_lang = LANG_CXX;
  } else if (!strcmp(lang, "c-header")) {
    drv_error("precompiled headers are not supported");
  } else {
    drv_error("language '%s' is not supported by andoc", lang);
  }
}

static bool is_cxx_name(char *name) {
  static char *exts[] = {".cc", ".cpp", ".cxx", ".C", ".c++", ".cp", ".CPP", ".ii"};
  for (size_t i = 0; i < sizeof(exts) / sizeof(*exts); i++)
    if (endswith(name, exts[i]))
      return true;
  return false;
}

static void add_input(char *name) {
  int lang = opt_lang >= 0 ? opt_lang : endswith(name, ".s") ? LANG_ASM
             : endswith(name, ".S") || endswith(name, ".sx") ? LANG_ASM_CPP
             : is_cxx_name(name) ? LANG_CXX
             : endswith(name, ".c") || endswith(name, ".i") || !strcmp(name, "-") ? (cxx_driver ? LANG_CXX : LANG_C) : -1;
  if (lang >= 0) {
    strarray_push(&sources, name);
    source_langs = realloc(source_langs, sizeof(Lang) * sources.len);
    source_langs[sources.len - 1] = lang;
    strarray_push(&link_args, format("\001%d", sources.len - 1));
    return;
  }
  if (endswith(name, ".h")) {        // -E may still follow
    strarray_push(&headers, name);
    strarray_push(&sources, name);
    source_langs = realloc(source_langs, sizeof(Lang) * sources.len);
    source_langs[sources.len - 1] = cxx_driver ? LANG_CXX : LANG_C;
    return;
  }
  if (endswith(name, ".asm"))
    drv_error("the syntax of .asm files is not supported (%s)", name);
  if (endswith(name, ".m") || endswith(name, ".mm"))
    drv_error("Objective-C is not supported by andoc (%s)", name);
  strarray_push(&link_args, name);  // .o, .a, .so, .so.N and unknown: linker inputs
}

static void add_define(char *spec) {
  char *eq = strchr(spec, '=');
  char *name = eq ? xstrndup(spec, eq - spec) : spec;
  char *val = eq ? eq + 1 : "1";
  if (strchr(name, '('))
    add_macro_op(MO_RAW, name, val);
  else
    add_macro_op(MO_DEFINE, name, val);
}

// A search directory without trailing slashes ("/usr/include/" -> "/usr/include").
static char *norm_dir(char *d) {
  size_t n = strlen(d);
  while (n > 1 && is_path_sep(d[n - 1]))
    n--;
  return n == strlen(d) ? d : xstrndup(d, n);
}

static void cc_parse(StringArray *args);

// -Wp,OPTS: options for the preprocessor. The list is split at commas; -D, -U
// and -I go through cc_parse, -MD/-MMD/-MF take the next item as the
// dependency file, anything else is ignored with a warning.
static void wp_parse(char *list) {
  StringArray items = {0};
  char *p = list;
  for (;;) {
    char *comma = strchr(p, ',');
    size_t n = comma ? (size_t)(comma - p) : strlen(p);
    if (n)
      strarray_push(&items, xstrndup(p, n));
    if (!comma)
      break;
    p = comma + 1;
  }

  for (int i = 0; i < items.len; i++) {
    char *o = items.data[i];
    bool has_next = i + 1 < items.len;
    if (!strcmp(o, "-MD") || !strcmp(o, "-MMD") || !strcmp(o, "-MF")) {
      if (strcmp(o, "-MF")) {
        opt_dep_md = true;
        if (!strcmp(o, "-MMD"))
          opt_dep_nosys = true;
      }
      if (has_next)
        opt_dep_file = items.data[++i];
    } else if (!strcmp(o, "-MP")) {
      opt_dep_phony = true;
    } else if (!strcmp(o, "-D") || !strcmp(o, "-U") || !strcmp(o, "-I")) {
      if (!has_next)
        drv_error("missing argument to '%s' in -Wp", o);
      StringArray pair = {0};
      strarray_push(&pair, o);
      strarray_push(&pair, items.data[++i]);
      cc_parse(&pair);
    } else if (startswith(o, "-D") || startswith(o, "-U") || startswith(o, "-I")) {
      StringArray one = {0};
      strarray_push(&one, o);
      cc_parse(&one);
    } else {
      fprintf(stderr, "andoc: warning: ignoring unsupported option '-Wp,%s'\n", o);
    }
  }
}

// Handle one cc-personality option. Returns when the option is handled.
// -Wa,OPT,...: the options of GNU as that change something here. The others
// (--noexecstack, -mrelax-relocations=yes, -march=...) ask for what andoc does
// anyway or are harmless.
static void wa_parse(char *s) {
  StringArray items = {0};
  for (char *p = strtok(xstrndup(s, strlen(s)), ","); p; p = strtok(NULL, ","))
    strarray_push(&items, p);
  for (int i = 0; i < items.len; i++) {
    char *a = items.data[i];
    if (!strcmp(a, "-I") && i + 1 < items.len)
      strarray_push(&asm_include_paths, items.data[++i]);
    else if (startswith(a, "-I"))
      strarray_push(&asm_include_paths, a + 2);
    else if (!strcmp(a, "--defsym") && i + 1 < items.len)
      strarray_push(&asm_defsyms, items.data[++i]);
  }
}

// Unknown -f, -m and -W options are ignored, so that the flags of a project
// for another compiler do not stop its build. Not so for a build system that
// asks whether an option exists: meson passes -Werror=unknown-warning-option
// for that, and would take a yes for -mavx512f as "write AVX-512 code".
// The options in these lists have the effect that they ask for, if only
// because andoc never does otherwise.
static bool in_list(char *s, char **list, bool prefix) {
  for (; *list; list++)
    if (prefix ? startswith(s, *list) : !strcmp(s, *list))
      return true;
  return false;
}

static bool known_option(char *a) {
  static char *f_options[] = {
    "common", "visibility=", "fp-contract=", "visibility-inlines-hidden", "delete-null-pointer-checks", "fast-math", "associative-math", "cx-limited-range",
    "cx-fortran-rules", "syntax-only", "PIC", "pic", "PIE", "pie", "strict-aliasing", "wrapv", "strict-overflow",
    "omit-frame-pointer", "math-errno", "trapping-math", "signed-zeros", "permissive", "diagnostics-color",
    "color-diagnostics", "gnu89-inline", "signed-char", "function-sections", "data-sections", "asynchronous-unwind-tables",
    "unwind-tables", "exceptions", "stack-check", "lto", "ident", "builtin", "inline", "inline-functions", "unroll-loops",
    "tree-vectorize", "vectorize", "plt", "semantic-interposition", "message-length=", "openmp-simd", NULL};
  // Only the "no-" form is what andoc does.
  static char *f_no_only[] = {"strict-overflow", "lto", "stack-check", "gnu89-inline",
    "openmp-simd", "function-sections", "data-sections", "ident", NULL};
  static char *f_with_value[] = {"visibility=", "fp-contract=", "diagnostics-color=", "message-length=", NULL};
  if (startswith(a, "-W"))
    return diag_known(a);
  if (startswith(a, "-m"))
    return true;   // see setup_isa
  if (!startswith(a, "-f"))
    return true;
  char *f = a + 2;
  bool no = startswith(f, "no-");
  if (!no && in_list(f, f_with_value, true))
    return true;
  return in_list(no ? f + 3 : f, f_options, false) && (no || !in_list(f, f_no_only, false));
}

static StringArray m_opts;   // -m options, for setup_isa
static bool strict_options;  // -Werror=unknown-warning-option

// The processor's features, once the target is known. -march=... counts first,
// wherever it stands.
static void setup_isa(void) {
  static char *m_options[] = {"64", "sse", "sse2", "mmx", "fxsr", "fpmath=sse", "cmodel=small", "tune=generic", "cx16", NULL};
  isa_default();
  for (int first = 1; first >= 0; first--)
    for (int i = 0; i < m_opts.len; i++) {
      char *a = m_opts.data[i];
      if ((startswith(a, "-march=") || startswith(a, "-mcpu=")) != first)
        continue;
      if (!isa_option(a) && !in_list(a + 2, m_options, false) && strict_options)
        drv_error("unknown option '%s'", a);
    }
}

static void cc_parse(StringArray *args) {
  static int unwind_opts;   // which of the three options ask for unwind tables
  bool strict = false;
  for (int i = 0; i < args->len; i++) {
    strict |= !strcmp(args->data[i], "-Werror=unknown-warning-option");
    if (!strcmp(args->data[i], "-shared"))
      opt_exe = false;
  }
  for (int i = 0; i < args->len; i++) {
    char *a = args->data[i];

    if (a[0] != '-' || !strcmp(a, "-")) {
      add_input(a);
      continue;
    }

    if (strict && !known_option(a))
      drv_error("unknown option '%s'", a);
    strict_options = strict;

    // Immediate actions
    if (!strcmp(a, "--version")) show_version = true;
    else if (!strcmp(a, "-dumpversion")) dump_version = true;
    else if (!strcmp(a, "-dumpmachine")) dump_machine = true;
    else if (!strcmp(a, "-print-search-dirs")) print_search_dirs = true;
    else if (startswith(a, "-print-file-name=")) print_file_name = a + 17;
    else if (startswith(a, "-print-prog-name=")) print_prog_name = a + 17;
    else if (!strcmp(a, "-print-libgcc-file-name")) print_libgcc = true;
    else if (!strcmp(a, "--help")) show_help = true;

    // Modes and outputs
    else if (!strcmp(a, "-c")) opt_c = true;
    else if (!strcmp(a, "-E")) opt_E = true;
    else if (!strcmp(a, "-dM")) { opt_dM = true; opt_E = true; }
    else if (!strcmp(a, "-P")) opt_P = true;
    else if (!strcmp(a, "-S")) drv_error("-S is not supported: andoc writes machine code directly");
    else if (!strcmp(a, "-fsyntax-only")) opt_syntax = true;
    else if (!strcmp(a, "-###")) opt_dry_run = true;
    else if (!strcmp(a, "-v")) opt_verbose = true;
    else if (!strcmp(a, "-o")) opt_output = next_value(args, &i);
    else if (!strcmp(a, "-x")) set_lang(next_value(args, &i));
    else if (startswith(a, "-x") && a[2]) set_lang(a + 2);

    // Preprocessor and include paths
    else if (!strcmp(a, "-I")) strarray_push(&include_paths, norm_dir(next_value(args, &i)));
    else if (startswith(a, "-I")) strarray_push(&include_paths, norm_dir(a + 2));
    else if (!strcmp(a, "-iquote")) strarray_push(&quote_include_paths, norm_dir(next_value(args, &i)));
    else if (!strcmp(a, "-isystem")) strarray_push(&opt_isystem, norm_dir(next_value(args, &i)));
    else if (!strcmp(a, "-idirafter")) strarray_push(&opt_idirafter, norm_dir(next_value(args, &i)));
    else if (!strcmp(a, "-include")) strarray_push(&forced_includes, next_value(args, &i));
    else if (!strcmp(a, "-imacros")) add_macro_op(MO_IMACROS, next_value(args, &i), NULL);
    else if (startswith(a, "-D")) add_define(a[2] ? a + 2 : next_value(args, &i));
    else if (startswith(a, "-U")) add_macro_op(MO_UNDEF, a[2] ? a + 2 : next_value(args, &i), NULL);
    else if (!strcmp(a, "-nostdinc")) opt_nostdinc = true;
    else if (!strcmp(a, "-nostdinc++")) opt_nostdincxx = true;
    else if (!strcmp(a, "--sysroot") || !strcmp(a, "-isysroot")) sysroot_opt = next_value(args, &i);
    else if (startswith(a, "--sysroot=")) sysroot_opt = a + 10;
    else if (!strcmp(a, "--embed-dir")) strarray_push(&embed_paths, norm_dir(next_value(args, &i)));
    else if (startswith(a, "--embed-dir=")) strarray_push(&embed_paths, norm_dir(a + 12));
    else if (startswith(a, "-std=")) opt_std = a + 5;
    else if (!strcmp(a, "-ansi")) opt_std = "c90";

    // Target
    else if (!strcmp(a, "--target") || !strcmp(a, "-target")) target_opt = next_value(args, &i);
    else if (startswith(a, "--target=")) target_opt = a + 9;

    // Dependency files
    else if (!strcmp(a, "-M")) opt_dep_only = true;
    else if (!strcmp(a, "-MM")) { opt_dep_only = true; opt_dep_nosys = true; }
    else if (!strcmp(a, "-MD")) opt_dep_md = true;
    else if (!strcmp(a, "-MMD")) { opt_dep_md = true; opt_dep_nosys = true; }
    else if (!strcmp(a, "-MP")) opt_dep_phony = true;
    else if (!strcmp(a, "-MF")) opt_dep_file = next_value(args, &i);
    else if (!strcmp(a, "-MT")) strarray_push(&dep_targets, next_value(args, &i));
    else if (!strcmp(a, "-MQ")) strarray_push(&dep_targets, dep_escape(next_value(args, &i)));

    // Driver-level link options
    else if (!strcmp(a, "-nostdlib")) opt_nostdlib = true;
    else if (!strcmp(a, "-nostartfiles")) opt_nostartfiles = true;
    else if (!strcmp(a, "-nodefaultlibs")) opt_nodefaultlibs = true;
    else if (!strcmp(a, "-pthread")) {
      opt_pthread = true;
      add_macro_op(MO_DEFINE, "_REENTRANT", "1");
    }
    else if (!strcmp(a, "-rdynamic")) strarray_push(&link_args, "--export-dynamic");
    else if (!strcmp(a, "-mwindows")) {
      strarray_push(&link_args, "--subsystem");
      strarray_push(&link_args, "windows");
    }
    else if (!strcmp(a, "-mconsole")) {
      strarray_push(&link_args, "--subsystem");
      strarray_push(&link_args, "console");
    }
    else if (!strcmp(a, "-municode") || !strcmp(a, "-mthreads") || !strcmp(a, "-mdll")) {
      // accepted and ignored
    }
    else if (!strcmp(a, "-shared") || !strcmp(a, "-pie") || !strcmp(a, "-no-pie") ||
             !strcmp(a, "-static") || !strcmp(a, "-s") || !strcmp(a, "-Bsymbolic")) {
      strarray_push(&link_args, a);
    }
    else if (!strcmp(a, "-L") || !strcmp(a, "-l") || !strcmp(a, "-u") || !strcmp(a, "-z")) {
      strarray_push(&link_args, a);
      strarray_push(&link_args, next_value(args, &i));
    }
    else if (startswith(a, "-L") || startswith(a, "-l")) strarray_push(&link_args, a);
    else if (startswith(a, "-Wp,")) wp_parse(a + 4);
    else if (startswith(a, "-Wa,")) wa_parse(a + 4);
    else if (!strcmp(a, "-Xassembler")) wa_parse(next_value(args, &i));
    else if (startswith(a, "-Wl,")) {
      char *p = a + 4;
      while (*p) {
        char *comma = strchr(p, ',');
        size_t n = comma ? (size_t)(comma - p) : strlen(p);
        if (n)
          strarray_push(&link_args, xstrndup(p, n));
        if (!comma)
          break;
        p = comma + 1;
      }
    }
    else if (!strcmp(a, "-Xlinker")) strarray_push(&link_args, next_value(args, &i));

    // Warnings, optimization, debug and code generation options
    else if (!strcmp(a, "-w")) opt_quiet_warnings = true;
    else if (!strcmp(a, "-fcommon")) opt_fcommon = true;
    else if (!strcmp(a, "-fno-common")) opt_fcommon = false;
    else if (!strcmp(a, "-fvisibility=hidden")) opt_visibility_hidden = true;
    else if (!strcmp(a, "-fvisibility=default")) opt_visibility_hidden = false;
    else if (!strcmp(a, "-fvisibility-inlines-hidden")) opt_visibility_inlines_hidden = true;
    else if (!strcmp(a, "-fno-visibility-inlines-hidden")) opt_visibility_inlines_hidden = false;
    else if (!strcmp(a, "-fPIC") || !strcmp(a, "-fpic")) opt_exe = false;
    else if (!strcmp(a, "-fPIE") || !strcmp(a, "-fpie") || !strcmp(a, "-fno-PIC") || !strcmp(a, "-fno-pic"))
      opt_exe = true;
    else if (!strcmp(a, "-fstrict-aliasing")) opt_strict_aliasing = true;
    else if (!strcmp(a, "-fno-strict-aliasing")) opt_strict_aliasing = false;
    else if (!strcmp(a, "-fdelete-null-pointer-checks")) opt_delete_null_checks = true;
    else if (!strcmp(a, "-fno-delete-null-pointer-checks")) opt_delete_null_checks = false;
    else if (!strcmp(a, "-fexceptions")) opt_exceptions = true, unwind_opts |= 1;
    else if (!strcmp(a, "-fnon-call-exceptions")) opt_non_call_exceptions = opt_exceptions = true, unwind_opts |= 1;
    else if (!strcmp(a, "-fno-non-call-exceptions")) opt_non_call_exceptions = false;
    else if (!strcmp(a, "-fno-exceptions")) opt_exceptions = false, unwind_opts &= ~1;
    else if (!strcmp(a, "-funwind-tables")) unwind_opts |= 2;
    else if (!strcmp(a, "-fno-unwind-tables")) unwind_opts &= ~2;
    else if (!strcmp(a, "-fasynchronous-unwind-tables")) unwind_opts |= 4;
    else if (!strcmp(a, "-fno-asynchronous-unwind-tables")) unwind_opts &= ~4;
    else if (!strcmp(a, "-fandoc-eh")) opt_eh_syntax = true;
    else if (!strcmp(a, "-fdump-ir")) opt_dump_ir = true;
    else if (!strcmp(a, "-ffast-math") || !strcmp(a, "-fassociative-math")) {
      opt_fast_math = true;
      opt_cx_limited_range |= !strcmp(a, "-ffast-math");
    }
    else if (!strcmp(a, "-fno-fast-math") || !strcmp(a, "-fno-associative-math")) {
      opt_fast_math = false;
      opt_cx_limited_range &= strcmp(a, "-fno-fast-math") != 0;
    }
    else if (startswith(a, "-ffp-contract=")) fp_contract = a + 14;
    else if (!strcmp(a, "-fcx-limited-range")) opt_cx_limited_range = true;
    else if (!strcmp(a, "-fno-cx-limited-range")) opt_cx_limited_range = false;
    else if (!strcmp(a, "-fcx-fortran-rules")) opt_cx_fortran_rules = true;
    else if (!strcmp(a, "-fno-cx-fortran-rules")) opt_cx_fortran_rules = false;
    else if (startswith(a, "-O")) {
      char *l = a + 2;
      if (!*l) opt_level = 1;
      else if (!strcmp(l, "s") || !strcmp(l, "z")) opt_level = 2;
      else if (!strcmp(l, "fast")) opt_level = 3, opt_fast_math = opt_cx_limited_range = true;
      else if (!strcmp(l, "g")) opt_level = 1;
      else if (isdigit((unsigned char)*l)) opt_level = MIN(atoi(l), 3);
    }
    else if (startswith(a, "-W") || startswith(a, "-pedantic") ||
             !strcmp(a, "-fpermissive"))
      diag_option(a);
    else if (startswith(a, "-stdlib=") || !strcmp(a, "-static-libstdc++") || !strcmp(a, "-static-libgcc") ||
             !strcmp(a, "-shared-libgcc")) {
      // andoc has one C++ library and runtime, always linked statically
    }
    else if (!strcmp(a, "-m32")) drv_error("-m32 is not supported: andoc only builds 64-bit code");
    else if (startswith(a, "-m")) strarray_push(&m_opts, a);
    else if (startswith(a, "-O") || startswith(a, "-g") || startswith(a, "-W") ||
             startswith(a, "-f") || startswith(a, "-pedantic") ||
             startswith(a, "-d") || startswith(a, "-P") || startswith(a, "-B") ||
             startswith(a, "-no-")) {
      // accepted and ignored
    }
    else if (strict)
      drv_error("unknown option '%s'", a);
    else {
      fprintf(stderr, "andoc: warning: ignoring unrecognized option '%s'\n", a);
    }
  }
  opt_unwind_tables = unwind_opts || opt_eh_syntax;
}

//
// Immediate actions (-print-*, -dumpmachine, --version, --help, ...)
//

static void print_immediate(void) {
  if (show_help) {
    fputs("Usage: andoc [options] file...\n"
          "Options:\n"
          "  -c                 Compile to an object file, do not link\n"
          "  -E                 Preprocess only\n"
          "  -fsyntax-only      Check the syntax only\n"
          "  -o FILE            Write output to FILE\n"
          "  -I DIR -D NAME[=VAL] -U NAME -include FILE   Preprocessor options\n"
          "  -shared -L DIR -l LIB -Wl,OPTS -Xlinker OPT  Link options\n"
          "  --target=TRIPLE    Target, e.g. aarch64-linux-android24\n"
          "  --driver-mode=g++  Be andoc++, the C++ driver, whatever this program is called\n"
          "  -v --version -dumpversion -dumpmachine -print-search-dirs\n",
          stdout);
  }
  // Build systems look for a compiler they know here: meson takes the word
  // "clang" and the first number before a space, and picks the options to use by them.
  if (show_version)
    printf("andoc, compatible with clang version " CLANG_COMPAT_VERSION " (AndoC %s)\nTarget: %s\n",
           ANDOC_VERSION, arch_triple());
  if (dump_version)
    printf(CLANG_COMPAT_VERSION "\n");
  if (dump_machine)
    printf("%s\n", arch_triple());
  if (print_search_dirs) {
    StringArray libs = {0};
    sysroot_lib_dirs(&libs);
    printf("install: %s/\n", andoc_resource_dir);
    printf("programs: =%s/bin\n", andoc_resource_dir);
    printf("libraries: =");
    for (int i = 0; i < libs.len; i++)
      printf("%s%s", i ? ":" : "", libs.data[i]);
    printf("\n");
  }
  if (print_file_name) {
    StringArray libs = {0};
    sysroot_lib_dirs(&libs);
    strarray_push(&libs, path_join(andoc_resource_dir, format("lib/%s", rt_subdir())));
    char *p = find_in_dirs(&libs, print_file_name);
    printf("%s\n", p ? p : print_file_name);
  }
  if (print_prog_name) {
    char *p = path_join(andoc_resource_dir, format("bin/%s", print_prog_name));
    printf("%s\n", file_exists(p) ? p : print_prog_name);
  }
  if (print_libgcc)
    printf("%s\n", path_join(andoc_resource_dir, format("lib/%s/libandoc_rt.a", rt_subdir())));
}

static void print_verbose(void) {
  fprintf(stderr, "andoc version %s (%s)\n", ANDOC_VERSION, arch_triple());
  fprintf(stderr, "resource directory: %s\n", andoc_resource_dir);
  fprintf(stderr, "#include \"...\" search starts here:\n");
  for (int i = 0; i < quote_include_paths.len; i++)
    fprintf(stderr, " %s\n", quote_include_paths.data[i]);
  fprintf(stderr, "#include <...> search starts here:\n");
  for (int i = 0; i < include_paths.len; i++)
    fprintf(stderr, " %s\n", include_paths.data[i]);
  for (int i = 0; i < system_include_paths.len; i++)
    fprintf(stderr, " %s\n", system_include_paths.data[i]);
  fprintf(stderr, "End of search list.\n");
}

//
// The cc personality
//

static int cc_main(StringArray *raw) {
  StringArray args = {0};
  expand_responses(raw, &args);
  cc_parse(&args);
  setup_target();
  setup_isa();
  resolve_sysroot();

  if (show_help || show_version || dump_version || dump_machine || print_search_dirs ||
      print_file_name || print_prog_name || print_libgcc) {
    print_immediate();
    return 0;
  }

  bool compile_only = opt_c || opt_E || opt_syntax || opt_dep_only;
  if (headers.len && !opt_E && !opt_syntax && !opt_dep_only)
    drv_error("precompiled headers are not supported (%s)", headers.data[0]);
  bool link = !compile_only;

  if (sources.len == 0 && (!link || link_args.len == 0))
    drv_error("no input files");
  if (opt_output && sources.len > 1 && !link)
    drv_error("cannot specify -o with -c, -S, -E or -M with multiple files");
  for (int i = 0; i < sources.len; i++) {
    char *s = sources.data[i];
    if (strcmp(s, "-") && access(s, R_OK) != 0)
      drv_error("%s: No such file or directory", s);
  }

  setup_include_paths();
  system_header_dirs = system_include_paths;
  if (opt_verbose)
    print_verbose();

  // A re-run of the driver that compiles one job (see compile_job).
  char *job_env = getenv("ANDOC_JOB");
  int job_child = job_env && *job_env ? atoi(job_env) : -1;

  char *tmp_dir = NULL;
  if (link && sources.len > 0 && !opt_dry_run && job_child < 0)
    tmp_dir = make_temp_dir(opt_output);

  char **objs = xcalloc(sources.len + 1, sizeof(char *));
  for (int i = 0; i < sources.len; i++) {
    char *src = sources.data[i];
    char *obj = NULL;
    if (opt_c)
      obj = opt_output ? opt_output : format("%s.o", strip_ext(basename_of(strcmp(src, "-") ? src : "a")));
    else if (link)
      obj = tmp_dir ? format("%s/%d.o", tmp_dir, i) : format("<tmp>/%d.o", i);  // <tmp>: -### only
    objs[i] = obj;
    if (link && !opt_dry_run && job_child < 0)
      strarray_push(&temp_files, obj);
  }

  for (int i = 0; i < sources.len; i++) {
    char *src = sources.data[i];
    Job j = {0};
    j.src = src;
    j.lang = source_langs[i];
    j.stage = opt_E ? STAGE_PP : opt_syntax ? STAGE_SYNTAX : STAGE_OBJ;
    j.out = opt_E ? opt_output : (opt_c || link) ? objs[i] : NULL;
    j.dep = opt_dep_only || opt_dep_md;
    if (j.dep) {
      if (opt_dep_file)
        j.dep_path = opt_dep_file;
      else if (opt_dep_only && opt_output)  // -M -o FILE: the rule goes to FILE
        j.dep_path = opt_output;
      else if (opt_dep_md)
        j.dep_path = format("%s.d", (opt_c && opt_output) ? strip_ext(opt_output)
                                                          : strip_ext(basename_of(src)));
    }
    j.dep_target = opt_c && objs[i] ? objs[i] : format("%s.o", strip_ext(basename_of(src)));

    if (opt_dry_run) {
      fprintf(stderr, " andoc%s%s%s %s%s%s\n", opt_E ? " -E" : "", opt_c ? " -c" : "",
              opt_syntax ? " -fsyntax-only" : "", src, j.out ? " -o " : "", j.out ? j.out : "");
      continue;
    }
    if (job_child >= 0) {
      if (i != job_child)
        continue;
      char *out = getenv("ANDOC_JOB_OUT");
      j.out = out && *out ? out : NULL;
      compile_now(&j);
      fflush(NULL);
      return 0;
    }
    compile_job(&j, i);
  }

  if (!link)
    return 0;

  StringArray resolved = {0};
  for (int i = 0; i < link_args.len; i++) {
    char *s = link_args.data[i];
    if (s[0] == '\001')
      s = objs[atoi(s + 1)];
    strarray_push(&resolved, s);
  }

  if (opt_dry_run) {
    fprintf(stderr, " andoc -o %s", opt_output ? opt_output : "a.out");
    for (int i = 0; i < resolved.len; i++)
      fprintf(stderr, " %s", resolved.data[i]);
    fprintf(stderr, "\n");
    return 0;
  }

  int rc = link_cc(&resolved);
  cleanup_temps();
  return rc;
}

//
// The ld personality
//

static int ld_main(StringArray *raw) {
  StringArray args = {0};
  expand_responses(raw, &args);
  // "andoc ld --target=TRIPLE ...": the target when the program name has none.
  for (int i = 0; i < args.len; i++)
    if (startswith(args.data[i], "--target=")) {
      target_opt = args.data[i] + 9;
      memmove(args.data + i, args.data + i + 1, sizeof(char *) * (args.len - i - 1));
      args.len--;
      i--;
    }
  setup_target();

  LinkOptions lo;
  memset(&lo, 0, sizeof(lo));
  lo.output = target.os == OS_WINDOWS ? "a.exe" : "a.out";
  lo.page_size = 0x10000;
  ld_parse(&lo, &args, false);
  if (target.os != OS_WINDOWS)
    check_static(&lo);
  if (lo.inputs.len == 0)
    drv_error("no input files");
  lo.allow_undefined = lo.shared;
  if (!lo.shared && !lo.entry && target.os != OS_WINDOWS)
    lo.entry = "_start";
  return link_main(&lo);
}

//
// The ar and ranlib personalities
//

typedef struct {
  ArchiveMember *items;
  int len, cap;
} MemberList;

static void ml_push(MemberList *l, ArchiveMember m) {
  if (l->len == l->cap) {
    l->cap = l->cap ? l->cap * 2 : 16;
    l->items = realloc(l->items, sizeof(ArchiveMember) * l->cap);
    if (!l->items)
      drv_error("out of memory");
  }
  l->items[l->len++] = m;
}

static int ml_find(MemberList *l, char *name) {
  for (int i = 0; i < l->len; i++)
    if (!strcmp(l->items[i].name, name))
      return i;
  return -1;
}

static void ml_load(MemberList *l, char *path) {
  size_t len = 0;
  char *data = read_file_contents(path, &len);
  if (!data)
    drv_error("%s: cannot read archive", path);
  ArchiveMember *mem = NULL;
  int n = ar_read((uint8_t *)data, len, &mem);
  for (int i = 0; i < n; i++)
    ml_push(l, mem[i]);
}

static int ar_main(StringArray *args) {
  if (args->len == 1 && !strcmp(args->data[0], "--version")) {
    printf("andoc ar (AndoC) %s\n", ANDOC_VERSION);
    return 0;
  }
  if (args->len < 2)
    drv_error("usage: ar [-]{dqrtpx}[cDSsTuv] archive [member...]");

  char *ops = args->data[0];
  if (*ops == '-')
    ops++;
  bool del = false, quick = false, repl = false, table = false;
  bool extract = false, print = false, verbose = false, index = false;
  for (char *c = ops; *c; c++) {
    switch (*c) {
    case 'd': del = true; break;
    case 'q': quick = true; break;
    case 'r': case 'u': repl = true; break;
    case 't': table = true; break;
    case 'x': extract = true; break;
    case 'p': print = true; break;
    case 's': index = true; break;
    case 'v': verbose = true; break;
    // T asks for a thin archive; an ordinary one does the same job.
    case 'c': case 'D': case 'U': case 'S': case 'T': break;
    default: drv_error("ar: unsupported operation or modifier '%c'", *c);
    }
  }

  char *archive = args->data[1];
  char **names = args->data + 2;
  int nnames = args->len - 2;

  MemberList list = {0};
  if (file_exists(archive))
    ml_load(&list, archive);
  else if (!repl && !quick)
    drv_error("%s: No such file or directory", archive);

  if (table || extract || print) {
    for (int i = 0; i < list.len; i++) {
      ArchiveMember *m = &list.items[i];
      if (nnames && !named(names, nnames, m->name))
        continue;
      if (table)
        printf("%s\n", m->name);
      if (print)
        fwrite(m->data, 1, m->len, stdout);
      if (extract) {
        FILE *fp = fopen(m->name, "wb");
        if (!fp)
          drv_error("%s: cannot create file", m->name);
        fwrite(m->data, 1, m->len, fp);
        fclose(fp);
        if (verbose)
          printf("x - %s\n", m->name);
      }
    }
  }

  if (del) {
    for (int i = 0; i < nnames; i++) {
      int idx = ml_find(&list, names[i]);
      if (idx < 0) {
        fprintf(stderr, "ar: no entry %s in archive\n", names[i]);
        continue;
      }
      memmove(&list.items[idx], &list.items[idx + 1], sizeof(ArchiveMember) * (list.len - idx - 1));
      list.len--;
      if (verbose)
        printf("d - %s\n", names[i]);
    }
  }

  if (repl || quick) {
    for (int i = 0; i < nnames; i++) {
      size_t len = 0;
      char *data = read_file_contents(names[i], &len);
      if (!data)
        drv_error("%s: No such file or directory", names[i]);
      ArchiveMember m = {basename_of(names[i]), (uint8_t *)data, len};
      int idx = repl ? ml_find(&list, m.name) : -1;
      if (idx >= 0)
        list.items[idx] = m;
      else
        ml_push(&list, m);
      if (verbose)
        printf("%s - %s\n", idx >= 0 ? "r" : "a", m.name);
    }
  }

  if (del || repl || quick || index)
    ar_write(archive, list.items, list.len);
  return 0;
}

static int ranlib_main(StringArray *args) {
  int nfiles = 0;
  for (int i = 0; i < args->len; i++) {
    char *a = args->data[i];
    if (a[0] == '-')
      continue;  // options such as -t or -D are accepted and ignored
    nfiles++;
    if (!file_exists(a))
      drv_error("%s: No such file or directory", a);
    size_t len = 0;
    char *data = read_file_contents(a, &len);
    if (!data)
      drv_error("%s: cannot read archive", a);
    ArchiveMember *mem = NULL;
    int n = ar_read((uint8_t *)data, len, &mem);
    ar_write(a, mem, n < 0 ? 0 : n);
  }
  if (nfiles == 0)
    drv_error("usage: ranlib archive...");
  return 0;
}

//
// Entry point: pick the personality from argv[0] and the first argument.
//

int main(int argc, char **argv) {
  owner_pid = getpid();
  prog_path = argv[0];
#ifdef JOB_RERUNS_ANDOC
  orig_argc = argc;
  orig_argv = argv;
#endif
  char *base = basename_of(argv[0]);
#ifdef _WIN32
  // "andoc.exe", "ld.exe": the personality is the name without the suffix.
  size_t blen = strlen(base);
  if (blen > 4 && !strcasecmp(base + blen - 4, ".exe"))
    base = xstrndup(base, blen - 4);
#endif

  StringArray args = {0};
  for (int i = 1; i < argc; i++)
    strarray_push(&args, argv[i]);

  // "<triple>-<tool>": the part before the last '-' is a target when it parses.
  char *tool = base;
  char *dash = strrchr(base, '-');
  if (dash) {
    Target t;
    if (dash != base && target_parse(xstrndup(base, dash - base), &t))
      name_triple = xstrndup(base, dash - base);
    tool = dash + 1;
  }

  if (!strcmp(tool, "ld") || !strcmp(tool, "ld.lld"))
    mode = MODE_LD;
  else if (!strcmp(tool, "ar"))
    mode = MODE_AR;
  else if (!strcmp(tool, "ranlib"))
    mode = MODE_RANLIB;
  else if (!strcmp(tool, "andoc") && args.len > 0) {
    char *sub = args.data[0];
    Mode m = MODE_CC;
    if (!strcmp(sub, "ld"))
      m = MODE_LD;
    else if (!strcmp(sub, "ar"))
      m = MODE_AR;
    else if (!strcmp(sub, "ranlib"))
      m = MODE_RANLIB;
    if (m != MODE_CC) {
      mode = m;
      memmove(args.data, args.data + 1, sizeof(char *) * (args.len - 1));
      args.len--;
    }
  }

  // --driver-mode=, as clang has it, is for where the program has one name only.
  cxx_driver = endswith(base, "++") || !strcmp(tool, "c++");
  for (int i = 0; mode == MODE_CC && i < args.len; i++) {
    if (!startswith(args.data[i], "--driver-mode="))
      continue;
    char *name = args.data[i] + strlen("--driver-mode=");
    if (strcmp(name, "g++") && strcmp(name, "gcc"))
      drv_error("unknown --driver-mode '%s': g++ and gcc are supported", name);
    cxx_driver = !strcmp(name, "g++");
    memmove(args.data + i, args.data + i + 1, sizeof(char *) * (args.len - i - 1));
    args.len--;
    i--;
  }

  switch (mode) {
  case MODE_LD:
    return ld_main(&args);
  case MODE_AR:
    return ar_main(&args);
  case MODE_RANLIB:
    return ranlib_main(&args);
  case MODE_CC:
    break;
  }
  return cc_main(&args);
}
