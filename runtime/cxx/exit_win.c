// exit_win.c - what the C libraries of Windows leave out of the C++ ABI: the
// destructors of static objects (__cxa_atexit) and of thread_local ones.
#ifdef __ANDOC_WINDOWS__
#include "cxxabi.h"

typedef struct Entry {
  struct Entry *next;
  Destructor destructor;
  void *obj;
} Entry;

int atexit(void (*)(void));
void AcquireSRWLockExclusive(void **);
void ReleaseSRWLockExclusive(void **);
int InitOnceExecuteOnce(void **once, int (*)(void **, void *, void **), void *, void **);
extern const unsigned char __ImageBase[];

static bool in_dll(void) {
  const unsigned char *pe = __ImageBase + *(const int32_t *)(__ImageBase + 0x3c);
  return *(const uint16_t *)(pe + 22) & 0x2000;   // IMAGE_FILE_HEADER.Characteristics
}

static bool push(Entry **list, Destructor d, void *obj) {
  Entry *e = malloc(sizeof *e);
  if (!e)
    return false;
  *e = (Entry){*list, d, obj};
  *list = e;
  return true;
}

static void run_last(Entry **list) {
  Entry *e = *list;
  *list = e->next;
  Destructor d = e->destructor;
  void *obj = e->obj;
  free(e);
  d(obj);
}

// --- thread_local objects ------------------------------------------------------

static _Thread_local Entry *thread_list;

// Called for the thread that ends, by emutls.c and by the POSIX layer.
void __andoc_thread_dtors(void) {
  while (thread_list)
    run_last(&thread_list);
}

#ifdef __ANDOC_POSIX__
static void before_exit(void) {}   // exit() calls __andoc_thread_dtors
#else
int _register_thread_local_exe_atexit_callback(void (*)(void *, unsigned, void *));
static void main_ends(void *module, unsigned reason, void *reserved) { __andoc_thread_dtors(); }
static int register_main(void **once, void *arg, void **context) {
  _register_thread_local_exe_atexit_callback(main_ends);
  return 1;
}
static void before_exit(void) {
  static void *once;
  if (!in_dll())
    InitOnceExecuteOnce(&once, register_main, NULL, NULL);
}
#endif

int __cxa_thread_atexit(Destructor d, void *obj, void *module) {
  before_exit();
  return push(&thread_list, d, obj) ? 0 : -1;
}

// --- Static objects --------------------------------------------------------------

static Entry *list;
static void *lock;

static void run_one(void) {
  AcquireSRWLockExclusive(&lock);
  Entry *e = list;
  if (e)
    list = e->next;
  ReleaseSRWLockExclusive(&lock);
  if (e) {
    e->destructor(e->obj);
    free(e);
  }
}

// In a program the destructors take their turn among the functions given to
// atexit. In a DLL they run when it is unloaded, at the latest when the process
// ends.
int __cxa_atexit(Destructor d, void *obj, void *module) {
  AcquireSRWLockExclusive(&lock);
  bool ok = push(&list, d, obj);
  ReleaseSRWLockExclusive(&lock);
  return !ok || (!in_dll() && atexit(run_one)) ? -1 : 0;
}

__attribute__((destructor)) static void unload(void) {
  if (in_dll())
    __andoc_thread_dtors();
  while (list)
    run_one();
}
#else
typedef int exit_win_unused;
#endif
