// weak.c - undefined weak function. The guarded call is skipped; an
// unguarded call (taken when an argument is given) jumps through a PLT slot
// that holds 0 and faults at address 0.
extern void wf(void) __attribute__((weak));
int main(int argc, char **argv) {
  (void)argv;
  if (argc > 1)
    wf();
  if (wf)
    wf();
  return 0;
}
