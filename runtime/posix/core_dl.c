/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* core_dl.c - dlopen, dlsym, dlclose, dlerror, dladdr on LoadLibraryW and
 * GetProcAddress. dlopen(NULL) returns the program's module; RTLD_DEFAULT
 * searches the program then every loaded module; RTLD_NEXT searches the
 * modules other than the one containing the caller's return address...
 * approximated as "every module but the program". RTLD_NOLOAD only finds a
 * module that is loaded already. A name without a directory and without a
 * dot gets ".dll" appended (as LoadLibrary does). */
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include "px_internal.h"

static _Thread_local char *dl_err;
static _Thread_local char dl_errbuf[512];

static void set_err(const char *what, const char *name) {
  DWORD e = GetLastError();
  size_t n = 0;
  const char *parts[3] = {what, name ? ": " : "", name ? name : ""};
  for (int i = 0; i < 3; i++)
    for (const char *p = parts[i]; *p && n < sizeof dl_errbuf - 40; p++)
      dl_errbuf[n++] = *p;
  /* append the Win32 error number */
  char num[16];
  int k = 0;
  do {
    num[k++] = (char)('0' + e % 10);
    e /= 10;
  } while (e && k < 15);
  const char *mid = " (Windows error ";
  for (const char *p = mid; *p; p++)
    dl_errbuf[n++] = *p;
  while (k)
    dl_errbuf[n++] = num[--k];
  dl_errbuf[n++] = ')';
  dl_errbuf[n] = 0;
  dl_err = dl_errbuf;
}

void *dlopen(const char *file, int mode) {
  if (!file)
    return GetModuleHandleW(NULL);
  px_wchar *w = __px_path_w(file);
  if (!w) {
    set_err("dlopen: bad name", file);
    return NULL;
  }
  HMODULE h;
  if (mode & RTLD_NOLOAD)
    h = GetModuleHandleW(w);
  else
    h = LoadLibraryW(w);
  free(w);
  if (!h)
    set_err("dlopen: cannot load", file);
  return h;
}

static HMODULE *modules(DWORD *count) {
  DWORD need = 0;
  HMODULE one;
  if (!K32EnumProcessModules(GetCurrentProcess(), &one, sizeof one, &need) || !need)
    return NULL;
  HMODULE *m = malloc(need + 16 * sizeof(HMODULE));
  if (!m)
    return NULL;
  DWORD got = 0;
  if (!K32EnumProcessModules(GetCurrentProcess(), m, need + 16 * sizeof(HMODULE), &got)) {
    free(m);
    return NULL;
  }
  *count = got / sizeof(HMODULE);
  return m;
}

void *dlsym(void *handle, const char *name) {
  void *p = NULL;
  if (handle == RTLD_DEFAULT || handle == RTLD_NEXT) {
    HMODULE self = GetModuleHandleW(NULL);
    if (handle == RTLD_DEFAULT)
      p = (void *)GetProcAddress(self, name);
    if (!p) {
      DWORD n = 0;
      HMODULE *m = modules(&n);
      for (DWORD i = 0; m && i < n && !p; i++)
        if (m[i] != self)
          p = (void *)GetProcAddress(m[i], name);
      free(m);
    }
  } else {
    p = (void *)GetProcAddress((HMODULE)handle, name);
  }
  if (!p)
    set_err("dlsym: undefined symbol", name);
  return p;
}

int dlclose(void *handle) {
  if (!handle || handle == GetModuleHandleW(NULL))
    return 0;
  if (!FreeLibrary((HMODULE)handle)) {
    set_err("dlclose: invalid handle", NULL);
    return -1;
  }
  return 0;
}

char *dlerror(void) {
  char *e = dl_err;
  dl_err = NULL;
  return e;
}

/* dladdr: the module containing addr (no symbol names: dli_sname = NULL). */
int dladdr(const void *addr, Dl_info *info) {
  MEMORY_BASIC_INFORMATION mbi;
  if (!VirtualQuery(addr, &mbi, sizeof mbi) || !mbi.AllocationBase || mbi.Type != MEM_IMAGE)
    return 0;
  static _Thread_local char fname[1024];
  px_wchar w[1024];
  DWORD n = GetModuleFileNameW((HMODULE)mbi.AllocationBase, w, 1023);
  fname[0] = 0;
  if (n) {
    w[n] = 0;
    char *s = __px_path_from_w(w);
    if (s) {
      strncpy(fname, s, sizeof fname - 1);
      fname[sizeof fname - 1] = 0;
      free(s);
    }
  }
  info->dli_fname = fname;
  info->dli_fbase = mbi.AllocationBase;
  info->dli_sname = NULL;
  info->dli_saddr = NULL;
  return 1;
}
