// loader.c - loads two DLLs that share one preferred ImageBase, so at least one
// of them is rebased, and checks that their pointers were fixed up.
#include "common.h"
typedef MS int (*getfn)(void);
typedef MS int (*addfn)(int, int);
MS void start(void) {
  void *h1 = LoadLibraryA("dll1.dll"), *h2 = LoadLibraryA("dll2.dll");
  if (!h1 || !h2) { out("load failed\n"); ExitProcess(1); }
  int rebased = ((unsigned long)h1 != 0x180000000ul) + ((unsigned long)h2 != 0x180000000ul);
  out("distinct bases "); out(h1 != h2 ? "yes" : "no"); out("\n");
  out("at least one rebased "); out(rebased >= 1 ? "yes" : "no"); out("\n");
  out("dll1 get "); outnum(((getfn)GetProcAddress(h1, "dll_get"))()); out("\n");
  out("dll2 get "); outnum(((getfn)GetProcAddress(h2, "dll_get"))()); out("\n");
  out("dll1 call "); outnum(((getfn)GetProcAddress(h1, "dll_call"))()); out("\n");
  out("dll2 call "); outnum(((getfn)GetProcAddress(h2, "dll_call"))()); out("\n");
  out("dll1 add "); outnum(((addfn)GetProcAddress(h1, "dll_add"))(2, 3)); out("\n");
  out("dll2 add "); outnum(((addfn)GetProcAddress(h2, "dll_add"))(2, 3)); out("\n");
  out("dll1 counter "); outnum(*(int *)GetProcAddress(h1, "dll_counter")); out("\n");
  out("dll2 attaches "); outnum(((getfn)GetProcAddress(h2, "dll_attaches"))()); out("\n");
  ExitProcess(0);
}
