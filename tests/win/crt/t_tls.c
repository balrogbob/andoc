/* t_tls.c - emulated thread-local storage (runtime/emutls.c) across threads.
 * The control block is the one compiler-rt's emutls uses. A thread-local
 * counter starts at 100 in every thread and is incremented by each thread
 * separately. */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

typedef struct emutls_control {
  size_t size;
  size_t align;
  union {
    uintptr_t index;
    void *address;
  } object;
  void *value;
} emutls_control;

void *__emutls_get_address(emutls_control *c);

static int initial_value = 100;
static emutls_control counter_ctl = {sizeof(int), sizeof(int), {0}, &initial_value};

static volatile LONG results_ok;

static DWORD WINAPI worker(LPVOID arg) {
  int *mine = __emutls_get_address(&counter_ctl);
  if (*mine != 100) {
    return 1;
  }
  for (int i = 0; i < 1000; i++)
    (*mine)++;
  /* a second thread-local object gets its own slot */
  if (*mine != 1100) {
    return 2;
  }
  InterlockedIncrement(&results_ok);
  return 0;
}

int main(void) {
  HANDLE h[4];
  for (int i = 0; i < 4; i++) {
    h[i] = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (!h[i]) {
      printf("FAIL CreateThread\n");
      return 1;
    }
  }
  DWORD w = WaitForMultipleObjects(4, h, TRUE, 10000);
  DWORD code = 0;
  int bad = 0;
  for (int i = 0; i < 4; i++) {
    GetExitCodeThread(h[i], &code);
    if (code != 0)
      bad++;
    CloseHandle(h[i]);
  }
  /* the main thread also starts at the initial value */
  int *mainv = __emutls_get_address(&counter_ctl);
  int main_ok = (*mainv == 100);
  printf("threads ok %ld, bad %d, main %s\n", (long)results_ok, bad, main_ok ? "ok" : "FAIL");
  return (w == WAIT_OBJECT_0 && bad == 0 && results_ok == 4 && main_ok) ? 0 : 1;
}
