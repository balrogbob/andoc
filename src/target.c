// target.c - target triples and per-target properties.
#include "andoc.h"

Target target;

static void fill(Target *t) {
  t->char_is_unsigned = (t->arch == ARCH_ARM64);
  t->long_double_size = 16;
  // Android uses IEEE quad long double on both 64-bit ABIs; aarch64 Linux
  // does too. x86_64 Linux uses the x87 80-bit format padded to 16 bytes.
  t->long_double_is_quad = !(t->arch == ARCH_X86_64 && t->os == OS_LINUX);
  t->pic = true;
  char *arch = t->arch == ARCH_ARM64 ? "aarch64" : "x86_64";
  if (t->os == OS_ANDROID)
    t->triple = format("%s-linux-android%d", arch, t->api_level);
  else
    t->triple = format("%s-linux-gnu", arch);
}

bool target_parse(char *triple, Target *out) {
  Target t = {0};
  if (startswith(triple, "aarch64") || startswith(triple, "arm64"))
    t.arch = ARCH_ARM64;
  else if (startswith(triple, "x86_64") || startswith(triple, "amd64"))
    t.arch = ARCH_X86_64;
  else
    return false;

  char *android = strstr(triple, "android");
  if (android) {
    t.os = OS_ANDROID;
    char *num = android + strlen("android");
    t.api_level = isdigit((unsigned char)*num) ? atoi(num) : 24;
  } else if (strstr(triple, "linux") || !strchr(triple, '-')) {
    // A bare "aarch64"/"x86_64" means the same OS as the host.
    Target host;
    target_set_host_default(&host);
    if (strchr(triple, '-')) {
      t.os = OS_LINUX;
    } else {
      t.os = host.os;
      t.api_level = host.api_level;
    }
  } else {
    return false;
  }
  fill(&t);
  *out = t;
  return true;
}

void target_set_host_default(Target *out) {
  Target t = {0};
#if defined(__aarch64__)
  t.arch = ARCH_ARM64;
#else
  t.arch = ARCH_X86_64;
#endif
#if defined(__ANDROID__)
  t.os = OS_ANDROID;
#ifdef __ANDROID_API__
  t.api_level = __ANDROID_API__ < 24 ? 24 : __ANDROID_API__;
#else
  t.api_level = 24;
#endif
#else
  t.os = OS_LINUX;
#endif
  fill(&t);
  *out = t;
}
